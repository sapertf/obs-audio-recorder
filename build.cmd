@echo off
setlocal
cd /d "%~dp0"
if not defined VCToolsInstallDir call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
if not exist build mkdir build
pushd build
lib /nologo /machine:x64 /def:..\obs.def /out:obs.lib || exit /b 1
lib /nologo /machine:x64 /def:..\frontend.def /out:frontend.lib || exit /b 1
set "FLAGS=/Gy /Gw /Brepro /nologo /std:c++17 /Zc:__cplusplus /permissive- /O2 /utf-8 /EHsc /W4 /MD /LD /DUNICODE /D_UNICODE /DQT_NO_DEBUG /DQT_NO_KEYWORDS /external:Iqt\include /external:Iqt\include\QtWidgets /external:Iqt\include\QtGui /external:Iqt\include\QtCore /external:W0"
set "LIBS=obs.lib frontend.lib qt\lib\Qt6Widgets.lib qt\lib\Qt6Gui.lib qt\lib\Qt6Core.lib user32.lib shell32.lib"
call :plugin ffmpeg-7.1 61 59 audio-take || exit /b 1
call :plugin FFmpeg-n8.1 62 60 audio-take-ff8 || exit /b 1
goto installer

:plugin
copy /y ..\avconfig.h %1\libavutil\avconfig.h >nul || exit /b 1
(echo LIBRARY avcodec-%2.dll& type ..\codec.def) >codec.def
(echo LIBRARY avutil-%3.dll& type ..\util.def) >util.def
(echo LIBRARY avformat-%2.dll& type ..\format.def) >format.def
for %%L in (codec util format) do lib /nologo /machine:x64 /def:%%L.def /out:%%L.lib || exit /b 1
cl %FLAGS% /external:I%1 ..\recorder.cpp codec.lib util.lib format.lib %LIBS% /link /out:%4.dll /DYNAMICBASE /NXCOMPAT /OPT:REF,ICF /INCREMENTAL:NO /DEBUG:NONE /Brepro || exit /b 1
exit /b 0

:installer
rc /nologo /fo setup.res ..\setup.rc || exit /b 1
cl /nologo /O2 /GL /Gy /MT /utf-8 /EHsc /std:c++17 /W4 /DUNICODE /D_UNICODE ..\setup.cpp setup.res shell32.lib user32.lib /link /out:obs-audio-recorder-setup.exe /SUBSYSTEM:WINDOWS /LTCG /OPT:REF,ICF /DYNAMICBASE /NXCOMPAT /DEBUG:NONE /Brepro || exit /b 1
if "%1"=="test" cl %FLAGS% /external:Iffmpeg-7.1 ..\driver.cpp %LIBS% /link /out:zz-audio-test.dll || exit /b 1
popd

