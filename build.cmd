@echo off
setlocal
cd /d "%~dp0"
if not defined VCToolsInstallDir call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
if not exist build mkdir build
pushd build
lib /nologo /machine:x64 /def:..\obs.def /out:obs.lib || exit /b 1
lib /nologo /machine:x64 /def:..\frontend.def /out:frontend.lib || exit /b 1
copy /y ..\avconfig.h ffmpeg-7.1\libavutil\avconfig.h >nul || exit /b 1
for %%L in (codec util) do lib /nologo /machine:x64 /def:..\%%L.def /out:%%L.lib || exit /b 1
set "FLAGS=/GL /Gy /Gw /Brepro /external:Iffmpeg-7.1 /nologo /std:c++17 /Zc:__cplusplus /permissive- /O2 /utf-8 /EHsc /W4 /MD /LD /DUNICODE /D_UNICODE /DQT_NO_DEBUG /DQT_NO_KEYWORDS /external:Iqt\include /external:Iqt\include\QtWidgets /external:Iqt\include\QtGui /external:Iqt\include\QtCore /external:W0"
set "LIBS=codec.lib util.lib obs.lib frontend.lib qt\lib\Qt6Widgets.lib qt\lib\Qt6Gui.lib qt\lib\Qt6Core.lib user32.lib shell32.lib"
cl %FLAGS% ..\recorder.cpp %LIBS% /link /out:audio-take.dll /DYNAMICBASE /NXCOMPAT /OPT:REF,ICF /LTCG /INCREMENTAL:NO /DEBUG:NONE /Brepro || exit /b 1
rc /nologo /fo setup.res ..\setup.rc || exit /b 1
cl /nologo /O2 /GL /Gy /MT /utf-8 /EHsc /std:c++17 /W4 /DUNICODE /D_UNICODE ..\setup.cpp setup.res shell32.lib user32.lib /link /out:obs-audio-recorder-setup.exe /SUBSYSTEM:WINDOWS /LTCG /OPT:REF,ICF /DYNAMICBASE /NXCOMPAT /DEBUG:NONE /Brepro || exit /b 1
if "%1"=="test" cl %FLAGS% ..\driver.cpp %LIBS% /link /out:zz-audio-test.dll || exit /b 1
popd

