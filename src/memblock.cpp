#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"
#include "memblock.h"
#include "zlib.h"

namespace
{
  Memblock *AllocateMemblock(size_t capacity)
  {
    if (capacity > (size_t)INT_MAX)
      return NULL;
    int *storage = (int *)malloc(sizeof(int) + capacity);
    if (!storage)
      return NULL;
    storage[0] = (int)capacity;
    return (Memblock *)(storage + 1);
  }

  Memblock *ResizeMemblock(Memblock *memblock, size_t capacity)
  {
    if (capacity > (size_t)INT_MAX)
      return NULL;
    int *storage = (int *)memblock - 1;
    int *resized = (int *)realloc(storage, sizeof(int) + capacity);
    if (!resized)
      return NULL;
    return (Memblock *)(resized + 1);
  }

  Memblock *FinishMemblock(Memblock *memblock, size_t size)
  {
    int *storage = (int *)memblock - 1;
    storage[0] = (int)size;
    int *resized = (int *)realloc(storage, sizeof(int) + size);
    if (resized)
      return (Memblock *)(resized + 1);
    return memblock;
  }
}

extern "C"
{

  EXPORT Memblock *CALL CreateMemblock(int size)
  {
    char *memblock = (char *)calloc(1, size + 4);
    ((int *)memblock)[0] = (int)size;
    return (Memblock *)((int *)memblock + 1);
  }

  EXPORT Memblock *CALL LoadMemblock(const char *filename)
  {
    Memblock *memblock = NULL;
    IReadFile *file = _Device()->getFileSystem()->createAndOpenFile(filename);
    if (file)
    {
      memblock = CreateMemblock(file->getSize());
      file->read(memblock, file->getSize());
      file->drop();
    }
    return memblock;
  }

  EXPORT void CALL SaveMemblock(Memblock *memblock, const char *filename)
  {
    IWriteFile *file = _Device()->getFileSystem()->createAndWriteFile(filename);
    if (file)
    {
      file->write(memblock, MemblockSize(memblock));
      file->drop();
    }
  }

  EXPORT void CALL FreeMemblock(Memblock *memblock)
  {
    free((int *)memblock - 1);
  }

  EXPORT int CALL MemblockSize(const Memblock *memblock)
  {
    return ((const int *)memblock - 1)[0];
  }

  EXPORT Memblock *CALL CompressMemblock(const Memblock *memblock)
  {
    if (!memblock)
      return NULL;

    const int inputSize = MemblockSize(memblock);
    if (inputSize < 0)
      return NULL;

    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
      return NULL;

    const uLong bound = deflateBound(&stream, (uLong)inputSize);
    Memblock *result = NULL;
    if (bound <= (uLong)INT_MAX)
    {
      const size_t capacity = bound > 0 ? (size_t)bound : 1;
      result = AllocateMemblock(capacity);
      if (result)
      {
        stream.next_in = (Bytef *)memblock;
        stream.avail_in = (uInt)inputSize;
        stream.next_out = (Bytef *)result;
        stream.avail_out = (uInt)capacity;
        if (deflate(&stream, Z_FINISH) == Z_STREAM_END)
        {
          result = FinishMemblock(result, (size_t)stream.total_out);
        }
        else
        {
          free((int *)result - 1);
          result = NULL;
        }
      }
    }
    deflateEnd(&stream);
    return result;
  }

  EXPORT Memblock *CALL DecompressMemblock(const Memblock *memblock)
  {
    if (!memblock)
      return NULL;

    const int inputSize = MemblockSize(memblock);
    if (inputSize < 0)
      return NULL;

    z_stream stream;
    memset(&stream, 0, sizeof(stream));
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
      return NULL;

    size_t capacity = 64;
    if (inputSize > 0)
    {
      capacity = (size_t)inputSize * 2;
      if (capacity < 64)
        capacity = 64;
    }
    if (capacity > (size_t)INT_MAX)
      capacity = (size_t)INT_MAX;

    Memblock *result = AllocateMemblock(capacity);
    if (!result)
    {
      inflateEnd(&stream);
      return NULL;
    }

    stream.next_in = (Bytef *)memblock;
    stream.avail_in = (uInt)inputSize;

    size_t size = 0;
    bool success = false;
    for (;;)
    {
      if (size == capacity)
      {
        const size_t newCapacity = capacity > (size_t)INT_MAX / 2 ? (size_t)INT_MAX : capacity * 2;
        if (newCapacity <= capacity)
          break;
        Memblock *resized = ResizeMemblock(result, newCapacity);
        if (!resized)
          break;
        result = resized;
        capacity = newCapacity;
      }

      const uInt available = (uInt)(capacity - size);
      stream.next_out = (Bytef *)result + size;
      stream.avail_out = available;

      const int status = inflate(&stream, Z_NO_FLUSH);
      const uInt produced = available - stream.avail_out;
      size += produced;

      if (status == Z_STREAM_END)
      {
        success = true;
        break;
      }
      if (status != Z_OK && status != Z_BUF_ERROR)
        break;
      if (status == Z_BUF_ERROR && produced == 0)
        break;
    }

    inflateEnd(&stream);

    if (!success)
    {
      free((int *)result - 1);
      return NULL;
    }

    return FinishMemblock(result, size);
  }

  EXPORT void CALL PokeByte(Memblock *memblock, int offset, int val)
  {
    unsigned char b = (unsigned char)val;
    memcpy((char *)memblock + offset, &b, sizeof(unsigned char));
  }

  EXPORT void CALL PokeShort(Memblock *memblock, int offset, int val)
  {
    unsigned short s = (unsigned short)val;
    memcpy((char *)memblock + offset, &s, sizeof(unsigned short));
  }

  EXPORT void CALL PokeInt(Memblock *memblock, int offset, int val)
  {
    memcpy((char *)memblock + offset, &val, sizeof(val));
  }

  EXPORT void CALL PokeFloat(Memblock *memblock, int offset, float val)
  {
    memcpy((char *)memblock + offset, &val, sizeof(val));
  }

  EXPORT void CALL PokeString(Memblock *memblock, int offset, const char *val)
  {
    const int len = (int)strlen(val);
    PokeInt(memblock, offset, len);
    for (int i = 0; i < len; ++i)
    {
      PokeByte(memblock, offset + 4 + i, val[i]);
    }
  }

  EXPORT int CALL PeekByte(const Memblock *memblock, int offset)
  {
    unsigned char val;
    memcpy(&val, (const char *)memblock + offset, sizeof(val));
    return val;
  }

  EXPORT int CALL PeekShort(const Memblock *memblock, int offset)
  {
    unsigned short val;
    memcpy(&val, (const char *)memblock + offset, sizeof(val));
    return val;
  }

  EXPORT int CALL PeekInt(const Memblock *memblock, int offset)
  {
    int val;
    memcpy(&val, (const char *)memblock + offset, sizeof(val));
    return val;
  }

  EXPORT float CALL PeekFloat(const Memblock *memblock, int offset)
  {
    float val;
    memcpy(&val, (const char *)memblock + offset, sizeof(val));
    return val;
  }

  EXPORT const char *CALL PeekString(const Memblock *memblock, int offset)
  {
    static stringc result;
    result = "";
    const int len = PeekInt(memblock, offset);
    for (int i = 0; i < len; ++i)
    {
      result += (char)PeekByte(memblock, offset + 4 + i);
    }
    return result.c_str();
  }

} // extern "C"
