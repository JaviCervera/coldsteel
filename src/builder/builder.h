#pragma once

#ifdef __STRICT_ANSI__
#undef __STRICT_ANSI__
#define STEELBASIC_DID_UNDEF_STRICT_ANSI
#endif
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "../compiler/steelbasic_compiler.h"
#include "zip_writer.h"
#include "dir.hh"
#include "file.hh"
#include "strmanip.hh"
#ifdef STEELBASIC_DID_UNDEF_STRICT_ANSI
#define __STRICT_ANSI__
#undef STEELBASIC_DID_UNDEF_STRICT_ANSI
#endif

#define MSG_LEN 1024
#define JS_SIZE_TPL_QUOTED "{\"files\":[{\"filename\":\"/data.bin\",\"start\":0,\"end\":0}],\"remote_package_size\":0"
#define JS_SIZE_REP_QUOTED "{\"files\":[{\"filename\":\"/data.bin\",\"start\":0,\"end\":#SIZE}],\"remote_package_size\":#SIZE"
#define JS_SIZE_TPL_UNQUOTED "{files:[{filename:\"/data.bin\",start:0,end:0}],remote_package_size:0"
#define JS_SIZE_REP_UNQUOTED "{files:[{filename:\"/data.bin\",start:0,end:#SIZE}],remote_package_size:#SIZE"

struct Builder
{
  typedef void (*PrintCallback)(const char *);

  struct OutputInfo
  {
    irr::core::stringc script_path;
    irr::core::stringc script_dir;
    irr::core::stringc output_path;
    irr::core::stringc program_name;
    irr::core::stringc runtime_path;
    irr::core::stringc data_path;
    irr::core::stringc bytecode_path;
    irr::core::stringc bytecode_name;
    irr::core::stringc excluded_output;
  };

  Builder(PrintCallback cb, const char * = NULL, bool exitOnPrecompileError = true)
      : m_print(cb), m_exitOnPrecompileError(exitOnPrecompileError)
  {
  }

  bool IsReady() const
  {
    return true;
  }

  bool Build(const char *script_path, bool precompile, irr::core::stringc &error) const
  {
    return BuildExecutable(script_path, "", precompile, error);
  }

  // Builds a standalone executable and its matching <program>.bcd bytecode
  // file next to it. No data.bin is produced.
  bool BuildExecutable(const char *script_path_raw, const char *output_path_raw,
                       bool precompile, irr::core::stringc &error) const
  {
    OutputInfo info;
    unsigned char *bytecode = NULL;
    size_t bytecode_size = 0;
    bool ok;

    error = "";
    if (!PrepareOutput(script_path_raw, output_path_raw, info, error))
      return false;
    if (!CompileScript(info.script_path, &bytecode, &bytecode_size, error))
      return false;
    ok = WriteBytecodeFile(info.bytecode_path, bytecode, bytecode_size, error);
    sb_compile_free(bytecode);
    if (!ok)
      return false;
    if (!CopyRuntimeFile(info.runtime_path, error))
      return false;
    remove(info.data_path.c_str());
    (void)precompile;
    return true;
  }

  bool BuildWeb(const char *script_path_raw, bool precompile, irr::core::stringc &error) const
  {
    error = "";
    const irr::core::stringc script_path =
        TrimTrailingSeparators(NormalizeSeparators(script_path_raw ? script_path_raw : ""));
    if (!ValidateScript(script_path, error))
      return false;
    const irr::core::stringc script_dir = DirName(script_path);
    const irr::core::stringc base = ScriptBase(script_path);
    if (base.size() == 0)
    {
      error = "Invalid script file name.";
      return false;
    }
    const irr::core::stringc out_dir = script_dir + "/" + base + ".build";
    if (!EnsureDirectory(out_dir))
    {
      error = irr::core::stringc("Could not create output folder: ") + out_dir;
      return false;
    }

    unsigned char *bytecode = NULL;
    size_t bytecode_size = 0;
    if (!CompileScript(script_path, &bytecode, &bytecode_size, error))
      return false;

    const irr::core::stringc zip_path = out_dir + "/" + base + ".data";
    const irr::core::stringc bytecode_name = base + ".bcd";
    const irr::core::stringc bytecode_path = script_dir + "/" + bytecode_name;
    size_t pkg_size = 0;
    if (!WriteZip(script_dir, zip_path, bytecode, bytecode_size, bytecode_name,
                  "", zip_path, bytecode_path, pkg_size, error))
    {
      sb_compile_free(bytecode);
      return false;
    }
    sb_compile_free(bytecode);

    WriteJS(out_dir, base, pkg_size);
    WriteWasm(out_dir, base);
    WriteHtml(out_dir, base);
    (void)precompile;
    return true;
  }

