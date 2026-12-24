#pragma once

#include <irrString.h>
#include <irrArray.h>
#include <stdio.h>

namespace zipwriter
{

class Writer
{
public:
  Writer();
  ~Writer();

  bool Open(const char *path);
  bool AddFile(const char *archiveName, const char *filePath);
  bool AddMemory(const char *archiveName, const void *data, size_t size);
  bool Close();

private:
  struct Entry
  {
    irr::core::stringc name;
    unsigned int crc;
    unsigned long compressedSize;
    unsigned long uncompressedSize;
    unsigned long offset;
    unsigned short time;
    unsigned short date;

    Entry()
        : name(), crc(0), compressedSize(0), uncompressedSize(0), offset(0),
          time(0), date(0) {}
  };

  FILE *m_file;
  irr::core::array<Entry> m_entries;
  bool m_failed;

  bool WriteEntry(const irr::core::stringc &name, FILE *input, const unsigned char *memory, size_t memorySize);
  bool WriteStreamData(const irr::core::stringc &name, FILE *input, const unsigned char *memory, size_t memorySize);
  bool Fail();
};

} // namespace zipwriter
