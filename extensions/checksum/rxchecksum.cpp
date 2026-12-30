/*----------------------------------------------------------------------------*/
/*                                                                            */
/* Copyright (c) 2026 Rexx Language Association. All rights reserved.         */
/*                                                                            */
/* This program and the accompanying materials are made available under       */
/* the terms of the Common Public License v1.0 which accompanies this         */
/* distribution. A copy is also available at the following address:           */
/* https://www.oorexx.org/license.html                                        */
/*                                                                            */
/* Redistribution and use in source and binary forms, with or                 */
/* without modification, are permitted provided that the following            */
/* conditions are met:                                                        */
/*                                                                            */
/* Redistributions of source code must retain the above copyright             */
/* notice, this list of conditions and the following disclaimer.              */
/* Redistributions in binary form must reproduce the above copyright          */
/* notice, this list of conditions and the following disclaimer in            */
/* the documentation and/or other materials provided with the distribution.   */
/*                                                                            */
/* Neither the name of Rexx Language Association nor the names                */
/* of its contributors may be used to endorse or promote products             */
/* derived from this software without specific prior written permission.      */
/*                                                                            */
/* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS        */
/* "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT          */
/* LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS          */
/* FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT   */
/* OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,      */
/* SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED   */
/* TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA,        */
/* OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY     */
/* OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING    */
/* NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS         */
/* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.               */
/*                                                                            */
/*----------------------------------------------------------------------------*/

/******************************************************************************/
/* rxchecksum: native support for checksum.cls (RFE #687)                     */
/*                                                                            */
/* CRC-32/ISO-HDLC, the CRC-32 of Ethernet, ZIP, gzip, PNG and zlib:          */
/* polynomial 04C11DB7 (EDB88320 reflected), initial value FFFFFFFF, input    */
/* and output reflected, final XOR FFFFFFFF.  Check value: the CRC-32 of      */
/* "123456789" is CBF43926.                                                   */
/*                                                                            */
/* The bytes are processed eight at a time ("slicing-by-8").  The words are   */
/* assembled from single bytes, never loaded through a cast pointer, so the   */
/* result does not depend on the byte order of the machine nor on the         */
/* alignment of the data.                                                     */
/*                                                                            */
/* MD5: RFC 1321.  SHA-256: FIPS 180-4.  Both process the data in blocks of   */
/* 64 bytes and share the code that cuts the data into blocks and pads the    */
/* last one.  Their words are assembled from single bytes too.                */
/******************************************************************************/

