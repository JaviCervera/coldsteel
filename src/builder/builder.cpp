#include "builder.h"

extern "C"
{

  void Build(const char *dir, bool precompile, Builder::PrintCallback print)
  {
    Builder(print).Build(dir, precompile);
  }

  void BuildWeb(const char *dir, bool precompile, Builder::PrintCallback print)
  {
    Builder(print).BuildWeb(dir, precompile);
  }

} // extern "C"
