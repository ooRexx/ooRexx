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

/* proxyauth.h: Negotiate (Kerberos) and NTLM for an HTTP proxy (v90), and
   Kerberos for a SOCKS5 one (RFC 1961, v96), whose messages it also signs or
   enciphers: the tokens, without HTTP or SOCKS around them and in no thread
   of their own. No ooRexx in it. After digest.h, and on Windows after
   security.h (secur32).

   Windows: SSPI for both. Elsewhere, Kerberos is the system's GSS-API
   library, loaded when first needed, with declarations of our own, and NTLM
   is ours: NTLMv2 (MS-NLMP) and nothing older.

   Kerberos never turns into NTLM here, on any system; a caller that wants
   NTLM asks for it.                                                          */

#ifndef OOSOCKETS_PROXYAUTH_H
#define OOSOCKETS_PROXYAUTH_H

#include <stdint.h>
#include <string.h>
#include <time.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#ifndef _WIN32
  #include <dlfcn.h>
#endif

namespace proxyauth
{

struct Settings
{
    bool ntlm = false;                 // else Kerberos
    bool loggedOn = false;             // the user who is logged on: no user and password
    std::string service = "HTTP";      // the proxy's, as Kerberos knows it: "HTTP", "rcmd"...
    bool messages = false;             // SOCKS5: Kerberos' own token, without SPNEGO, and wrap and unwrap after it
    bool datagrams = false;            // ... and the messages may be datagrams, which get lost and overtake each other
    std::string host;                  // the proxy's name, in ASCII
    std::string user, domain, password;   // UTF-8; domain may be empty
    std::string binding;               // RFC 5929's application data, or empty
    std::string random;                // 8 bytes, for NTLM
};

// Which of the proxy's messages have come, when they may be datagrams: each is
// taken once, in any order, and none older than the last 1024. Ours, since the
// libraries do not agree: Windows' takes none after one that is missing, and
// Heimdal's counts one that was forged as if it had come (measured, 26/12/2026).
// The number is in clear in RFC 4121's messages (AES), which the library has
// checked. The older ones (RC4, RFC 1964) hide it: those are taken as they come,
// as datagrams may come twice anyway.
class Seen
{
public:
    // message: as it came, or its first 16 bytes
    bool isNew(const std::string &message)
    {
        if (message.size() < 16 || message[0] != 5 || message[1] != 4)
        {
            return true;
        }
        uint64_t n = 0;
        for (int i = 8; i < 16; i++)
        {
            n = n << 8 | (unsigned char)message[i];
        }
        if (!any)
        {
            any = true;
            last = n;
        }
        else if ((int64_t)(n - last) > 0)
        {
            for (uint64_t k = last + 1; k != n && k - last <= SIZE; k++)
            {
                come[k % SIZE] = false;
            }
            last = n;
        }
        else if (last - n >= SIZE || come[n % SIZE])
        {
            return false;
        }
        come[n % SIZE] = true;
        return true;
    }

private:
    static const uint64_t SIZE = 1024;
    bool come[1024] = {};
    bool any = false;
    uint64_t last = 0;
};

// A message of Kerberos' (RFC 4121, a Wrap token of the acceptor's) opened by
// hand, with the context's key: AES with SHA-1 (RFC 3962), 128 or 256 bits. For
// Windows, whose own function takes no message after one that is missing, and
// has no way not to look (measured, 26/12/2026). Cipher has the system's
//   void aes(const std::string &key, bool decipher, unsigned char *block)
//   std::string hmac(const std::string &key, const std::string &data)
// False: it is none, or not one that the proxy made.
template <class Cipher> class MessageOpener
{
public:
    MessageOpener(Cipher &system, const std::string &contextKey) : with(system)
    {
        kc = derive(contextKey, 0x99);
        ke = derive(contextKey, 0xaa);
        ki = derive(contextKey, 0x55);
    }

    bool open(const std::string &t, std::string &out, bool &enciphered)
    {
        const size_t MAC = 12;
        if (t.size() < 16 + MAC || t[0] != 5 || t[1] != 4 || (t[2] & 1) == 0 || (unsigned char)t[3] != 0xff)
        {
            return false;
        }
        enciphered = (t[2] & 2) != 0;
        size_t extra = (size_t)(unsigned char)t[4] << 8 | (unsigned char)t[5];
        size_t turn = (size_t)(unsigned char)t[6] << 8 | (unsigned char)t[7];
        std::string head = t.substr(0, 16), body = t.substr(16);
        turn %= body.size();
        body = body.substr(turn) + body.substr(0, turn);
        std::string mac = body.substr(body.size() - MAC);
        body.resize(body.size() - MAC);
        head[6] = head[7] = 0;                       // as it was when it was signed
        if (!enciphered)
        {
            head[4] = head[5] = 0;
            if (extra != MAC || !same(with.hmac(kc, body + head), mac))
            {
                return false;
            }
            out = body;
            return true;
        }
        // what was enciphered: 16 random bytes, the data, extra bytes, the header
        if (body.size() < 32 + extra)
        {
            return false;
        }
        decipher(body);
        if (!same(with.hmac(ki, body), mac) || body.compare(body.size() - 16, 16, head) != 0)
        {
            return false;
        }
        out = body.substr(16, body.size() - 32 - extra);
        return true;
    }

private:
    Cipher &with;
    std::string kc, ke, ki;

    static bool same(const std::string &whole, const std::string &mac)
    {
        unsigned char differs = whole.size() < mac.size();
        for (size_t i = 0; i < mac.size() && i < whole.size(); i++)
        {
            differs |= (unsigned char)(whole[i] ^ mac[i]);
        }
        return differs == 0;
    }

    // RFC 3961's DK, for the usage 22 (the acceptor's messages)
    std::string derive(const std::string &key, unsigned char kind)
    {
        const unsigned char usage[5] = {0, 0, 0, 22, kind};
        // its n-fold to 16 bytes: 16 copies, each turned 13 bits more, added in
        // 16 bytes with the carry brought round
        unsigned char all[80], block[16];
        for (int bit = 0; bit < 640; bit++)
        {
            int copy = bit / 40, from = ((bit % 40 - 13 * copy) % 40 + 40) % 40;
            int on = usage[from / 8] >> (7 - from % 8) & 1;
            all[bit / 8] = (unsigned char)((bit % 8 == 0 ? 0 : all[bit / 8]) | on << (7 - bit % 8));
        }
        unsigned sum[16] = {};
        for (int i = 0; i < 80; i++)
        {
            sum[i % 16] += all[i];
        }
        for (int pass = 0; pass < 3; pass++)
        {
            unsigned carry = 0;
            for (int i = 15; i >= 0; i--)
            {
                sum[i] += carry;
                carry = sum[i] >> 8;
                sum[i] &= 255;
            }
            sum[15] += carry;
        }
        for (int i = 0; i < 16; i++)
        {
            block[i] = (unsigned char)sum[i];
        }
        std::string made;
        while (made.size() < key.size())
        {
            with.aes(key, false, block);
            made.append((const char *)block, 16);
        }
        made.resize(key.size());
        return made;
    }

    // CBC with ciphertext stealing (RFC 3962), from zeros; 32 bytes or more
    void decipher(std::string &c)
    {
        size_t n = c.size(), rest = n % 16 == 0 ? 16 : n % 16, whole = n - rest - 16;
        std::string before(16, '\0');
        unsigned char b[16];
        auto one = [&](size_t at)
        {
            std::string now = c.substr(at, 16);
            memcpy(b, now.data(), 16);
            with.aes(ke, true, b);
            for (int i = 0; i < 16; i++)
            {
                c[at + i] = (char)(b[i] ^ (unsigned char)before[i]);
            }
            before = now;
        };
        for (size_t at = 0; at < whole; at += 16)
        {
            one(at);
        }
        // the last two, exchanged, and the last one cut
        memcpy(b, c.data() + whole, 16);
        with.aes(ke, true, b);
        std::string last(c, whole + 16, rest), end(rest, '\0');
        for (size_t i = 0; i < rest; i++)
        {
            end[i] = (char)(b[i] ^ (unsigned char)last[i]);
        }
        last.append((const char *)b + rest, 16 - rest);
        c.replace(whole, 16, last);
        one(whole);
        c.replace(whole + 16, rest, end);
    }
};

struct Answer
{
    enum Status { DONE, MORE, NO };
    Status status = NO;                // MORE: an answer of the proxy's is expected
    std::string token;                 // to send, if not empty
    std::string text;                  // NO: why
    bool denied = false;               // NO: the user or the password was refused (Kerberos' server)
    bool unknown = false;              // NO: Kerberos' server knows no such service
};

inline Answer no(const std::string &text, bool denied = false)
{
    Answer a;
    a.text = text;
    a.denied = denied;
    return a;
}

static const char *const UNPROTECTED = "Kerberos gives this connection no protection";

/* ---- SPNEGO's framing (RFC 4178), as RFC 4559 wants it --------------------- */

inline std::string der(unsigned char tag, const std::string &v)
{
    std::string out(1, (char)tag);
    size_t n = v.size();
    if (n < 128)
    {
        out.push_back((char)n);
    }
    else if (n < 256)
    {
        out.push_back((char)0x81);
        out.push_back((char)n);
    }
    else
    {
        out.push_back((char)0x82);     // a token has at most 65,535 bytes here
        out.push_back((char)(n >> 8));
        out.push_back((char)(n & 255));
    }
    return out + v;
}

// Kerberos' first token inside a NegTokenInit that offers Kerberos alone (so
// no mechListMIC is needed). The libraries' own SPNEGO is not used: they differ
// (measured 23/12/2026: Heimdal refuses a password's credential, and macOS
// makes a token without Kerberos where there is no ticket).
inline std::string spnegoInit(const std::string &krb5)
{
    const std::string mech("\x06\x09\x2a\x86\x48\x86\xf7\x12\x01\x02\x02", 11);
    const std::string spnego("\x06\x06\x2b\x06\x01\x05\x05\x02", 8);
    return der(0x60, spnego + der(0xA0, der(0x30, der(0xA0, der(0x30, mech)) + der(0xA2, der(0x04, krb5)))));
}

inline bool tlv(const std::string &s, size_t &at, unsigned char &tag, std::string &v)
{
    if (at + 2 > s.size())
    {
        return false;
    }
    tag = (unsigned char)s[at];
    size_t n = (unsigned char)s[at + 1];
    at += 2;
    if (n >= 128)
    {
        size_t k = n & 127;
        if (k == 0 || k > 3 || at + k > s.size())
        {
            return false;
        }
        n = 0;
        while (k-- > 0)
        {
            n = (n << 8) | (unsigned char)s[at++];
        }
    }
    if (n > s.size() - at)
    {
        return false;
    }
    v = s.substr(at, n);
    at += n;
    return true;
}

// The mechanism's token inside a NegTokenResp ("" if it has none); what is no
// NegTokenResp is the token itself.  False: malformed.
inline bool spnegoAnswer(const std::string &in, std::string &out)
{
    if (in.empty() || (unsigned char)in[0] != 0xA1)
    {
        out = in;
        return true;
    }
    size_t at = 0;
    unsigned char tag;
    std::string body, seq, part, inner;
    out.clear();
    if (!tlv(in, at, tag, body) || at != in.size() || (at = 0, !tlv(body, at, tag, seq)) || tag != 0x30)
    {
        return false;
    }
    for (at = 0; at < seq.size(); )
    {
        if (!tlv(seq, at, tag, part))
        {
            return false;
        }
        if (tag == 0xA2)
        {
            size_t p = 0;
            if (!tlv(part, p, tag, inner) || tag != 0x04)
            {
                return false;
            }
            out = inner;
        }
    }
    return true;
}

#ifdef _WIN32

/* ---- Windows: SSPI ---------------------------------------------------------- */

inline std::wstring utf16(const std::string &s)
{
    std::wstring w(s.size() + 1, L'\0');
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
    w.resize(n > 0 ? (size_t)n : 0);
    return w;
}

inline std::string sspiText(SECURITY_STATUS s)
{
    char buf[512] = "", number[16];
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, (DWORD)s, 0, buf, sizeof(buf), nullptr);
    std::string t = buf;
    while (!t.empty() && strchr("\r\n .", t.back()) != nullptr)
    {
        t.pop_back();
    }
    snprintf(number, sizeof(number), "0x%08lx", (unsigned long)s);
    return (t.empty() ? "error" : t) + " (" + number + ")";
}

