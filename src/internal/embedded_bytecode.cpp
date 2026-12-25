#include "embedded_bytecode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utils.h"

namespace embedded_bytecode
{

namespace
{
  const unsigned char TRAILER_MAGIC[8] = {'S', 'B', 'B', 'Y', 'T', 'E', 'C', '1'};
  const size_t TRAILER_SIZE = 16;

  unsigned int ReadU32(const unsigned char *data)
  {
    return (unsigned int)data[0] |
           ((unsigned int)data[1] << 8) |
           ((unsigned int)data[2] << 16) |
           ((unsigned int)data[3] << 24);
  }

  void WriteU32(unsigned char *data, unsigned int value)
  {
    data[0] = (unsigned char)(value & 0xFF);
    data[1] = (unsigned char)((value >> 8) & 0xFF);
    data[2] = (unsigned char)((value >> 16) & 0xFF);
    data[3] = (unsigned char)((value >> 24) & 0xFF);
  }

  unsigned int Checksum(const unsigned char *data, size_t size)
  {
    unsigned int hash = 2166136261u;
    for (size_t i = 0; i < size; ++i)
    {
      hash ^= data[i];
      hash *= 16777619u;
    }
    return hash;
  }

  bool GetFileSize(FILE *file, long &size)
  {
    if (fseek(file, 0, SEEK_END) != 0)
      return false;
    const long end = ftell(file);
    if (end < 0)
      return false;
    size = end;
    return true;
  }

  bool ReadFooter(FILE *file, long fileSize, unsigned int &payloadSize,
                  unsigned int &payloadChecksum)
  {
    if (fileSize < (long)TRAILER_SIZE)
      return false;
    if (fseek(file, fileSize - (long)TRAILER_SIZE, SEEK_SET) != 0)
      return false;
    unsigned char footer[TRAILER_SIZE];
    if (fread(footer, 1, TRAILER_SIZE, file) != TRAILER_SIZE)
      return false;
    if (memcmp(footer, TRAILER_MAGIC, sizeof(TRAILER_MAGIC)) != 0)
      return false;
    payloadSize = ReadU32(footer + 8);
    payloadChecksum = ReadU32(footer + 12);
    return true;
  }

  bool HasTrailer(const char *path)
  {
    FILE *file = fopen(path, "rb");
    if (!file)
      return false;
    long fileSize = 0;
    unsigned int payloadSize = 0;
    unsigned int payloadChecksum = 0;
    const bool hasTrailer =
        GetFileSize(file, fileSize) &&
        ReadFooter(file, fileSize, payloadSize, payloadChecksum) &&
        payloadSize > 0 &&
        (long)payloadSize <= fileSize - (long)TRAILER_SIZE;
    fclose(file);
    return hasTrailer;
  }

  ReadResult ReadTrailerFile(const char *path, unsigned char *&bytecode,
                             size_t &bytecodeSize, irr::core::stringc &error)
  {
    bytecode = NULL;
    bytecodeSize = 0;
    error = "";
    FILE *file = fopen(path, "rb");
    if (!file)
      return READ_NOT_FOUND;
    long fileSize = 0;
    if (!GetFileSize(file, fileSize))
    {
      fclose(file);
      error = "Could not read packaged bytecode.";
      return READ_ERROR;
    }
    unsigned int payloadSize = 0;
    unsigned int payloadChecksum = 0;
    if (!ReadFooter(file, fileSize, payloadSize, payloadChecksum))
    {
      fclose(file);
      return READ_NOT_FOUND;
    }
    if (payloadSize == 0)
    {
      fclose(file);
      error = "Packaged bytecode is empty.";
      return READ_ERROR;
    }
    if ((long)payloadSize > fileSize - (long)TRAILER_SIZE)
    {
      fclose(file);
      error = "Packaged bytecode size is invalid.";
      return READ_ERROR;
    }
    const long payloadOffset =
        fileSize - (long)TRAILER_SIZE - (long)payloadSize;
    unsigned char *buffer = (unsigned char *)malloc((size_t)payloadSize);
    if (!buffer)
    {
      fclose(file);
      error = "Could not allocate packaged bytecode buffer.";
      return READ_ERROR;
    }
    if (fseek(file, payloadOffset, SEEK_SET) != 0 ||
        fread(buffer, 1, (size_t)payloadSize, file) != (size_t)payloadSize)
    {
      free(buffer);
      fclose(file);
      error = "Could not read packaged bytecode.";
      return READ_ERROR;
    }
    fclose(file);
    if (Checksum(buffer, (size_t)payloadSize) != payloadChecksum)
    {
      free(buffer);
      error = "Packaged bytecode is corrupted.";
      return READ_ERROR;
    }
    bytecode = buffer;
    bytecodeSize = (size_t)payloadSize;
    return READ_OK;
  }

