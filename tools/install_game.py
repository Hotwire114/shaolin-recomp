"""Create the private native Shaolin build from the game its owner installed.

The distributed launcher holds no game bytes, translated functions or compiled game. This
script produces those only inside the player's own installation, from their own disc:

  1. the boot executable SLES_016.58 is read from the disc and checked against its SHA-256;
  2. the psxrecomp recompiler translates it to C;
  3. the code modules in BIN/OVER.FLD are checked against recipe/overlays.json (addresses
     and digests only) and translated ahead of time (aot_overlay_pipeline.py);
  4. the runtime, the generated code and the Shaolin PC sources are compiled;
  5. the game is staged in runtime/ with its overlay toolchain (stage_overlay_toolchain.py),
     so code the game loads later from its archives is compiled in the background too.

  install_game.py --data-root <dir> --workspace <toolkit dir> [--force-compile]
"""
import argparse, hashlib, json, os, pathlib, re, shutil, struct, subprocess, sys, threading, time
from disc import Disc, DiscError
import setup_report

EXE_NAME = 'SLES_016.58'
EXE_HASH = '00f84ef128796f4e6d518112ebb43ab60fefdeaadccf6dfc8d1167c4d77f249b'
FRAMEWORK_REVISION = '7b3b1ea2869721d9d1fe546778952db3820c077d'
BUILD_ID = 'sh-pc-1.29'   # bump with any change that needs every player's game rebuilt
SOURCES = ['shaolin_pc.c', 'pc_menu.c', 'sh_window.cpp', 'sh_camera.c', 'sh_ghost.c', 'sh_fgkey.c', 'sh_hdart.c', 'sh_villagers.c', 'sh_mainmenu.c', 'sh_achievements.c', 'sh_achievements.h', 'sh_bossstyle.c', 'sh_boss_art.h', 'sh_lifebar.c', 'sh_gauntlet.c', 'sh_practice.c', 'sh_fight.h', 'sh_pgo.c']

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('--data-root', type=pathlib.Path, required=True)
ap.add_argument('--workspace', type=pathlib.Path, required=True)
ap.add_argument('--force-compile', action='store_true')
args = ap.parse_args()
store = setup_report.plain_path(args.data_root.resolve()) or args.data_root.resolve()
workspace = setup_report.plain_path(args.workspace.resolve()) or args.workspace.resolve()
PYTHON = str(setup_report.plain_path(sys.executable) or sys.executable)
package = pathlib.Path(__file__).resolve().parent.parent
X = '.exe' if os.name == 'nt' else ''
store.mkdir(parents=True, exist_ok=True)
log = (store / 'build.log').open('w', encoding='utf-8', buffering=1)
STEP = ['starting']

def say(message): log.write(message + '\n'); print(message, flush=True)
def status(message, percent=None):
    say(message); STEP[0] = message.split(':')[0].split(' (')[0]
    text = message + (f'\nprogress={percent}\n' if percent is not None else '')
    (store / 'build-status.txt').write_text(text, encoding='utf-8')
say(setup_report.header('install_game.py', package, store, workspace))

def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''): h.update(block)
    return h.hexdigest()
def toml_path(path): return json.dumps(pathlib.Path(path).resolve().as_posix())
def required(path):
    if not pathlib.Path(path).exists(): raise RuntimeError('Missing local build dependency: ' + str(path))
    return pathlib.Path(path)
def run(command, env=None, out=None):
    say('Running ' + pathlib.Path(str(command[0])).name)
    r = subprocess.run([str(x) for x in command], env=env, stdout=out or log, stderr=subprocess.STDOUT,
                       creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    if r.returncode:
        say(setup_report.tool_failed(pathlib.Path(str(command[0])).name, r.returncode, STEP[0], pathlib.Path((out or log).name)))
        raise RuntimeError(f'{pathlib.Path(str(command[0])).name} failed (exit {r.returncode}) during "{STEP[0]}"; see build.log.')

def build_jobs():
    """One job per CPU thread (one left for the PC), at most one per 0.75 GB of free memory."""
    memory_jobs = 2
    if os.name == 'nt':
        import ctypes
        class Memory(ctypes.Structure):
            _fields_ = [('length', ctypes.c_ulong), ('load', ctypes.c_ulong)] + [(n, ctypes.c_ulonglong) for n in
                        ('total', 'available', 'page_total', 'page_available', 'virtual_total', 'virtual_available', 'extended')]
        m = Memory(); m.length = ctypes.sizeof(m)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)): memory_jobs = int(m.available / (0.75 * 2**30))
    return max(2, min((os.cpu_count() or 2) - 1, memory_jobs))
JOBS = int(os.environ.get('SH_BUILD_JOBS') or build_jobs())