// What MessageOpener needs of the system.
class WindowsCipher
{
public:
    WindowsCipher()
    {
        BCryptOpenAlgorithmProvider(&aesAlgorithm, BCRYPT_AES_ALGORITHM, nullptr, 0);
        BCryptSetProperty(aesAlgorithm, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
        BCryptOpenAlgorithmProvider(&shaAlgorithm, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    }
    ~WindowsCipher()
    {
        dropKey();
        if (aesAlgorithm != nullptr)
        {
            BCryptCloseAlgorithmProvider(aesAlgorithm, 0);
        }
        if (shaAlgorithm != nullptr)
        {
            BCryptCloseAlgorithmProvider(shaAlgorithm, 0);
        }
    }
    WindowsCipher(const WindowsCipher &) = delete;
    WindowsCipher &operator=(const WindowsCipher &) = delete;

    // One block of 16 bytes. What fails here, the signature says.
    void aes(const std::string &k, bool decipher, unsigned char *block)
    {
        if (key == nullptr || k != keyBytes)         // the same for a whole message
        {
            dropKey();
            keyBytes = k;
            BCryptGenerateSymmetricKey(aesAlgorithm, &key, nullptr, 0, (PUCHAR)k.data(), (ULONG)k.size(), 0);
        }
        ULONG n = 0;
        if (decipher)
        {
            BCryptDecrypt(key, block, 16, nullptr, nullptr, 0, block, 16, &n, 0);
        }
        else
        {
            BCryptEncrypt(key, block, 16, nullptr, nullptr, 0, block, 16, &n, 0);
        }
    }

    // HMAC with SHA-1; empty if it cannot be made, which is no signature.
    std::string hmac(const std::string &k, const std::string &data)
    {
        BCRYPT_HASH_HANDLE h = nullptr;
        std::string out(20, '\0');
        bool good = BCryptCreateHash(shaAlgorithm, &h, nullptr, 0, (PUCHAR)k.data(), (ULONG)k.size(), 0) == 0
            && BCryptHashData(h, (PUCHAR)data.data(), (ULONG)data.size(), 0) == 0 && BCryptFinishHash(h, (PUCHAR)&out[0], 20, 0) == 0;
        if (h != nullptr)
        {
            BCryptDestroyHash(h);
        }
        return good ? out : "";
    }

private:
    BCRYPT_ALG_HANDLE aesAlgorithm = nullptr, shaAlgorithm = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    std::string keyBytes;

    void dropKey()
    {
        if (key != nullptr)
        {
            BCryptDestroyKey(key);
        }
        key = nullptr;
    }
};

class Logon
{
public:
    explicit Logon(const Settings &settings) : set(settings) { }
    ~Logon()
    {
        if (haveCtx)
        {
            DeleteSecurityContext(&ctx);
        }
        if (haveCred)
        {
            FreeCredentialsHandle(&cred);
        }
    }
    Logon(const Logon &) = delete;
    Logon &operator=(const Logon &) = delete;

    Answer step(const std::string &in)
    {
        TimeStamp ts;
        SECURITY_STATUS s;
        if (!haveCred)
        {
            std::wstring user = utf16(set.user), domain = utf16(set.domain), password = utf16(set.password);
            std::wstring list = L"!ntlm";            // Negotiate, but never NTLM inside it
            SEC_WINNT_AUTH_IDENTITY_EXW id;
            memset(&id, 0, sizeof(id));
            id.Version = SEC_WINNT_AUTH_IDENTITY_VERSION;
            id.Length = sizeof(id);
            id.Flags = SEC_WINNT_AUTH_IDENTITY_UNICODE;
            if (!set.loggedOn)
            {
                id.User = (unsigned short *)&user[0];
                id.UserLength = (unsigned long)user.size();
                if (!domain.empty())
                {
                    id.Domain = (unsigned short *)&domain[0];
                    id.DomainLength = (unsigned long)domain.size();
                }
                id.Password = (unsigned short *)&password[0];
                id.PasswordLength = (unsigned long)password.size();
            }
            if (!set.ntlm && !set.messages)
            {
                id.PackageList = (unsigned short *)&list[0];
                id.PackageListLength = (unsigned long)list.size();
            }
            wchar_t package[16];
            wcscpy(package, set.ntlm ? L"NTLM" : set.messages ? L"Kerberos" : L"Negotiate");
            s = AcquireCredentialsHandleW(nullptr, package, SECPKG_CRED_OUTBOUND, nullptr,
                                          set.loggedOn && (set.ntlm || set.messages) ? nullptr : &id, nullptr, nullptr, &cred, &ts);
            SecureZeroMemory(&password[0], password.size() * sizeof(wchar_t));
            if (s != SEC_E_OK)
            {
                return no(sspiText(s));
            }
            haveCred = true;
        }
        std::string bound;
        if (!set.binding.empty())
        {
            SEC_CHANNEL_BINDINGS b;
            memset(&b, 0, sizeof(b));
            b.cbApplicationDataLength = (unsigned long)set.binding.size();
            b.dwApplicationDataOffset = sizeof(b);
            bound.assign((const char *)&b, sizeof(b));
            bound += set.binding;
        }
        SecBuffer ib[2];
        SecBufferDesc id = {SECBUFFER_VERSION, 0, ib};
        if (haveCtx)
        {
            ib[id.cBuffers++] = {(unsigned long)in.size(), SECBUFFER_TOKEN, (void *)in.data()};
        }
        if (!bound.empty())
        {
            ib[id.cBuffers++] = {(unsigned long)bound.size(), SECBUFFER_CHANNEL_BINDINGS, (void *)bound.data()};
        }
        SecBuffer ob = {0, SECBUFFER_TOKEN, nullptr};
        SecBufferDesc od = {SECBUFFER_VERSION, 1, &ob};
        unsigned long got = 0;
        std::wstring target = utf16(set.service + "/" + set.host);
        const unsigned long protect = (set.datagrams ? 0 : ISC_REQ_REPLAY_DETECT | ISC_REQ_SEQUENCE_DETECT) | ISC_REQ_CONFIDENTIALITY | ISC_REQ_INTEGRITY;
        s = InitializeSecurityContextW(&cred, haveCtx ? &ctx : nullptr, (SEC_WCHAR *)target.c_str(),
                                       ISC_REQ_ALLOCATE_MEMORY | (set.messages ? protect : ISC_REQ_CONNECTION) | (set.ntlm ? 0 : ISC_REQ_MUTUAL_AUTH),
                                       0, SECURITY_NATIVE_DREP, id.cBuffers > 0 ? &id : nullptr, 0, &ctx, &od, &got, &ts);
        Answer a;
        if (ob.pvBuffer != nullptr)
        {
            a.token.assign((const char *)ob.pvBuffer, ob.cbBuffer);
            FreeContextBuffer(ob.pvBuffer);
        }
        if (s < 0)
        {
            // refused by Kerberos' server: nothing has been sent to the proxy
            a = no(sspiText(s), !set.loggedOn && !haveCtx && s == SEC_E_LOGON_DENIED);
            a.unknown = !haveCtx && s == SEC_E_TARGET_UNKNOWN;
            return a;
        }
        haveCtx = true;
        if (s == SEC_I_COMPLETE_NEEDED || s == SEC_I_COMPLETE_AND_CONTINUE)
        {
            CompleteAuthToken(&ctx, &od);
        }
        a.status = s == SEC_I_CONTINUE_NEEDED || s == SEC_I_COMPLETE_AND_CONTINUE ? Answer::MORE : Answer::DONE;
        if (set.messages && a.status == Answer::DONE)
        {
            const unsigned long all = ISC_RET_MUTUAL_AUTH | ISC_RET_CONFIDENTIALITY | ISC_RET_INTEGRITY;
            if ((got & all) != all || QueryContextAttributesW(&ctx, SECPKG_ATTR_SIZES, &sizes) != SEC_E_OK)
            {
                return no(UNPROTECTED);
            }
            if (set.datagrams && !openByHand())
            {
                return no("Windows' Kerberos cannot protect datagrams without AES (SHA-1)");
            }
            ready = true;
        }
        return a;
    }

    // The longest message that wrap makes into at most 65,535 bytes.
    size_t longest(bool)
    {
        size_t more = ready ? (size_t)sizes.cbSecurityTrailer + sizes.cbBlockSize : 65535;
        return more < 65535 ? 65535 - more : 0;
    }

    // A message (never an empty one: SSPI enciphers those as Heimdal does not
    // read them) signed, or enciphered too.
    bool wrap(const char *data, size_t n, bool encipher, std::string &out)
    {
        if (!ready || n == 0)
        {
            return false;
        }
        size_t head = sizes.cbSecurityTrailer;
        std::string all(head + n + sizes.cbBlockSize, '\0');
        memcpy(&all[head], data, n);
        SecBuffer b[3] = {{sizes.cbSecurityTrailer, SECBUFFER_TOKEN, &all[0]}, {(unsigned long)n, SECBUFFER_DATA, &all[head]},
                          {sizes.cbBlockSize, SECBUFFER_PADDING, &all[0] + head + n}};
        SecBufferDesc d = {SECBUFFER_VERSION, 3, b};
        if (EncryptMessage(&ctx, encipher ? 0 : SECQOP_WRAP_NO_ENCRYPT, &d, 0) != SEC_E_OK)
        {
            return false;
        }
        out.clear();
        for (const SecBuffer &x : b)
        {
            out.append((const char *)x.pvBuffer, x.cbBuffer);
        }
        return true;
    }

    // A message of the proxy's. False: not one that it made now, for us (also
    // one that comes twice, or after a gap).
    bool unwrap(std::string in, std::string &out, bool &enciphered)
    {
        if (!ready || in.empty())
        {
            return false;
        }
        if (opener)
        {
            return opener->open(in, out, enciphered) && seen.isNew(in);
        }
        SecBuffer b[2] = {{(unsigned long)in.size(), SECBUFFER_STREAM, &in[0]}, {0, SECBUFFER_DATA, nullptr}};
        SecBufferDesc d = {SECBUFFER_VERSION, 2, b};
        unsigned long quality = 0;
        if (DecryptMessage(&ctx, &d, 0, &quality) != SEC_E_OK)
        {
            return false;
        }
        out.assign(b[1].pvBuffer == nullptr ? "" : (const char *)b[1].pvBuffer, b[1].cbBuffer);
        enciphered = quality != SECQOP_WRAP_NO_ENCRYPT;
        return true;
    }

private:
    Settings set;
    CredHandle cred;
    CtxtHandle ctx;
    SecPkgContext_Sizes sizes;
    bool haveCred = false, haveCtx = false, ready = false;
    Seen seen;
    std::unique_ptr<WindowsCipher> cipher;                  // for datagrams, both
    std::unique_ptr<MessageOpener<WindowsCipher>> opener;

    bool openByHand()
    {
        SecPkgContext_SessionKey k = {0, nullptr};
        SecPkgContext_KeyInfoW info;
        memset(&info, 0, sizeof(info));
        bool good = QueryContextAttributesW(&ctx, SECPKG_ATTR_KEY_INFO, &info) == SEC_E_OK
            && (info.EncryptAlgorithm == 17 || info.EncryptAlgorithm == 18)
            && QueryContextAttributesW(&ctx, SECPKG_ATTR_SESSION_KEY, &k) == SEC_E_OK && k.SessionKeyLength == (info.EncryptAlgorithm == 17 ? 16u : 32u);
        if (good)
        {
            cipher.reset(new WindowsCipher);
            opener.reset(new MessageOpener<WindowsCipher>(*cipher, std::string((const char *)k.SessionKey, k.SessionKeyLength)));
        }
        for (void *p : {(void *)k.SessionKey, (void *)info.sSignatureAlgorithmName, (void *)info.sEncryptAlgorithmName})
        {
            if (p != nullptr)
            {
                FreeContextBuffer(p);
            }
        }
        return good;
    }
};

#else

/* ---- elsewhere, NTLM: our own NTLMv2 (MS-NLMP) ------------------------------- */

inline std::string le16(unsigned v)
{
    std::string s;
    s.push_back((char)(v & 255));
    s.push_back((char)((v >> 8) & 255));
    return s;
}

inline std::string le32(uint32_t v)
{
    return le16(v & 0xffff) + le16(v >> 16);
}

inline uint32_t get(const std::string &s, size_t at, int n)
{
    uint32_t v = 0;
    while (n-- > 0)
    {
        v = (v << 8) | (unsigned char)s[at + n];
    }
    return v;
}

inline std::string hmacMd5(std::string key, const std::string &data)
{
    if (key.size() > 64)
    {
        key = httpdigest::md5(key);
    }
    key.resize(64, '\0');
    std::string in = key, out = key;
    for (int i = 0; i < 64; i++)
    {
        in[i] = (char)(in[i] ^ 0x36);
        out[i] = (char)(out[i] ^ 0x5c);
    }
    return httpdigest::md5(out + httpdigest::md5(in + data));
}

// A letter's capital, in the alphabets of Europe: what Windows does with a
// user's name before it is hashed.
inline uint32_t capital(uint32_t c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3CB && c != 0x3C2)
        || (c >= 0x430 && c <= 0x44F))
    {
        return c - 32;
    }
    if (c >= 0x450 && c <= 0x45F)
    {
        return c - 80;
    }
    if (c >= 0x561 && c <= 0x586)
    {
        return c - 48;
    }
    if (((c >= 0x100 && c <= 0x130) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177) || (c >= 0x460 && c <= 0x481)
         || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0 && c <= 0x52F)) && (c & 1) != 0)
    {
        return c - 1;
    }
    if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && (c & 1) == 0)
    {
        return c - 1;
    }
    switch (c)
    {
        case 0xFF:  return 0x178;
        case 0x3AC: return 0x386;
        case 0x3AD: case 0x3AE: case 0x3AF: return c - 37;
        case 0x3C2: return 0x3A3;
        case 0x3CC: return 0x38C;
        case 0x3CD: case 0x3CE: return c - 63;
        default:    return c;
    }
}

