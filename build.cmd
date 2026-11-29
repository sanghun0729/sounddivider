@echo off
setlocal
cd /d "%~dp0"
if not defined VCToolsInstallDir (
  for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%I\VC\Auxiliary\Build\vcvars64.bat" >nul
)
if not exist build mkdir build
rc /nologo /fobuild\mixer.res mixer.rc || exit /b 1
cl /nologo /std:c++17 /utf-8 /EHsc /W4 /O2 /MT /DNOMINMAX /DUNICODE /D_UNICODE main.cpp updater.cpp build\mixer.res /Fobuild\ /Febuild\SoundDivider.exe /link /subsystem:windows ole32.lib uuid.lib comctl32.lib shell32.lib user32.lib gdi32.lib winhttp.lib bcrypt.lib version.lib urlmon.lib || exit /b 1
python "%~dp0distribution\sbom.py" build\SoundDivider.exe || exit /b 1
if /i "%~1"=="test" (
  cl /nologo /std:c++17 /utf-8 /EHsc /W4 /O2 /MT /DNOMINMAX /DUNICODE /D_UNICODE verify.cpp /Fobuild\verify.obj /Febuild\verify.exe /link ole32.lib uuid.lib || exit /b 1
  build\verify.exe || exit /b 1
)
