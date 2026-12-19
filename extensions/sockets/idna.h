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

/*----------------------------------------------------------------------------*/
/* Internationalized host names (Rony's R3): a name with characters that are  */
/* not ASCII ("m<u umlaut>ller.example", in UTF-8) as the DNS, SNI and        */
/* certificates have it ("xn--mller-kva.example"), by UTS #46                 */
/* (non-transitional, as the browsers do), RFC 3492 (Punycode), RFC 5892      */
/* (joiners) and RFC 5893 (bidirectional names). In ooSockets itself, so that */
/* every system gives the same answer: their own functions differ, or are     */
/* missing.                                                                   */
/*                                                                            */
/* Stricter than UTS #46 asks: of the ASCII characters, only letters, digits, */
/* "-" and "_" are taken in a name that is converted, also when mapping makes */
/* them (U+2100 is "a/c"). Not checked, as the browsers do not: a hyphen at   */
/* the ends of a label, or two in its third and fourth place.                 */
/*                                                                            */
/* No ooRexx here: probes/idna compiles it alone and runs Unicode's tests.    */
/*----------------------------------------------------------------------------*/

#ifndef OOSOCKETS_IDNA_H
#define OOSOCKETS_IDNA_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "idna_data.h"

// What can be wrong with a name (a name may have several).
enum IdnaError
{
    IDNA_OK        = 0,
    IDNA_UTF8      = 1,                // not UTF-8
    IDNA_CHARACTER = 2,                // one that no name may have
    IDNA_ASCII     = 4,                // an ASCII one that is no letter, digit, "-" or "_"
    IDNA_PUNYCODE  = 8,                // an "xn--" label that is not one
    IDNA_MARK      = 16,               // a label begins with a combining mark
    IDNA_JOINER    = 32,               // a joiner out of its place
    IDNA_BIDI      = 64,               // right to left and left to right, mixed
    IDNA_EMPTY     = 128,              // an empty label
    IDNA_LENGTH    = 256               // a label or the name too long
};

typedef std::vector<uint32_t> IdnaText;

// What is wrong, in words: the first of the errors.
static const char *idnaErrorText(int errors)
{
    return errors & IDNA_UTF8      ? "it is not in UTF-8"
         : errors & IDNA_CHARACTER ? "it has a character no host name may have"
         : errors & IDNA_ASCII     ? "only letters, digits, \"-\" and \"_\" may be in a label"
         : errors & IDNA_PUNYCODE  ? "a label that begins with \"xn--\" is not valid"
         : errors & IDNA_MARK      ? "a label begins with a combining mark"
         : errors & IDNA_JOINER    ? "a joiner is out of its place"
         : errors & IDNA_BIDI      ? "its right-to-left and left-to-right characters cannot be mixed so"
         : errors & IDNA_EMPTY     ? "it has an empty label"
         : errors & IDNA_LENGTH    ? "it is too long (63 bytes a label, 253 in all, in its ASCII form)"
         :                           "";
}

static bool idnaIsAscii(const std::string &s)
{
    for (char c : s)
    {
        if ((unsigned char)c >= 0x80)
        {
            return false;
        }
    }
    return true;
}

// UTF-8 to characters; false if it is not (overlong forms, surrogates and
// what is above U+10FFFF included).
static bool idnaDecode(const std::string &s, IdnaText &out)
{
    size_t i = 0, n = s.size();
    while (i < n)
    {
        uint32_t c = (unsigned char)s[i++];
        int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0)
        {
            return false;
        }
        static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
        c &= more == 0 ? 0x7F : more == 1 ? 0x1F : more == 2 ? 0x0F : 0x07;
        for (int k = 0; k < more; k++)
        {
            if (i >= n || ((unsigned char)s[i] & 0xC0) != 0x80)
            {
                return false;
            }
            c = (c << 6) | ((unsigned char)s[i++] & 0x3F);
        }
        if (c < least[more] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        {
            return false;
        }
        out.push_back(c);
    }
    return true;
}