// UTF-8 as UTF-16LE; what is not UTF-8 is read as Latin-1.
inline std::string utf16le(const std::string &s, bool capitals = false)
{
    std::vector<uint32_t> cs;
    bool good = true;
    for (size_t i = 0; good && i < s.size(); )
    {
        unsigned char b = (unsigned char)s[i++];
        int more = b < 0x80 ? 0 : b >= 0xC2 && b < 0xE0 ? 1 : b >= 0xE0 && b < 0xF0 ? 2 : b >= 0xF0 && b < 0xF5 ? 3 : -1;
        uint32_t c = more <= 0 ? b : b & (0x3F >> more);
        good = more >= 0;
        for (int k = 0; good && k < more; k++)
        {
            good = i < s.size() && ((unsigned char)s[i] & 0xC0) == 0x80;
            if (good)
            {
                c = (c << 6) | ((unsigned char)s[i++] & 0x3F);
            }
        }
        good = good && c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF) && !(more == 2 && c < 0x800) && !(more == 3 && c < 0x10000);
        cs.push_back(c);
    }
    if (!good)
    {
        cs.clear();
        for (unsigned char b : s)
        {
            cs.push_back(b);
        }
    }
    std::string out;
    for (uint32_t c : cs)
    {
        if (capitals)
        {
            c = capital(c);
        }
        if (c >= 0x10000)
        {
            c -= 0x10000;
            out += le16(0xD800 + (c >> 10)) + le16(0xDC00 + (c & 0x3FF));
        }
        else
        {
            out += le16(c);
        }
    }
    return out;
}

