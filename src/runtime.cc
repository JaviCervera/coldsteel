#include <setjmp.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "internal/builder.h"
#include "internal/editor.h"
#else
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif
#include "builder/builder.h"
#include "editor/editor.h"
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

// ====================================
// Runtime options
// ====================================

enum Mode
{
  MODE_RUN,
  MODE_EDIT,
  MODE_BUILD,
  MODE_BUILD_WEB
};

struct Options
{
  Mode mode;
  stringc dir;
  irr::core::array<stringc> editPaths;
  bool precompile;
  bool no_args;

  Options()
      : mode(MODE_RUN), dir(), editPaths(), precompile(true), no_args(false) {}

  static Options Parse(int argc, char *argv[]);
};

static void Usage()
{
  Error("Usage: coldsteel [run [project_dir] | edit [path ...] | build [project_dir] | build-web [project_dir] | path ...]");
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

static stringc ResolveProjectDir(const char *path)
{
  if (!path || !path[0])
    return "";
  stringc dir;
  if (IsDir(path))
    dir = RealDir(path);
  else
  {
    stringc parent = ExtractDir(path);
    if (parent == "")
      parent = ".";
    dir = RealDir(parent.c_str());
  }
  return TrimTrailingSlash(dir);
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
    const stringc dir = TrimTrailingSlash(RealDir(arg));
    if (opts.dir == "")
      opts.dir = dir;
    const stringc mainPath = dir + "/main.lua";
    FILE *file = fopen(mainPath.c_str(), "rb");
    if (file)
    {
      fclose(file);
      opts.editPaths.push_back(mainPath);
    }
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
#ifdef __APPLE__
    opts.dir = BinDir().c_str();
#endif
    return opts;
  }

  const char *command = argv[1];
  if (strcmp(command, "run") == 0)
  {
    if (argc > 3)
      Usage();
    opts.mode = MODE_RUN;
    if (argc == 3)
      opts.dir = ResolveProjectDir(argv[2]);
#ifdef __APPLE__
    if (opts.dir == "")
      opts.dir = BinDir().c_str();
#endif
    return opts;
  }

  if (strcmp(command, "build") == 0 || strcmp(command, "build-web") == 0)
  {
    if (argc > 3)
      Usage();
    opts.mode = (strcmp(command, "build") == 0) ? MODE_BUILD : MODE_BUILD_WEB;
    opts.dir = (argc == 3) ? ResolveProjectDir(argv[2]) : TrimTrailingSlash(RealDir("."));
    if (opts.dir == "")
      opts.dir = TrimTrailingSlash(RealDir("."));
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

// ====================================
// Main program
// ====================================

static jmp_buf g_editorScriptExit;
static bool g_editorScriptExitActive = false;
static int g_editorScriptExitCode = 0;

extern "C" bool _HandleEditorScriptExit(int code)
{
  if (!g_editorScriptExitActive)
    return false;
  g_editorScriptExitCode = code;
  longjmp(g_editorScriptExit, 1);
  return true;
}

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

static void RunScriptFromEditor(const stringc &projectDir)
{
  const stringc previousFsDir = CurrentDir();
  char previousCwd[4096];
  const bool haveCwd = GetOsCwd(previousCwd, sizeof(previousCwd));

  SetOsCwd(projectDir.c_str());
  ChangeDir(projectDir.c_str());

  Scripting &scripting = Scripting::Get();
  scripting.Reset();
  _SetEditorFullscreen(editor_is_fullscreen());
  g_editorScriptExitActive = true;
  g_editorScriptExitCode = 0;
  bool ok = true;
  bool exited = false;
  stringc error;
  if (setjmp(g_editorScriptExit) == 0)
  {
    if (!scripting.Load("main.lua"))
    {
      ok = false;
      error = scripting.Error();
    }
  }
  else
  {
    exited = true;
  }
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
  editor_load((ColdSteelSDK *)Scripting::Get().GetSDKPtr(), bindir.c_str());
  for (irr::u32 i = 0; i < opts.editPaths.size(); ++i)
    editor_queue_open_path(opts.editPaths[i].c_str());
  for (;;)
  {
    const int result = editor_run();
    if (result == EDITOR_RESULT_EXIT)
      break;
    if (result == EDITOR_RESULT_REOPEN)
      continue;
    const stringc projectDir = editor_current_run_dir();
    RunScriptFromEditor(projectDir);
  }
}

#endif // !__EMSCRIPTEN__

static void Run(const Options &opts)
{
  if (!Scripting::Get().Load("main.lua"))
  {
    if (opts.no_args)
    {
#ifdef __EMSCRIPTEN__
      Editor editor(BinDir().c_str());
      if (editor.IsReady()
          && editor.Init((ColdSteelSDK *)Scripting::Get().GetSDKPtr(), BinDir().c_str()))
      {
        editor.Run();
        RefreshScreen();
        CloseScreen();
        return;
      }
      puts((stringc("ColdSteel: ") + editor.LastError()).c_str());
#else
      RunEditorInteractive(opts);
      return;
#endif
    }
    Error(Scripting::Get().Error());
  }
  RefreshScreen();
  CloseScreen();
}

static void PrintInfo(const char *msg)
{
  puts(msg);
}

static void Build(const stringc &dir, bool precompile)
{
  Builder builder(PrintInfo, BinDir().c_str());
  if (!builder.IsReady())
    Error("Could not initialize builder");
  builder.Build(dir.c_str(), precompile);
}

static void BuildWeb(const stringc &dir, bool precompile)
{
  Builder builder(PrintInfo, BinDir().c_str());
  if (!builder.IsReady())
    Error("Could not initialize builder");
  builder.BuildWeb(dir.c_str(), precompile);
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
    Build(opts.dir, opts.precompile);
    break;
  case MODE_BUILD_WEB:
    BuildWeb(opts.dir, opts.precompile);
    break;
  }
  _Finish();
  return 0;
}