  // Packages script_path into output_path (or the default sibling output when
  // output_path is empty). On Windows/Linux data.bin is written next to the
  // output executable; on macOS the output is a .app bundle.
  bool Package(const char *script_path_raw, const char *output_path_raw, bool precompile,
               irr::core::stringc &error) const
  {
    OutputInfo info;
    unsigned char *bytecode = NULL;
    size_t bytecode_size = 0;
    size_t package_size = 0;
    bool ok;

    error = "";
    if (!PrepareOutput(script_path_raw, output_path_raw, info, error))
      return false;
    if (!CompileScript(info.script_path, &bytecode, &bytecode_size, error))
      return false;
    ok = WriteZip(info.script_dir, info.data_path, bytecode, bytecode_size,
                  info.bytecode_name, info.excluded_output, info.data_path,
                  info.bytecode_path, package_size, error);
    sb_compile_free(bytecode);
    if (!ok)
      return false;
    if (!CopyRuntimeFile(info.runtime_path, error))
      return false;
    remove(info.bytecode_path.c_str());
    (void)precompile;
    return true;
  }

  static irr::core::stringc DefaultPackagePath(const irr::core::stringc &script_path_raw)
  {
    const irr::core::stringc script_path =
        TrimTrailingSeparators(NormalizeSeparators(script_path_raw));
    const irr::core::stringc script_dir = DirName(script_path);
    irr::core::stringc base = ScriptBase(script_path);
    if (base.size() == 0)
      base = "game";
    irr::core::stringc result = script_dir;
    if (result.size() > 0 && result[result.size() - 1] != '/' && result[result.size() - 1] != '\\')
      result += "/";
    result += base;
#if defined(_WIN32)
    result += ".exe";
#elif defined(__APPLE__) && defined(__MACH__)
    result += ".app";
#endif
    return result;
  }

  static irr::core::stringc RuntimeFileName()
  {
    return "runtime.dat";
  }

private:
  PrintCallback m_print;
  bool m_exitOnPrecompileError;