const uint32_t NTLM_FLAGS = 0x00000001     // Unicode
                          | 0x00000004     // the target's name
                          | 0x00000200     // NTLM
                          | 0x00008000     // always sign (said by every client; nothing is signed)
                          | 0x00080000     // extended session security
                          | 0x20000000 | 0x80000000;   // 128 and 56 bits

inline std::string ntlmFirst()
{
    return std::string("NTLMSSP\0", 8) + le32(1) + le32(NTLM_FLAGS) + std::string(16, '\0');
}

// The third message for the proxy's second.
inline Answer ntlmThird(const Settings &set, const std::string &second)
{
    const char *bad = "the proxy's NTLM message is malformed";
    if (second.size() < 32 || second.compare(0, 8, std::string("NTLMSSP\0", 8)) != 0 || get(second, 8, 4) != 2)
    {
        return no(bad);
    }
    uint32_t flags = get(second, 20, 4);
    if ((flags & 1) == 0)
    {
        return no("the proxy's NTLM knows no Unicode");
    }
    std::string challenge = second.substr(24, 8), info, stamp;
    if ((flags & 0x00800000) != 0 && second.size() >= 48)
    {
        size_t n = get(second, 40, 2), at = get(second, 44, 4);
        if (at > second.size() || n > second.size() - at)
        {
            return no(bad);
        }
        std::string given = second.substr(at, n);
        for (size_t p = 0; p < given.size(); )
        {
            if (given.size() - p < 4)
            {
                return no(bad);
            }
            unsigned id = get(given, p, 2);
            size_t len = get(given, p + 2, 2);
            if (id == 0)
            {
                break;
            }
            if (given.size() - p - 4 < len)
            {
                return no(bad);
            }
            if (id == 7 && len == 8)
            {
                stamp = given.substr(p + 4, 8);
            }
            if (id != 6 && id != 9 && id != 10)      // ours, below
            {
                info += given.substr(p, 4 + len);
            }
            p += 4 + len;
        }
    }
    bool mic = !stamp.empty();
    if (mic)
    {
        info += le16(6) + le16(4) + le32(2);         // there is a MIC
    }
    else
    {
        uint64_t t = ((uint64_t)time(nullptr) + 11644473600ULL) * 10000000ULL;
        stamp = le32((uint32_t)t) + le32((uint32_t)(t >> 32));
    }
    // the channel (RFC 5929), as the MD5 of a gss_channel_bindings_struct; zeros: none
    std::string bound(16, '\0');
    if (!set.binding.empty())
    {
        bound = httpdigest::md5(std::string(16, '\0') + le32((uint32_t)set.binding.size()) + set.binding);
    }
    std::string target = utf16le("HTTP/" + set.host);
    info += le16(10) + le16(16) + bound + le16(9) + le16((unsigned)target.size()) + target + le32(0);

    std::string user = utf16le(set.user), domain = utf16le(set.domain);
    std::string key = hmacMd5(httpdigest::md4(utf16le(set.password)), utf16le(set.user, true) + domain);
    std::string blob = std::string("\1\1\0\0\0\0\0\0", 8) + stamp + set.random + le32(0) + info + le32(0);
    std::string proof = hmacMd5(key, challenge + blob);
    std::string lm(24, '\0');
    if (!mic)
    {
        lm = hmacMd5(key, challenge + set.random) + set.random;   // LMv2
    }
    const std::string parts[6] = {lm, proof + blob, domain, user, "", ""};
    std::string head = std::string("NTLMSSP\0", 8) + le32(3), body;
    for (const std::string &p : parts)
    {
        if (p.size() > 65535)
        {
            return no("the user, the password or the proxy's message is too long for NTLM");
        }
        head += le16((unsigned)p.size()) + le16((unsigned)p.size()) + le32((uint32_t)(88 + body.size()));
        body += p;
    }
    head += le32(flags & NTLM_FLAGS) + std::string("\x0a\0\0\0\0\0\0\x0f", 8);
    Answer a;
    a.token = head + std::string(16, '\0') + body;
    if (mic)
    {
        a.token = head + hmacMd5(hmacMd5(key, proof), ntlmFirst() + second + a.token) + body;
    }
    a.status = Answer::DONE;
    return a;
}

