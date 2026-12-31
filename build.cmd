@echo off
setlocal
cd /d "%~dp0"
call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1
if not exist build mkdir build
pushd build
lib /nologo /machine:x64 /def:..\obs.def /out:obs.lib || exit /b 1
lib /nologo /machine:x64 /def:..\frontend.def /out:frontend.lib || exit /b 1
set "FLAGS=/nologo /std:c++17 /Zc:__cplusplus /permissive- /O2 /utf-8 /EHsc /W4 /MD /LD /DUNICODE /D_UNICODE /DQT_NO_DEBUG /DQT_NO_KEYWORDS /external:Iqt\include /external:Iqt\include\QtWidgets /external:Iqt\include\QtGui /external:Iqt\include\QtCore /external:W0"
set "LIBS=obs.lib frontend.lib qt\lib\Qt6Widgets.lib qt\lib\Qt6Gui.lib qt\lib\Qt6Core.lib user32.lib shell32.lib"
cl %FLAGS% ..\recorder.cpp %LIBS% /link /out:audio-take.dll /DYNAMICBASE /NXCOMPAT || exit /b 1
if "%1"=="test" cl %FLAGS% ..\driver.cpp %LIBS% /link /out:zz-audio-test.dll || exit /b 1
popd