  bool PrepareOutput(const char *script_path_raw, const char *output_path_raw,
                     OutputInfo &info, irr::core::stringc &error) const
  {
    info.script_path = TrimTrailingSeparators(
        NormalizeSeparators(script_path_raw ? script_path_raw : ""));
    if (!ValidateScript(info.script_path, error))
      return false;
    info.script_dir = DirName(info.script_path);
    if (output_path_raw && output_path_raw[0])
      info.output_path = TrimTrailingSeparators(NormalizeSeparators(output_path_raw));
    else
      info.output_path = DefaultPackagePath(info.script_path);
    if (info.output_path.size() == 0)
    {
      error = "Invalid package path.";
      return false;
    }
#if defined(_WIN32)
    if (!EndsWithIgnoreCase(info.output_path, ".exe"))
      info.output_path += ".exe";
#elif defined(__APPLE__) && defined(__MACH__)
    if (!EndsWithIgnoreCase(info.output_path, ".app"))
      info.output_path += ".app";
#endif

#if defined(__APPLE__) && defined(__MACH__)
    {
      irr::core::stringc app_name = BaseName(info.output_path);
      if (app_name.size() > 4 && EndsWithIgnoreCase(app_name, ".app"))
        app_name = app_name.subString(0, app_name.size() - 4);
      if (app_name.size() == 0)
      {
        error = "Invalid package name.";
        return false;
      }
      const irr::core::stringc contents_dir = info.output_path + "/Contents";
      const irr::core::stringc runtime_dir = contents_dir + "/MacOS";
      const irr::core::stringc resources_dir = contents_dir + "/Resources";
      if (!EnsureDirectory(runtime_dir) || !EnsureDirectory(resources_dir))
      {
        error = "Could not create application bundle.";
        return false;
      }
      if (!WritePlistFile(contents_dir + "/Info.plist", app_name, error))
        return false;
      if (!CopyIcnsFile(resources_dir + "/" + app_name + ".icns", error))
        return false;
      info.program_name = app_name;
      info.runtime_path = runtime_dir + "/" + app_name;
      info.data_path = runtime_dir + "/data.bin";
      info.bytecode_path = runtime_dir + "/" + app_name + ".bcd";
      info.excluded_output = info.output_path;
    }
#else
    {
      const irr::core::stringc output_dir = DirName(info.output_path);
      if (!EnsureDirectory(output_dir))
      {
        error = irr::core::stringc("Could not create output directory: ") + output_dir;
        return false;
      }
      info.program_name = BaseName(info.output_path);
      if (EndsWithIgnoreCase(info.program_name, ".exe"))
        info.program_name = info.program_name.subString(0, info.program_name.size() - 4);
      if (info.program_name.size() == 0)
      {
        error = "Invalid output name.";
        return false;
      }
      info.runtime_path = info.output_path;
      info.data_path = output_dir + "/data.bin";
      info.bytecode_path = output_dir + "/" + info.program_name + ".bcd";
      info.excluded_output = info.output_path;
    }
#endif
    info.bytecode_name = info.program_name + ".bcd";
    if (SamePath(info.runtime_path, info.data_path))
    {
      error = "Package file name conflicts with data.bin.";
      return false;
    }
    const irr::core::stringc source_runtime = BinDir() + "/" + RuntimeFileName();
    if (filetype(source_runtime.c_str()) != ffile)
    {
      error = "Could not find the SteelBasic runtime executable.";
      return false;
    }
    return true;
  }

  static bool EndsWithIgnoreCase(const irr::core::stringc &text, const char *suffix)
  {
    irr::u32 length = 0;
    while (suffix && suffix[length])
      ++length;
    if (length == 0)
      return true;
    if (text.size() < length)
      return false;
    for (irr::u32 i = 0; i < length; ++i)
    {
      const char a = text[text.size() - length + i];
      const char b = suffix[i];
      if (tolower((unsigned char)a) != tolower((unsigned char)b))
        return false;
    }
    return true;
  }

  static bool EqualsIgnoreCase(const irr::core::stringc &text, const char *other)
  {
    if (!other)
      return text.size() == 0;
    irr::u32 length = 0;
    while (other[length])
      ++length;
    if (text.size() != length)
      return false;
    for (irr::u32 i = 0; i < length; ++i)
    {
      if (tolower((unsigned char)text[i]) != tolower((unsigned char)other[i]))
        return false;
    }
    return true;
  }

  static irr::core::stringc NormalizeSeparators(const irr::core::stringc &path)
  {
    irr::core::stringc result;
#ifdef _WIN32
    for (irr::u32 i = 0; i < path.size(); ++i)
    {
      char c = path[i];
      if (c == '\\')
        c = '/';
      result.append(c);
    }
#else
    result = path;
#endif
    return result;
  }

  static irr::core::stringc NormalizeForCompare(const irr::core::stringc &path)
  {
    irr::core::stringc result;
    char previous = 0;
    for (irr::u32 i = 0; i < path.size(); ++i)
    {
      char c = path[i];
#ifdef _WIN32
      if (c == '\\')
        c = '/';
      if (c >= 'A' && c <= 'Z')
        c = (char)(c - 'A' + 'a');
#endif
      if (c == '/' && previous == '/')
        continue;
      result.append(c);
      previous = c;
    }
    while (result.size() > 1 && result[result.size() - 1] == '/')
      result = result.subString(0, result.size() - 1);
    return result;
  }

  static irr::core::stringc TrimTrailingSeparators(const irr::core::stringc &path)
  {
    irr::core::stringc result = path;
    while (result.size() > 1 &&
           (result[result.size() - 1] == '/' || result[result.size() - 1] == '\\'))
    {
      if (result.size() == 3 && result[1] == ':')
        break;
      result = result.subString(0, result.size() - 1);
    }
    return result;
  }