/* ---- elsewhere, Kerberos: the system's GSS-API library (RFC 2744) ------------ */

typedef uint32_t OM;
#if defined(__APPLE__) && (defined(__i386__) || defined(__x86_64__))
#pragma pack(push, 2)                    // as Apple's own header does
#endif
struct Oid     { OM length; void *elements; };
struct OidSet  { size_t count; Oid *elements; };
struct Buf     { size_t length; void *value; };
struct Binding { OM initiatorType; Buf initiator; OM acceptorType; Buf acceptor; Buf data; };
#if defined(__APPLE__) && (defined(__i386__) || defined(__x86_64__))
#pragma pack(pop)
#endif

struct Gss
{
    OM (*import_name)(OM *, Buf *, Oid *, void **) = nullptr;
    OM (*release_name)(OM *, void **) = nullptr;
    OM (*acquire_cred_with_password)(OM *, void *, Buf *, OM, OidSet *, int, void **, OidSet **, OM *) = nullptr;
    OM (*acquire_cred)(OM *, void *, OM, OidSet *, int, void **, OidSet **, OM *) = nullptr;
    OM (*release_cred)(OM *, void **) = nullptr;
    OM (*init_sec_context)(OM *, void *, void **, void *, Oid *, OM, OM, Binding *, Buf *, Oid **, Buf *, OM *, OM *) = nullptr;
    OM (*delete_sec_context)(OM *, void **, Buf *) = nullptr;
    OM (*display_status)(OM *, OM, int, Oid *, OM *, Buf *) = nullptr;
    OM (*release_buffer)(OM *, Buf *) = nullptr;
    OM (*wrap)(OM *, void *, int, OM, Buf *, int *, Buf *) = nullptr;
    OM (*unwrap)(OM *, void *, Buf *, Buf *, int *, OM *) = nullptr;
    OM (*wrap_size_limit)(OM *, void *, int, OM, OM, OM *) = nullptr;
    bool loaded = false;
};