  ReadResult ReadStandaloneFile(const char *path, unsigned char *&bytecode,
                                size_t &bytecodeSize, irr::core::stringc &error)
  {
    bytecode = NULL;
    bytecodeSize = 0;
    error = "";
    FILE *file = fopen(path, "rb");
    if (!file)
      return READ_NOT_FOUND;
    long fileSize = 0;
    if (!GetFileSize(file, fileSize))
    {
      fclose(file);
      error = "Could not read packaged bytecode.";
      return READ_ERROR;
    }
    if (fileSize <= 0)
    {
      fclose(file);
      error = "Packaged bytecode is empty.";
      return READ_ERROR;
    }
    unsigned char *buffer = (unsigned char *)malloc((size_t)fileSize);
    if (!buffer)
    {
      fclose(file);
      error = "Could not allocate packaged bytecode buffer.";
      return READ_ERROR;
    }
    if (fseek(file, 0, SEEK_SET) != 0 ||
        fread(buffer, 1, (size_t)fileSize, file) != (size_t)fileSize)
    {
      free(buffer);
      fclose(file);
      error = "Could not read packaged bytecode.";
      return READ_ERROR;
    }
    fclose(file);
    bytecode = buffer;
    bytecodeSize = (size_t)fileSize;
    return READ_OK;
  }

#if defined(__APPLE__) && defined(__MACH__)
  irr::core::stringc BundleBytecodePath()
  {
    return BinDir() + "/../Resources/__bytecode__";
  }
#endif

} // namespace

bool AppendToExecutable(const char *executablePath,
                        const unsigned char *bytecode, size_t bytecodeSize,
                        irr::core::stringc &error)
{
  error = "";
  if (!executablePath || !executablePath[0] || !bytecode || bytecodeSize == 0)
  {
    error = "Invalid bytecode payload.";
    return false;
  }
  if (bytecodeSize > 0xFFFFFFFFUL)
  {
    error = "Bytecode is too large to embed.";
    return false;
  }
  FILE *file = fopen(executablePath, "r+b");
  if (!file)
  {
    error = irr::core::stringc("Could not open runtime executable for embedding: ") +
            executablePath;
    return false;
  }
  bool ok = fseek(file, 0, SEEK_END) == 0;
  if (ok && fwrite(bytecode, 1, bytecodeSize, file) != bytecodeSize)
    ok = false;
  unsigned char footer[TRAILER_SIZE];
  memcpy(footer, TRAILER_MAGIC, sizeof(TRAILER_MAGIC));
  WriteU32(footer + 8, (unsigned int)bytecodeSize);
  WriteU32(footer + 12, Checksum(bytecode, bytecodeSize));
  if (ok && fwrite(footer, 1, TRAILER_SIZE, file) != TRAILER_SIZE)
    ok = false;
  if (fclose(file) != 0)
    ok = false;
  if (!ok)
  {
    error = "Could not append bytecode to runtime executable.";
    return false;
  }
  return true;
}

bool HasPackagedBytecode()
{
#if defined(__EMSCRIPTEN__)
  return false;
#elif defined(__APPLE__) && defined(__MACH__)
  FILE *file = fopen(BundleBytecodePath().c_str(), "rb");
  if (!file)
    return false;
  fclose(file);
  return true;
#else
  const irr::core::stringc path = BinPath();
  if (path.size() == 0)
    return false;
  return HasTrailer(path.c_str());
#endif
}

ReadResult ReadPackagedBytecode(unsigned char *&bytecode, size_t &bytecodeSize,
                                irr::core::stringc &error)
{
  bytecode = NULL;
  bytecodeSize = 0;
  error = "";
#if defined(__EMSCRIPTEN__)
  return READ_NOT_FOUND;
#elif defined(__APPLE__) && defined(__MACH__)
  return ReadStandaloneFile(BundleBytecodePath().c_str(), bytecode,
                            bytecodeSize, error);
#else
  const irr::core::stringc path = BinPath();
  if (path.size() == 0)
    return READ_NOT_FOUND;
  return ReadTrailerFile(path.c_str(), bytecode, bytecodeSize, error);
#endif
}

void FreeBytecode(unsigned char *bytecode)
{
  free(bytecode);
}

} // namespace embedded_bytecode