static std::string idnaEncode(const IdnaText &t)
{
    std::string s;
    for (uint32_t c : t)
    {
        if (c < 0x80)
        {
            s += (char)c;
        }
        else if (c < 0x800)
        {
            s += (char)(0xC0 | (c >> 6));
            s += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            s += (char)(0xE0 | (c >> 12));
            s += (char)(0x80 | ((c >> 6) & 0x3F));
            s += (char)(0x80 | (c & 0x3F));
        }
        else
        {
            s += (char)(0xF0 | (c >> 18));
            s += (char)(0x80 | ((c >> 12) & 0x3F));
            s += (char)(0x80 | ((c >> 6) & 0x3F));
            s += (char)(0x80 | (c & 0x3F));
        }
    }
    return s;
}

// The value of the range c is in, or 0.
template <size_t N> static int idnaIn(const IdnaRange (&table)[N], uint32_t c)
{
    const IdnaRange *r = std::upper_bound(table, table + N, c,
                                          [](uint32_t x, const IdnaRange &y) { return x < y.first; });
    return r != table && c <= r[-1].last ? r[-1].value : 0;
}

static const IdnaRun &idnaRunOf(uint32_t c)
{
    const IdnaRun *end = idnaRuns + sizeof(idnaRuns) / sizeof(idnaRuns[0]);
    return std::upper_bound(idnaRuns, end, c, [](uint32_t x, const IdnaRun &y) { return x < y.first; })[-1];
}

/*--- Normalization Form C (UAX #15) ---*/

static void idnaDecompose(uint32_t c, IdnaText &out)
{
    if (c >= 0xAC00 && c < 0xAC00 + 11172)             // a Hangul syllable
    {
        uint32_t s = c - 0xAC00;
        out.push_back(0x1100 + s / 588);
        out.push_back(0x1161 + s % 588 / 28);
        if (s % 28 != 0)
        {
            out.push_back(0x11A7 + s % 28);
        }
        return;
    }
    const IdnaPair *end = idnaPairs + sizeof(idnaPairs) / sizeof(idnaPairs[0]);
    const IdnaPair *p = std::lower_bound(idnaPairs, end, c, [](const IdnaPair &x, uint32_t y) { return x.c < y; });
    if (p == end || p->c != c)
    {
        out.push_back(c);
        return;
    }
    idnaDecompose(p->a, out);
    if (p->b != 0)
    {
        idnaDecompose(p->b, out);
    }
}

// The character that a and b make, or 0.
static uint32_t idnaCompose(uint32_t a, uint32_t b)
{
    if (a >= 0x1100 && a < 0x1113 && b >= 0x1161 && b < 0x1176)
    {
        return 0xAC00 + ((a - 0x1100) * 21 + (b - 0x1161)) * 28;
    }
    if (a >= 0xAC00 && a < 0xAC00 + 11172 && (a - 0xAC00) % 28 == 0 && b > 0x11A7 && b < 0x11C3)
    {
        return a + (b - 0x11A7);
    }
    static const std::vector<IdnaPair> made = []
    {
        std::vector<IdnaPair> v;
        for (const IdnaPair &p : idnaPairs)
        {
            if (p.composes)
            {
                v.push_back(p);
            }
        }
        std::sort(v.begin(), v.end(), [](const IdnaPair &x, const IdnaPair &y)
                  { return x.a != y.a ? x.a < y.a : x.b < y.b; });
        return v;
    }();
    auto p = std::lower_bound(made.begin(), made.end(), std::make_pair(a, b),
                              [](const IdnaPair &x, const std::pair<uint32_t, uint32_t> &y)
                              { return x.a != y.first ? x.a < y.first : x.b < y.second; });
    return p != made.end() && p->a == a && p->b == b ? p->c : 0;
}

