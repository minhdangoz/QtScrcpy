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
"%qt_root%\bin\windeployqt.exe" --release --compiler-runtime --no-translations "%publish_path%\QtScrcpy.exe"
exit /b %errorlevel%
