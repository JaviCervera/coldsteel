#!/bin/sh
cd `dirname $0`

# Detect OS and set C++ compiler
if [ "$(uname)" = "Darwin" ]; then
    CXX="clang++"
    FONTTOOL_LIBS="-lIrrlicht -framework Cocoa -framework IOKit -framework OpenGL -lobjc -lpthread -s -flto -Wl,-dead_strip"
else
    CXX="g++"
    FONTTOOL_LIBS="-lIrrlicht -lGL -lX11 -lXxf86vm -lEGL -lpthread -s -static-libgcc -static-libstdc++ -flto -Wl,--gc-sections"
fi

generate_bindings() {
  echo "# Generating SDK header and Pawn binding ..."
  swig -xml -xmllite -c++ -o steelbasic.xml steelbasic.i
  haxe -m SdkBuilder --interp
  haxe --run PawnWrapperBuilder
  rm steelbasic.xml
}

emscripten_build() {
  mkdir -p _CMAKE/_IRRLICHT_EMSCRIPTEN
  mkdir -p _CMAKE/_STEELBASIC_EMSCRIPTEN

  echo "# Building Irrlicht (Emscripten) ..."
  cd lib/irrlicht190_ogles
  emcmake cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_SHARED=OFF -DCMAKE_CXX_FLAGS="-sUSE_SDL=1" -B ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
  cd ../../_CMAKE/_IRRLICHT_EMSCRIPTEN
  emmake make NDEBUG=1 CPATH="" -j8
  cd ../..

  echo "# Building steelbasic (Emscripten) ..."
  emcmake cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -B _CMAKE/_STEELBASIC_EMSCRIPTEN
  cd _CMAKE/_STEELBASIC_EMSCRIPTEN
  emmake make NDEBUG=1 -j8
  mv steelbasic.html ../../_build/steelbasic.html
  mv steelbasic.js ../../_build/steelbasic.js
  mv steelbasic.data ../../_build/steelbasic.data
  mv steelbasic.wasm ../../_build/steelbasic.wasm
  cd ../..
}

ALLDRIVERS=0
EMSCRIPTEN_ONLY=0
for arg in "$@"; do
  case "$arg" in
    --all-drivers)
      ALLDRIVERS=1
      ;;
    --emscripten|--web)
      EMSCRIPTEN_ONLY=1
      ;;
  esac
done

generate_bindings

if [ "$EMSCRIPTEN_ONLY" = "1" ]; then
  if ! command -v emcmake >/dev/null 2>&1; then
    echo "Emscripten SDK not found!" >&2
    exit 1
  fi
  emscripten_build
  exit 0
fi

# ---- Desktop build ----

echo "# Creating folders for CMake ..."
mkdir -p _CMAKE/_STEELBASIC
mkdir -p _CMAKE/_IRRLICHT

echo "# Building Irrlicht (Desktop) ..."
ALLDRIVERS_FLAGS="-DIRRLICHT_ALL_DRIVERS=OFF"
if [ "$ALLDRIVERS" = "1" ]; then
  ALLDRIVERS_FLAGS="-DIRRLICHT_ALL_DRIVERS=ON"
fi
cd lib/irrlicht190_ogles
cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -DIRRLICHT_SHARED=OFF $ALLDRIVERS_FLAGS -B ../../_CMAKE/_IRRLICHT
cd ../../_CMAKE/_IRRLICHT
make -j8
cd ../..

echo "# Building steelbasic (Desktop) ..."
cmake -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=MinSizeRel -B _CMAKE/_STEELBASIC
cd _CMAKE/_STEELBASIC
make -j8
mv steelbasic ../../_build/steelbasic
mv runtime ../../_build/runtime.dat
cd ../..

echo "# Building fonttool ..."
$CXX -std=c++98 -Os -D_IRR_STATIC_LIB_ -ffunction-sections -fdata-sections -flto -I lib/irrlicht190_ogles/include -L _CMAKE/_IRRLICHT -o _build/fonttool fonttool/fonttool.cpp $FONTTOOL_LIBS

# ---- Web (Emscripten) build ----

if command -v emcmake >/dev/null 2>&1; then
  emscripten_build
else
  echo "# Emscripten SDK not found, skipping web build ..."
fi

# ---- Haxe wrappers ----

echo "# Generating Haxe wrappers ..."
mkdir -p _build/haxe
swig -xml -xmllite -c++ -o _build/haxe/steelbasic.xml steelbasic.i
haxe --run HaxeWrapperBuilder
rm _build/haxe/steelbasic.xml

# ---- Documentation ----

echo "# Generating documentation ..."
doxygen
python3 gen_doc.py
