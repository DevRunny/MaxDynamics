@echo off
rem Jolt is compiled once into build\jolt.lib. "build.cmd all" compiles it again.
setlocal
rem Any Visual Studio or Build Tools with the C++ compiler will do.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (
    echo Visual Studio with the C++ x86 compiler was not found.
    exit /b 1
)
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86
if errorlevel 1 exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set CLFLAGS=/nologo /O2 /MT /W3 /wd4100 /wd4189 /wd4706 /EHsc /std:c++17 /arch:SSE2 /DWIN32 /DNDEBUG /DNOMINMAX /utf-8
set INCLUDES=/I src /I third_party\minhook\include /I third_party\minhook\src /I third_party\JoltPhysics /I build\jpeg111\native /I build\jpeg111\libjpeg-turbo-3.2.2\src
if not exist build\jpeg111\native\jpeg-static.lib (
    pwsh.exe -NoProfile -File build-jpeg.ps1
    if errorlevel 1 exit /b 1
)

if /i "%~1"=="all" if exist build\jolt.lib del build\jolt.lib
if exist build\jolt.lib goto :mod
if exist build\jolt rmdir /s /q build\jolt
mkdir build\jolt
if exist build\jolt.rsp del build\jolt.rsp
for /r third_party\JoltPhysics\Jolt %%f in (*.cpp) do (
    echo %%f | findstr /i /c:"\Hair\" /c:"\Shaders\" >nul
    if errorlevel 1 echo "%%f">> build\jolt.rsp
)
cl %CLFLAGS% /MP %INCLUDES% /c @build\jolt.rsp /Fo:build\jolt\
if errorlevel 1 exit /b 1
lib /nologo /OUT:build\jolt.lib build\jolt\*.obj
if errorlevel 1 exit /b 1

