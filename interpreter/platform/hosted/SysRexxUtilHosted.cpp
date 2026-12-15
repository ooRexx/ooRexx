/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/*----------------------------------------------------------------------------*/
/**
 * RexxUtil on the platforms that run inside a host; see
 * SysRexxUtilHosted.hpp.
 */

#include "SysRexxUtilHosted.hpp"
#include "SysFileSystemHosted.hpp"
#include "FileNameBuffer.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

/**
 * What the host answers for RexxUtil, if its system is its own: asked once.
 *
 * @return The host's, or NULL.
 */
HostRexxUtil *hostRexxUtil()
{
    static HostRexxUtil *host = orxWasmRexxUtil != NULL ? orxWasmRexxUtil() : NULL;
    return host;
}


// the first word of a catalog: the GNU C library's, in the byte order of the
// machine that wrote it, and BSD's, always big endian
#define GLIBC_CATALOG 0x960408deU
#define BSD_CATALOG   0xff88ff89U

/**
 * A catalog in memory.  Every offset in it comes from the file, so nothing is
 * read that is not inside of it.
 */
class Catalog
{
 public:
    Catalog() : data(NULL), size(0), bigEndian(false) { }
    ~Catalog() { free(data); }

    CatalogResult read(const char *name);
    CatalogResult message(uint32_t set, uint32_t number, char **text);

 private:
    bool word(uint64_t offset, uint32_t &value);
    CatalogResult text(uint64_t offset, char **text);
    CatalogResult glibcMessage(uint32_t set, uint32_t number, char **text);
    CatalogResult bsdMessage(uint32_t set, uint32_t number, char **text);

    unsigned char *data;
    uint64_t size;
    bool bigEndian;
};


/**
 * Read the whole file.
 */
CatalogResult Catalog::read(const char *name)
{
    FileNameBuffer file;
    file = name;
    if (hostFileNames() != NULL)
    {
        hostFileNames()->forPlatform(file);
    }
    int fd = open((const char *)file, O_RDONLY);
    if (fd < 0)
    {
        return CATALOG_NOT_FOUND;
    }
    struct stat info;
    if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode))
    {
        close(fd);
        return CATALOG_NOT_FOUND;
    }
    uint64_t length = (uint64_t)info.st_size;
    data = (unsigned char *)malloc(length + 1);
    while (data != NULL && size < length)
    {
        ssize_t count = ::read(fd, data + size, length - size);
        if (count <= 0)
        {
            break;
        }
        size += (uint64_t)count;
    }
    close(fd);
    return data != NULL && size == length ? CATALOG_MESSAGE : CATALOG_INVALID;
}


/**
 * A 32-bit word of the file.
 */
bool Catalog::word(uint64_t offset, uint32_t &value)
{
    if (size < 4 || offset > size - 4)
    {
        return false;
    }
    const unsigned char *p = data + offset;
    value = bigEndian ? ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3])
                      : ((uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]);
    return true;
}


/**
 * A message, which ends with a null.
 */
CatalogResult Catalog::text(uint64_t offset, char **text)
{
    if (offset >= size || memchr(data + offset, '\0', (size_t)(size - offset)) == NULL)
    {
        return CATALOG_INVALID;
    }
    *text = strdup((const char *)data + offset);
    return CATALOG_MESSAGE;
}


/**
 * A message of the catalog, in either format.
 */
CatalogResult Catalog::message(uint32_t set, uint32_t number, char **text)
{
    uint32_t magic;
    for (int order = 0; order < 2; order++)
    {
        bigEndian = order == 1;
        if (!word(0, magic))
        {
            return CATALOG_NOT_FOUND;
        }
        if (magic == GLIBC_CATALOG)
        {
            return glibcMessage(set, number, text);
        }
        if (bigEndian && magic == BSD_CATALOG)
        {
            return bsdMessage(set, number, text);
        }
    }
    // not a catalog: catopen() does not open it
    return CATALOG_NOT_FOUND;
}


/**
 * The GNU C library's format: the magic number, the buckets of a plane and
 * the number of planes; two copies of a hash table (little endian, then big
 * endian), whose entries are the set, the message's number and the offset of
 * its text; and the texts.
 */
CatalogResult Catalog::glibcMessage(uint32_t set, uint32_t number, char **text)
{
    uint32_t planeSize;
    uint32_t planes;
    if (!word(4, planeSize) || !word(8, planes))
    {
        // less than a header: catopen() does not open it
        return CATALOG_NOT_FOUND;
    }
    if (planeSize == 0 || planes == 0)
    {
        return CATALOG_INVALID;
    }
    uint64_t entries = (uint64_t)planeSize * planes;
    // both tables must fit (tested by division: the product can overflow)
    if (entries > (size - 12) / 24)
    {
        return CATALOG_INVALID;
    }
    uint64_t texts = 12 + entries * 24;
    // as native ooRexx (isUsableCatalog()): there are texts, the last one has
    // its end, and no offset points after the end of the file
    if (texts == size || data[size - 1] != '\0')
    {
        return CATALOG_INVALID;
    }
    // either table will do, read in its own order: the first one
    bigEndian = false;
    for (uint64_t i = 0; i < entries; i++)
    {
        uint32_t offset;
        if (!word(12 + i * 12 + 8, offset) || offset >= size - texts)
        {
            return CATALOG_INVALID;
        }
    }
    // the sets are stored with one more than their number
    set++;
    uint64_t index = ((uint64_t)(uint32_t)(set * number) % planeSize);
    for (uint32_t plane = 0; plane < planes; plane++, index += planeSize)
    {
        uint32_t entrySet;
        uint32_t entryNumber;
        uint32_t offset;
        uint64_t entry = 12 + index * 12;
        if (!word(entry, entrySet) || !word(entry + 4, entryNumber) || !word(entry + 8, offset))
        {
            return CATALOG_INVALID;
        }
        if (entrySet == set && entryNumber == number)
        {
            return this->text(texts + offset, text);
        }
    }
    return CATALOG_NO_MESSAGE;
}