template <class F> inline bool gssFunction(void *lib, const char *name, F &f)
{
    *(void **)&f = dlsym(lib, name);
    return f != nullptr;
}

// The first library that loads and has what is needed (measured on every
// system, 23/12/2026: probes/negotiate).
inline const Gss &gssLibrary()
{
    static Gss gss;
    static std::mutex mu;
    std::lock_guard<std::mutex> guard(mu);
    if (gss.loaded)
    {
        return gss;
    }
    static const char *const names[] = {
#ifdef __APPLE__
        "/System/Library/Frameworks/GSS.framework/GSS", "/usr/lib/libgssapi_krb5.dylib",
#else
        "libgssapi_krb5.so.2", "libgssapi_krb5.so", "libgssapi.so.4", "libgssapi.so.3", "libgssapi.so.2",
        "libgssapi.so.1", "libgssapi.so", "libgss.so.1",
        "/usr/local/lib/libgssapi_krb5.so.2", "/usr/local/heimdal/lib/libgssapi.so",
        "/usr/local/lib/heimdal/libgssapi.so.3", "/usr/pkg/lib/libgssapi_krb5.so.2",
#endif
        nullptr};
    for (int i = 0; names[i] != nullptr; i++)
    {
        void *lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        if (lib == nullptr)
        {
            continue;
        }
        Gss g;
        if (gssFunction(lib, "gss_import_name", g.import_name) && gssFunction(lib, "gss_release_name", g.release_name)
            && gssFunction(lib, "gss_acquire_cred", g.acquire_cred) && gssFunction(lib, "gss_release_cred", g.release_cred)
            && gssFunction(lib, "gss_init_sec_context", g.init_sec_context)
            && gssFunction(lib, "gss_delete_sec_context", g.delete_sec_context)
            && gssFunction(lib, "gss_display_status", g.display_status)
            && gssFunction(lib, "gss_release_buffer", g.release_buffer) && gssFunction(lib, "gss_wrap", g.wrap)
            && gssFunction(lib, "gss_unwrap", g.unwrap) && gssFunction(lib, "gss_wrap_size_limit", g.wrap_size_limit))
        {
            gssFunction(lib, "gss_acquire_cred_with_password", g.acquire_cred_with_password);   // FreeBSD 14 has none
            g.loaded = true;
            gss = g;
            break;
        }
        dlclose(lib);
    }
    return gss;
}

#ifdef __APPLE__

// macOS: gss_acquire_cred_with_password leaves the ticket in the user's own
// cache, for every program of the session, even once it is released, and fails
// if KRB5CCNAME names a file that has one (measured, 23/12/2026). So the ticket
// is asked for with Kerberos.framework, into a cache in memory that is named to
// GSS-API for this thread, while it needs it.
class MacTicket
{
public:
    ~MacTicket()
    {
        if (cache != nullptr)
        {
            cc_destroy(context, cache);
        }
        if (context != nullptr)
        {
            free_context(context);
        }
    }

    // "" or why not; code, the library's number.
    std::string get(const std::string &who, const std::string &password, const std::string &id, int &code)
    {
        void *lib = dlopen("/System/Library/Frameworks/Kerberos.framework/Kerberos", RTLD_NOW | RTLD_LOCAL);
        void *gss = dlopen("/System/Library/Frameworks/GSS.framework/GSS", RTLD_NOW | RTLD_LOCAL);
        code = 0;
        if (lib == nullptr || gss == nullptr || !gssFunction(lib, "krb5_init_context", init_context)
            || !gssFunction(lib, "krb5_free_context", free_context) || !gssFunction(lib, "krb5_parse_name", parse_name)
            || !gssFunction(lib, "krb5_free_principal", free_principal)
            || !gssFunction(lib, "krb5_get_init_creds_password", get_init_creds_password)
            || !gssFunction(lib, "krb5_free_cred_contents", free_cred_contents)
            || !gssFunction(lib, "krb5_cc_resolve", cc_resolve) || !gssFunction(lib, "krb5_cc_initialize", cc_initialize)
            || !gssFunction(lib, "krb5_cc_store_cred", cc_store_cred) || !gssFunction(lib, "krb5_cc_destroy", cc_destroy)
            || !gssFunction(lib, "krb5_get_error_message", get_error_message)
            || !gssFunction(lib, "krb5_free_error_message", free_error_message)
            || (!gssFunction(gss, "gss_krb5_ccache_name", ccache_name) && !gssFunction(lib, "gss_krb5_ccache_name", ccache_name)))
        {
            return "this system's Kerberos library takes no password, only a ticket (kinit)";
        }
        void *principal = nullptr;
        alignas(16) char creds[4096];             // a krb5_creds, which nobody looks into here: far smaller
        memset(creds, 0, sizeof(creds));
        if ((code = init_context(&context)) != 0)
        {
            context = nullptr;
            return "Kerberos cannot begin (" + std::to_string(code) + ")";
        }
        if ((code = parse_name(context, who.c_str(), &principal)) != 0)
        {
            return error(code);
        }
        code = get_init_creds_password(context, creds, principal, password.c_str(), nullptr, nullptr, 0, nullptr, nullptr);
        std::string why = code != 0 ? error(code) : "";
        if (code == 0)
        {
            name = "MEMORY:oosockets-" + id;
            if ((code = cc_resolve(context, name.c_str(), &cache)) != 0 || (code = cc_initialize(context, cache, principal)) != 0
                || (code = cc_store_cred(context, cache, creds)) != 0)
            {
                why = error(code);
            }
            free_cred_contents(context, creds);
        }
        free_principal(context, principal);
        return why;
    }