  static irr::core::stringc BaseName(const irr::core::stringc &path)
  {
    irr::s32 slash = path.findLast('/');
    irr::s32 backslash = path.findLast('\\');
    irr::s32 pos = backslash > slash ? backslash : slash;
    if (pos >= 0 && pos + 1 < (irr::s32)path.size())
      return path.subString(pos + 1, path.size() - pos - 1);
    return path;
  }

  static irr::core::stringc ScriptBase(const irr::core::stringc &path)
  {
    irr::core::stringc name = BaseName(path);
    if (name.size() >= 3 && EndsWithIgnoreCase(name, ".sb"))
      name = name.subString(0, name.size() - 3);
    return name;
  }

  static irr::core::stringc DirName(const irr::core::stringc &path)
  {
    irr::s32 slash = path.findLast('/');
    irr::s32 backslash = path.findLast('\\');
    irr::s32 pos = backslash > slash ? backslash : slash;
    if (pos < 0)
      return ".";
    if (pos == 0)
      return path.subString(0, 1);
    if (pos == 2 && path[1] == ':')
      return path.subString(0, 3);
    return path.subString(0, pos);
  }

  static bool EnsureDirectory(const irr::core::stringc &path)
  {
    if (path.size() == 0 || path == ".")
      return true;
    const irr::core::stringc normalized = NormalizeSeparators(path);
    if (filetype(normalized.c_str()) == fdir)
      return true;
    dir::create(normalized);
    return filetype(normalized.c_str()) == fdir;
  }

  static bool SamePath(const irr::core::stringc &a, const irr::core::stringc &b)
  {
    return NormalizeForCompare(a) == NormalizeForCompare(b);
  }

  static bool ValidateScript(const irr::core::stringc &script_path,
                             irr::core::stringc &error)
  {
    if (script_path.size() == 0)
    {
      error = "No script file specified.";
      return false;
    }
    if (filetype(script_path.c_str()) != ffile)
    {
      error = irr::core::stringc("Script file does not exist: ") + script_path;
      return false;
    }
    if (!EndsWithIgnoreCase(script_path, ".sb"))
    {
      error = irr::core::stringc("Script file must use the .sb extension: ") + script_path;
      return false;
    }
    return true;
  }

  bool CompileScript(const irr::core::stringc &script_path, unsigned char **bytecode,
                     size_t *bytecode_size, irr::core::stringc &error) const
  {
    sb_compile_error compile_error;
    *bytecode = NULL;
    *bytecode_size = 0;
    if (!sb_compile_file(script_path.c_str(), bytecode, bytecode_size, &compile_error))
    {
      const char *file = compile_error.file[0] ? compile_error.file : script_path.c_str();
      const char *message = compile_error.message[0] ? compile_error.message : "compile error";
      char location[600];
      if (compile_error.line > 0)
        sprintf(location, "%s(%d,%d): ", file, compile_error.line,
                compile_error.column > 0 ? compile_error.column : 1);
      else
        sprintf(location, "%s: ", file);
      error = irr::core::stringc(location) + message;
      if (m_print)
        m_print(error.c_str());
      if (m_exitOnPrecompileError)
        exit(-1);
      return false;
    }
    return true;
  }

  bool WriteZip(const irr::core::stringc &script_dir, const irr::core::stringc &zip_path,
                const unsigned char *bytecode, size_t bytecode_size,
                const irr::core::stringc &bytecode_name,
                const irr::core::stringc &excluded_output,
                const irr::core::stringc &excluded_data,
                const irr::core::stringc &excluded_bytecode,
                size_t &out_size, irr::core::stringc &error) const
  {
    out_size = 0;
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing assets '%s' ...", zip_path.c_str());
      m_print(msg);
    }
    zipwriter::Writer zip;
    if (!zip.Open(zip_path.c_str()))
    {
      error = irr::core::stringc("Could not create package archive: ") + zip_path;
      return false;
    }
    if (!zip.AddMemory(bytecode_name.c_str(), bytecode, bytecode_size))
    {
      zip.Close();
      remove(zip_path.c_str());
      error = "Could not add compiled bytecode to package.";
      return false;
    }
    if (!AddZipFiles(zip, script_dir, script_dir, excluded_output, excluded_data,
                     excluded_bytecode, true, error))
    {
      zip.Close();
      remove(zip_path.c_str());
      return false;
    }
    if (!AddZipFiles(zip, BinDir() + "/media", BinDir(), excluded_output,
                     excluded_data, excluded_bytecode, false, error))
    {
      zip.Close();
      remove(zip_path.c_str());
      return false;
    }
    if (!zip.Close())
    {
      error = irr::core::stringc("Could not write package archive: ") + zip_path;
      remove(zip_path.c_str());
      return false;
    }