def pe_dependencies(file):
    """Imported DLL names of a PE file (parsed, never executed)."""
    b = pathlib.Path(file).read_bytes()
    if len(b) < 64 or b[:2] != b'MZ': return []
    pe = struct.unpack_from('<I', b, 60)[0]
    count = struct.unpack_from('<H', b, pe + 6)[0]; optional = struct.unpack_from('<H', b, pe + 20)[0]; opt = pe + 24
    magic = struct.unpack_from('<H', b, opt)[0]; directory = opt + (112 if magic == 0x20b else 96)
    imports = struct.unpack_from('<I', b, directory + 8)[0]; sections = []
    for n in range(count):
        p = opt + optional + 40 * n; vsize, rva, size, offset = struct.unpack_from('<4I', b, p + 8)
        sections.append((rva, max(vsize, size), offset))
    def address(rva):
        for base, size, off in sections:
            if base <= rva < base + size: return off + rva - base
        raise ValueError('Invalid import RVA')
    if not imports: return []
    p = address(imports); names = []
    while p + 20 <= len(b):
        row = struct.unpack_from('<5I', b, p); p += 20
        if not any(row): break
        pos = address(row[3]); end = b.find(b'\0', pos, pos + 256)
        names.append(b[pos:end].decode('ascii'))
    return names

class NinjaProgress(threading.Thread):
    """build-status.txt "progress=" from ninja's [done/total] lines in the build log."""
    def __init__(self, path, lo, hi, label):
        super().__init__(daemon=True); self.path = path; self.lo = lo; self.hi = hi; self.label = label
        self.done = threading.Event(); self.percent = lo
    def run(self):
        while not self.done.wait(2):
            try:
                text = self.path.read_text(encoding='utf-8', errors='replace')[-20000:]
                m = re.findall(r'\[(\d+)/(\d+)\]', text)
                if m:
                    a, b = map(int, m[-1]); p = self.lo + (self.hi - self.lo) * a // max(1, b)
                    self.percent = max(self.percent, min(self.hi, p))
                status(f'{self.label}: {self.percent}% - keep this window open', self.percent)
            except Exception: pass

def overlay_profile(tools_python, disc_hash):
    """recipe/overlays.json -> the psxrecomp AOT profile, after checking every member of the
    player's OVER.FLD against the recipe's digests."""
    sys.path.insert(0, str(package / 'tools')); import overlay_profile as op
    recipe = json.loads((package / 'recipe/overlays.json').read_text())
    profile = store / 'compile/stage2/overlays.json'
    op.build(str(package / 'recipe/overlays.json'), str(profile), disc_sha256=disc_hash)
    return profile, len(recipe['members'])