static IdnaText idnaNFC(const IdnaText &in)
{
    IdnaText t;
    for (uint32_t c : in)
    {
        idnaDecompose(c, t);
    }
    std::vector<int> cc(t.size());
    for (size_t i = 0; i < t.size(); i++)
    {
        cc[i] = idnaIn(idnaCcc, t[i]);
    }
    // The canonical order: each run of marks by its combining classes.
    for (size_t i = 0; i < t.size(); )
    {
        size_t j = i;
        while (j < t.size() && cc[j] != 0)
        {
            j++;
        }
        if (j > i + 1)
        {
            std::vector<std::pair<int, uint32_t> > marks;
            for (size_t k = i; k < j; k++)
            {
                marks.push_back(std::make_pair(cc[k], t[k]));
            }
            std::stable_sort(marks.begin(), marks.end(),
                             [](const std::pair<int, uint32_t> &x, const std::pair<int, uint32_t> &y)
                             { return x.first < y.first; });
            for (size_t k = i; k < j; k++)
            {
                cc[k] = marks[k - i].first;
                t[k] = marks[k - i].second;
            }
        }
        i = j + 1;
    }
    IdnaText out;
    bool hasStarter = false;
    size_t starter = 0;
    int last = 0;                                      // the class of the last one kept after the starter
    for (size_t i = 0; i < t.size(); i++)
    {
        bool next = hasStarter && out.size() == starter + 1;
        if (hasStarter && (next || (last < cc[i] && last != 0)))
        {
            uint32_t c = idnaCompose(out[starter], t[i]);
            if (c != 0)
            {
                out[starter] = c;
                continue;
            }
        }
        if (cc[i] == 0)
        {
            hasStarter = true;
            starter = out.size();
        }
        last = cc[i];
        out.push_back(t[i]);
    }
    return out;
}

/*--- Punycode (RFC 3492) ---*/

static uint32_t idnaAdapt(uint32_t delta, uint32_t points, bool first)
{
    delta = first ? delta / 700 : delta / 2;
    delta += delta / points;
    uint32_t k = 0;
    while (delta > 455)
    {
        delta /= 35;
        k += 36;
    }
    return k + 36 * delta / (delta + 38);
}

static uint32_t idnaThreshold(uint32_t k, uint32_t bias)
{
    return k <= bias ? 1 : k >= bias + 26 ? 26 : k - bias;
}

// A label (of a few thousand characters at most: no overflow).
static std::string idnaToPunycode(const IdnaText &label)
{
    std::string out;
    for (uint32_t c : label)
    {
        if (c < 0x80)
        {
            out += (char)c;
        }
    }
    uint32_t basic = (uint32_t)out.size(), done = basic;
    if (basic > 0)
    {
        out += '-';
    }
    uint32_t n = 0x80, bias = 72;
    uint64_t delta = 0;
    while (done < label.size())
    {
        uint32_t m = 0xFFFFFFFF;
        for (uint32_t c : label)
        {
            if (c >= n && c < m)
            {
                m = c;
            }
        }
        delta += (uint64_t)(m - n) * (done + 1);
        n = m;
        for (uint32_t c : label)
        {
            if (c < n)
            {
                delta++;
            }
            if (c == n)
            {
                uint64_t q = delta;
                for (uint32_t k = 36; ; k += 36)
                {
                    uint32_t t = idnaThreshold(k, bias);
                    if (q < t)
                    {
                        break;
                    }
                    uint32_t d = t + (uint32_t)((q - t) % (36 - t));
                    out += (char)(d < 26 ? 'a' + d : '0' + d - 26);
                    q = (q - t) / (36 - t);
                }
                out += (char)(q < 26 ? 'a' + q : '0' + q - 26);
                bias = idnaAdapt((uint32_t)delta, done + 1, done == basic);
                delta = 0;
                done++;
            }
        }
        delta++;
        n++;
    }
    return out;
}