    FILE *file = fopen(zip_path.c_str(), "rb");
    if (!file)
    {
      error = irr::core::stringc("Could not read package archive: ") + zip_path;
      return false;
    }
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    fclose(file);
    if (size < 0)
    {
      error = irr::core::stringc("Could not read package archive: ") + zip_path;
      return false;
    }
    out_size = (size_t)size;
    return true;
  }

  bool AddZipFiles(zipwriter::Writer &zip, const irr::core::stringc &path,
                   const irr::core::stringc &root_dir,
                   const irr::core::stringc &excluded_output,
                   const irr::core::stringc &excluded_data,
                   const irr::core::stringc &excluded_bytecode, bool at_root,
                   irr::core::stringc &error) const
  {
    const irr::core::array<irr::core::stringc> contents = dir::contents(path);
    const irr::core::stringc normalized_excluded_output = NormalizeForCompare(excluded_output);
    const irr::core::stringc normalized_excluded_data = NormalizeForCompare(excluded_data);
    const irr::core::stringc normalized_excluded_bytecode =
        NormalizeForCompare(excluded_bytecode);
    for (irr::u32 i = 0; i < contents.size(); ++i)
    {
      if (contents[i].subString(0, 1) == ".")
        continue;
      const irr::core::stringc filepath = path + "/" + contents[i];
      const irr::core::stringc normalized_filepath = NormalizeForCompare(filepath);
      if (normalized_excluded_output.size() > 0 &&
          normalized_filepath == normalized_excluded_output)
        continue;
      if (normalized_excluded_data.size() > 0 &&
          normalized_filepath == normalized_excluded_data)
        continue;
      if (normalized_excluded_bytecode.size() > 0 &&
          normalized_filepath == normalized_excluded_bytecode)
        continue;
      if (filetype(filepath.c_str()) == fdir)
      {
        if (EndsWithIgnoreCase(contents[i], ".app") ||
            EndsWithIgnoreCase(contents[i], ".build"))
          continue;
        if (!AddZipFiles(zip, filepath, root_dir, excluded_output, excluded_data,
                         excluded_bytecode, false, error))
          return false;
        continue;
      }
      if (at_root && (EqualsIgnoreCase(contents[i], "data.bin") ||
                      EndsWithIgnoreCase(contents[i], ".exe")))
        continue;
      if (EndsWithIgnoreCase(filepath, ".sb") ||
          EndsWithIgnoreCase(filepath, ".bcd"))
        continue;
      {
        const irr::core::stringc rel_filepath = strmanip::replaceall(filepath, root_dir + "/", "");
        if (m_print)
        {
          char msg[MSG_LEN];
          sprintf(msg, "Adding '%s' as '%s' ...", filepath.c_str(), rel_filepath.c_str());
          m_print(msg);
        }
        if (!zip.AddFile(rel_filepath.c_str(), filepath.c_str()))
        {
          error = irr::core::stringc("Could not add file to package: ") + filepath;
          return false;
        }
      }
    }
    return true;
  }

  void WriteJS(const irr::core::stringc &out_dir, const irr::core::stringc &out_file, size_t pkg_size) const
  {
    const irr::core::stringc size_str = strmanip::fromnumber(pkg_size, "%li");
    irr::core::stringc js = strmanip::read(BinDir() + "/steelbasic.js");
    js = strmanip::replaceall(js, JS_SIZE_TPL_QUOTED,
        strmanip::replaceall(JS_SIZE_REP_QUOTED, "#SIZE", size_str));
    js = strmanip::replaceall(js, JS_SIZE_TPL_UNQUOTED,
        strmanip::replaceall(JS_SIZE_REP_UNQUOTED, "#SIZE", size_str));
    js = strmanip::replaceall(js, "steelbasic", out_file);
    const irr::core::stringc dst = out_dir + "/" + out_file + ".js";
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing js '%s' ...", dst.c_str());
      m_print(msg);
    }
    strmanip::write(js, dst, false);
  }

  void WriteWasm(const irr::core::stringc &out_dir, const irr::core::stringc &out_file) const
  {
    const irr::core::stringc src = BinDir() + "/steelbasic.wasm";
    const irr::core::stringc dst = out_dir + "/" + out_file + ".wasm";
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing wasm '%s' ...", dst.c_str());
      m_print(msg);
    }
    filecopy(src.c_str(), dst.c_str());
  }

  void WriteHtml(const irr::core::stringc &out_dir, const irr::core::stringc &out_file) const
  {
    const irr::core::stringc html = strmanip::replaceall(
        strmanip::replaceall(
            strmanip::read(BinDir() + "/steelbasic.html"),
            "steelbasic",
            out_file),
        "Emscripten-Generated Code",
        out_file);
    const irr::core::stringc dst = out_dir + "/index.html";
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing html '%s' ...", dst.c_str());
      m_print(msg);
    }
    strmanip::write(html, dst, false);
  }

  bool CopyRuntimeFile(const irr::core::stringc &dst, irr::core::stringc &error) const
  {
    const irr::core::stringc src = BinDir() + "/" + RuntimeFileName();
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing runtime '%s' ...", dst.c_str());
      m_print(msg);
    }
    if (!filecopy(src.c_str(), dst.c_str()))
    {
      error = irr::core::stringc("Could not copy runtime executable to ") + dst;
      return false;
    }
    return true;
  }

  bool WriteBytecodeFile(const irr::core::stringc &path, const unsigned char *data,
                         size_t size, irr::core::stringc &error) const
  {
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing bytecode '%s' ...", path.c_str());
      m_print(msg);
    }
    FILE *file = fopen(path.c_str(), "wb");
    if (!file)
    {
      error = irr::core::stringc("Could not create bytecode file: ") + path;
      return false;
    }
    bool ok = size == 0 || fwrite(data, 1, size, file) == size;
    if (fclose(file) != 0)
      ok = false;
    if (!ok)
    {
      remove(path.c_str());
      error = irr::core::stringc("Could not write bytecode file: ") + path;
      return false;
    }
    return true;
  }

  static irr::core::stringc BinDir()
  {
    return strmanip::extractdir(dir::bin_filename());
  }

