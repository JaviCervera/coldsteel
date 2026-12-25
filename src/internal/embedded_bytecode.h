#pragma once

#include <stddef.h>
#include <irrString.h>

namespace embedded_bytecode
{
  const char *const ARCHIVE_BYTECODE_NAME = "__bytecode__";

  enum ReadResult
  {
    READ_NOT_FOUND,
    READ_OK,
    READ_ERROR
  };

  // Appends [bytecode][footer] to a copy of the runtime executable.
  bool AppendToExecutable(const char *executablePath,
                          const unsigned char *bytecode, size_t bytecodeSize,
                          irr::core::stringc &error);

  // Returns true if this executable (trailer) or app bundle contains bytecode.
  bool HasPackagedBytecode();

  // Reads bytecode embedded in this executable or stored in the app bundle.
  // On READ_OK the caller owns the allocated buffer.
  ReadResult ReadPackagedBytecode(unsigned char *&bytecode, size_t &bytecodeSize,
                                  irr::core::stringc &error);

  void FreeBytecode(unsigned char *bytecode);
}
