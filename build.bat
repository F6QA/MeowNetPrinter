@echo off
rem Fabrique "Cv2 Printer CPP.exe" (dans le dossier du projet) a partir des fichiers C++.
rem   build.bat         -> l'appli normale
rem   build.bat test    -> la version test "Cv2 Printer CPP Test.exe" (texte compresse :4.9:)
rem   ajoute "nopause" pour ne pas attendre a la fin.
rem Il faut Visual Studio (outils C++) et le Windows SDK.
chcp 65001 >nul
cd /d "%~dp0"
set "OUT=Cv2 Printer CPP.exe"
set "DEFS="
set "OBJ=build"
set "NOPAUSE="
for %%a in (%*) do (
    if /i "%%a"=="test" (
        set "OUT=Cv2 Printer CPP Test.exe"
        set "DEFS=/DCV2_TEST"
        set "OBJ=build\test"
    )
    if /i "%%a"=="nopause" set "NOPAUSE=1"
)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo Visual Studio introuvable.
    if not defined NOPAUSE pause
    exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if not exist "%OBJ%" mkdir "%OBJ%"
echo Fabrication de %OUT% ...
pushd src
rc /nologo /fo ..\%OBJ%\app.res app.rc || goto :err
popd
cl /nologo /std:c++20 /O2 /utf-8 /EHsc /MT /W3 /DUNICODE /D_UNICODE /DNDEBUG %DEFS% /Isrc /Ithird_party\imgui /Fo%OBJ%\ /Fe"..\%OUT%" ^
   src\main.cpp third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp third_party\imgui\imgui_tables.cpp ^
   third_party\imgui\imgui_widgets.cpp third_party\imgui\imgui_impl_win32.cpp third_party\imgui\imgui_impl_dx11.cpp %OBJ%\app.res ^
   /link /SUBSYSTEM:WINDOWS d3d11.lib d3dcompiler.lib dxgi.lib dwmapi.lib windowscodecs.lib ole32.lib comdlg32.lib shell32.lib user32.lib gdi32.lib || goto :err
echo.
echo C'est fait : "%OUT%" est dans le dossier du projet.
if defined NOPAUSE exit /b 0
pause
exit /b 0
:err
echo.
echo Erreur pendant la fabrication.
if defined NOPAUSE exit /b 1
pause
exit /b 1
