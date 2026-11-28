@echo off
rem Utamite - build script (MSVC)
rem   build.bat        : build build\Utamite.mod2
rem   build.bat deploy : also copy Utamite.mod2 / @Utamite.obj2 / @Utamite.anm2 to C:\ProgramData\aviutl2\Script\Utamite
setlocal
set VSLANG=1033
set VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat
if not defined VSCMD_VER call "%VCVARS%" >nul || goto :fail
cd /d "%~dp0"
if not exist build mkdir build
if not exist build\obj mkdir build\obj

rem AviUtl2 SDK: set the SDK environment variable, or put the SDK in the aviutl2_sdk folder next to this file
if not defined SDK set "SDK=%~dp0aviutl2_sdk"
if not exist "%SDK%\module2.h" (echo AviUtl2 SDK not found: %SDK% & goto :fail)
set CFLAGS=/nologo /O2 /EHsc /std:c++17 /utf-8 /MT /W3 /DUNICODE /D_UNICODE /DNOMINMAX /I "%SDK%" /wd4996 /wd4244 /wd4267 /wd4305 /wd4828 /d1trimfile:"%~dp0\"
set LIBS=d2d1.lib dwrite.lib d3d11.lib dxgi.lib dxguid.lib windowscodecs.lib ole32.lib user32.lib

rem third party (compiled once)
if not exist build\obj\pugixml.obj cl %CFLAGS% /c third_party\pugixml\pugixml.cpp /Fobuild\obj\pugixml.obj || goto :fail
if not exist build\obj\miniz.obj cl /nologo /O2 /MT /c /TC third_party\miniz\miniz.c /Fobuild\obj\miniz.obj || goto :fail
cl %CFLAGS% /c src\parsers.cpp /Fobuild\obj\parsers.obj || goto :fail
cl %CFLAGS% /c src\render.cpp /Fobuild\obj\render.obj || goto :fail
cl %CFLAGS% /c src\lipsync.cpp /Fobuild\obj\lipsync.obj || goto :fail
cl %CFLAGS% /c src\module.cpp /Fobuild\obj\module.obj || goto :fail

link /nologo /DLL /OUT:build\Utamite.mod2 build\obj\module.obj build\obj\lipsync.obj build\obj\render.obj build\obj\parsers.obj build\obj\pugixml.obj build\obj\miniz.obj %LIBS% || goto :fail
copy /y "script\@Utamite.obj2" "build\@Utamite.obj2" >nul
copy /y "script\@Utamite.anm2" "build\@Utamite.anm2" >nul

set DEST=C:\ProgramData\aviutl2\Script\Utamite
if /i "%1"=="deploy" (
  if not exist "%DEST%" mkdir "%DEST%"
  copy /y build\Utamite.mod2 "%DEST%\Utamite.mod2" || goto :fail
  copy /y "build\@Utamite.obj2" "%DEST%\@Utamite.obj2" || goto :fail
  if exist "%DEST%\Utamite.obj2" del "%DEST%\Utamite.obj2"
  copy /y "build\@Utamite.anm2" "%DEST%\@Utamite.anm2" || goto :fail
  echo deployed to %DEST%
)
echo BUILD OK
exit /b 0
:fail
echo BUILD FAILED
exit /b 1
