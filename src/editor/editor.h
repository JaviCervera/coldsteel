#pragma once

#include "../../_build/sdk/sdk.h"

enum
{
  EDITOR_FPS_LIMIT = 60
};

enum EditorRunResult
{
  EDITOR_RESULT_EXIT = 0,
  EDITOR_RESULT_RUN = 1,
  EDITOR_RESULT_REOPEN = 2
};

#ifdef __cplusplus
extern "C"
{
#endif

int editor_load(SteelBasicSDK *sdk, const char *bindir);
void editor_queue_open_path(const char *path);
int editor_run();
const char *editor_current_run_script();
void editor_set_status_message(const char *message);
void editor_set_error_message(const char *message);
void editor_set_error_location(const char *file, int line, int column);
bool editor_is_fullscreen();

#ifdef __cplusplus
} /* extern "C" */
#endif
