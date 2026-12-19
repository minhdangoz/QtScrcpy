@echo off
setlocal
set "build_mode=%~1"
if not defined build_mode set "build_mode=Release"
if "%build_mode%"=="Release" goto mode_ok
if "%build_mode%"=="Debug" goto mode_ok
if "%build_mode%"=="MinSizeRel" goto mode_ok
if "%build_mode%"=="RelWithDebInfo" goto mode_ok
echo Unknown build mode: %build_mode%
exit /b 1
:mode_ok
set "cpu_arch=%~2"
if not defined cpu_arch set "cpu_arch=x64"
if "%cpu_arch%"=="x64" (set "vs_arch=x64") else if "%cpu_arch%"=="x86" (set "vs_arch=Win32") else (exit /b 1)
set "qt_root=%QT_ROOT_DIR%"
if not defined qt_root (
    if "%cpu_arch%"=="x64" (set "qt_root=%ENV_QT_PATH%\msvc2019_64") else (set "qt_root=%ENV_QT_PATH%\msvc2019")
)
if not exist "%qt_root%\lib\cmake" (
    echo Qt not found: %qt_root%
    exit /b 1
)
set "project_root=%~dp0..\.."
set "build_dir=%QTSCRCPY_BUILD_DIR%"
if not defined build_dir set "build_dir=%project_root%\build\win-%cpu_arch%-%build_mode%"
if not defined CMAKE_BUILD_PARALLEL_LEVEL set "CMAKE_BUILD_PARALLEL_LEVEL=4"
cmake -S "%project_root%" -B "%build_dir%" -G "Visual Studio 17 2022" -A %vs_arch% "-DCMAKE_PREFIX_PATH=%qt_root%" "-DCMAKE_BUILD_TYPE=%build_mode%" "-DQTSCRCPY_BUILD_TESTS=%QTSCRCPY_BUILD_TESTS%"
if errorlevel 1 exit /b 1
cmake --build "%build_dir%" --config "%build_mode%" --parallel %CMAKE_BUILD_PARALLEL_LEVEL%
exit /b %errorlevel%
