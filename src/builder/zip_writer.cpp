#include "zip_writer.h"

#include "zlib.h"

#include <string.h>
#include <time.h>

namespace zipwriter
{

namespace
{
  const unsigned int LOCAL_HEADER_SIGNATURE = 0x04034b50U;
  const unsigned int CENTRAL_HEADER_SIGNATURE = 0x02014b50U;
  const unsigned int EOCD_SIGNATURE = 0x06054b50U;
  const unsigned int MAX_ENTRIES = 0xFFFFU;
  const unsigned long MAX_ZIP32_VALUE = 0xFFFFFFFFUL;

  void Put16(FILE *file, unsigned int value)
  {
    unsigned char bytes[2];
    bytes[0] = (unsigned char)(value & 0xFF);
    bytes[1] = (unsigned char)((value >> 8) & 0xFF);
    fwrite(bytes, 1, 2, file);
  }

  void Put32(FILE *file, unsigned long value)
  {
    unsigned char bytes[4];
    bytes[0] = (unsigned char)(value & 0xFF);
    bytes[1] = (unsigned char)((value >> 8) & 0xFF);
    bytes[2] = (unsigned char)((value >> 16) & 0xFF);
    bytes[3] = (unsigned char)((value >> 24) & 0xFF);
    fwrite(bytes, 1, 4, file);
  }

