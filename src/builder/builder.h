#pragma once

#ifdef __STRICT_ANSI__
#undef __STRICT_ANSI__
#define __DID_UNDEF__STRICT_ANSI__
#endif
extern "C"
{
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
}
#include "zip_writer.h"
#include <stdio.h>
#include <stdlib.h>
#include "dir.hh"
#include "file.hh"
#include "strmanip.hh"
#ifdef __DID_UNDEF__STRICT_ANSI__
#define __STRICT_ANSI__
#endif

#define MSG_LEN 1024
#define JS_SIZE_TPL_QUOTED "{\"files\":[{\"filename\":\"/data.bin\",\"start\":0,\"end\":0}],\"remote_package_size\":0"
#define JS_SIZE_REP_QUOTED "{\"files\":[{\"filename\":\"/data.bin\",\"start\":0,\"end\":#SIZE}],\"remote_package_size\":#SIZE"
#define JS_SIZE_TPL_UNQUOTED "{files:[{filename:\"/data.bin\",start:0,end:0}],remote_package_size:0"
#define JS_SIZE_REP_UNQUOTED "{files:[{filename:\"/data.bin\",start:0,end:#SIZE}],remote_package_size:#SIZE"

struct Builder
{
  typedef void (*PrintCallback)(const char *);

  Builder(PrintCallback cb, const char * = NULL, bool exitOnPrecompileError = true)
      : m_print(cb), m_exitOnPrecompileError(exitOnPrecompileError)
  {
  }

  bool IsReady() const
  {
    return true;
  }

  void Build(const char *dir, bool precompile) const
  {
    const irr::core::stringc project_dir = TrimTrailingSeparators(NormalizeSeparators(dir));
    if (project_dir.size() == 0)
      return;
    const irr::core::stringc out_file = BaseName(project_dir);
    const irr::core::stringc out_dir = project_dir + ".build";
    if (!EnsureDirectory(out_dir))
      return;
#if defined(__APPLE__) && defined(__MACH__)
    CreateBundle(out_dir, out_file);
#endif
    irr::core::stringc error;
    size_t size = 0;
    WriteZip(project_dir, DataBinPath(out_dir, out_file), precompile, "", "", size, error);
    CopyRuntime(out_dir, out_file);
  }

  void BuildWeb(const char *dir, bool precompile) const
  {
    const irr::core::stringc project_dir = TrimTrailingSeparators(NormalizeSeparators(dir));
    if (project_dir.size() == 0)
      return;
    const irr::core::stringc out_file = BaseName(project_dir);
    const irr::core::stringc out_dir = project_dir + ".build";
    if (!EnsureDirectory(out_dir))
      return;
    irr::core::stringc error;
    size_t pkg_size = 0;
    const irr::core::stringc zip_path = out_dir + "/" + out_file + ".data";
    WriteZip(project_dir, zip_path, precompile, "", "", pkg_size, error);
    WriteJS(out_dir, out_file, pkg_size);
    WriteWasm(out_dir, out_file);
    WriteHtml(out_dir, out_file);
  }

