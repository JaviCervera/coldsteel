#include <setjmp.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
#ifndef STEELBASIC_RUNTIME_ONLY
#include "builder/builder.h"
#ifdef __EMSCRIPTEN__
#include "internal/editor.h"
#else
#include "editor/editor.h"
#endif
#include "internal/audio.h"
#endif
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <Windows.h>
#endif
#include "internal/scripting.h"
#include "internal/utils.h"
#include "core.h"
#include "dir.h"
#include "input.h"
#include "screen.h"
#include "string.h"

static void Error(const char *msg)
{
  if (_Device())
    _Device()->getLogger()->log(msg, ELL_ERROR);
  else
    puts(msg);
#ifdef _WIN32
  MessageBoxA(NULL, msg, "Error", MB_OK | MB_ICONERROR);
#endif
  exit(-1);
}

static bool EndsWithIgnoreCase(const stringc &text, const char *suffix)
{
  const int suffixLength = (int)strlen(suffix);
  if ((int)text.size() < suffixLength)
    return false;
  for (int i = 0; i < suffixLength; ++i)
  {
    char a = text[text.size() - suffixLength + i];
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

static stringc ProgramNameFromExecutable(const char *argv0)
{
#ifdef __EMSCRIPTEN__
  stringc path = argv0 ? argv0 : "";
#else
  stringc path = BinPath();
  if (path.size() == 0)
    path = argv0 ? argv0 : "";
#endif
  int slash = (int)path.findLast('/');
  int backslash = (int)path.findLast('\\');
  int pos = backslash > slash ? backslash : slash;
  stringc name = pos >= 0 ? path.subString((irr::u32)(pos + 1),
                                           path.size() - (irr::u32)pos - 1)
                          : path;
  if (EndsWithIgnoreCase(name, ".exe"))
    name = name.subString(0, name.size() - 4);
  return name;
}

static stringc BytecodeFileNameForExecutable(const char *argv0)
{
  stringc base = ProgramNameFromExecutable(argv0);
  if (base.size() == 0)
    return stringc();
  return base + ".bcd";
}

#ifndef STEELBASIC_RUNTIME_ONLY
// ====================================
// Runtime options
// ====================================

enum Mode
{
  MODE_RUN,
  MODE_EDIT,
  MODE_BUILD,
  MODE_PACKAGE,
  MODE_BUILD_WEB
};

struct Options
{
  Mode mode;
  stringc dir;
  stringc scriptPath;
  stringc bytecodeName;
  irr::core::array<stringc> editPaths;
  bool precompile;
  bool no_args;
  bool hasProgram;

  Options()
      : mode(MODE_RUN), dir(), scriptPath(), bytecodeName(), editPaths(),
        precompile(true), no_args(false), hasProgram(false) {}

  static Options Parse(int argc, char *argv[]);
};

static void Usage()
{
  Error("Usage: steelbasic [run <script.sb> | edit [path ...] | build <script.sb> | package <script.sb> | build-web <script.sb> | path ...]");
}

static stringc TrimTrailingSlash(const stringc &dir)
{
  if (dir.size() <= 1)
    return dir;
  const char last = dir[dir.size() - 1];
  if (last == '/' || last == '\\')
  {
    if (dir.size() == 3 && dir[1] == ':')
      return dir;
    return dir.subString(0, dir.size() - 1);
  }
  return dir;
}

static bool FileExists(const char *path)
{
  if (!path || !path[0])
    return false;
  FILE *file = fopen(path, "rb");
  if (file)
  {
    fclose(file);
    return true;
  }
  return false;
}

static stringc ResolveScriptPath(const char *path)
{
  if (!path || !path[0])
    return "";
  if (IsDir(path))
    return "";
  if (FileExists(path))
    return TrimTrailingSlash(RealDir(path));
  return stringc(path);
}

static stringc ResolveScriptDir(const stringc &scriptPath)
{
  if (scriptPath == "")
    return "";
  stringc parent = ExtractDir(scriptPath.c_str());
  if (parent == "")
    parent = ".";
  if (IsDir(parent.c_str()))
    return TrimTrailingSlash(RealDir(parent.c_str()));
  return TrimTrailingSlash(RealDir("."));
}

static stringc ResolveExistingOrOriginal(const char *path)
{
  if (!path || !path[0])
    return "";
  if (IsDir(path))
    return TrimTrailingSlash(RealDir(path));
  FILE *file = fopen(path, "rb");
  if (file)
  {
    fclose(file);
    return TrimTrailingSlash(RealDir(path));
  }
  return stringc(path);
}

static void AddEditorArgument(Options &opts, const char *arg)
{
  if (!arg || !arg[0])
    return;
  if (IsDir(arg))
  {
    if (opts.dir == "")
      opts.dir = TrimTrailingSlash(RealDir(arg));
    return;
  }
  const stringc path = ResolveExistingOrOriginal(arg);
  if (path == "")
    return;
  opts.editPaths.push_back(path);
  if (opts.dir == "")
  {
    stringc parent = ExtractDir(path.c_str());
    if (parent == "")
      parent = ".";
    if (IsDir(parent.c_str()))
      opts.dir = TrimTrailingSlash(RealDir(parent.c_str()));
    else
      opts.dir = RealDir(".");
  }
}

Options Options::Parse(int argc, char *argv[])
{
  Options opts;
  if (argc <= 1)
  {
    opts.no_args = true;
    opts.bytecodeName = BytecodeFileNameForExecutable(argc > 0 ? argv[0] : "");
    const stringc bindir = BinDir();
    if (FileExists("data.bin"))
    {
      opts.hasProgram = true;
    }
    else if (opts.bytecodeName.size() != 0 &&
             FileExists(opts.bytecodeName.c_str()))
    {
      opts.hasProgram = true;
    }
    else if (FileExists((bindir + "/data.bin").c_str()))
    {
      opts.hasProgram = true;
      opts.dir = bindir;
    }
    else if (opts.bytecodeName.size() != 0 &&
             FileExists((bindir + "/" + opts.bytecodeName).c_str()))
    {
      opts.hasProgram = true;
      opts.dir = bindir;
    }
#ifdef __APPLE__
    if (opts.dir == "")
      opts.dir = BinDir().c_str();
#endif
    return opts;
  }

  const char *command = argv[1];
  if (strcmp(command, "run") == 0)
  {
    if (argc != 3)
      Usage();
    opts.mode = MODE_RUN;
    opts.scriptPath = ResolveScriptPath(argv[2]);
    if (opts.scriptPath == "")
      Error("Script path is not a file.");
    opts.dir = ResolveScriptDir(opts.scriptPath);
    return opts;
  }

  if (strcmp(command, "build") == 0 ||
      strcmp(command, "package") == 0 ||
      strcmp(command, "build-package") == 0 ||
      strcmp(command, "build-web") == 0)
  {
    if (argc != 3)
      Usage();
    if (strcmp(command, "build") == 0)
      opts.mode = MODE_BUILD;
    else if (strcmp(command, "package") == 0 || strcmp(command, "build-package") == 0)
      opts.mode = MODE_PACKAGE;
    else
      opts.mode = MODE_BUILD_WEB;
    opts.scriptPath = ResolveScriptPath(argv[2]);
    if (opts.scriptPath == "")
      Error("Script path is not a file.");
    opts.dir = ResolveScriptDir(opts.scriptPath);
    return opts;
  }

  if (strcmp(command, "edit") == 0)
  {
    opts.mode = MODE_EDIT;
    for (int i = 2; i < argc; ++i)
      AddEditorArgument(opts, argv[i]);
#ifdef __APPLE__
    if (opts.dir == "")
      opts.dir = BinDir().c_str();
#endif
    return opts;
  }

  opts.mode = MODE_EDIT;
  for (int i = 1; i < argc; ++i)
    AddEditorArgument(opts, argv[i]);
#ifdef __APPLE__
  if (opts.dir == "")
    opts.dir = BinDir().c_str();
#endif
  return opts;
}
#endif // !STEELBASIC_RUNTIME_ONLY

// ====================================
// Main program
// ====================================

static jmp_buf g_editorScriptExit;
static bool g_editorScriptExitActive = false;
static int g_editorScriptExitCode = 0;
#ifndef STEELBASIC_RUNTIME_ONLY
static bool g_editorScriptAborted = false;
#endif

extern "C" bool _HandleEditorScriptExit(int code)
{
  if (!g_editorScriptExitActive)
    return false;
  g_editorScriptExitCode = code;
  longjmp(g_editorScriptExit, 1);
  return true;
}

#ifndef STEELBASIC_RUNTIME_ONLY
extern "C" bool _AbortEditorScript()
{
  if (!g_editorScriptExitActive)
    return false;
  g_editorScriptAborted = true;
  longjmp(g_editorScriptExit, 1);
  return true;
}
#endif

#ifndef __EMSCRIPTEN__

static bool GetOsCwd(char *buffer, size_t size)
{
#ifdef _WIN32
  return _getcwd(buffer, (int)size) != NULL;
#else
  return getcwd(buffer, size) != NULL;
#endif
}

static bool SetOsCwd(const char *path)
{
#ifdef _WIN32
  return _chdir(path) == 0;
#else
  return chdir(path) == 0;
#endif
}

#ifndef STEELBASIC_RUNTIME_ONLY
static void RunScriptFromEditor(const stringc &scriptPath)
{
  const stringc previousFsDir = CurrentDir();
  char previousCwd[4096];
  const bool haveCwd = GetOsCwd(previousCwd, sizeof(previousCwd));
  stringc scriptDir = ExtractDir(scriptPath.c_str());
  if (scriptDir == "")
    scriptDir = ".";

  SetOsCwd(scriptDir.c_str());
  ChangeDir(scriptDir.c_str());

  Scripting &scripting = Scripting::Get();
  _SetEditorFullscreen(editor_is_fullscreen());
  g_editorScriptExitActive = true;
  g_editorScriptExitCode = 0;
  g_editorScriptAborted = false;
  bool ok = true;
  bool exited = false;
  stringc error;
  SetScreenFPS(0);
  if (setjmp(g_editorScriptExit) == 0)
  {
    if (!scripting.Load(scriptPath.c_str()))
    {
      ok = false;
      error = scripting.Error();
    }
  }
  else
  {
    exited = true;
  }
  SetScreenFPS(EDITOR_FPS_LIMIT);
  SetCursorVisible(true);
  g_editorScriptExitActive = false;
  _SetEditorFullscreen(false);

  CloseScreen();

  Audio::Get().StopMusic();
  Audio::Get().Finish();
  Audio::Get().Init();

  if (haveCwd)
    SetOsCwd(previousCwd);
  ChangeDir(previousFsDir.c_str());

  if (!ok)
  {
    editor_set_error_message(error.c_str());
    editor_set_error_location(scripting.ErrorFile(), scripting.ErrorLine(),
                              scripting.ErrorColumn());
  }
  else if (g_editorScriptAborted)
  {
    editor_set_status_message("Program aborted");
  }
  else if (exited)
  {
    char buffer[64];
    sprintf(buffer, "Program exited (%d)", g_editorScriptExitCode);
    editor_set_status_message(buffer);
  }
  else
  {
    editor_set_status_message("Program finished");
  }
}

static void RunEditorInteractive(const Options &opts)
{
  const stringc bindir = BinDir();
  editor_load((SteelBasicSDK *)Scripting::Get().GetSDKPtr(), bindir.c_str());
  for (irr::u32 i = 0; i < opts.editPaths.size(); ++i)
    editor_queue_open_path(opts.editPaths[i].c_str());
  for (;;)
  {
    const int result = editor_run();
    if (result == EDITOR_RESULT_EXIT)
      break;
    if (result == EDITOR_RESULT_REOPEN)
      continue;
    const stringc scriptPath = editor_current_run_script();
    RunScriptFromEditor(scriptPath);
  }
}
#endif // !STEELBASIC_RUNTIME_ONLY

#endif // !__EMSCRIPTEN__

#ifndef STEELBASIC_RUNTIME_ONLY
static void Run(const Options &opts)
{
  Scripting &scripting = Scripting::Get();
  if (opts.no_args)
  {
    if (opts.hasProgram)
    {
      if (!scripting.LoadBytecode(opts.bytecodeName.c_str()))
        Error(scripting.Error());
      RefreshScreen();
      CloseScreen();
      return;
    }
#ifdef __EMSCRIPTEN__
    Editor editor(BinDir().c_str());
    if (editor.IsReady()
        && editor.Init((SteelBasicSDK *)scripting.GetSDKPtr(), BinDir().c_str()))
    {
      editor.Run();
      RefreshScreen();
      CloseScreen();
      return;
    }
    puts((stringc("SteelBasic: ") + editor.LastError()).c_str());
#else
    RunEditorInteractive(opts);
    return;
#endif
  }
  if (!scripting.Load(opts.scriptPath.c_str()))
    Error(scripting.Error());
  RefreshScreen();
  CloseScreen();
}

static void PrintInfo(const char *msg)
{
  puts(msg);
}

static void Build(const stringc &scriptPath, bool precompile)
{
  Builder builder(PrintInfo, BinDir().c_str(), false);
  if (!builder.IsReady())
    Error("Could not initialize builder");
  stringc error;
  if (!builder.Build(scriptPath.c_str(), precompile, error))
    Error(error.c_str());
}

static void BuildPackage(const stringc &scriptPath, bool precompile)
{
  Builder builder(PrintInfo, BinDir().c_str(), false);
  if (!builder.IsReady())
    Error("Could not initialize builder");
  stringc error;
  if (!builder.Package(scriptPath.c_str(), "", precompile, error))
    Error(error.c_str());
}

static void BuildWeb(const stringc &scriptPath, bool precompile)
{
  Builder builder(PrintInfo, BinDir().c_str(), false);
  if (!builder.IsReady())
    Error("Could not initialize builder");
  stringc error;
  if (!builder.BuildWeb(scriptPath.c_str(), precompile, error))
    Error(error.c_str());
}

int main(
#ifdef __EMSCRIPTEN__
  void
#else
  int argc, char *argv[]
#endif
)
{
#ifdef __EMSCRIPTEN__
  int argc = 1;
  char *argv[] = {(char*)""};
#endif
  const Options opts = Options::Parse(argc, argv);
#ifndef __EMSCRIPTEN__
  if (opts.mode == MODE_RUN && opts.dir != "")
    SetOsCwd(opts.dir.c_str());
#endif
  _Init(opts.dir.c_str());
  switch (opts.mode)
  {
  case MODE_RUN:
    Run(opts);
    break;
  case MODE_EDIT:
#ifndef __EMSCRIPTEN__
    RunEditorInteractive(opts);
#endif
    break;
  case MODE_BUILD:
    Build(opts.scriptPath, opts.precompile);
    break;
  case MODE_PACKAGE:
    BuildPackage(opts.scriptPath, opts.precompile);
    break;
  case MODE_BUILD_WEB:
    BuildWeb(opts.scriptPath, opts.precompile);
    break;
  }
  _Finish();
  return 0;
}
#else // STEELBASIC_RUNTIME_ONLY
static bool RuntimeFileExists(const char *path)
{
  if (!path || !path[0])
    return false;
  FILE *file = fopen(path, "rb");
  if (!file)
    return false;
  fclose(file);
  return true;
}

int main(int argc, char *argv[])
{
  stringc bytecodeName = BytecodeFileNameForExecutable(argc > 0 ? argv[0] : "");
  stringc dir = "";
  if (!RuntimeFileExists("data.bin") &&
      (bytecodeName.size() == 0 || !RuntimeFileExists(bytecodeName.c_str())))
  {
    const stringc bindir = BinDir();
    if (RuntimeFileExists((bindir + "/data.bin").c_str()) ||
        (bytecodeName.size() != 0 &&
         RuntimeFileExists((bindir + "/" + bytecodeName).c_str())))
    {
      dir = bindir;
      SetOsCwd(dir.c_str());
    }
  }
  _Init(dir.c_str());
  Scripting &scripting = Scripting::Get();
  if (!scripting.LoadBytecode(bytecodeName.c_str()))
    Error(scripting.Error());
  RefreshScreen();
  CloseScreen();
  _Finish();
  return 0;
}
#endif // !STEELBASIC_RUNTIME_ONLY
