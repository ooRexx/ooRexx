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
/******************************************************************************/

#include "oorexxapi.h"
#include <stdint.h>
#include <stddef.h>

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

} // namespace


/**
 * crc32Update(crc, data): the CRC-32 of the data so far (crc, a whole number
 * from 0 to 4294967295) followed by data, a String or a MutableBuffer.
 * checksum.cls checks the class of data before calling this.
 */
RexxRoutine2(uint32_t, crc32Update, uint32_t, crc, RexxObjectPtr, data)
{
    if (context->IsMutableBuffer(data))
    {
        RexxMutableBufferObject mb = (RexxMutableBufferObject)data;
        return updateCrc(crc, (const unsigned char *)context->MutableBufferData(mb),
                           context->MutableBufferLength(mb));
    }
    // a String, or an instance of a subclass of String
    RexxStringObject s = context->ObjectToString(data);
    return updateCrc(crc, (const unsigned char *)context->StringData(s),
                       context->StringLength(s));
}


RexxRoutineEntry rxchecksum_functions[] =
{
    REXX_TYPED_ROUTINE(crc32Update, crc32Update),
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
