param([string]$CompilerRoot,[string]$Output)
# Builds ShaolinRecomp.exe (the launcher) with the toolkit's clang. Default compiler: the one
# setup installs (%LOCALAPPDATA%\ShaolinRecomp\toolkits\sh-toolkit-1\work\tooling\toolchain\bin).
# -Output writes the exe somewhere else (an absolute path); the default is beside this script.
$ErrorActionPreference='Stop'
if(-not $CompilerRoot){$CompilerRoot=Join-Path $env:LOCALAPPDATA 'ShaolinRecomp\toolkits\sh-toolkit-1\work\tooling\toolchain\bin'}
if(-not $Output){$Output=Join-Path $PSScriptRoot 'ShaolinRecomp.exe'}
$env:PATH=$CompilerRoot+';'+$env:PATH
$source=Join-Path $PSScriptRoot 'source'
$object=Join-Path $env:TEMP 'shaolin-launcher-res.o'
# The exe's version details come from SH_VERSION, so the two can't differ.
$found=Select-String -LiteralPath (Join-Path $source 'launcher.c') -Pattern '^#define SH_VERSION "(\d+)\.(\d+)\.(\d+)"' | Select-Object -First 1
if(-not $found){throw 'SH_VERSION was not found in source\launcher.c.'}
$parts=@($found.Matches[0].Groups[1].Value,$found.Matches[0].Groups[2].Value,$found.Matches[0].Groups[3].Value,'0')
$numbers='-DSH_RC_NUMBERS='+($parts -join ',')
$version='-DSH_RC_VERSION='+($parts -join '.')
Push-Location $source
try{
 & (Join-Path $CompilerRoot 'llvm-windres.exe') $numbers $version launcher.rc -O coff -o $object
 if($LASTEXITCODE -ne 0){throw 'Resource compilation failed.'}
 # 16 MB stack: the launcher keeps long-path buffers (32,768 characters) on the stack, and Play
 # alone needs about 1 MB of them when it runs from inside window message handling.
 & (Join-Path $CompilerRoot 'clang.exe') -std=c11 -O2 -Wall -Wextra -municode -mwindows -static '-Wl,--stack,16777216' launcher.c $object -o $Output -luser32 -lgdi32 -lcomdlg32 -lbcrypt -lshell32 -lshlwapi -lole32 -lwinhttp -ldwmapi -lwindowscodecs -luuid
 if($LASTEXITCODE -ne 0){throw 'Launcher build failed.'}
}finally{Pop-Location;Remove-Item -LiteralPath $object -ErrorAction SilentlyContinue}
