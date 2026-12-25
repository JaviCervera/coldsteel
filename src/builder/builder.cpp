#include "builder.h"

extern "C"
{

  void Build(const char *script_path, bool precompile, Builder::PrintCallback print)
  {
    irr::core::stringc error;
    Builder(print).Build(script_path, precompile, error);
  }

  void BuildWeb(const char *script_path, bool precompile, Builder::PrintCallback print)
  {
    irr::core::stringc error;
    Builder(print).BuildWeb(script_path, precompile, error);
  }

} // extern "C"
