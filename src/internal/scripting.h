#pragma once

class Scripting
{
public:
  static Scripting &Get();
  virtual void Reset() = 0;
  virtual bool Load(const char *filename) = 0;
  virtual const char *Error() const = 0;
  virtual void *GetSDKPtr() = 0;
};