try:
    image = required(store / 'game-disc.bin'); disc = Disc(image)
    record = next((e for e in disc.inventory() if e['path'] == '/' + EXE_NAME), None)
    if not record: raise DiscError('Installed disc does not contain the supported game')
    original = disc.read(record)
    if hashlib.sha256(original).hexdigest() != EXE_HASH: raise DiscError('Unsupported game revision')
    over = next((e for e in disc.inventory() if e['path'] == '/BIN/OVER.FLD'), None)
    if not over: raise DiscError('Installed disc does not contain the supported game')
    over_bytes = disc.read(over)
    recipe = json.loads((package / 'recipe/overlays.json').read_text())
    for m in recipe['members']:
        o, n = int(m['file_offset'], 16), int(m['size'], 16)
        if hashlib.sha256(over_bytes[o:o + n]).hexdigest() != m['sha256']: raise DiscError('Unsupported game revision (code modules differ)')
    stride = disc.sector_size; disc.close()
    status('Checking your game files', 2)
    image_hash = digest(image)
    inputs = store / 'inputs'; inputs.mkdir(exist_ok=True); exe = inputs / EXE_NAME; exe.write_bytes(original)
    cue = store / 'installed-disc.cue'
    cue.write_text('FILE "game-disc.bin" BINARY\n  TRACK 01 ' + ('MODE2/2352' if stride == 2352 else 'MODE1/2048') + '\n    INDEX 01 00:00:00\n')
    toolbin = required(workspace / 'work/tooling/toolchain/bin'); framework = required(workspace / 'work/upstream/psxrecomp')
    recompiler = required(workspace / ('work/build-framework/psxrecomp-game' + X))
    env = os.environ.copy(); env['PATH'] = str(toolbin) + os.pathsep + env.get('PATH', '')
    env['SOURCE_DATE_EPOCH'] = '1792281600'   # reproducible: every player's build of the same disc is identical
    temp = store / 'build-temp'; temp.mkdir(exist_ok=True); env['TMP'] = env['TEMP'] = env['TMPDIR'] = str(temp)

    # 1-2. The boot executable.
    status('Generating native game code from your installed files', 4)
    private = store / 'compile'; stage = private / 'stage2'; (stage / 'bios').mkdir(parents=True, exist_ok=True)
    shutil.copy2(framework / 'bios/SCPH1001.toml', stage / 'bios/SCPH1001.toml')
    (private / 'seeds.txt').write_text('0x80051648\n')
    game = stage / 'game.toml'
    game.write_text(f'''[game]
name="Shaolin Local Build"
id="SLES-01658"
exe={toml_path(exe)}
disc={toml_path(cue)}
load_address="0x80010000"
entry_pc="0x80051648"
text_size="0x58800"
stack_base="0x801FFFF0"
[recompiler]
bios_config={toml_path(framework / 'bios/SCPH1001.toml')}
seeds={toml_path(private / 'seeds.txt')}
strict=true
out_dir={toml_path(private / 'framework-generated')}
[widescreen.cull]
auto_screen_x=true
[runtime]
bios_hle=false
openbios=true
[video]
renderer="opengl"
''', encoding='utf-8')
    run([recompiler, '--config', game, '--project-root', framework], env=env)

    # 3. The code modules in OVER.FLD.
    status('Preparing native code modules from your installed files', 8)
    profile, count = overlay_profile(PYTHON, image_hash)
    run([PYTHON, framework / 'tools/aot_overlay_pipeline.py', 'static', '--profile', profile, '--game-toml', game,
         '--recompiler', recompiler, '--work-dir', stage / 'aot-build', '--gcc', toolbin / ('clang' + X),
         '--workers', str(max(2, JOBS)), '--out-dir', stage / 'overlays', '--cmake', toolbin / ('cmake' + X)], env=env)

    # 4-5. Compile and stage.
    source = store / 'runtime-project'; source.mkdir(exist_ok=True)
    shutil.copy2(package / 'source/runtime-CMakeLists.txt', source / 'CMakeLists.txt')
    for name in SOURCES: shutil.copy2(package / 'source' / name, source / name)
    # Online play: the pinned packages setup unpacked (runtime-CMakeLists.txt links them when all
    # three are there). A stale copy from an earlier build is replaced, a missing one removed.
    for name in ('recomp-ui', 'recomp-net', 'retcomm-rbengine'):
        target = source / name
        if target.exists(): shutil.rmtree('\\\\?\\' + str(target) if os.name == 'nt' else target)
        if (store / 'online' / name).is_dir() and (store / 'online' / 'online-ready.txt').is_file():
            shutil.copytree(store / 'online' / name, target)
    # The online rooms screen in Shaolin's colours: recomp-ui has only built-in console themes, so
    # source/sh_lobby_theme.h goes into this build's copy of its theme header and the PlayStation
    # theme name returns it. A recomp-ui pin without the expected text keeps its own look.
    theme_h = source / 'recomp-ui/src/common/launcher_theme.h'
    if theme_h.is_file():
        anchor = 'static inline LauncherTheme launcher_theme_by_name(const char* name) {'
        text = theme_h.read_text(encoding='utf-8')
        if text.count(anchor) == 1:
            ours = (package / 'source/sh_lobby_theme.h').read_text(encoding='utf-8')
            pick = ("\n    if (name && (name[0] == 'p' || name[0] == 'P') && (name[1] == 's' || name[1] == 'S'))"
                    "\n        return launcher_theme_shaolin();   /* Shaolin Recomp */")
            theme_h.write_text(text.replace(anchor, ours + '\n' + anchor + pick), encoding='utf-8')
        else: say('recomp-ui theme header changed: the online screen keeps its own colours')
    # recomp-ui leaves a few colours at ImGui's grey-blue defaults (dialog title bars, table
    # headers and rules, the dimming behind a dialog); take them from the theme as well.
    style_cpp = source / 'recomp-ui/src/common/backends/imgui/launcher_imgui.cpp'
    if style_cpp.is_file():
        anchor = '    style.Colors[ImGuiCol_ScrollbarGrabHovered] = col(th.control_hovered);\n'
        text = style_cpp.read_text(encoding='utf-8')
        if text.count(anchor) == 1:
            extra = ('    /* Shaolin Recomp: the rest of the palette from the theme too */\n'
                     '    style.Colors[ImGuiCol_TitleBg]           = col(th.panel);\n'
                     '    style.Colors[ImGuiCol_TitleBgActive]     = col(th.control);\n'
                     '    style.Colors[ImGuiCol_TitleBgCollapsed]  = col(th.panel);\n'
                     '    style.Colors[ImGuiCol_TableHeaderBg]     = col(th.control);\n'
                     '    style.Colors[ImGuiCol_TableBorderStrong] = col(th.border);\n'
                     '    style.Colors[ImGuiCol_TableBorderLight]  = ImVec4(th.border.r, th.border.g, th.border.b, 0.45f);\n'
                     '    style.Colors[ImGuiCol_ModalWindowDimBg]  = ImVec4(th.background.r, th.background.g, th.background.b, 0.62f);\n'
                     '    style.Colors[ImGuiCol_SliderGrab]        = col(th.accent);\n'
                     '    style.Colors[ImGuiCol_SliderGrabActive]  = col(th.accent_dim);\n')
            style_cpp.write_text(text.replace(anchor, anchor + extra), encoding='utf-8')
        else: say('recomp-ui style code changed: dialog title bars keep their default colours')

    def build_game(build, runtime, lo, hi, label):
        configure = [toolbin / ('cmake' + X), '--fresh', '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                     '-DCMAKE_C_COMPILER=' + str(toolbin / ('clang' + X)), '-DCMAKE_CXX_COMPILER=' + str(toolbin / ('clang++' + X)),
                     '-DPSXRECOMP_ROOT=' + str(framework), '-DSH_PRIVATE_ROOT=' + str(private), '-DPSX_DEPS_OFFLINE=ON',
                     '-DPython3_EXECUTABLE=' + PYTHON, '-DPSX_PYTHON=' + PYTHON, '-DPSX_ENABLE_VULKAN=OFF']
        # ThinLTO backend jobs (about 1 GB each; the result is the same for any number) and the speed profile.
        configure.append('-DSH_LINK_JOBS=' + str(max(1, min(8, JOBS // 2))))
        profile_data = package / 'recipe/game.profdata'
        if profile_data.is_file(): configure.append('-DSH_PGO_USE=' + profile_data.as_posix())
        status(f'{label} ({JOBS} jobs) - keep this window open', lo)
        run(configure, env=env)
        progress = NinjaProgress(store / 'build.log', lo + 1, hi, label); progress.start()
        try:
            cmd = [toolbin / ('cmake' + X), '--build', build, '--target', 'sh-game', '-j', str(JOBS)]
            try: run(cmd, env=env)
            except RuntimeError: say('Build stopped; trying once more'); time.sleep(5); run(cmd, env=env)
        finally:
            progress.done.set(); progress.join()
        runtime.mkdir(exist_ok=True)
        built = required(build / ('ShaolinNative' + X)); shutil.copy2(built, runtime / built.name)
        run([PYTHON, framework / 'tools/release_stage.py', 'stage-execution', '--binary', runtime / built.name,
             '--manifest', required(build / 'ShaolinNative.execution.json')], env=env)
        if (build / 'bios').exists(): shutil.copytree(build / 'bios', runtime / 'bios', dirs_exist_ok=True)
        # The online rooms screen loads its fonts and pictures from assets\ beside the exe; recomp-ui
        # stages them in the build folder only. Without them it falls back to a bitmap font.
        if (build / 'assets').is_dir():
            if (runtime / 'assets').exists(): shutil.rmtree(runtime / 'assets')
            shutil.copytree(build / 'assets', runtime / 'assets')
            if (runtime / 'assets/img/brand_psx.tga').is_file():   # the corner emblem: Shaolin's, not the console's
                shutil.copy2(package / 'source/sh_lobby_brand.tga', runtime / 'assets/img/brand_psx.tga')
        queue = [runtime / built.name]; seen = set()
        while queue:
            for name in pe_dependencies(queue.pop()):
                if name.lower() in seen: continue
                seen.add(name.lower())
                src = next((p for p in [build / name, toolbin / name] if p.is_file()), None)
                if src: shutil.copy2(src, runtime / name); queue.append(runtime / name)
        run([PYTHON, package / 'tools/stage_overlay_toolchain.py', '--runtime', runtime, '--workspace', workspace], env=env)
        return runtime / built.name

    game_exe = build_game(store / 'runtime-build', store / 'runtime', 12, 96, 'Building your native game')
    runtime = store / 'runtime'; built = game_exe
    status('Putting your game in place', 97)
    receipt = {'schema': 1, 'created': time.strftime('%Y-%m-%d %H:%M:%S'), 'game_executable_sha256': EXE_HASH,
               'installed_disc_sha256': image_hash, 'runtime_sha256': digest(runtime / built.name),
               'framework_revision': FRAMEWORK_REVISION, 'build_id': BUILD_ID, 'overlay_modules': count,
               # the files runtime-CMakeLists.txt checks before it links online play
               'online': all((source / f).is_file() for f in ('recomp-ui/recomp_ui.cmake', 'recomp-net/CMakeLists.txt',
                                                             'retcomm-rbengine/include/retcomm_rbengine/snap_ring.h')),
               'original_disc_required_again': False, 'distributed_game_data_or_backend': False}
    (store / 'local-build.json').write_text(json.dumps(receipt, indent=2) + '\n')
    status('Local game installation is ready. Return to the launcher and select Play.', 100)
except Exception as error:
    say(setup_report.failure(error, STEP[0])); sys.exit(1)
finally:
    log.close()