  // Packages project_dir into an explicit output path. On Windows/Linux the
  // output path is the executable and data.bin is written next to it. On macOS
  // the output path is the .app bundle and both files live in Contents/MacOS.
  bool Package(const char *project_dir_raw, const char *output_path_raw, bool precompile,
               irr::core::stringc &error) const
  {
    error = "";
    if (!project_dir_raw || !project_dir_raw[0] || !output_path_raw || !output_path_raw[0])
    {
      error = "Invalid package path.";
      return false;
    }
    const irr::core::stringc project_dir =
        TrimTrailingSeparators(NormalizeSeparators(project_dir_raw));
    if (project_dir.size() == 0 || filetype(project_dir.c_str()) != fdir)
    {
      error = "Project folder does not exist.";
      return false;
    }
    if (filetype((project_dir + "/main.lua").c_str()) != ffile)
    {
      error = "Could not find main.lua in the project folder.";
      return false;
    }
    irr::core::stringc output_path =
        TrimTrailingSeparators(NormalizeSeparators(output_path_raw));
    if (output_path.size() == 0)
    {
      error = "Invalid package path.";
      return false;
    }
#if defined(_WIN32)
    if (!EndsWithIgnoreCase(output_path, ".exe"))
      output_path += ".exe";
#elif defined(__APPLE__) && defined(__MACH__)
    if (!EndsWithIgnoreCase(output_path, ".app"))
      output_path += ".app";
#endif
    const irr::core::stringc output_dir = DirName(output_path);
    if (!EnsureDirectory(output_dir))
    {
      error = "Could not create output directory.";
      return false;
    }

#if defined(__APPLE__) && defined(__MACH__)
    irr::core::stringc app_name = BaseName(output_path);
    if (app_name.size() > 4 && EndsWithIgnoreCase(app_name, ".app"))
      app_name = app_name.subString(0, app_name.size() - 4);
    if (app_name.size() == 0)
    {
      error = "Invalid package name.";
      return false;
    }
    const irr::core::stringc contents_dir = output_path + "/Contents";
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
    const irr::core::stringc runtime_path = runtime_dir + "/" + app_name;
    const irr::core::stringc data_path = runtime_dir + "/data.bin";
    const irr::core::stringc excluded_output = output_path;
#else
    const irr::core::stringc runtime_path = output_path;
    const irr::core::stringc data_path = output_dir + "/data.bin";
    const irr::core::stringc excluded_output = output_path;
#endif
    if (SamePath(runtime_path, data_path))
    {
      error = "Package file name conflicts with data.bin.";
      return false;
    }
    const irr::core::stringc source_runtime = BinDir() + "/" + RuntimeFileName();
    if (filetype(source_runtime.c_str()) != ffile)
    {
      error = "Could not find the ColdSteel runtime executable.";
      return false;
    }

    size_t package_size = 0;
    if (!WriteZip(project_dir, data_path, precompile, excluded_output, data_path, package_size,
                  error))
      return false;
    if (!CopyRuntimeFile(runtime_path, error))
      return false;
    return true;
  }

private:
  PrintCallback m_print;
  bool m_exitOnPrecompileError;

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

  static irr::core::stringc RuntimeFileName()
  {
#ifdef _WIN32
    return "coldsteel.exe";
#else
    return "coldsteel";
#endif
  }

