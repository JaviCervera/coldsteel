#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../_build/sdk/sdk.h"
#ifndef STEELBASIC_RUNTIME_ONLY
#include "../compiler/steelbasic_compiler.h"
#endif
#include "../script/script_blitz.h"
#include "../script/script_pointer.h"
#include "../script/script_string.h"
#include "amx.h"
#include "../engine.h"
#include "scripting.h"
#include "scripting_pawn.h"
#undef DrawText
#undef LoadString

class Scripting_Pawn : public Scripting
{
public:
  Scripting_Pawn()
      : m_amx(), m_image(NULL), m_active(false), m_error(), m_sdk()
  {
    memset(&m_amx, 0, sizeof(m_amx));
    m_sdk = GetSDK();
    Reset();
  }

  ~Scripting_Pawn()
  {
    Unload();
    script_blitz_shutdown();
  }

  void Reset()
  {
    Unload();
    script_blitz_init();
    m_error = "";
  }

#ifdef STEELBASIC_RUNTIME_ONLY
  bool Load(const char *)
  {
    m_error = "Script compilation is not available in the runtime.";
    return false;
  }
#else
  bool Load(const char *filename)
  {
    unsigned char *bytes = NULL;
    size_t size = 0;
    sb_compile_error compileError;
    bool result;

    Reset();
    if (!filename || !filename[0])
    {
      m_error = "No script file specified.";
      return false;
    }
    if (!sb_compile_file(filename, &bytes, &size, &compileError))
    {
      m_error = FormatCompileError(compileError, filename);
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

    Reset();
    if (!filename || !filename[0])
    {
      m_error = "No bytecode entry specified.";
      return false;
    }
    memblock = LoadMemblock(filename);
    if (!memblock)
      memblock = LoadMemblock((stringc("/") + filename).c_str());
    if (!memblock)
    {
      m_error = stringc("Cannot find packaged bytecode: ") + filename;
      return false;
    }
    size = MemblockSize(memblock);
    if (size <= 0)
    {
      FreeMemblock(memblock);
      m_error = stringc("Packaged bytecode is empty: ") + filename;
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

  void *GetSDKPtr() { return &m_sdk; }

private:
  AMX m_amx;
  unsigned char *m_image;
  bool m_active;
  stringc m_error;
  SteelBasicSDK m_sdk;

#ifndef STEELBASIC_RUNTIME_ONLY
  static stringc FormatCompileError(const sb_compile_error &error,
                                    const char *fallback)
  {
    const char *file = error.file[0] ? error.file : (fallback ? fallback : "");
    char prefix[640];
    char location[700];
    if (error.line > 0)
      sprintf(prefix, "%s", file);
    else
      sprintf(prefix, "%s", file);
    if (error.line > 0)
      sprintf(location, "%s(%d,%d): ", prefix, error.line,
              error.column > 0 ? error.column : 1);
    else
      sprintf(location, "%s: ", prefix);
    return stringc(location) + (error.message[0] ? error.message : "compile error");
  }
#endif

  static const char *AmxErrorName(int code)
  {
    switch (code)
    {
    case AMX_ERR_NONE:
      return "no error";
    case AMX_ERR_EXIT:
      return "forced exit";
    case AMX_ERR_ASSERT:
      return "assertion failed";
    case AMX_ERR_STACKERR:
      return "stack/heap collision";
    case AMX_ERR_BOUNDS:
      return "array index out of bounds";
    case AMX_ERR_MEMACCESS:
      return "invalid memory access";
    case AMX_ERR_INVINSTR:
      return "invalid instruction";
    case AMX_ERR_STACKLOW:
      return "stack underflow";
    case AMX_ERR_HEAPLOW:
      return "heap underflow";
    case AMX_ERR_CALLBACK:
      return "invalid native callback";
    case AMX_ERR_NATIVE:
      return "native function failed";
    case AMX_ERR_DIVIDE:
      return "divide by zero";
    case AMX_ERR_SLEEP:
      return "sleep mode";
    case AMX_ERR_MEMORY:
      return "out of memory";
    case AMX_ERR_FORMAT:
      return "invalid bytecode format";
    case AMX_ERR_VERSION:
      return "unsupported bytecode version";
    case AMX_ERR_NOTFOUND:
      return "entry point not found";
    case AMX_ERR_INDEX:
      return "invalid entry point";
    case AMX_ERR_INIT:
      return "AMX not initialized";
    case AMX_ERR_DOMAIN:
      return "domain error";
    default:
      return "runtime error";
    }
  }

  void Unload()
  {
    if (m_image != NULL)
    {
      if (m_active)
      {
        amx_Cleanup(&m_amx);
        m_active = false;
      }
      free(m_image);
      m_image = NULL;
    }
    memset(&m_amx, 0, sizeof(m_amx));
  }

  bool RunBytecode(const unsigned char *bytes, size_t size)
  {
    AMX_HEADER header;
    size_t allocation;
    cell result = 0;
    int error;

    if (!bytes || size < sizeof(AMX_HEADER))
    {
      m_error = "invalid bytecode (file too small)";
      return false;
    }
    memcpy(&header, bytes, sizeof(header));
    amx_Align16(&header.magic);
    amx_Align32((uint32_t *)&header.size);
    amx_Align32((uint32_t *)&header.stp);
    if (header.magic != AMX_MAGIC)
    {
      m_error = "invalid bytecode (bad AMX magic)";
      return false;
    }
    if (header.size <= 0 || (size_t)header.size > size ||
        header.stp <= 0 || (size_t)header.stp < (size_t)header.size)
    {
      m_error = "invalid bytecode (bad AMX header)";
      return false;
    }
    allocation = (size_t)header.stp;
    if (allocation < size)
      allocation = size;
    if (allocation > (size_t)64 * 1024 * 1024)
    {
      m_error = "invalid bytecode (image too large)";
      return false;
    }
    m_image = (unsigned char *)malloc(allocation);
    if (!m_image)
    {
      m_error = "out of memory loading bytecode";
      return false;
    }
    memset(m_image, 0, allocation);
    memcpy(m_image, bytes, size);

    memset(&m_amx, 0, sizeof(m_amx));
    error = amx_Init(&m_amx, m_image);
    if (error != AMX_ERR_NONE)
    {
      free(m_image);
      m_image = NULL;
      m_error = stringc("AMX init error: ") + AmxErrorName(error);
      return false;
    }
    m_active = true;

    (void)amx_Register(&m_amx, sb_api_natives, -1);
    (void)amx_Register(&m_amx, blitz_natives, -1);
    error = amx_FloatInit(&m_amx);
    if (error != AMX_ERR_NONE)
    {
      Unload();
      m_error = stringc("AMX native registration error: ") + AmxErrorName(error);
      return false;
    }

    error = amx_Exec(&m_amx, &result, AMX_EXEC_MAIN);
    if (error != AMX_ERR_NONE)
    {
      Unload();
      m_error = stringc("runtime error: ") + AmxErrorName(error);
      return false;
    }
    if (script_blitz_failed())
    {
      const char *failure = script_blitz_failure();
      Unload();
      m_error = stringc("runtime error: ") +
                (failure ? failure : "language") + " limit or allocation failed";
      return false;
    }
    Unload();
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
  static Scripting_Pawn *instance = new Scripting_Pawn();
  return *instance;
}

#include "get_sdk_impl.h"