#if defined(__APPLE__) && defined(__MACH__)
  bool WriteTextFile(const irr::core::stringc &path, const irr::core::stringc &text) const
  {
    FILE *file = fopen(path.c_str(), "wb");
    if (!file)
      return false;
    bool ok = text.size() == 0 || fwrite(text.c_str(), 1, text.size(), file) == text.size();
    if (fclose(file) != 0)
      ok = false;
    return ok;
  }

  bool WritePlistFile(const irr::core::stringc &dst, const irr::core::stringc &name,
                      irr::core::stringc &error) const
  {
    const irr::core::stringc plist =
        strmanip::replaceall(strmanip::read(BinDir() + "/Info.plist"), "$NAME", name);
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing plist '%s' ...", dst.c_str());
      m_print(msg);
    }
    if (!WriteTextFile(dst, plist))
    {
      error = irr::core::stringc("Could not write plist: ") + dst;
      return false;
    }
    return true;
  }

  bool CopyIcnsFile(const irr::core::stringc &dst, irr::core::stringc &error) const
  {
    const irr::core::stringc src = BinDir() + "/steelbasic.icns";
    if (m_print)
    {
      char msg[MSG_LEN];
      sprintf(msg, "Writing icns '%s' ...", dst.c_str());
      m_print(msg);
    }
    if (!filecopy(src.c_str(), dst.c_str()))
    {
      error = irr::core::stringc("Could not copy application icon to ") + dst;
      return false;
    }
    return true;
  }
#endif
};
