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
  MODE_BUILD,
  MODE_BUILD_WEB
};

struct Options
{
  Mode mode;
  stringc dir;
  bool precompile;
  bool no_args;

  Options(Mode mode, const stringc &dir, bool precompile, bool no_args)
      : mode(mode), dir(dir), precompile(precompile), no_args(no_args) {}

  static Options Parse(int argc, char *argv[])
  {
    if (argc != 1 && argc != 3)
      Error("Usage: coldsteel mode project_dir (mode=run,build,build_web)");
    const Mode mode = (argc > 1) ? ParseMode(argv[1]) : MODE_RUN;
    stringc dir = (argc > 2) ? argv[2] : "";
    if (dir != "")
    {
      dir = RealDir(IsDir(dir) ? dir : core::stringc(ExtractDir(dir.c_str())));
    }
    if (dir.findLast('\\') == dir.size() - 1 || dir.findLast('/') == dir.size() - 1)
      dir = dir.subString(0, dir.size() - 1);
#ifdef __APPLE__
    if (dir == "")
      dir = BinDir().c_str();
#endif
    return Options(mode, dir, true, argc == 1);
  }

private:
  static Mode ParseMode(const stringc &mode_name)
  {
    if (mode_name == "run")
      return MODE_RUN;
    if (mode_name == "build")
      return MODE_BUILD;
    if (mode_name == "build_web")
      return MODE_BUILD_WEB;
    Error((stringc("Invalid mode ") + mode_name + ". Accepted values: run, build, build_web").c_str());
    return MODE_RUN;
  }
};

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

  editor_clear_output();

  Scripting &scripting = Scripting::Get();
  scripting.Reset();
  _SetOutputCallback(editor_append_output);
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
  _SetOutputCallback(NULL);

  CloseScreen();

  Audio::Get().StopMusic();
  Audio::Get().Finish();
  Audio::Get().Init();

  if (haveCwd)
    SetOsCwd(previousCwd);
  ChangeDir(previousFsDir.c_str());

  if (!ok)
  {
    editor_append_output(error.c_str());
    editor_append_output("\n");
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
  if (editor_has_output())
    editor_set_output_visible(true);
}

static void RunEditorInteractive()
{
  const stringc bindir = BinDir();
  editor_load((ColdSteelSDK *)Scripting::Get().GetSDKPtr(), bindir.c_str());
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

static void Run(bool no_args)
{
  if (!Scripting::Get().Load("main.lua"))
  {
    if (no_args)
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
      RunEditorInteractive();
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
    Run(opts.no_args);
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
