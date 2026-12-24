/**
 * @file
 * INI file parsing functions. Supports section headers, key=value entries, blank lines, and
 * full-line comments beginning with a semicolon or hash character. Section and key names are
 * matched case-insensitively.
 */
#pragma once

#include "common.h"

#ifdef __cplusplus
extern "C"
{
#endif

  /**
   * Parses INI content from a string, replacing any previously loaded entries. Passing an empty
   * string clears the currently loaded INI data.
   *
   * @param text The INI text to parse.
   * @return True if the text was parsed, false if text is NULL.
   */
  EXPORT bool_t CALL ParseIni(const char *text);

  /**
   * Loads and parses an INI file, replacing any previously loaded entries.
   *
   * @param filename The path to the INI file to load.
   * @return True if the file was loaded and parsed, false otherwise.
   */
  EXPORT bool_t CALL LoadIni(const char *filename);

  /**
   * Returns the value of an entry from the loaded INI data. Use an empty section name or NULL to
   * look up keys before any section header. The returned pointer remains valid only until the next
   * ParseIni or LoadIni call.
   *
   * @param section The section name.
   * @param key The key name.
   * @return The entry value, or NULL if the section or key was not found.
   */
  EXPORT const char *CALL IniGet(const char *section, const char *key);

#ifdef __cplusplus
} /* extern "C" */
#endif
