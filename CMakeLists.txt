#Minimum version
cmake_minimum_required(VERSION 3.5)

#Define project
project(steelbasic)

#Options
option(LUAJIT "Use LuaJIT instead of Lua" OFF)

if (LUAJIT AND ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	message(FATAL_ERROR "LuaJIT is not compatible with Emscripten.")
endif()

if (LUAJIT)
	set(STEELBASIC_LUA_SOURCES "")
	set(STEELBASIC_LUA_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/luajit-2.1/src")
else()
	file(GLOB STEELBASIC_LUA_SOURCES "lib/lua/*.c")
	set(STEELBASIC_LUA_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/lua")
endif()

set(STEELBASIC_LUA_FILES
	src/lua_runtime.c
	${STEELBASIC_LUA_SOURCES})

#Define file groups
file(
	GLOB
	STEELBASIC_SOLOUD_FILES
	"lib/soloud/src/audiosource/wav/*.cpp"
	"lib/soloud/src/audiosource/wav/stb_vorbis.c"
	"lib/soloud/src/backend/alsa/soloud_alsa.cpp"
	"lib/soloud/src/backend/coreaudio/soloud_coreaudio.cpp"
	"lib/soloud/src/backend/winmm/soloud_winmm.cpp"
	"lib/soloud/src/core/*.cpp")
file(
	GLOB
	STEELBASIC_SRC_FILES
	"src/*.cpp"
	"src/internal/*.cpp")
file(
	GLOB
	STEELBASIC_EXE_FILES
	"src/*.cc"
	"src/internal/*.cc"
	"src/runtime.rc")
file(
	GLOB
	STEELBASIC_COMPILER_FILES
	"src/compiler/*.c"
	"src/compiler/blitz/*.c"
	"src/compiler/core/*.c")
file(
	GLOB
	BUILDER_FILES
	"src/builder/*.cpp"
	"src/win95_fix.cpp")
file(
	GLOB
	EDITOR_FILES
	"src/editor/*.cpp")

#Add header and lib directories
include_directories(
	${INCLUDE_DIRECTORIES}
	${CMAKE_CURRENT_SOURCE_DIR}/src/compiler
	${STEELBASIC_LUA_INCLUDE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/lib/irrlicht190_ogles/include
	${CMAKE_CURRENT_SOURCE_DIR}/lib/stb
	${CMAKE_CURRENT_SOURCE_DIR}/lib/soloud/include)
if (${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	link_directories(${LINK_DIRECTORIES} ${CMAKE_CURRENT_SOURCE_DIR}/_CMAKE/_IRRLICHT_EMSCRIPTEN)
else (${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	link_directories(${LINK_DIRECTORIES} ${CMAKE_CURRENT_SOURCE_DIR}/_CMAKE/_IRRLICHT)
endif (${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")

if (NOT MSVC)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -std=gnu99")
endif()

#Add executable targets
add_executable(steelbasic
	${STEELBASIC_SOLOUD_FILES}
	${STEELBASIC_SRC_FILES}
	${STEELBASIC_EXE_FILES}
	${STEELBASIC_COMPILER_FILES}
	${STEELBASIC_LUA_FILES})
target_sources(steelbasic PRIVATE ${BUILDER_FILES})
if (NOT ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	target_sources(steelbasic PRIVATE ${EDITOR_FILES})
	add_executable(runtime
		${STEELBASIC_SOLOUD_FILES}
		${STEELBASIC_SRC_FILES}
		${STEELBASIC_EXE_FILES}
		${STEELBASIC_LUA_FILES}
		src/win95_fix.cpp)
	target_compile_definitions(runtime PRIVATE STEELBASIC_RUNTIME_ONLY)
	add_executable(editor_tests
		src/editor/tests/editor_tests.cpp
		src/editor/basic_completion.cpp
		src/editor/basic_highlighter.cpp
		src/editor/basic_symbols.cpp
		src/editor/display_config.cpp
		src/editor/file_utils.cpp
		src/editor/help_document.cpp
		src/editor/project_package.cpp
		src/editor/text_document.cpp
		src/editor/text_editor.cpp
		src/editor/text_search.cpp)
	add_executable(compiler_tests
		src/compiler/tests/compiler_tests.cpp
		${STEELBASIC_COMPILER_FILES}
		${STEELBASIC_LUA_FILES})
	target_include_directories(compiler_tests PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/src/compiler
		${STEELBASIC_LUA_INCLUDE_DIR})
endif()

enable_testing()
if (NOT ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	add_test(NAME editor_tests COMMAND editor_tests)
	add_test(NAME compiler_tests COMMAND compiler_tests)
endif()

target_include_directories(steelbasic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/_build/sdk)
target_include_directories(steelbasic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/lib/irrlicht190_ogles/source/Irrlicht/zlib)
if (NOT ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	target_include_directories(runtime PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/_build/sdk)
	target_include_directories(runtime PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/lib/irrlicht190_ogles/source/Irrlicht/zlib)
	target_include_directories(editor_tests PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}/_build/sdk)
endif()

#Link LuaJIT static library (prebuilt by build script)
if (LUAJIT)
	set(STEELBASIC_LUAJIT_LIB "${CMAKE_CURRENT_SOURCE_DIR}/_CMAKE/_LUAJIT/libluajit.a")
	if (NOT EXISTS ${STEELBASIC_LUAJIT_LIB})
		message(FATAL_ERROR "LuaJIT library not found at ${STEELBASIC_LUAJIT_LIB}. Run build script with --luajit first.")
	endif()
	target_link_libraries(steelbasic ${STEELBASIC_LUAJIT_LIB})
	if (NOT ${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
		if (TARGET runtime)
			target_link_libraries(runtime ${STEELBASIC_LUAJIT_LIB})
		endif()
		if (TARGET compiler_tests)
			target_link_libraries(compiler_tests ${STEELBASIC_LUAJIT_LIB})
		endif()
	endif()
endif()

#Add platform specific options
add_definitions(-D_IRR_STATIC_LIB_)
if (${CMAKE_SYSTEM_NAME} MATCHES "Windows")
	add_definitions(-DWIN32 -DWITH_WINMM -DDISABLE_SIMD -DWINVER=0x0400 -D_WIN32_WINNT=0x0400)
	if (MSVC)
		message("Platform is Windows (MSVC)")
		set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /OPT:REF /OPT:ICF")
		set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} /OPT:REF /OPT:ICF")
	else (MSVC)
		message("Platform is Windows (MinGW)")
		set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -march=i586 -ffunction-sections")
		set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -march=i586 -std=c++98 -fno-exceptions -fno-rtti -ffunction-sections")
		set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -s -static -Wl,--gc-sections -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0")
		set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -s -static -Wl,--gc-sections -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0")
	endif (MSVC)
	target_link_libraries(steelbasic -mwindows -lIrrlicht -lopengl32 -lwinmm ${TARGET_LINK_LIBRARIES})
	target_link_libraries(runtime -mwindows -lIrrlicht -lopengl32 -lwinmm ${TARGET_LINK_LIBRARIES})
elseif (${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
	message("Platform is macOS")
	add_definitions(-DWITH_COREAUDIO)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -ffunction-sections -flto")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++98 -fno-exceptions -fno-rtti -ffunction-sections -flto")
	set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -flto -Wl,-dead_strip -Wl,-x")
	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -flto -Wl,-dead_strip -Wl,-x")
	target_link_libraries(steelbasic -lIrrlicht "-framework AudioToolbox" "-framework Cocoa" "-framework IOKit" "-framework OpenGL" ${TARGET_LINK_LIBRARIES})
	target_link_libraries(steelbasic -ldl -lm ${TARGET_LINK_LIBRARIES})
	target_link_libraries(runtime -lIrrlicht "-framework AudioToolbox" "-framework Cocoa" "-framework IOKit" "-framework OpenGL" ${TARGET_LINK_LIBRARIES})
	target_link_libraries(runtime -ldl -lm ${TARGET_LINK_LIBRARIES})
	add_custom_command(TARGET steelbasic POST_BUILD COMMAND codesign --force --sign - $<TARGET_FILE:steelbasic>)
	add_custom_command(TARGET runtime POST_BUILD COMMAND codesign --force --sign - $<TARGET_FILE:runtime>)
elseif (${CMAKE_SYSTEM_NAME} MATCHES "Linux")
	message("Platform is Linux")
	add_definitions(-DWITH_ALSA)
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -ffunction-sections -flto")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=c++98 -fno-exceptions -fno-rtti -fPIC -ffunction-sections -flto")
	set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -s -flto -Wl,--gc-sections")
	set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -s -flto -Wl,--gc-sections")
	target_link_libraries(steelbasic -lIrrlicht -lasound -lGL -lX11 -lXxf86vm -lEGL ${TARGET_LINK_LIBRARIES})
	target_link_libraries(steelbasic -ldl -lm ${TARGET_LINK_LIBRARIES})
	target_link_libraries(runtime -lIrrlicht -lasound -lGL -lX11 -lXxf86vm -lEGL ${TARGET_LINK_LIBRARIES})
	target_link_libraries(runtime -ldl -lm ${TARGET_LINK_LIBRARIES})
elseif (${CMAKE_SYSTEM_NAME} MATCHES "Emscripten")
	message("Platform is Emscripten")
	add_definitions(-DWITH_OPENAL -DSOLOUD_STATIC_OPENAL)
	target_sources(steelbasic PRIVATE
		lib/soloud/src/backend/openal/soloud_openal.cpp
		lib/soloud/src/backend/openal/soloud_openal_dll.c)
	set_source_files_properties(lib/soloud/src/backend/openal/soloud_openal_dll.c PROPERTIES LANGUAGE CXX)
	set(CMAKE_EXECUTABLE_SUFFIX ".html")
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-exceptions -fno-rtti -fstrict-aliasing -U__STRICT_ANSI__ -fPIC -ffunction-sections -flto")
	set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC -ffunction-sections -flto")
	set(CMAKE_EXE_LINKER_FLAGS ${CMAKE_EXE_LINKER_FLAGS} "-lIrrlicht -lGL --preload-file ../../data.bin@/ -s MAIN_MODULE=2 -s ALLOW_MEMORY_GROWTH=1 -s NO_EXIT_RUNTIME=1 -s USE_SDL=1 -s ASYNCIFY -s MINIFY_HTML=0 -flto")
else (${CMAKE_SYSTEM_NAME} MATCHES "Windows")
	message("Unrecognized platform " ${CMAKE_SYSTEM_NAME})
endif(${CMAKE_SYSTEM_NAME} MATCHES "Windows")