    void use(bool on)
    {
        OM minor;
        const char *old = nullptr;
        if (cache != nullptr)
        {
            ccache_name(&minor, on ? name.c_str() : nullptr, &old);
        }
    }

private:
    void *context = nullptr, *cache = nullptr;
    std::string name;
    int (*init_context)(void **) = nullptr;
    void (*free_context)(void *) = nullptr;
    int (*parse_name)(void *, const char *, void **) = nullptr;
    void (*free_principal)(void *, void *) = nullptr;
    int (*get_init_creds_password)(void *, void *, void *, const char *, void *, void *, int32_t, const char *, void *) = nullptr;
    void (*free_cred_contents)(void *, void *) = nullptr;
    int (*cc_resolve)(void *, const char *, void **) = nullptr;
    int (*cc_initialize)(void *, void *, void *) = nullptr;
    int (*cc_store_cred)(void *, void *, void *) = nullptr;
    int (*cc_destroy)(void *, void *) = nullptr;
    const char *(*get_error_message)(void *, int) = nullptr;
    void (*free_error_message)(void *, const char *) = nullptr;
    OM (*ccache_name)(OM *, const char *, const char **) = nullptr;

    std::string error(int code)
    {
        const char *text = get_error_message(context, code);
        std::string t = text != nullptr ? text : "Kerberos error " + std::to_string(code);
        if (text != nullptr)
        {
            free_error_message(context, text);
        }
        return t;
    }
};

#endif

inline Oid *krb5Mechanism()
{
    static Oid oid = {9, (void *)"\x2a\x86\x48\x86\xf7\x12\x01\x02\x02"};
    return &oid;
}

class Logon
{
public:
    explicit Logon(const Settings &settings) : set(settings) { }
    ~Logon()
    {
        OM minor;
        if (ctx != nullptr)
        {
            gss->delete_sec_context(&minor, &ctx, nullptr);
        }
        if (name != nullptr)
        {
            gss->release_name(&minor, &name);
        }
        if (cred != nullptr)
        {
            gss->release_cred(&minor, &cred);
        }
    }
    Logon(const Logon &) = delete;
    Logon &operator=(const Logon &) = delete;

    Answer step(const std::string &in)
    {
        if (!set.ntlm)
        {
            return kerberos(in);
        }
        if (set.loggedOn)
        {
            return no("only Windows can present the user who is logged on by NTLM");
        }
        if (begun)
        {
            return ntlmThird(set, in);
        }
        begun = true;
        Answer a;
        a.token = ntlmFirst();
        a.status = Answer::MORE;
        return a;
    }

    // The longest message that wrap makes into at most 65,535 bytes.
    size_t longest(bool encipher)
    {
        OM minor, n = 0;
        if (!ready || gss->wrap_size_limit(&minor, ctx, encipher ? 1 : 0, 0, 65535, &n) != 0)
        {
            return 0;
        }
        return n < 65535 ? n : 0;
    }

    // A message (never an empty one, as on Windows) signed, or enciphered too.
    // Not at the same time as unwrap: OpenIndiana's library then spoils it.
    bool wrap(const char *data, size_t n, bool encipher, std::string &out)
    {
        if (!ready || n == 0)
        {
            return false;
        }
        OM minor, m;
        Buf in = {n, (void *)data}, o = {0, nullptr};
        int did = 0;
        OM major = gss->wrap(&minor, ctx, encipher ? 1 : 0, 0, &in, &did, &o);
        bool good = major == 0 && (did != 0) == encipher;
        if (good)
        {
            out.assign((const char *)o.value, o.length);
        }
        if (o.value != nullptr)
        {
            gss->release_buffer(&m, &o);
        }
        return good;
    }

    // A message of the proxy's. False: not one that it made now, for us; also
    // one that comes twice or after a gap, which the library only remarks on
    // (any answer but 0).
    bool unwrap(std::string data, std::string &out, bool &enciphered)
    {
        if (!ready)
        {
            return false;
        }
        OM minor, m, quality = 0;
        std::string start = data.substr(0, 16);      // MIT's opens a signed one where it is
        Buf in = {data.size(), (void *)data.data()}, o = {0, nullptr};
        int did = 0;
        OM major = gss->unwrap(&minor, ctx, &in, &o, &did, &quality);
        if (major == 0)
        {
            out.assign(o.length == 0 ? "" : (const char *)o.value, o.length);
            enciphered = did != 0;
        }
        if (o.value != nullptr)
        {
            gss->release_buffer(&m, &o);
        }
        return major == 0 && (!set.datagrams || seen.isNew(start));
    }

private:
    Settings set;
    const Gss *gss = nullptr;
    void *ctx = nullptr, *name = nullptr, *cred = nullptr;
    bool begun = false, ready = false;
    Seen seen;
#ifdef __APPLE__
    MacTicket ticket;
#endif

    // What the library says of an error: Kerberos' own text, or else GSS-API's.
    std::string why(OM major, OM minor)
    {
        std::string texts[2];
        for (int k = 0; k < 2; k++)
        {
            OM more = 0, m;
            int n = 0;
            do
            {
                Buf b = {0, nullptr};
                if ((gss->display_status(&m, k == 0 ? minor : major, k == 0 ? 2 : 1, k == 0 ? krb5Mechanism() : nullptr, &more, &b) >> 16) != 0)
                {
                    break;
                }
                texts[k] += (n > 0 ? "; " : "") + std::string((const char *)b.value, b.length);
                gss->release_buffer(&m, &b);
            } while (more != 0 && ++n < 4);
        }
        // MIT's says "Success" of a token that is malformed
        bool nothing = minor == 0 || texts[0].empty() || texts[0].compare(0, 7, "Success") == 0;
        std::string t = nothing ? texts[1] : texts[0];
        while (!t.empty() && (t.back() == '\0' || t.back() == '.' || t.back() == ' '))
        {
            t.pop_back();
        }
        return t.empty() ? "GSS-API error " + std::to_string(major >> 16) : t;
    }

