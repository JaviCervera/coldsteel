@echo off

set PATH=%~dp0TDM-GCC-32\bin;%PATH%

set ALLDRIVERS=0
set EMSCRIPTEN_ONLY=0
for %%a in (%*) do (
  if /i "%%a"=="--all-drivers" set ALLDRIVERS=1
  if /i "%%a"=="--emscripten" set EMSCRIPTEN_ONLY=1
  if /i "%%a"=="--web" set EMSCRIPTEN_ONLY=1
)
if %EMSCRIPTEN_ONLY%==1 goto emscripten

rem ---- Desktop build ----

echo # Generating SDK header and Pawn binding ...
swig.exe -xml -xmllite -c++ -o steelbasic.xml steelbasic.i
haxe -m SdkBuilder --interp
haxe --run PawnWrapperBuilder
del steelbasic.xml

echo # Creating folders for CMake ...
if not exist _CMAKE\_IRRLICHT mkdir _CMAKE\_IRRLICHT
if not exist _CMAKE\_STEELBASIC mkdir _CMAKE\_STEELBASIC

echo # Building Irrlicht (Desktop) ...
set ALLDRIVERS_FLAGS=-DIRRLICHT_ALL_DRIVERS=OFF
if %ALLDRIVERS%==1 set ALLDRIVERS_FLAGS=-DIRRLICHT_ALL_DRIVERS=ON
cd lib/irrlicht190_ogles
cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_M32=ON -DIRRLICHT_SHARED=OFF %ALLDRIVERS_FLAGS% -B ../../_CMAKE/_IRRLICHT
cd ../../_CMAKE/_IRRLICHT
mingw32-make -j8
cd ../..

echo # Building steelbasic (Desktop) ...
cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_RC_FLAGS="-F pe-i386" -B _CMAKE/_STEELBASIC
cd _CMAKE/_STEELBASIC
mingw32-make -j8
if errorlevel 1 goto error
move /Y "steelbasic.exe" "..\..\_build\steelbasic.exe"
move /Y "runtime.exe" "..\..\_build\runtime.dat"
cd ../..

echo # Building fonttool ...
g++ -m32 -march=i586 -std=c++98 -Os -D_IRR_STATIC_LIB_ -ffunction-sections -fdata-sections -I lib/irrlicht190_ogles/include -L _CMAKE/_IRRLICHT -o _build/fonttool.exe fonttool/fonttool.cpp -lIrrlicht -lopengl32 -lwinmm -lgdi32 -mwindows -Wl,--gc-sections -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 -s -static-libgcc -static-libstdc++

rem ---- Web (Emscripten) build ----

where emcmake >nul 2>nul
if %errorlevel% equ 0 (
  if not exist _CMAKE\_IRRLICHT_EMSCRIPTEN mkdir _CMAKE\_IRRLICHT_EMSCRIPTEN
  if not exist _CMAKE\_STEELBASIC_EMSCRIPTEN mkdir _CMAKE\_STEELBASIC_EMSCRIPTEN

  echo # Building Irrlicht ^(Emscripten^) ...
  cd lib/irrlicht190_ogles
  call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_SHARED=OFF -B ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
  cd ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
  call emmake make NDEBUG=1 -j8
  cd ../..

  echo # Building steelbasic ^(Emscripten^) ...
  call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -B _CMAKE/_STEELBASIC_EMSCRIPTEN
  cd _CMAKE/_STEELBASIC_EMSCRIPTEN
  call emmake make NDEBUG=1 -j8
  move /Y "steelbasic.html" "..\..\_build\steelbasic.html"
  move /Y "steelbasic.js" "..\..\_build\steelbasic.js"
  move /Y "steelbasic.data" "..\..\_build\steelbasic.data"
  move /Y "steelbasic.wasm" "..\..\_build\steelbasic.wasm"
  cd ../..
) else (
  echo # Emscripten SDK not found, skipping web build ...
)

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
echo # Generating SDK header and Pawn binding ...
swig.exe -xml -xmllite -c++ -o steelbasic.xml steelbasic.i
haxe -m SdkBuilder --interp
haxe --run PawnWrapperBuilder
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
call emcmake cmake -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -B _CMAKE/_STEELBASIC_EMSCRIPTEN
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
