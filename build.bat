@echo off
setlocal
cd /d "%~dp0" || exit /b 1

rem 优先沿用已初始化的 x64 开发环境，普通命令行通过 vswhere 查找可用的 C++ 工具链。
if /i "%VSCMD_ARG_TGT_ARCH%"=="x64" goto :build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_compiler
set "VSROOT="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT goto :no_compiler
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :no_compiler

:build
if not exist "build\tests" mkdir "build\tests" || goto :failed
if not exist "bin" mkdir "bin" || goto :failed
set "CXXFLAGS=/nologo /O2 /W4 /EHsc /utf-8 /MT /std:c++17 /DUNICODE /D_UNICODE"

echo === Building dupRemover ===
rc /nologo /i src /fo build\resource.res src\resource.rc
if errorlevel 1 goto :failed

rem 一次提交全部源文件，由编译器生成对象文件并链接，最多并行编译四个文件。
cl %CXXFLAGS% /MP4 /Fo:build\ /Fe:bin\dupRemover.exe ^
    src\main.cpp src\md5.cpp src\scanner.cpp src\image_preview.cpp src\result_list.cpp ^
    src\dialog.cpp src\dialog_title.cpp src\dialog_popup.cpp src\dialog_art.cpp ^
    src\dialog_buttons.cpp src\dialog_input.cpp src\dialog_view.cpp src\dialog_preview.cpp ^
    src\dialog_results.cpp src\dialog_scan.cpp src\dialog_cleanup.cpp src\dialog_commands.cpp ^
    src\context_menu.cpp src\cleanup.cpp build\resource.res ^
    /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED ^
    advapi32.lib comctl32.lib shell32.lib ole32.lib user32.lib gdi32.lib gdiplus.lib uuid.lib uxtheme.lib windowscodecs.lib
if errorlevel 1 goto :failed
echo [OK] bin\dupRemover.exe

echo === Building console tests ===
call :console_test test_md5 build\scanner.obj
call :console_test test_vectors
call :console_test test_scanner build\scanner.obj
if /i not "%~1"=="--no-pause" pause
exit /b 0

:console_test
cl %CXXFLAGS% test\%1.cpp /Fo:build\tests\%1.obj build\md5.obj %2 /Fe:test\%1.exe /link advapi32.lib shell32.lib
if errorlevel 1 (
    echo WARNING: %1 build failed
) else (
    echo [OK] test\%1.exe
)
exit /b 0

:no_compiler
echo ERROR: Install Visual Studio C++ desktop tools or use an x64 Developer Command Prompt.
:failed
if /i not "%~1"=="--no-pause" pause
exit /b 1