// What follows "xn--" in a label, ASCII; false if it is not Punycode.
static bool idnaFromPunycode(const IdnaText &in, size_t from, IdnaText &out)
{
    size_t basic = in.size();
    while (basic > from && in[basic - 1] != '-')
    {
        basic--;
    }
    size_t i = from;
    if (basic > from)                                  // the last "-": before it, the ASCII characters
    {
        for (; i < basic - 1; i++)
        {
            out.push_back(in[i]);
        }
        i = basic;
    }
    uint32_t n = 0x80, bias = 72;
    uint64_t at = 0;
    while (i < in.size())
    {
        uint64_t old = at, w = 1;
        for (uint32_t k = 36; ; k += 36)
        {
            if (i >= in.size())
            {
                return false;
            }
            uint32_t c = in[i++];
            uint32_t d = c >= '0' && c <= '9' ? c - '0' + 26 : c >= 'a' && c <= 'z' ? c - 'a'
                       : c >= 'A' && c <= 'Z' ? c - 'A' : 36;
            if (d >= 36)
            {
                return false;
            }
            at += d * w;
            uint32_t t = idnaThreshold(k, bias);
            if (at > 0x7FFFFFFF)
            {
                return false;
            }
            if (d < t)
            {
                break;
            }
            w *= 36 - t;
            if (w > 0x7FFFFFFF)
            {
                return false;
            }
        }
        uint32_t points = (uint32_t)out.size() + 1;
        bias = idnaAdapt((uint32_t)(at - old), points, old == 0);
        if (at / points > 0x10FFFF - n)
        {
            return false;
        }
        n += (uint32_t)(at / points);
        at %= points;
        if (n >= 0xD800 && n <= 0xDFFF)
        {
            return false;
        }
        out.insert(out.begin() + (size_t)at, n);
        at++;
    }
    return true;
}

/*--- UTS #46 ---*/

// RFC 5892, A.1 and A.2: a zero width non-joiner or joiner is good after a
// virama; a non-joiner also between two characters that join.
static bool idnaJoinersGood(const IdnaText &l)
{
    for (size_t i = 0; i < l.size(); i++)
    {
        if (l[i] != 0x200C && l[i] != 0x200D)
        {
            continue;
        }
        if (i > 0 && idnaIn(idnaCcc, l[i - 1]) == 9)
        {
            continue;
        }
        if (l[i] == 0x200D)
        {
            return false;
        }
        size_t b = i, a = i + 1;                       // 1 L, 2 R, 3 D, 4 T
        while (b > 0 && idnaIn(idnaJoining, l[b - 1]) == 4)
        {
            b--;
        }
        while (a < l.size() && idnaIn(idnaJoining, l[a]) == 4)
        {
            a++;
        }
        int before = b > 0 ? idnaIn(idnaJoining, l[b - 1]) : 0;
        int after = a < l.size() ? idnaIn(idnaJoining, l[a]) : 0;
        if ((before != 1 && before != 3) || (after != 2 && after != 3))
        {
            return false;
        }
    }
    return true;
}

// RFC 5893, 2: the six rules of a label of a name that has right-to-left
// characters. 1 L, 2 R, 3 AL, 4 AN, 5 EN, 6 ES, 7 CS, 8 ET, 9 ON, 10 BN, 11 NSM.
static bool idnaBidiGood(const IdnaText &l)
{
    if (l.empty())
    {
        return true;
    }
    int first = idnaIn(idnaBidi, l[0]);
    bool rtl = first == 2 || first == 3;
    if (!rtl && first != 1)
    {
        return false;
    }
    bool en = false, an = false;
    int last = 0;
    for (uint32_t c : l)
    {
        int b = idnaIn(idnaBidi, c);
        en = en || b == 5;
        an = an || b == 4;
        if (rtl ? b < 2 : b < 1 || (b >= 2 && b <= 4))
        {
            return false;
        }
        if (b != 11)
        {
            last = b;
        }
    }
    return rtl ? (last >= 2 && last <= 5 && !(en && an)) : (last == 1 || last == 5);
}

