#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

#include "../../_build/sdk/sdk.h"
#ifndef STEELBASIC_RUNTIME_ONLY
#include "../compiler/steelbasic_compiler.h"
#endif
#include "../engine.h"
#include "../lua_runtime.h"
#include "scripting.h"

#undef DrawText
#undef LoadString

extern "C" void luaopen_steelbasic(lua_State *L);

class Scripting_Lua : public Scripting
{
public:
  Scripting_Lua()
      : m_state(NULL), m_error(), m_errorFile(), m_errorLine(0), m_errorColumn(0),
        m_sdk()
  {
    m_sdk = GetSDK();
    Reset();
  }

  ~Scripting_Lua()
  {
    if (m_state != NULL)
      lua_close(m_state);
  }

  void Reset()
  {
    if (m_state != NULL) {
      lua_close(m_state);
      m_state = NULL;
    }
    m_state = luaL_newstate();
    m_error = "";
    m_errorFile = "";
    m_errorLine = 0;
    m_errorColumn = 0;
    if (m_state == NULL) {
      m_error = "Could not initialize Lua state.";
      return;
    }
    if (!lua_runtime_open(m_state)) {
      const char *message = lua_tostring(m_state, -1);
      m_error = stringc("Could not initialize Lua runtime: ") +
                (message != NULL ? message : "unknown error");
      lua_pop(m_state, 1);
      return;
    }
    luaopen_steelbasic(m_state);
  }

#ifdef STEELBASIC_RUNTIME_ONLY
  bool Compile(const char *)
  {
    m_error = "Script compilation is not available in the runtime.";
    return false;
  }

  bool Load(const char *)
  {
    m_error = "Script compilation is not available in the runtime.";
    return false;
  }
#else
  bool Compile(const char *filename)
  {
    unsigned char *bytes = NULL;
    size_t size = 0;
    sb_compile_error compileError;

    m_error = "";
    m_errorFile = "";
    m_errorLine = 0;
    m_errorColumn = 0;
    if (!filename || !filename[0]) {
      m_error = "No script file specified.";
      return false;
    }
    if (!sb_compile_file(filename, &bytes, &size, &compileError)) {
      m_error = FormatCompileError(compileError, filename);
      m_errorFile = compileError.file[0] ? compileError.file : filename;
      m_errorLine = compileError.line;
      m_errorColumn = compileError.column;
      return false;
    }
    sb_compile_free(bytes);
    return true;
  }

  bool Load(const char *filename)
  {
    unsigned char *bytes = NULL;
    size_t size = 0;
    sb_compile_error compileError;
    bool result;

    Reset();
    if (m_state == NULL)
      return false;
    if (!filename || !filename[0]) {
      m_error = "No script file specified.";
      return false;
    }
    if (!sb_compile_file(filename, &bytes, &size, &compileError)) {
      m_error = FormatCompileError(compileError, filename);
      m_errorFile = compileError.file[0] ? compileError.file : filename;
      m_errorLine = compileError.line;
      m_errorColumn = compileError.column;
      return false;
    }
    result = RunBytecode(bytes, size);
    sb_compile_free(bytes);
    return result;
  }
#endif

  bool LoadBytecode(const char *filename)
  {
    Memblock *memblock;
    int size;
    bool result;
    stringc bytecode_name = filename ? filename : "";

    Reset();
    if (m_state == NULL)
      return false;
    memblock = NULL;
    if (bytecode_name.size() > 0) {
      memblock = LoadMemblock(bytecode_name.c_str());
      if (!memblock)
        memblock = LoadMemblock((stringc("/") + bytecode_name).c_str());
    }
    if (!memblock) {
      bytecode_name = FindArchiveBytecode();
      if (bytecode_name.size() > 0) {
        memblock = LoadMemblock(bytecode_name.c_str());
        if (!memblock)
          memblock = LoadMemblock((stringc("/") + bytecode_name).c_str());
      }
    }
    if (!memblock) {
      if (bytecode_name.size() > 0)
        m_error = stringc("Cannot find packaged bytecode: ") + bytecode_name;
      else
        m_error = "Cannot find packaged bytecode.";
      return false;
    }
    size = MemblockSize(memblock);
    if (size <= 0) {
      FreeMemblock(memblock);
      m_error = stringc("Packaged bytecode is empty: ") + bytecode_name;
      return false;
    }
    result = RunBytecode((const unsigned char *)memblock, (size_t)size);
    FreeMemblock(memblock);
    return result;
  }

  const char *Error() const
  {
    return m_error.c_str();
  }