  irr::core::stringc NormalizeName(const char *archiveName)
  {
    irr::core::stringc name(archiveName ? archiveName : "");
    irr::core::stringc result;
    for (irr::u32 i = 0; i < name.size(); ++i)
    {
      char c = name[i];
      result.append(c == '\\' ? '/' : c);
    }
    return result;
  }
} // namespace

Writer::Writer()
    : m_file(NULL), m_entries(), m_failed(false)
{
}

Writer::~Writer()
{
  if (m_file)
  {
    fclose(m_file);
    m_file = NULL;
  }
}

bool Writer::Fail()
{
  m_failed = true;
  return false;
}

bool Writer::Open(const char *path)
{
  if (m_file)
  {
    fclose(m_file);
    m_file = NULL;
  }
  m_entries.clear();
  m_failed = false;
  m_file = fopen(path, "wb");
  return m_file != NULL;
}

bool Writer::AddFile(const char *archiveName, const char *filePath)
{
  if (!m_file || m_failed)
    return false;
  FILE *input = fopen(filePath, "rb");
  if (!input)
    return Fail();
  bool result = WriteEntry(NormalizeName(archiveName), input, NULL, 0);
  fclose(input);
  return result;
}

bool Writer::AddMemory(const char *archiveName, const void *data, size_t size)
{
  if (!m_file || m_failed)
    return false;
  return WriteEntry(NormalizeName(archiveName), NULL, (const unsigned char *)data, size);
}

bool Writer::WriteEntry(const irr::core::stringc &name, FILE *input, const unsigned char *memory, size_t memorySize)
{
  if (m_entries.size() >= MAX_ENTRIES)
    return Fail();
  if (name.size() > 0xFFFFU)
    return Fail();

  long headerOffset = ftell(m_file);
  if (headerOffset < 0)
    return Fail();

  time_t now = time(NULL);
  struct tm *parts = localtime(&now);
  unsigned short dosTime = 0;
  unsigned short dosDate = 0;
  if (parts)
  {
    int year = parts->tm_year + 1900;
    if (year < 1980)
      year = 1980;
    if (year > 2107)
      year = 2107;
    dosDate = (unsigned short)(((year - 1980) << 9) | ((parts->tm_mon + 1) << 5) | parts->tm_mday);
    dosTime = (unsigned short)((parts->tm_hour << 11) | (parts->tm_min << 5) | (parts->tm_sec / 2));
  }

  Put32(m_file, LOCAL_HEADER_SIGNATURE);
  Put16(m_file, 20);
  Put16(m_file, 0);
  Put16(m_file, 8);
  Put16(m_file, dosTime);
  Put16(m_file, dosDate);
  Put32(m_file, 0);
  Put32(m_file, 0);
  Put32(m_file, 0);
  Put16(m_file, (unsigned int)name.size());
  Put16(m_file, 0);
  if (name.size() > 0 && fwrite(name.c_str(), 1, name.size(), m_file) != name.size())
    return Fail();
  if (ferror(m_file))
    return Fail();

  unsigned int crc = 0;
  unsigned long uncompressedSize = 0;
  unsigned long compressedSize = 0;
  z_stream stream;
  memset(&stream, 0, sizeof(stream));
  if (deflateInit2(&stream, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
    return Fail();

  unsigned char inBuffer[16384];
  unsigned char outBuffer[16384];
  bool ok = true;

  if (memory && memorySize > 0)
  {
    size_t offset = 0;
    while (offset < memorySize)
    {
      size_t chunk = memorySize - offset;
      if (chunk > sizeof(inBuffer))
        chunk = sizeof(inBuffer);
      crc = (unsigned int)crc32(crc, memory + offset, (uInt)chunk);
      offset += chunk;
      uncompressedSize += (unsigned long)chunk;
      stream.next_in = (Bytef *)(memory + offset - chunk);
      stream.avail_in = (uInt)chunk;
      while (stream.avail_in > 0)
      {
        stream.next_out = outBuffer;
        stream.avail_out = sizeof(outBuffer);
        int status = deflate(&stream, Z_NO_FLUSH);
        if (status != Z_OK)
        {
          ok = false;
          break;
        }
        size_t produced = sizeof(outBuffer) - stream.avail_out;
        if (produced > 0)
        {
          if (fwrite(outBuffer, 1, produced, m_file) != produced)
          {
            ok = false;
            break;
          }
          compressedSize += (unsigned long)produced;
        }
      }
      if (!ok)
        break;
    }
  }
  else if (input)
  {
    for (;;)
    {
      size_t read = fread(inBuffer, 1, sizeof(inBuffer), input);
      if (ferror(input))
      {
        ok = false;
        break;
      }
      if (read == 0)
        break;
      crc = (unsigned int)crc32(crc, inBuffer, (uInt)read);
      uncompressedSize += (unsigned long)read;
      stream.next_in = inBuffer;
      stream.avail_in = (uInt)read;
      while (stream.avail_in > 0)
      {
        stream.next_out = outBuffer;
        stream.avail_out = sizeof(outBuffer);
        int status = deflate(&stream, Z_NO_FLUSH);
        if (status != Z_OK)
        {
          ok = false;
          break;
        }
        size_t produced = sizeof(outBuffer) - stream.avail_out;
        if (produced > 0)
        {
          if (fwrite(outBuffer, 1, produced, m_file) != produced)
          {
            ok = false;
            break;
          }
          compressedSize += (unsigned long)produced;
        }
      }
      if (!ok)
        break;
    }
  }

  if (ok)
  {
    for (;;)
    {
      stream.next_out = outBuffer;
      stream.avail_out = sizeof(outBuffer);
      int status = deflate(&stream, Z_FINISH);
      if (status != Z_STREAM_END && status != Z_OK && status != Z_BUF_ERROR)
      {
        ok = false;
        break;
      }
      size_t produced = sizeof(outBuffer) - stream.avail_out;
      if (produced > 0)
      {
        if (fwrite(outBuffer, 1, produced, m_file) != produced)
        {
          ok = false;
          break;
        }
        compressedSize += (unsigned long)produced;
      }
      if (status == Z_STREAM_END)
        break;
      if (status == Z_BUF_ERROR && produced == 0)
      {
        ok = false;
        break;
      }
    }
  }
  deflateEnd(&stream);

  if (!ok || ferror(m_file))
    return Fail();
  if (uncompressedSize > MAX_ZIP32_VALUE || compressedSize > MAX_ZIP32_VALUE)
    return Fail();

  long endOffset = ftell(m_file);
  if (endOffset < 0)
    return Fail();
  if (fseek(m_file, headerOffset + 14, SEEK_SET) != 0)
    return Fail();
  Put32(m_file, (unsigned long)crc);
  Put32(m_file, compressedSize);
  Put32(m_file, (unsigned long)uncompressedSize);
  if (ferror(m_file) || fseek(m_file, endOffset, SEEK_SET) != 0)
    return Fail();

  Entry entry;
  entry.name = name;
  entry.crc = crc;
  entry.compressedSize = compressedSize;
  entry.uncompressedSize = (unsigned long)uncompressedSize;
  entry.offset = (unsigned long)headerOffset;
  entry.time = dosTime;
  entry.date = dosDate;
  if (entry.offset > MAX_ZIP32_VALUE)
    return Fail();
  m_entries.push_back(entry);
  return true;
}

bool Writer::Close()
{
  if (!m_file)
    return false;
  bool ok = !m_failed && !ferror(m_file);
  long centralOffset = ftell(m_file);
  if (centralOffset < 0)
    ok = false;

  if (ok)
  {
    for (irr::u32 i = 0; i < m_entries.size(); ++i)
    {
      const Entry &entry = m_entries[i];
      if (entry.compressedSize > MAX_ZIP32_VALUE ||
          entry.uncompressedSize > MAX_ZIP32_VALUE ||
          entry.offset > MAX_ZIP32_VALUE ||
          entry.name.size() > 0xFFFFU)
      {
        ok = false;
        break;
      }
      Put32(m_file, CENTRAL_HEADER_SIGNATURE);
      Put16(m_file, 20);
      Put16(m_file, 20);
      Put16(m_file, 0);
      Put16(m_file, 8);
      Put16(m_file, entry.time);
      Put16(m_file, entry.date);
      Put32(m_file, (unsigned long)entry.crc);
      Put32(m_file, entry.compressedSize);
      Put32(m_file, entry.uncompressedSize);
      Put16(m_file, (unsigned int)entry.name.size());
      Put16(m_file, 0);
      Put16(m_file, 0);
      Put16(m_file, 0);
      Put16(m_file, 0);
      Put32(m_file, 0);
      Put32(m_file, entry.offset);
      if (entry.name.size() > 0 && fwrite(entry.name.c_str(), 1, entry.name.size(), m_file) != entry.name.size())
      {
        ok = false;
        break;
      }
    }
  }

  long centralEnd = ftell(m_file);
  if (ok && centralEnd >= 0)
  {
    unsigned long centralSize = (unsigned long)(centralEnd - centralOffset);
    if ((unsigned long)centralOffset > MAX_ZIP32_VALUE || centralSize > MAX_ZIP32_VALUE)
      ok = false;
    else
    {
      Put32(m_file, EOCD_SIGNATURE);
      Put16(m_file, 0);
      Put16(m_file, 0);
      Put16(m_file, (unsigned int)m_entries.size());
      Put16(m_file, (unsigned int)m_entries.size());
      Put32(m_file, centralSize);
      Put32(m_file, (unsigned long)centralOffset);
      Put16(m_file, 0);
    }
  }

  if (ferror(m_file))
    ok = false;
  if (fclose(m_file) != 0)
    ok = false;
  m_file = NULL;
  m_failed = !ok;
  return ok;
}

} // namespace zipwriter