/**
 * BSD's format, big endian: the magic number, the number of sets, the size of
 * what follows the header, and the offsets of the messages' entries and of
 * their texts after it; the sets (number, how many messages, the first one's
 * index); the messages (number, length, offset of the text).
 */
CatalogResult Catalog::bsdMessage(uint32_t set, uint32_t number, char **text)
{
    uint32_t sets;
    uint32_t messages;
    uint32_t texts;
    if (!word(4, sets) || !word(12, messages) || !word(16, texts))
    {
        return CATALOG_INVALID;
    }
    for (uint32_t i = 0; i < sets; i++)
    {
        uint64_t entry = 20 + (uint64_t)i * 12;
        uint32_t value;
        uint32_t count;
        uint32_t first;
        if (!word(entry, value) || !word(entry + 4, count) || !word(entry + 8, first))
        {
            return CATALOG_INVALID;
        }
        if (value != set)
        {
            continue;
        }
        for (uint32_t j = 0; j < count; j++)
        {
            uint32_t offset;
            entry = 20 + (uint64_t)messages + ((uint64_t)first + j) * 12;
            if (!word(entry, value) || !word(entry + 8, offset))
            {
                return CATALOG_INVALID;
            }
            if (value == number)
            {
                return this->text(20 + (uint64_t)texts + offset, text);
            }
        }
        break;
    }
    return CATALOG_NO_MESSAGE;
}


/**
 * One name of NLSPATH, with its % sequences replaced: %N the catalog, %L the
 * value of LANG, %l, %t and %c its language, territory and codeset.
 */
static std::string catalogName(const char *pattern, size_t length, const char *name)
{
    const char *value = getenv("LANG");
    std::string lang = value == NULL ? "" : value;
    std::string language = lang.substr(0, lang.find_first_of("_.@"));
    std::string territory;
    std::string codeset;
    size_t at = lang.find('_');
    if (at != std::string::npos)
    {
        territory = lang.substr(at + 1, lang.find_first_of(".@", at) == std::string::npos ?
                                std::string::npos : lang.find_first_of(".@", at) - at - 1);
    }
    at = lang.find('.');
    if (at != std::string::npos)
    {
        size_t end = lang.find('@', at);
        codeset = lang.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1);
    }

    std::string result;
    for (size_t i = 0; i < length; i++)
    {
        if (pattern[i] != '%' || i + 1 == length)
        {
            result += pattern[i];
            continue;
        }
        switch (pattern[++i])
        {
            case 'N': result += name; break;
            case 'L': result += lang; break;
            case 'l': result += language; break;
            case 't': result += territory; break;
            case 'c': result += codeset; break;
            case '%': result += '%'; break;
            default: break;
        }
    }
    return result;
}


/**
 * Is this the name of a file, and not one to look for along NLSPATH?  It is
 * if it has a directory delimiter, the host's too, or a drive.
 */
static bool isCatalogPath(const char *name)
{
    HostFileNames *names = hostFileNames();
    if (names != NULL && names->rootLength(name) != 0)
    {
        return true;
    }
    for (const char *p = name; *p != '\0'; p++)
    {
        if (*p == '/' || (names != NULL && names->isDelimiter(*p)))
        {
            return true;
        }
    }
    return false;
}


CatalogResult readCatalogMessage(const char *name, int set, int number, char **message)
{
    if (isCatalogPath(name))
    {
        Catalog catalog;
        CatalogResult result = catalog.read(name);
        return result == CATALOG_MESSAGE ? catalog.message(set, number, message) : result;
    }

    const char *path = getenv("NLSPATH");
    const char separator = hostFileNames() == NULL ? ':' : *hostFileNames()->listSeparator();
    while (path != NULL && *path != '\0')
    {
        const char *end = strchr(path, separator);
        size_t length = end == NULL ? strlen(path) : (size_t)(end - path);
        // an empty entry is the name itself
        std::string file = length == 0 ? std::string(name) : catalogName(path, length, name);
        Catalog catalog;
        if (catalog.read(file.c_str()) == CATALOG_MESSAGE)
        {
            return catalog.message(set, number, message);
        }
        path = end == NULL ? NULL : end + 1;
    }
    return CATALOG_NOT_FOUND;
}