  bool WriteZip(const irr::core::stringc &project_dir, const irr::core::stringc &zip_path,
                bool precompile, const irr::core::stringc &excluded_output,
                const irr::core::stringc &excluded_data, size_t &out_size,
                irr::core::stringc &error) const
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
    if (!AddZipFiles(zip, project_dir, project_dir, precompile, excluded_output, excluded_data,
                     true, error))
    {
      zip.Close();
      remove(zip_path.c_str());
      return false;
    }
    if (!AddZipFiles(zip, BinDir() + "/media", BinDir(), precompile, excluded_output,
                     excluded_data, false, error))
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
                   const irr::core::stringc &root_dir, bool precompile,
                   const irr::core::stringc &excluded_output,
                   const irr::core::stringc &excluded_data, bool at_root,
                   irr::core::stringc &error) const
  {
    const irr::core::array<irr::core::stringc> contents = dir::contents(path);
    const irr::core::stringc normalized_excluded_output = NormalizeForCompare(excluded_output);
    const irr::core::stringc normalized_excluded_data = NormalizeForCompare(excluded_data);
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
      if (filetype(filepath.c_str()) == fdir)
      {
        if (at_root && EndsWithIgnoreCase(contents[i], ".app"))
          continue;
        if (!AddZipFiles(zip, filepath, root_dir, precompile, excluded_output, excluded_data,
                         false, error))
          return false;
        continue;
      }
      if (at_root && (EqualsIgnoreCase(contents[i], "data.bin") ||
                      EndsWithIgnoreCase(contents[i], ".exe")))
        continue;
      if (strmanip::extractext(filepath) == "lua" && precompile)
      {
        const irr::core::stringc rel_filepath = strmanip::replaceall(filepath, root_dir + "/", "");
        if (m_print)
        {
          char msg[MSG_LEN];
          sprintf(msg, "Adding precompiled '%s' as '%s' ...", filepath.c_str(),
                  rel_filepath.c_str());
          m_print(msg);
        }
        FILE *file = CreateCompiledFile(filepath, error);
        if (!file)
          return false;
        fseek(file, 0, SEEK_END);
        const long raw_size = ftell(file);
        rewind(file);
        if (raw_size < 0)
        {
          fclose(file);
          error = irr::core::stringc("Could not read precompiled file: ") + filepath;
          return false;
        }
        const size_t size = (size_t)raw_size;
        char *data = new char[size > 0 ? size : 1];
        if (size > 0 && fread(data, 1, size, file) != size)
        {
          fclose(file);
          delete[] data;
          error = irr::core::stringc("Could not read precompiled file: ") + filepath;
          return false;
        }
        fclose(file);
        const bool added = zip.AddMemory(rel_filepath.c_str(), data, size);
        delete[] data;
        if (!added)
        {
          error = irr::core::stringc("Could not add file to package: ") + filepath;
          return false;
        }
        continue;
      }
      if (strmanip::extractext(filepath) != "hx" && strmanip::extractext(filepath) != "hxml")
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

  FILE *CreateCompiledFile(const irr::core::stringc &file, irr::core::stringc &error) const
  {
    lua_State *L = luaL_newstate();
    if (!L)
    {
      error = "Could not initialize Lua for precompiling.";
      return NULL;
    }
    if (luaL_loadfile(L, file.c_str()))
    {
      const char *err = lua_tostring(L, -1);
      char msg[MSG_LEN];
      snprintf(msg, sizeof(msg), "Error precompiling '%s': %s", file.c_str(),
               err ? err : "unknown error");
      error = msg;
      if (m_print)
        m_print(msg);
      lua_close(L);
      if (m_exitOnPrecompileError)
        exit(-1);
      return NULL;
    }
    FILE *f = tmpfile();
    if (!f)
    {
      lua_close(L);
      error = "Could not create temporary file for precompiling.";
      return NULL;
    }
    if (lua_dump(L, writer, f) != 0)
    {
      lua_close(L);
      fclose(f);
      error = irr::core::stringc("Could not precompile '") + file + "'.";
      return NULL;
    }
    lua_close(L);
    rewind(f);
    return f;
  }

  static int writer(lua_State *, const void *p, size_t size, void *u)
  {
    return (fwrite(p, size, 1, (FILE *)u) != 1) && (size != 0);
  }

  void WriteJS(const irr::core::stringc &out_dir, const irr::core::stringc &out_file, size_t pkg_size) const
  {
    const irr::core::stringc size_str = strmanip::fromnumber(pkg_size, "%li");
    irr::core::stringc js = strmanip::read(BinDir() + "/coldsteel.js");
    js = strmanip::replaceall(js, JS_SIZE_TPL_QUOTED,
        strmanip::replaceall(JS_SIZE_REP_QUOTED, "#SIZE", size_str));
    js = strmanip::replaceall(js, JS_SIZE_TPL_UNQUOTED,
        strmanip::replaceall(JS_SIZE_REP_UNQUOTED, "#SIZE", size_str));
    js = strmanip::replaceall(js, "coldsteel", out_file);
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
    const irr::core::stringc src = BinDir() + "/coldsteel.wasm";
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
            strmanip::read(BinDir() + "/coldsteel.html"),
            "coldsteel",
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

  void CopyRuntime(const irr::core::stringc &out_dir, const irr::core::stringc &out_file) const
  {
#ifdef _WIN32
    const irr::core::stringc out_file_with_ext = out_file + ".exe";
#else
    const irr::core::stringc out_file_with_ext = out_file;
#endif
    const irr::core::stringc dst = RuntimeDir(out_dir, out_file_with_ext) + "/" + out_file_with_ext;
    irr::core::stringc error;
    CopyRuntimeFile(dst, error);
  }

  static irr::core::stringc BinDir()
  {
    return strmanip::extractdir(dir::bin_filename());
  }

  static irr::core::stringc RuntimeDir(const irr::core::stringc &out_dir, const irr::core::stringc &out_file)
  {
#if defined(__APPLE__) && defined(__MACH__)
    return out_dir + "/" + out_file + ".app/Contents/MacOS";
#else
    return out_dir;
#endif
  }

  static irr::core::stringc DataBinPath(const irr::core::stringc &out_dir, const irr::core::stringc &out_file)
  {
    return RuntimeDir(out_dir, out_file) + "/data.bin";
  }

#if defined(__APPLE__) && defined(__MACH__)
  void CreateBundle(const irr::core::stringc &out_dir, const irr::core::stringc &out_file) const
  {
    const irr::core::stringc contents_dir = out_dir + "/" + out_file + ".app/Contents";
    EnsureDirectory(contents_dir + "/MacOS");
    EnsureDirectory(contents_dir + "/Resources");
    irr::core::stringc error;
    WritePlistFile(contents_dir + "/Info.plist", out_file, error);
    CopyIcnsFile(contents_dir + "/Resources/" + out_file + ".icns", error);
  }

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
    const irr::core::stringc src = BinDir() + "/coldsteel.icns";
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
