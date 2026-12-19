@echo off
setlocal
set "cpu_arch=%~1"
if not "%cpu_arch%"=="x64" if not "%cpu_arch%"=="x86" exit /b 1
if "%~2"=="" exit /b 1
set "publish_path=%~dp0%~2"
set "build_mode=%~3"
if not defined build_mode set "build_mode=Release"
set "qt_root=%QT_ROOT_DIR%"
if not defined qt_root (
    if "%cpu_arch%"=="x64" (set "qt_root=%ENV_QT_PATH%\msvc2019_64") else (set "qt_root=%ENV_QT_PATH%\msvc2019")
)
if not exist "%qt_root%\bin\windeployqt.exe" exit /b 1
set "project_root=%~dp0..\.."
set "release_path=%project_root%\output\%cpu_arch%\%build_mode%"
if not exist "%release_path%\QtScrcpy.exe" exit /b 1
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" exit /b 1
for /f "usebackq tokens=*" %%I in (`call "%vswhere%" -latest -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vs_install=%%I"
if not defined vs_install exit /b 1
call "%vs_install%\VC\Auxiliary\Build\vcvarsall.bat" %cpu_arch%
if errorlevel 1 exit /b 1
if exist "%publish_path%" (
    echo Destination exists: %publish_path%
    exit /b 1
)
mkdir "%publish_path%"
if errorlevel 1 exit /b 1
xcopy "%release_path%\*" "%publish_path%\" /E /I /Y >nul
if errorlevel 1 exit /b 1
xcopy "%project_root%\keymap" "%publish_path%\keymap\" /E /I /Y >nul
if errorlevel 1 exit /b 1
xcopy "%project_root%\config" "%publish_path%\config\" /E /I /Y >nul
if errorlevel 1 exit /b 1
del /q "%publish_path%\*.lib" "%publish_path%\*.pdb" 2>nul
set "deploy_mode=--release"
if "%build_mode%"=="Debug" set "deploy_mode=--debug"
"%qt_root%\bin\windeployqt.exe" %deploy_mode% --compiler-runtime --no-translations "%publish_path%\QtScrcpy.exe"
if errorlevel 1 exit /b 1
rem Ship the matching app-local CRT, so the ZIP runs without an installer.
for /d %%D in ("%VCToolsRedistDir%%cpu_arch%\Microsoft.VC*.CRT") do copy /y "%%~D\*.dll" "%publish_path%\" >nul
if not exist "%publish_path%\vcruntime140.dll" exit /b 1
if not exist "%publish_path%\msvcp140.dll" exit /b 1
exit /b 0
