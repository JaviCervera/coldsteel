#pragma once

class Scripting
{
public:
  static Scripting &Get();
  virtual void Reset() = 0;
  // Compiles a SteelBasic source file (.sb) without executing it.
  virtual bool Compile(const char *filename) = 0;
  // Compiles and executes a SteelBasic source file (.sb).
  virtual bool Load(const char *filename) = 0;
  // Loads and executes packaged bytecode from the executable, app bundle,
  // or the virtual filesystem/archive.
  virtual bool LoadBytecode() = 0;
  virtual const char *Error() const = 0;
  virtual const char *ErrorFile() const = 0;
  virtual int ErrorLine() const = 0;
  virtual int ErrorColumn() const = 0;
  virtual void *GetSDKPtr() = 0;
};