    bool import(const std::string &text, const char *type, size_t n, void **out, OM &major, OM &minor)
    {
        Oid oid = {(OM)n, (void *)type};
        Buf b = {text.size(), (void *)text.data()};
        major = gss->import_name(&minor, &b, &oid, out);
        return (major >> 16) == 0;
    }

    Answer kerberos(const std::string &in)
    {
        static const char HOSTBASED[] = "\x2a\x86\x48\x86\xf7\x12\x01\x02\x01\x04";
        static const char PRINCIPAL[] = "\x2a\x86\x48\x86\xf7\x12\x01\x02\x02\x01";
        OM major = 0, minor = 0, m, got = 0;
        std::string token;
        if (!begun)
        {
            gss = &gssLibrary();
            if (!gss->loaded)
            {
                return no("there is no Kerberos library (GSS-API) on this system");
            }
            if (!set.loggedOn)
            {
                // a realm is written in capitals
                std::string who = set.user, realm = set.domain;
                size_t at = who.rfind('@');
                if (realm.empty() && at != std::string::npos)
                {
                    realm = who.substr(at + 1);
                    who.resize(at);
                }
                for (char &c : realm)
                {
                    c = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
                }
                if (!realm.empty())
                {
                    who += "@" + realm;
                }
#ifdef __APPLE__
                std::string id;
                for (unsigned char c : set.random)
                {
                    id += std::to_string((int)c) + ".";
                }
                int code = 0;
                std::string text = ticket.get(who, set.password, id, code);
                if (!text.empty())
                {
                    return no(text, passwordRefused(code));
                }
                // a credential of its own: without one, the library may answer with
                // what it remembers of the user who is logged on
                OidSet krb5 = {1, krb5Mechanism()};
                ticket.use(true);
                major = gss->acquire_cred(&minor, nullptr, 0xffffffffu, &krb5, 1, &cred, nullptr, nullptr);
                ticket.use(false);
                if ((major >> 16) != 0)
                {
                    return no(why(major, minor));
                }
#else
                if (gss->acquire_cred_with_password == nullptr)
                {
                    return no("this system's Kerberos library takes no password, only a ticket (kinit)");
                }
                static const char USERNAME[] = "\x2a\x86\x48\x86\xf7\x12\x01\x02\x01\x01";
                void *user = nullptr;
                if (!import(who, USERNAME, 10, &user, major, minor))
                {
                    return no(why(major, minor));
                }
                Buf password = {set.password.size(), (void *)set.password.data()};
                OidSet krb5 = {1, krb5Mechanism()};
                major = gss->acquire_cred_with_password(&minor, user, &password, 0xffffffffu, &krb5, 1, &cred, nullptr, nullptr);
                gss->release_name(&m, &user);
                if ((major >> 16) != 0)
                {
                    return refused(major, minor);
                }
#endif
            }
        }
        else if (set.messages)
        {
            token = in;
        }
        else if (!spnegoAnswer(in, token))
        {
            return no("the proxy's token is malformed");
        }
        else if (token.empty())
        {
            Answer a;                                // nothing of Kerberos' in it
            a.status = Answer::DONE;
            return a;
        }
        // The proxy's name: a host's, for the library to find its realm; and as
        // Kerberos writes it where that needs a DNS that does not know it (illumos).
        Buf input = {token.size(), (void *)token.data()}, output = {0, nullptr};
        Binding b;
        memset(&b, 0, sizeof(b));
        b.data.length = set.binding.size();
        b.data.value = (void *)set.binding.data();
        for (int form = begun ? 2 : 0; form < 3; form++)
        {
            if (form < 2)
            {
                if (name != nullptr)
                {
                    gss->release_name(&m, &name);
                    name = nullptr;
                }
                if (!import(set.service + (form == 0 ? "@" : "/") + set.host, form == 0 ? HOSTBASED : PRINCIPAL, 10, &name, major, minor))
                {
                    name = nullptr;
                    if (form == 0)
                    {
                        continue;
                    }
                    return no(why(major, minor));
                }
            }
#ifdef __APPLE__
            ticket.use(true);
#endif
            // mutual; and for messages: replay and sequence (not for datagrams: see Seen), enciphered, signed
            major = gss->init_sec_context(&minor, cred, &ctx, name, krb5Mechanism(), set.messages ? 2 | (set.datagrams ? 0 : 4 | 8) | 16 | 32 : 2, 0,
                                          set.binding.empty() ? nullptr : &b, begun ? &input : nullptr, nullptr, &output, &got, nullptr);
#ifdef __APPLE__
            ticket.use(false);
#endif
            if (form == 0 && (major & 0xffff0000u) == 0x20000u)     // GSS_S_BAD_NAME
            {
                if (ctx != nullptr)
                {
                    gss->delete_sec_context(&m, &ctx, nullptr);
                    ctx = nullptr;
                }
                continue;
            }
            break;
        }
        Answer a;
        if (output.value != nullptr)
        {
            a.token.assign((const char *)output.value, output.length);
            gss->release_buffer(&m, &output);
        }
        if ((major >> 16) != 0)
        {
            return refused(major, minor);
        }
        if (!begun && a.token.size() > 65000)
        {
            return no("Kerberos' ticket is too long for a proxy");
        }
        if (!begun && !set.messages && !a.token.empty())
        {
            a.token = spnegoInit(a.token);
        }
        begun = true;
        a.status = (major & 1) != 0 ? Answer::MORE : Answer::DONE;
        if (set.messages && a.status == Answer::DONE)
        {
            const OM all = 2 | 16 | 32;
            if ((got & all) != all)
            {
                return no(UNPROTECTED);
            }
            ready = true;
        }
        return a;
    }

    // An error, and whether it is Kerberos' server that does not take the
    // password: KDC_ERR_PREAUTH_FAILED or, without preauthentication, an
    // answer that the password does not open; or the account: locked or
    // disabled (KDC_ERR_CLIENT_REVOKED), expired (KDC_ERR_NAME_EXP), or its
    // password (KDC_ERR_KEY_EXPIRED). The same numbers in MIT's and Heimdal's
    // libraries. (Windows does not tell an expired password from an unknown
    // user: SEC_E_NO_CREDENTIALS.)
    Answer refused(OM major, OM minor)
    {
        Answer a = no(why(major, minor), !set.loggedOn && !begun && passwordRefused((int32_t)minor));
        a.unknown = !begun && (int32_t)minor == -1765328377;      // KDC_ERR_S_PRINCIPAL_UNKNOWN
        return a;
    }

    static bool passwordRefused(int32_t code)
    {
        return code == -1765328360 || code == -1765328353
            || code == -1765328366 || code == -1765328383 || code == -1765328361;
    }
};

#endif // not Windows

} // namespace proxyauth

#endif