:mod
if exist build\mod rmdir /s /q build\mod
mkdir build\mod
cl %CLFLAGS% %INCLUDES% /c src\asi.c src\game.c src\policy.c src\config.c src\stats.c src\menu_script.c src\menu_settings.c /Fo:build\mod\
if errorlevel 1 exit /b 1
cl %CLFLAGS% %INCLUDES% /c src\ragdoll.cpp src\dive.cpp src\knockdown.cpp src\wounds.cpp src\body_mesh.cpp src\body_atlas.cpp src\body_skin.cpp src\body_render.cpp src\body_sim.cpp src\body_pool.cpp src\body_drag.cpp src\step_floor.cpp src\body_steps.cpp /Fo:build\mod\
if errorlevel 1 exit /b 1
cl %CLFLAGS% %INCLUDES% /c third_party\minhook\src\buffer.c third_party\minhook\src\hook.c third_party\minhook\src\trampoline.c third_party\minhook\src\hde\hde32.c /Fo:build\mod\
if errorlevel 1 exit /b 1
rc /nologo /I src /fo build\mod\MaxDynamics.res src\MaxDynamics.rc
if errorlevel 1 exit /b 1
link /nologo /DLL /DEF:src\MaxDynamics.def /MACHINE:X86 /OUT:MaxDynamics.asi /IMPLIB:build\mod\MaxDynamics.lib build\mod\*.obj build\mod\MaxDynamics.res build\jolt.lib build\jpeg111\native\jpeg-static.lib user32.lib version.lib
if errorlevel 1 exit /b 1
set SIMOBJS=build\mod\body_mesh.obj build\mod\body_atlas.obj build\mod\body_skin.obj build\mod\body_sim.obj build\mod\body_pool.obj build\mod\body_drag.obj
set HOOKOBJS=build\mod\buffer.obj build\mod\hook.obj build\mod\trampoline.obj build\mod\hde32.obj
call :asi_smoke || exit /b 1
for %%T in (body_mesh body_skin body_atlas body_sim body_pool) do (
    cl %CLFLAGS% %INCLUDES% src\%%T_test.cpp %SIMOBJS% %HOOKOBJS% build\mod\config.obj build\mod\menu_settings.obj /Fo:build\%%T_test.obj /Fe:build\%%T_test.exe
    if errorlevel 1 exit /b 1
    build\%%T_test.exe
    if errorlevel 1 exit /b 1
)
rem StepFloor needs a scene geometry callback supplied by these fixtures.
set SIMOBJS=%SIMOBJS% build\mod\step_floor.obj build\mod\body_steps.obj
for %%T in (step_floor body_steps wounds) do (
    cl %CLFLAGS% %INCLUDES% src\%%T_test.cpp %SIMOBJS% %HOOKOBJS% build\mod\config.obj build\mod\menu_settings.obj /Fo:build\%%T_test.obj /Fe:build\%%T_test.exe
    if errorlevel 1 exit /b 1
    build\%%T_test.exe
    if errorlevel 1 exit /b 1
)
cl %CLFLAGS% %INCLUDES% src\body_render_test.cpp build\mod\body_render.obj build\mod\body_drag.obj build\mod\MaxDynamics.res /Fo:build\body_render_test.obj /Fe:build\body_render_test.exe /link user32.lib
if errorlevel 1 exit /b 1
build\body_render_test.exe
if errorlevel 1 exit /b 1
for %%T in (menu_config menu_script menu_controls) do (
    cl %CLFLAGS% %INCLUDES% src\%%T_test.c build\mod\config.obj build\mod\menu_settings.obj build\mod\menu_script.obj /Fo:build\%%T_test.obj /Fe:build\%%T_test.exe
    if errorlevel 1 exit /b 1
    build\%%T_test.exe
    if errorlevel 1 exit /b 1
)
cl %CLFLAGS% /Gy %INCLUDES% src\weapon_test.c build\mod\config.obj build\mod\menu_settings.obj build\mod\menu_script.obj build\mod\ragdoll.obj build\mod\dive.obj build\mod\knockdown.obj build\mod\policy.obj build\mod\stats.obj build\mod\buffer.obj build\mod\hook.obj build\mod\trampoline.obj build\mod\hde32.obj build\jolt.lib build\jpeg111\native\jpeg-static.lib /Fo:build\weapon_test.obj /Fe:build\weapon_test.exe /link /OPT:REF user32.lib version.lib
if errorlevel 1 exit /b 1
build\weapon_test.exe
if errorlevel 1 exit /b 1
cl %CLFLAGS% %INCLUDES% src\ragdoll_test.cpp build\mod\ragdoll.obj build\mod\dive.obj build\mod\knockdown.obj build\mod\policy.obj build\mod\config.obj build\mod\menu_settings.obj build\mod\stats.obj build\jolt.lib /Fo:build\ragdoll_test.obj /Fe:build\ragdoll_test.exe /link user32.lib
if errorlevel 1 exit /b 1
rem Start the weapon scenarios in independent worlds. Jolt reuses body IDs
rem and the previous scene's fractional time step affects the next drop.
for %%F in (25 30 60 144) do (
    build\ragdoll_test.exe %%F wounds
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F corpse-contact
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F cabs
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F weapons
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F blast-profile
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F live-settings
    if errorlevel 1 exit /b 1
    build\ragdoll_test.exe %%F mixed-profile
    if errorlevel 1 exit /b 1
)
build\ragdoll_test.exe
if not "%ERRORLEVEL%"=="0" exit /b 1
rem At 25 FPS the half-second pose check falls between two frames.
build\ragdoll_test.exe 25
if not "%ERRORLEVEL%"=="0" exit /b 1
rem At 30 FPS a second blast can catch both arms folded against the body.
build\ragdoll_test.exe 30
if not "%ERRORLEVEL%"=="0" exit /b 1
rem The game has no frame rate limit of its own here: the same scenes at 144.
build\ragdoll_test.exe 144
if not "%ERRORLEVEL%"=="0" exit /b 1
echo build ok
exit /b 0

