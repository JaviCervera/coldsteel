@echo off

set PATH=%~dp0TDM-GCC-32\bin;%PATH%

set LUAJIT=0
set EMSCRIPTEN_ONLY=0
for %%a in (%*) do (
  if /i "%%a"=="--luajit" set LUAJIT=1
  if /i "%%a"=="--emscripten" set EMSCRIPTEN_ONLY=1
  if /i "%%a"=="--web" set EMSCRIPTEN_ONLY=1
)
if %EMSCRIPTEN_ONLY%==1 goto emscripten

rem ---- Desktop build ----

echo # Generating SDK header and Lua binding ...
swig.exe -xml -xmllite -c++ -o steelbasic.xml steelbasic.i
haxe -m SdkBuilder --interp
haxe --run LuaWrapperBuilder
del steelbasic.xml

echo # Creating folders for CMake ...
if not exist _CMAKE\_IRRLICHT mkdir _CMAKE\_IRRLICHT
if not exist _CMAKE\_STEELBASIC mkdir _CMAKE\_STEELBASIC

echo # Building Irrlicht (Desktop) ...
cd lib/irrlicht190_ogles
cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_M32=ON -DIRRLICHT_SHARED=OFF -DIRRLICHT_ALL_DRIVERS=OFF -B ../../_CMAKE/_IRRLICHT
cd ../../_CMAKE/_IRRLICHT
mingw32-make -j8
cd ../..

if %LUAJIT%==1 (
  echo # Building LuaJIT ...
  set TERM=
  set MSYSTEM=
  if not exist _CMAKE\_LUAJIT mkdir _CMAKE\_LUAJIT
  cd lib/luajit-2.1/src
  mingw32-make -j8 BUILDMODE=static
  if errorlevel 1 (
    cd ..\..\..
    goto error
  )
  cd ..\..\..
  copy lib\luajit-2.1\src\libluajit.a _CMAKE\_LUAJIT\libluajit.a >nul
  del /q lib\luajit-2.1\src\*.o 2>nul
  del /q lib\luajit-2.1\src\host\*.o 2>nul
  del /q lib\luajit-2.1\src\libluajit.a 2>nul
  del /q lib\luajit-2.1\src\host\minilua.exe 2>nul
  del /q lib\luajit-2.1\src\host\buildvm.exe 2>nul
)

echo # Building steelbasic (Desktop) ...
if %LUAJIT%==1 (
  cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DLUAJIT=ON -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_RC_FLAGS="-F pe-i386" -B _CMAKE/_STEELBASIC
) else (
  cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DLUAJIT=OFF -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_RC_FLAGS="-F pe-i386" -B _CMAKE/_STEELBASIC
)
cd _CMAKE/_STEELBASIC
mingw32-make -j8
if errorlevel 1 goto error
move /Y "steelbasic.exe" "..\..\_build\steelbasic.exe"
move /Y "runtime.exe" "..\..\_build\runtime.dat"
cd ../..

echo # Building fonttool ...
g++ -m32 -march=i586 -std=c++98 -Os -D_IRR_STATIC_LIB_ -ffunction-sections -fdata-sections -I lib/irrlicht190_ogles/include -L _CMAKE/_IRRLICHT -o _build/fonttool.exe fonttool/fonttool.cpp -lIrrlicht -lopengl32 -lwinmm -lgdi32 -mwindows -Wl,--gc-sections -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 -s -static-libgcc -static-libstdc++

rem ---- Web (Emscripten) build ----
rem Automatic web build disabled for now; invoke with --emscripten to build it explicitly.

rem if %LUAJIT%==1 goto skipweb
rem where emcmake >nul 2>nul
rem if %errorlevel% equ 0 (
rem   if not exist _CMAKE\_IRRLICHT_EMSCRIPTEN mkdir _CMAKE\_IRRLICHT_EMSCRIPTEN
rem   if not exist _CMAKE\_STEELBASIC_EMSCRIPTEN mkdir _CMAKE\_STEELBASIC_EMSCRIPTEN
rem 
rem   echo # Building Irrlicht ^(Emscripten^) ...
rem   cd lib/irrlicht190_ogles
rem   call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_SHARED=OFF -B ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
rem   cd ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
rem   call emmake make NDEBUG=1 -j8
rem   cd ../..
rem 
rem   echo # Building steelbasic ^(Emscripten^) ...
rem   call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -B _CMAKE/_STEELBASIC_EMSCRIPTEN
rem   cd _CMAKE/_STEELBASIC_EMSCRIPTEN
rem   call emmake make NDEBUG=1 -j8
rem   move /Y "steelbasic.html" "..\..\_build\steelbasic.html"
rem   move /Y "steelbasic.js" "..\..\_build\steelbasic.js"
rem   move /Y "steelbasic.data" "..\..\_build\steelbasic.data"
rem   move /Y "steelbasic.wasm" "..\..\_build\steelbasic.wasm"
rem   cd ../..
rem ) else (
rem   echo # Emscripten SDK not found, skipping web build ...
rem )
rem :skipweb

rem ---- Haxe wrappers ----

echo # Generating Haxe wrappers ...
if not exist _build\haxe mkdir _build\haxe
swig.exe -xml -xmllite -c++ -o _build/haxe/steelbasic.xml steelbasic.i
haxe --run HaxeWrapperBuilder
del _build\haxe\steelbasic.xml

rem ---- Documentation ----

echo # Generating documentation ...
doxygen
python gen_doc.py

pause
goto :EOF

rem ---- Emscripten-only build (invoked via --emscripten) ----

:emscripten
if %LUAJIT%==1 (
  echo LuaJIT is not compatible with Emscripten.
  exit /b 1
)
echo # Generating SDK header and Lua binding ...
swig.exe -xml -xmllite -c++ -o steelbasic.xml steelbasic.i
haxe -m SdkBuilder --interp
haxe --run LuaWrapperBuilder
del steelbasic.xml

where emcmake >nul 2>nul
if %errorlevel% neq 0 (
  echo Emscripten SDK not found!
  exit /b 1
)

if not exist _CMAKE\_IRRLICHT_EMSCRIPTEN mkdir _CMAKE\_IRRLICHT_EMSCRIPTEN
if not exist _CMAKE\_STEELBASIC_EMSCRIPTEN mkdir _CMAKE\_STEELBASIC_EMSCRIPTEN

echo # Building Irrlicht (Emscripten) ...
cd lib/irrlicht190_ogles
call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_SHARED=OFF -B ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
cd ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
call emmake make NDEBUG=1 -j8
cd ../..

echo # Building steelbasic (Emscripten) ...
call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DLUAJIT=OFF -B _CMAKE/_STEELBASIC_EMSCRIPTEN
cd _CMAKE/_STEELBASIC_EMSCRIPTEN
call emmake make NDEBUG=1 -j8
move /Y "steelbasic.html" "..\..\_build\steelbasic.html"
move /Y "steelbasic.js" "..\..\_build\steelbasic.js"
move /Y "steelbasic.data" "..\..\_build\steelbasic.data"
move /Y "steelbasic.wasm" "..\..\_build\steelbasic.wasm"
cd ../..
goto :EOF

:error
echo Build failed!
exit /b 1