// The labels of a name, mapped, normalized and, the "xn--" ones, decoded;
// what is wrong with them, all of it.
static int idnaProcess(const std::string &name, std::vector<IdnaText> &labels)
{
    IdnaText in, mapped;
    if (name.size() > 4000)                            // (the conversion takes longer than its size)
    {
        return IDNA_LENGTH;
    }
    if (!idnaDecode(name, in))
    {
        return IDNA_UTF8;
    }
    int errors = 0;
    for (uint32_t c : in)
    {
        const IdnaRun &r = idnaRunOf(c);
        switch (r.what)
        {
            case 1: break;
            case 3: mapped.push_back((uint32_t)((int32_t)c + r.a)); break;
            case 4: mapped.insert(mapped.end(), idnaPool + r.a, idnaPool + r.a + r.b); break;
            default: mapped.push_back(c);              // a disallowed one is seen below
        }
    }
    mapped = idnaNFC(mapped);
    labels.assign(1, IdnaText());
    for (uint32_t c : mapped)
    {
        if (c == '.')
        {
            labels.push_back(IdnaText());
        }
        else
        {
            labels.back().push_back(c);
        }
    }
    bool bidi = false;
    for (IdnaText &l : labels)
    {
        if (l.size() >= 4 && l[0] == 'x' && l[1] == 'n' && l[2] == '-' && l[3] == '-')
        {
            IdnaText d;
            bool good = std::all_of(l.begin(), l.end(), [](uint32_t c) { return c < 0x80; }) && idnaFromPunycode(l, 4, d)
                        && !std::all_of(d.begin(), d.end(), [](uint32_t c) { return c < 0x80; }) && idnaNFC(d) == d;
            if (!good)
            {
                errors |= IDNA_PUNYCODE;               // the label stays as it is
                continue;
            }
            l = d;
            if (l.size() >= 4 && l[0] == 'x' && l[1] == 'n' && l[2] == '-' && l[3] == '-')
            {
                errors |= IDNA_PUNYCODE;
            }
        }
        if (!l.empty() && idnaIn(idnaMarks, l[0]))
        {
            errors |= IDNA_MARK;
        }
        for (uint32_t c : l)
        {
            if (c < 0x80)
            {
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
                {
                    errors |= IDNA_ASCII;
                }
            }
            else if (idnaRunOf(c).what != 0)
            {
                errors |= IDNA_CHARACTER;
            }
            int b = idnaIn(idnaBidi, c);
            bidi = bidi || (b >= 2 && b <= 4);
        }
        if (!idnaJoinersGood(l))
        {
            errors |= IDNA_JOINER;
        }
    }
    if (bidi)
    {
        for (const IdnaText &l : labels)
        {
            if (!idnaBidiGood(l))
            {
                errors |= IDNA_BIDI;
            }
        }
    }
    return errors;
}

// The ASCII form of any name, and what is wrong with it. A name may end with
// the root's dot.
static int idnaConvert(const std::string &name, std::string &out)
{
    std::vector<IdnaText> labels;
    int errors = idnaProcess(name, labels);
    out.clear();
    for (size_t i = 0; i < labels.size(); i++)
    {
        const IdnaText &l = labels[i];
        std::string a = std::all_of(l.begin(), l.end(), [](uint32_t c) { return c < 0x80; }) ? idnaEncode(l)
                                                                                            : "xn--" + idnaToPunycode(l);
        if (a.size() > 63)
        {
            errors |= IDNA_LENGTH;
        }
        if (a.empty() && (i + 1 < labels.size() || i == 0))
        {
            errors |= IDNA_EMPTY;
        }
        out += (i > 0 ? "." : "") + a;
    }
    if (out.size() > (!out.empty() && out.back() == '.' ? 254u : 253u))
    {
        errors |= IDNA_LENGTH;
    }
    return errors;
}

// The name as the DNS has it. One that is ASCII already is not touched, nor
// checked: an address, "localhost", "_sip._tcp.example.org", "xn--...".
static int idnaToAscii(const std::string &name, std::string &out)
{
    if (idnaIsAscii(name))
    {
        out = name;
        return IDNA_OK;
    }
    return idnaConvert(name, out);
}

// The name to show: its "xn--" labels as the characters they stand for; as
// it was if it has none, or if anything is wrong with it.
static std::string idnaToUnicode(const std::string &name)
{
    std::string low;
    for (char c : name)
    {
        low += (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    if (idnaIsAscii(name) && low.compare(0, 4, "xn--") != 0 && low.find(".xn--") == std::string::npos)
    {
        return name;
    }
    std::vector<IdnaText> labels;
    if (idnaProcess(name, labels) != IDNA_OK)
    {
        return name;
    }
    std::string out;
    for (size_t i = 0; i < labels.size(); i++)
    {
        out += (i > 0 ? "." : "") + idnaEncode(labels[i]);
    }
    return out;
}

#endif