#include "oorexxapi.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace
{

/* the eight tables, built once when the library is loaded */
struct Crc32Tables
{
    uint32_t t[8][256];

    Crc32Tables()
    {
        for (uint32_t n = 0; n < 256; n++)
        {
            uint32_t c = n;
            for (int k = 0; k < 8; k++)
            {
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            t[0][n] = c;
        }
        for (uint32_t n = 0; n < 256; n++)
        {
            for (int k = 1; k < 8; k++)
            {
                t[k][n] = (t[k - 1][n] >> 8) ^ t[0][t[k - 1][n] & 0xFF];
            }
        }
    }
};

const Crc32Tables tables;

/**
 * Continue a CRC-32 with more data.
 *
 * @param crc    The CRC-32 of the data so far (0 for no data), as zlib's
 *               crc32() takes it.
 * @param p      The new data.
 * @param len    Its length.
 *
 * @return The CRC-32 of the data so far followed by the new data.
 */
uint32_t updateCrc(uint32_t crc, const unsigned char *p, size_t len)
{
    const uint32_t (*t)[256] = tables.t;
    uint32_t c = crc ^ 0xFFFFFFFFu;

    while (len >= 8)
    {
        uint32_t one = c ^ ((uint32_t)p[0] | (uint32_t)p[1] << 8 |
                            (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
        uint32_t two = (uint32_t)p[4] | (uint32_t)p[5] << 8 |
                       (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
        c = t[7][one & 0xFF] ^ t[6][(one >> 8) & 0xFF] ^
            t[5][(one >> 16) & 0xFF] ^ t[4][one >> 24] ^
            t[3][two & 0xFF] ^ t[2][(two >> 8) & 0xFF] ^
            t[1][(two >> 16) & 0xFF] ^ t[0][two >> 24];
        p += 8;
        len -= 8;
    }
    while (len--)
    {
        c = t[0][(c ^ *p++) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}


inline uint32_t rotateLeft(uint32_t x, int n)
{
    return x << n | x >> (32 - n);
}

inline uint32_t rotateRight(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}


/* MD5 (RFC 1321): the parts that are not common with SHA-256 */
struct Md5
{
    enum { WORDS = 4 };                  // words of the digest
    static const bool BigEndian = false; // the byte order of its words
    static const uint32_t initial[WORDS];
    static const uint32_t constants[64];
    static void block(uint32_t *h, const unsigned char *p);
};

const uint32_t Md5::initial[Md5::WORDS] =
{
    0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u
};

/* the integer part of 2**32 * abs(sin(i)), i = 1 to 64, in radians */
const uint32_t Md5::constants[64] =
{
    0xD76AA478u, 0xE8C7B756u, 0x242070DBu, 0xC1BDCEEEu,
    0xF57C0FAFu, 0x4787C62Au, 0xA8304613u, 0xFD469501u,
    0x698098D8u, 0x8B44F7AFu, 0xFFFF5BB1u, 0x895CD7BEu,
    0x6B901122u, 0xFD987193u, 0xA679438Eu, 0x49B40821u,
    0xF61E2562u, 0xC040B340u, 0x265E5A51u, 0xE9B6C7AAu,
    0xD62F105Du, 0x02441453u, 0xD8A1E681u, 0xE7D3FBC8u,
    0x21E1CDE6u, 0xC33707D6u, 0xF4D50D87u, 0x455A14EDu,
    0xA9E3E905u, 0xFCEFA3F8u, 0x676F02D9u, 0x8D2A4C8Au,
    0xFFFA3942u, 0x8771F681u, 0x6D9D6122u, 0xFDE5380Cu,
    0xA4BEEA44u, 0x4BDECFA9u, 0xF6BB4B60u, 0xBEBFBC70u,
    0x289B7EC6u, 0xEAA127FAu, 0xD4EF3085u, 0x04881D05u,
    0xD9D4D039u, 0xE6DB99E5u, 0x1FA27CF8u, 0xC4AC5665u,
    0xF4292244u, 0x432AFF97u, 0xAB9423A7u, 0xFC93A039u,
    0x655B59C3u, 0x8F0CCC92u, 0xFFEFF47Du, 0x85845DD1u,
    0x6FA87E4Fu, 0xFE2CE6E0u, 0xA3014314u, 0x4E0811A1u,
    0xF7537E82u, 0xBD3AF235u, 0x2AD7D2BBu, 0xEB86D391u
};

void Md5::block(uint32_t *h, const unsigned char *p)
{
    static const int shifts[4][4] =
    {
        {7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}
    };

    uint32_t x[16];
    for (int i = 0; i < 16; i++, p += 4)
    {
        x[i] = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
               (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    }

    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++)
    {
        uint32_t f;
        int k;
        switch (i >> 4)
        {
            case 0:  f = (b & c) | (~b & d); k = i;                break;
            case 1:  f = (b & d) | (c & ~d); k = (5 * i + 1) & 15; break;
            case 2:  f = b ^ c ^ d;          k = (3 * i + 5) & 15; break;
            default: f = c ^ (b | ~d);       k = (7 * i) & 15;     break;
        }
        uint32_t next = b + rotateLeft(a + f + x[k] + constants[i], shifts[i >> 4][i & 3]);
        a = d;
        d = c;
        c = b;
        b = next;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}


/* SHA-256 (FIPS 180-4): the parts that are not common with MD5 */
struct Sha256
{
    enum { WORDS = 8 };                  // words of the digest
    static const bool BigEndian = true;  // the byte order of its words
    static const uint32_t initial[WORDS];
    static const uint32_t constants[64];
    static void block(uint32_t *h, const unsigned char *p);
};

/* the first 32 bits of the fractional parts of the square roots of the
   first 8 primes */
const uint32_t Sha256::initial[Sha256::WORDS] =
{
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
    0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u
};

/* the first 32 bits of the fractional parts of the cube roots of the first
   64 primes */
const uint32_t Sha256::constants[64] =
{
    0x428A2F98u, 0x71374491u, 0xB5C0FBCFu, 0xE9B5DBA5u,
    0x3956C25Bu, 0x59F111F1u, 0x923F82A4u, 0xAB1C5ED5u,
    0xD807AA98u, 0x12835B01u, 0x243185BEu, 0x550C7DC3u,
    0x72BE5D74u, 0x80DEB1FEu, 0x9BDC06A7u, 0xC19BF174u,
    0xE49B69C1u, 0xEFBE4786u, 0x0FC19DC6u, 0x240CA1CCu,
    0x2DE92C6Fu, 0x4A7484AAu, 0x5CB0A9DCu, 0x76F988DAu,
    0x983E5152u, 0xA831C66Du, 0xB00327C8u, 0xBF597FC7u,
    0xC6E00BF3u, 0xD5A79147u, 0x06CA6351u, 0x14292967u,
    0x27B70A85u, 0x2E1B2138u, 0x4D2C6DFCu, 0x53380D13u,
    0x650A7354u, 0x766A0ABBu, 0x81C2C92Eu, 0x92722C85u,
    0xA2BFE8A1u, 0xA81A664Bu, 0xC24B8B70u, 0xC76C51A3u,
    0xD192E819u, 0xD6990624u, 0xF40E3585u, 0x106AA070u,
    0x19A4C116u, 0x1E376C08u, 0x2748774Cu, 0x34B0BCB5u,
    0x391C0CB3u, 0x4ED8AA4Au, 0x5B9CCA4Fu, 0x682E6FF3u,
    0x748F82EEu, 0x78A5636Fu, 0x84C87814u, 0x8CC70208u,
    0x90BEFFFAu, 0xA4506CEBu, 0xBEF9A3F7u, 0xC67178F2u
};

void Sha256::block(uint32_t *h, const unsigned char *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++, p += 4)
    {
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
               (uint32_t)p[2] << 8 | (uint32_t)p[3];
    }
    for (int i = 16; i < 64; i++)
    {
        uint32_t s0 = rotateRight(w[i - 15], 7) ^ rotateRight(w[i - 15], 18) ^ w[i - 15] >> 3;
        uint32_t s1 = rotateRight(w[i - 2], 17) ^ rotateRight(w[i - 2], 19) ^ w[i - 2] >> 10;
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t v[8];
    memcpy(v, h, sizeof(v));
    for (int i = 0; i < 64; i++)
    {
        uint32_t s1 = rotateRight(v[4], 6) ^ rotateRight(v[4], 11) ^ rotateRight(v[4], 25);
        uint32_t choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t t1 = v[7] + s1 + choice + constants[i] + w[i];
        uint32_t s0 = rotateRight(v[0], 2) ^ rotateRight(v[0], 13) ^ rotateRight(v[0], 22);
        uint32_t majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        v[7] = v[6];
        v[6] = v[5];
        v[5] = v[4];
        v[4] = v[3] + t1;
        v[3] = v[2];
        v[2] = v[1];
        v[1] = v[0];
        v[0] = t1 + s0 + majority;
    }
    for (int i = 0; i < 8; i++)
    {
        h[i] += v[i];
    }
}


/**
 * The state of a digest: what checksum.cls keeps between two updates, as a
 * string with the bytes of this structure (the null string for no data).
 * It is a value: an update returns a new one.
 */
template <class Algorithm> struct Digest
{
    uint64_t length;                     // bytes processed so far
    uint32_t h[Algorithm::WORDS];        // the digest of the whole blocks
    unsigned char pending[64];           // the bytes after them: length % 64

    Digest() : length(0)
    {
        memcpy(h, Algorithm::initial, sizeof(h));
        memset(pending, 0, sizeof(pending));
    }

    /* Set the state from its string.  Returns false if it is not one. */
    bool load(const char *data, size_t len)
    {
        if (len == 0)
        {
            return true;                 // no data: as constructed
        }
        if (len != sizeof(*this))
        {
            return false;
        }
        memcpy((void *)this, data, len);
        return true;
    }

    void update(const unsigned char *p, size_t len)
    {
        size_t used = (size_t)(length % 64);
        length += len;
        if (used > 0)
        {
            size_t n = 64 - used;
            if (len < n)
            {
                n = len;
            }
            memcpy(pending + used, p, n);
            if (used + n < 64)
            {
                return;
            }
            Algorithm::block(h, pending);
            p += n;
            len -= n;
        }
        while (len >= 64)
        {
            Algorithm::block(h, p);
            p += 64;
            len -= 64;
        }
        if (len > 0)
        {
            memcpy(pending, p, len);
        }
    }

    /* The digest, in upper-case hexadecimal (8 digits for each word). */
    void finish(char *hex)
    {
        // a 1 bit, zeros up to 8 bytes before the end of a block, and the
        // length of the data in bits
        static const unsigned char padding[64] = { 0x80 };
        static const char digits[] = "0123456789ABCDEF";

        uint64_t bits = length << 3;
        unsigned char size[8];
        for (int i = 0; i < 8; i++)
        {
            size[i] = (unsigned char)(bits >> 8 * (Algorithm::BigEndian ? 7 - i : i));
        }
        size_t used = (size_t)(length % 64);
        update(padding, used < 56 ? 56 - used : 120 - used);
        update(size, 8);

        for (int i = 0; i < 4 * Algorithm::WORDS; i++)
        {
            int byte = Algorithm::BigEndian ? 3 - i % 4 : i % 4;
            unsigned int c = h[i / 4] >> 8 * byte & 0xFF;
            *hex++ = digits[c >> 4];
            *hex++ = digits[c & 15];
        }
    }
};


/**
 * The characters of the data given to an update: a MutableBuffer, a String
 * or an instance of a subclass of String.  checksum.cls checks the class of
 * the data before calling the routines.
 */
const unsigned char *dataOf(RexxCallContext *context, RexxObjectPtr data, size_t &len)
{
    if (context->IsMutableBuffer(data))
    {
        RexxMutableBufferObject mb = (RexxMutableBufferObject)data;
        len = context->MutableBufferLength(mb);
        return (const unsigned char *)context->MutableBufferData(mb);
    }
    RexxStringObject s = context->ObjectToString(data);
    len = context->StringLength(s);
    return (const unsigned char *)context->StringData(s);
}


/* the state followed by data, as a new state */
template <class Algorithm>
RexxObjectPtr updateDigest(RexxCallContext *context, RexxStringObject state, RexxObjectPtr data)
{
    Digest<Algorithm> digest;
    if (!digest.load(context->StringData(state), context->StringLength(state)))
    {
        context->InvalidRoutine();
        return NULLOBJECT;
    }
    size_t len;
    const unsigned char *p = dataOf(context, data, len);
    digest.update(p, len);
    return context->NewString((const char *)&digest, sizeof(digest));
}


/* the digest of the data of a state, in hexadecimal */
template <class Algorithm>
RexxObjectPtr finishDigest(RexxCallContext *context, RexxStringObject state)
{
    Digest<Algorithm> digest;
    if (!digest.load(context->StringData(state), context->StringLength(state)))
    {
        context->InvalidRoutine();
        return NULLOBJECT;
    }
    char hex[8 * Algorithm::WORDS];
    digest.finish(hex);
    return context->NewString(hex, sizeof(hex));
}

} // namespace


/**
 * crc32Update(crc, data): the CRC-32 of the data so far (crc, a whole number
 * from 0 to 4294967295) followed by data, a String or a MutableBuffer.
 */
RexxRoutine2(uint32_t, crc32Update, uint32_t, crc, RexxObjectPtr, data)
{
    size_t len;
    const unsigned char *p = dataOf(context, data, len);
    return updateCrc(crc, p, len);
}


/**
 * md5Update(state, data), sha256Update(state, data): the state of the data
 * so far (the null string for no data) followed by data, a String or a
 * MutableBuffer.
 * md5Finish(state), sha256Finish(state): the digest, from the state.
 */
RexxRoutine2(RexxObjectPtr, md5Update, RexxStringObject, state, RexxObjectPtr, data)
{
    return updateDigest<Md5>(context, state, data);
}

RexxRoutine1(RexxObjectPtr, md5Finish, RexxStringObject, state)
{
    return finishDigest<Md5>(context, state);
}

RexxRoutine2(RexxObjectPtr, sha256Update, RexxStringObject, state, RexxObjectPtr, data)
{
    return updateDigest<Sha256>(context, state, data);
}

RexxRoutine1(RexxObjectPtr, sha256Finish, RexxStringObject, state)
{
    return finishDigest<Sha256>(context, state);
}


RexxRoutineEntry rxchecksum_functions[] =
{
    REXX_TYPED_ROUTINE(crc32Update,  crc32Update),
    REXX_TYPED_ROUTINE(md5Update,    md5Update),
    REXX_TYPED_ROUTINE(md5Finish,    md5Finish),
    REXX_TYPED_ROUTINE(sha256Update, sha256Update),
    REXX_TYPED_ROUTINE(sha256Finish, sha256Finish),
    REXX_LAST_ROUTINE()
};

RexxPackageEntry rxchecksum_package_entry =
{
    STANDARD_PACKAGE_HEADER
    REXX_INTERPRETER_4_0_0,              // anything after 4.0.0 will work
    "rxchecksum",                        // name of the package
    "1.0",                               // package information
    NULL,                                // no load/unload functions
    NULL,
    rxchecksum_functions,                // the exported functions
    NULL                                 // no methods
};

// package loading stub.
OOREXX_GET_PACKAGE(rxchecksum);