  const char *ErrorFile() const
  {
    return m_errorFile.c_str();
  }

  int ErrorLine() const
  {
    return m_errorLine;
  }

  int ErrorColumn() const
  {
    return m_errorColumn;
  }

  void *GetSDKPtr() { return &m_sdk; }

private:
  lua_State *m_state;
  stringc m_error;
  stringc m_errorFile;
  int m_errorLine;
  int m_errorColumn;
  SteelBasicSDK m_sdk;

  static bool EndsWithIgnoreCase(const stringc &text, const char *suffix)
  {
    const irr::u32 suffix_length = (irr::u32)strlen(suffix);
    if (text.size() < suffix_length)
      return false;
    for (irr::u32 i = 0; i < suffix_length; ++i)
    {
      char a = text[text.size() - suffix_length + i];
      char b = suffix[i];
      if (a >= 'A' && a <= 'Z')
        a = (char)(a - 'A' + 'a');
      if (b >= 'A' && b <= 'Z')
        b = (char)(b - 'A' + 'a');
      if (a != b)
        return false;
    }
    return true;
  }

  static stringc FindArchiveBytecode()
  {
    if (!_Device())
      return "";
    IFileSystem *file_system = _Device()->getFileSystem();
    if (!file_system)
      return "";
    for (int pass = 0; pass < 2; ++pass)
    {
      for (irr::u32 i = 0; i < file_system->getFileArchiveCount(); ++i)
      {
        IFileArchive *archive = file_system->getFileArchive(i);
        if (!archive)
          continue;
        const IFileList *list = archive->getFileList();
        if (!list)
          continue;
        for (irr::u32 j = 0; j < list->getFileCount(); ++j)
        {
          if (list->isDirectory(j))
            continue;
          const stringc name(list->getFullFileName(j).c_str());
          if (!EndsWithIgnoreCase(name, ".bcd"))
            continue;
          const bool nested = name.find("/") >= 0 || name.find("\\") >= 0;
          if (pass == 0 && nested)
            continue;
          if (pass == 1 && !nested)
            continue;
          return name;
        }
      }
    }
    return "";
  }

#ifndef STEELBASIC_RUNTIME_ONLY
  static stringc FormatCompileError(const sb_compile_error &error,
                                    const char *fallback)
  {
    const char *file = error.file[0] ? error.file : (fallback ? fallback : "");
    char location[700];
    if (error.line > 0)
      sprintf(location, "%s(%d,%d): ", file, error.line,
              error.column > 0 ? error.column : 1);
    else
      sprintf(location, "%s: ", file);
    return stringc(location) +
           (error.message[0] ? error.message : "compile error");
  }
#endif

  bool RunBytecode(const unsigned char *bytes, size_t size)
  {
    int status;
    if (m_state == NULL) {
      m_error = "Lua state is not initialized.";
      return false;
    }
    if (!bytes || size == 0) {
      m_error = "invalid bytecode (empty)";
      return false;
    }
    lua_runtime_reset_failure();
    status = luaL_loadbuffer(m_state, (const char *)bytes, size, "=steelbasic");
    if (status != 0) {
      const char *message = lua_tostring(m_state, -1);
      m_error = stringc("invalid bytecode: ") +
                (message != NULL ? message : "load error");
      lua_pop(m_state, 1);
      return false;
    }
    status = lua_pcall(m_state, 0, 0, 0);
    if (status != 0) {
      const char *message = lua_tostring(m_state, -1);
      m_error = stringc("runtime error: ") +
                (message != NULL ? message : "Lua error");
      lua_pop(m_state, 1);
      return false;
    }
    if (lua_runtime_failed()) {
      m_error = stringc("runtime error: ") +
                lua_runtime_failure() + " limit or allocation failed";
      return false;
    }
    return true;
  }

  static void RegisterFunction(const char *, int (*)(void *)) {}
  static int GetBoolArg(void *, int) { return 0; }
  static int GetIntArg(void *, int) { return 0; }
  static float GetFloatArg(void *, int) { return 0.0f; }
  static const char *GetStringArg(void *, int) { return ""; }
  static const void *GetPointerArg(void *, int) { return NULL; }
  static void PushBool(void *, int) {}
  static void PushInt(void *, int) {}
  static void PushFloat(void *, float) {}
  static void PushString(void *, const char *) {}
  static void PushPointer(void *, void *) {}

  static SteelBasicSDK GetSDK();
};

Scripting &Scripting::Get()
{
  static Scripting_Lua *instance = new Scripting_Lua();
  return *instance;
}

#include "get_sdk_impl.h"