:asi_smoke
cl %CLFLAGS% %INCLUDES% src\asi_device_test.c %HOOKOBJS% /Fo:build\asi_device_test.obj /Fe:build\asi_device_test.exe /link user32.lib version.lib
if errorlevel 1 exit /b 1
build\asi_device_test.exe || exit /b 1
set "TESTDIR=build\mod\asi-test"
mkdir "%TESTDIR%\scripts" || exit /b 1
copy /y MaxDynamics.asi "%TESTDIR%\scripts\" >nul || exit /b 1
lib /nologo /machine:x86 /def:src\asi_input_test.def /out:build\input_test.lib || exit /b 1
cl %CLFLAGS% /LD src\asi_engine_test.c /Fo:build\asi_engine_test.obj /Fe:%TESTDIR%\e2mfc.dll /link /IMPLIB:build\engine_test.lib || exit /b 1
cl %CLFLAGS% src\asi_host_test.c build\engine_test.lib build\input_test.lib /Fo:build\asi_host_test.obj /Fe:%TESTDIR%\asi_host.exe || exit /b 1
pushd "%TESTDIR%" || exit /b 1
call :test_asi
set "RC=%ERRORLEVEL%"
popd
if not "%RC%"=="0" exit /b %RC%
exit /b 0

:test_asi
.\asi_host.exe || exit /b 1
if exist MaxDynamics.ini exit /b 1
if exist scripts\MaxDynamics.ini exit /b 1
copy /y asi_host.exe maxpayne.exe >nul || exit /b 1
rem Extracting over a previous MaxDynamics DLL must not activate a second mod.
copy /y scripts\MaxDynamics.asi d3d8.dll >nul || exit /b 1
.\maxpayne.exe || exit /b 1
if exist MaxDynamics.ini exit /b 1
if exist scripts\MaxDynamics.ini exit /b 1
del d3d8.dll
>original.ini echo [Log]
>>original.ini echo Enabled=1
copy /y original.ini MaxRagdolls.ini >nul || exit /b 1
.\maxpayne.exe --late || exit /b 1
if exist MaxDynamics.ini exit /b 1
findstr /c:"MaxDynamics settings" scripts\MaxDynamics.ini >nul || exit /b 1
findstr /c:"MaxDynamics.log" scripts\MaxDynamics.ini >nul || exit /b 1
if exist MaxDynamics.log exit /b 1
move scripts\MaxDynamics.ini defaults.ini >nul || exit /b 1
copy /y original.ini MaxDynamics.ini >nul || exit /b 1
.\maxpayne.exe || exit /b 1
if exist MaxDynamics.ini exit /b 1
findstr /c:"settings: moved MaxDynamics.ini" MaxDynamics.log >nul || exit /b 1
findstr /c:"MaxRagdolls.ini is ignored" MaxDynamics.log >nul || exit /b 1
findstr /c:"diagnostics: crash log ready, large_address_aware=" MaxDynamics.log >nul || exit /b 1
findstr /c:"ASI: MaxDynamics.asi, driver init 1, scene 1" MaxDynamics.log >nul || exit /b 1
if exist MaxRagdolls.log exit /b 1
fc /b original.ini MaxRagdolls.ini >nul || exit /b 1
fc /b original.ini scripts\MaxDynamics.ini >nul || exit /b 1
rem A plugin INI wins over an older file left next to the game.
move MaxDynamics.log migration.log >nul || exit /b 1
copy /y defaults.ini MaxDynamics.ini >nul || exit /b 1
.\maxpayne.exe || exit /b 1
findstr /c:"settings: MaxDynamics.ini next to MaxDynamics.asi" MaxDynamics.log >nul || exit /b 1
fc /b original.ini scripts\MaxDynamics.ini >nul || exit /b 1
fc /b defaults.ini MaxDynamics.ini >nul || exit /b 1
echo MaxDynamics settings, migration, priority and legacy INI isolation test ok
exit /b 0
