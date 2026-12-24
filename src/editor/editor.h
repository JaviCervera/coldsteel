#pragma once

#include "../../_build/sdk/sdk.h"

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

int editor_load(ColdSteelSDK *sdk, const char *bindir);
int editor_run();
const char *editor_current_run_dir();
void editor_set_status_message(const char *message);
void editor_set_error_message(const char *message);
void editor_clear_output();
void editor_append_output(const char *text);
void editor_set_output_visible(bool visible);
bool editor_has_output();
bool editor_is_fullscreen();

#ifdef __cplusplus
} /* extern "C" */
#endif
