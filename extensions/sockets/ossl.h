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

/*
 * ossl.h: OpenSSL loaded when TLS is first used.
 *
 * The library does not link OpenSSL: the first way into TLS or DTLS that
 * needs it loads libssl (dlopen, or LoadLibrary on Windows), and takes
 * every function it calls from it and from the libcrypto libssl itself
 * depends on, so that the two always belong together. Without OpenSSL 3
 * or later the library still loads and the plain sockets work. Any
 * OpenSSL from 3.0 on that has every function ooSockets calls is taken,
 * and with several, the newest (Rony, 6/12/2026). Where it looks:
 *
 *   OOSOCKETS_OPENSSL set: libssl in that directory, and nowhere else
 *                          (Rony, 29/10/2026: an optional environment
 *                          variable, "to keep the flexibility")
 *   Linux and the BSDs: libssl.so.9 down to libssl.so.3, FreeBSD's
 *            libssl.so.30, NetBSD's libssl.so.16 and .15, libssl.so, as
 *            the system finds them; OpenBSD, whose libssl is LibreSSL's:
 *            its packages' own directories, /usr/local/lib/eopenssl<NN>
 *   macOS:   Homebrew's openssl@9 down to openssl@3 and its openssl
 *            (Apple Silicon, Intel), and MacPorts'
 *   Windows: libssl-9-x64.dll down to libssl-3-x64.dll next to
 *            oosockets.dll (the release ships OpenSSL 3.5 LTS there); never
 *            by its bare name (the current directory and the PATH would be
 *            searched: a planted DLL). Windows needs it only for DTLS and
 *            for OOSOCKETS_TLS=openssl: TLS is Schannel's (and the DTLS
 *            client too, without OpenSSL). Before Windows 10, OpenSSL does
 *            all of it.
 *
 * Include it after ossl_decl.h (the declarations of OpenSSL's functions,
 * ours: no header of OpenSSL is needed to build): from here on, each name
 * in OSSL_FUNCTIONS is a call through the table (the macros over them,
 * such as SSL_CTX_set_mode, expand to those names and go through it too).
 */

#ifndef OOSOCKETS_OSSL_H
#define OOSOCKETS_OSSL_H

#define OOSOCKETS_DYNAMIC_OPENSSL 1

// Every OpenSSL function the library calls. A name missing here is an
// undefined symbol in the library (`nm -u`; on Windows, a link error): the
// CI checks there is none.
#define OSSL_FUNCTIONS(X) \
    X(BIO_ADDR_free) X(BIO_ADDR_new) X(BIO_ADDR_rawmake) X(BIO_clear_flags) \
    X(BIO_free) X(BIO_get_data) X(BIO_get_new_index) X(BIO_meth_new) \
    X(BIO_meth_set_create) X(BIO_meth_set_ctrl) X(BIO_meth_set_read) \
    X(BIO_meth_set_write) X(BIO_new) X(BIO_new_mem_buf) X(BIO_set_data) \
    X(BIO_set_flags) X(BIO_set_init) X(BIO_test_flags) \
    X(CRYPTO_free) X(CRYPTO_malloc) X(CRYPTO_get_ex_new_index) X(CRYPTO_memcmp) \
    X(DTLS_client_method) X(DTLS_server_method) X(DTLSv1_listen) \
    X(ERR_clear_error) X(ERR_error_string_n) X(ERR_get_error) \
    X(ERR_peek_last_error) X(ERR_reason_error_string) \
    X(EVP_Digest) X(EVP_PKEY_free) X(EVP_sha256) X(HMAC) \
    X(OPENSSL_sk_free) X(OPENSSL_sk_num) X(OPENSSL_sk_shift) X(OPENSSL_sk_value) \
    X(OpenSSL_version) X(OpenSSL_version_num) \
    X(PEM_read_bio_PrivateKey) X(PEM_read_bio_X509) X(PKCS12_free) X(PKCS12_parse) \
    X(RAND_bytes) \
    X(SSL_CIPHER_get_name) X(SSL_CTX_callback_ctrl) X(SSL_CTX_check_private_key) X(SSL_CTX_ctrl) \
    X(SSL_CTX_free) X(SSL_CTX_get_cert_store) X(SSL_CTX_get_ex_data) X(SSL_CTX_new) \
    X(SSL_CTX_set_alpn_protos) X(SSL_CTX_set_alpn_select_cb) X(SSL_CTX_set_ex_data) \
    X(SSL_CTX_set_cert_verify_callback) X(SSL_CTX_set_cookie_generate_cb) \
    X(SSL_CTX_set_cookie_verify_cb) X(SSL_CTX_set_default_verify_paths) \
    X(SSL_CTX_set_num_tickets) X(SSL_CTX_set_options) \
    X(SSL_CTX_add_client_CA) X(SSL_CTX_set_session_id_context) X(SSL_CTX_set_verify) \
    X(SSL_CTX_up_ref) X(SSL_CTX_use_PrivateKey) X(SSL_CTX_use_certificate) \
    X(SSL_ctrl) X(SSL_do_handshake) X(SSL_free) X(SSL_get0_param) \
    X(SSL_get0_alpn_selected) X(SSL_get_servername) X(SSL_set_SSL_CTX) \
    X(SSL_CTX_set_cert_cb) X(SSL_use_PrivateKey) X(SSL_use_certificate) X(X509_get_issuer_name) X(X509_get_subject_name) \
    X(SSL_get1_peer_certificate) X(SSL_get_peer_cert_chain) X(SSL_get_client_CA_list) \
    X(SSL_get_current_cipher) X(SSL_get_error) X(SSL_get_ex_data) \
    X(SSL_get_ex_data_X509_STORE_CTX_idx) X(SSL_get_verify_result) \
    X(SSL_pending) \
    X(SSL_session_reused) X(SSL_set_session) X(SSL_CTX_sess_set_new_cb) X(SSL_SESSION_dup) \
    X(SSL_CTX_sess_set_get_cb) X(SSL_SESSION_get_id) X(SSL_new_session_ticket) X(SSL_get_SSL_CTX) \
    X(SSL_CTX_set_client_hello_cb) X(SSL_client_hello_get0_ext) \
    X(SSL_SESSION_free) X(SSL_SESSION_get_protocol_version) X(SSL_SESSION_get_timeout) \
    X(SSL_SESSION_get_ticket_lifetime_hint) X(SSL_SESSION_is_resumable) \
    X(SSL_get_version) X(SSL_is_init_finished) X(SSL_new) X(SSL_peek_ex) X(SSL_read_ex) \
    X(SSL_set1_host) X(SSL_set_accept_state) X(SSL_set_bio) \
    X(SSL_set_connect_state) X(SSL_set_ex_data) X(SSL_shutdown) X(SSL_write_ex) \
    X(TLS_client_method) X(TLS_server_method) \
    X(X509_STORE_CTX_get0_cert) X(X509_STORE_CTX_get0_untrusted) \
    X(X509_STORE_CTX_get_ex_data) X(X509_STORE_CTX_set_error) \
    X(X509_STORE_add_cert) X(X509_STORE_set_flags) \
    X(X509_VERIFY_PARAM_set1_ip_asc) X(X509_cmp) X(X509_free) \
    X(X509_verify_cert_error_string) X(d2i_PKCS12) X(d2i_X509) X(i2d_X509) \
    X(i2d_X509_NAME) \
    X(X509_STORE_CTX_get0_chain) X(X509_verify_cert) X(X509_verify) X(X509_get0_pubkey) \
    X(d2i_X509_CRL) X(X509_CRL_free) X(X509_CRL_verify) \
    X(EVP_sha1) X(EVP_sha384) X(EVP_sha512) \
    X(OPENSSL_sk_new_null) X(OPENSSL_sk_push) X(OPENSSL_sk_pop_free) \
    X(d2i_OCSP_BASICRESP) X(OCSP_BASICRESP_free) X(OCSP_basic_verify) \
    X(d2i_OCSP_RESPONSE) X(i2d_OCSP_RESPONSE) X(OCSP_RESPONSE_free) \
    X(X509_STORE_CTX_set0_untrusted) X(X509_STORE_CTX_get_error) X(X509_STORE_CTX_get_current_cert) \
    X(X509_VERIFY_PARAM_set_time) \
    X(X509_STORE_CTX_new) X(X509_STORE_CTX_free) X(X509_STORE_CTX_init) X(X509_STORE_CTX_set_default) \
    X(X509_STORE_CTX_get0_param) X(X509_VERIFY_PARAM_set1) \
    X(EVP_PKEY_Q_keygen) X(i2d_PrivateKey) X(i2d_PUBKEY) X(d2i_AutoPrivateKey) \
    X(EVP_MD_CTX_new) X(EVP_MD_CTX_free) X(EVP_DigestSignInit) X(EVP_DigestSign)

struct OsslTable
{
#define OSSL_FIELD(f) decltype(&::f) f;
    OSSL_FUNCTIONS(OSSL_FIELD)
#undef OSSL_FIELD
    // X509_VERIFY_PARAM_set1_host_input_validation, new in OpenSSL 4.0;
    // nullptr in an OpenSSL without it (see setPeerName)
    void (*set1_host_input_validation)(X509_VERIFY_PARAM *, int (*)(const char *, size_t));
};

static OsslTable ossl;

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// The OpenSSLs looked for: every major version from OSSL_NEWEST down to
// 3, newest first; any of them is taken if it is 3.0 or later and has
// every function in OSSL_FUNCTIONS, and of those that are, the newest
// (Rony, 6/12/2026: "as future-safe as possible": a later OpenSSL works
// without a new ooSockets, as long as it keeps those functions).
#define OSSL_NEWEST 9

#ifdef _WIN32

// OpenSSL's own names for its DLLs, by major version and architecture:
// libssl-3-x64.dll, libssl-3.dll (32 bit), libssl-3-arm64.dll.
#if defined(_M_ARM64) || defined(__aarch64__)
  #define OSSL_DLL_ARCH "-arm64"
#elif defined(_WIN64)
  #define OSSL_DLL_ARCH "-x64"
#else
  #define OSSL_DLL_ARCH ""
#endif
static std::string osslDll(const char *lib, int major)
{
    return std::string(lib) + "-" + std::to_string(major) + OSSL_DLL_ARCH ".dll";
}

typedef HMODULE OsslHandle;

// A DLL from a directory, with the libcrypto it needs looked for there
// first. Only a directory: never the bare name, which Windows would look
// for in the current directory and on the PATH too (a planted DLL).
static OsslHandle osslOpen(const std::wstring &dir, const std::string &name)
{
    wchar_t full[MAX_PATH * 2];
    DWORD n = GetFullPathNameW(dir.c_str(), MAX_PATH * 2, full, nullptr);
    if (n == 0 || n >= MAX_PATH * 2)
    {
        return nullptr;
    }
    std::wstring path(full, n);
    if (path.back() != L'\\' && path.back() != L'/')
    {
        path += L'\\';
    }
    for (char c : name)
    {
        path += (wchar_t)c;
    }
    return LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

// The directory oosockets.dll was loaded from (empty if unknown).
static std::wstring osslOwnDirectory()
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)&osslOwnDirectory, &self))
    {
        return L"";
    }
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(self, buf, MAX_PATH * 4);
    if (n == 0 || n >= MAX_PATH * 4)
    {
        return L"";
    }
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

// A function, from libssl or from the libcrypto of its major version.
static void *osslSymbol(OsslHandle h, const char *name, int major)
{
    void *f = (void *)GetProcAddress(h, name);
    if (f == nullptr)
    {
        HMODULE crypto = GetModuleHandleA(osslDll("libcrypto", major).c_str());
        f = crypto != nullptr ? (void *)GetProcAddress(crypto, name) : nullptr;
    }
    return f;
}

static void osslClose(OsslHandle h)
{
    FreeLibrary(h);
}

#else

#include <dlfcn.h>
#include <unistd.h>
#ifdef __OpenBSD__
  #include <glob.h>
#endif

typedef void *OsslHandle;

// A libssl by its path (OOSOCKETS_OPENSSL; macOS' directories) comes with
// the libcrypto of the same directory, loaded first by its path: libssl
// names libcrypto by its soname only, which the system looks for in its
// own directories, not in libssl's (an OpenSSL built with its defaults has
// no RUNPATH), and a library loaded already with that soname is taken. So
// an OpenSSL outside the system's directories is found whole, and never
// its libssl with the system's libcrypto (Rony, 6/12/2026).
static OsslHandle osslOpen(const std::string &path)
{
    void *crypto = nullptr;
    size_t slash = path.rfind('/');
    if (slash != std::string::npos && path.compare(slash + 1, 6, "libssl") == 0)
    {
        std::string c = path.substr(0, slash + 1) + "libcrypto" + path.substr(slash + 7);
        crypto = dlopen(c.c_str(), RTLD_NOW | RTLD_LOCAL);
    }
    void *h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (crypto != nullptr)
    {
        dlclose(crypto);                    // libssl keeps it, if it loaded
    }
    return h;
}

// libssl's handle finds libcrypto's functions too: the libcrypto that this
// libssl was built with.
static void *osslSymbol(OsslHandle h, const char *name, int)
{
    return dlsym(h, name);
}

static void osslClose(OsslHandle h)
{
    dlclose(h);
}

#endif

// The version string of the OpenSSL loaded ("OpenSSL 3.5.1 1 Jul 2025"),
// set by osslLoad; empty while there is none.
static std::string osslVersionText;

// Loads OpenSSL once, the first time any thread asks; true if it is there.
// Otherwise false, and why says what to do (the same text every time).
static bool osslLoad(std::string &why)
{
    static std::once_flag once;
    static bool loaded = false;
    static std::string reason;
    std::call_once(once, []
    {
        const char *env = getenv("OOSOCKETS_OPENSSL");
        bool own = env != nullptr && *env != '\0';
        // Each candidate: where it is (a path, or a name the system looks
        // for), and the major version its name says (Windows: which
        // libcrypto goes with it).
        struct Candidate
        {
#ifdef _WIN32
            std::wstring dir;
            std::string name;
#else
            std::string path;
#endif
            int major;
        };
        std::vector<Candidate> candidates;
#ifdef _WIN32
        // In a directory: OOSOCKETS_OPENSSL's, or oosockets.dll's.
        std::wstring dir = osslOwnDirectory();
        reason = "OpenSSL 3 or later not found; put " + osslDll("libssl", 3) + " and " + osslDll("libcrypto", 3) +
                 " (or those of a later OpenSSL) next to oosockets.dll, or name their directory in OOSOCKETS_OPENSSL";
        if (own)
        {
            const wchar_t *wenv = _wgetenv(L"OOSOCKETS_OPENSSL");
            dir = wenv != nullptr ? wenv : L"";
            reason = std::string("OpenSSL 3 or later not found in ") + env + " (OOSOCKETS_OPENSSL)";
        }
        if (!dir.empty())
        {
            for (int major = OSSL_NEWEST; major >= 3; major--)
            {
                candidates.push_back({dir, osslDll("libssl", major), major});
            }
        }
#else
        std::vector<std::string> dirs;
        std::vector<std::string> names;
        for (int major = OSSL_NEWEST; major >= 3; major--)
        {
#ifdef __APPLE__
            names.push_back("libssl." + std::to_string(major) + ".dylib");
#else
            names.push_back("libssl.so." + std::to_string(major));
#endif
        }
#ifdef __APPLE__
        // Homebrew's openssl@N (Apple Silicon, Intel) and its plain openssl
        // (the newest); MacPorts' openssl, in its own directories too.
        for (int major = OSSL_NEWEST; major >= 3; major--)
        {
            std::string n = std::to_string(major);
            dirs.push_back("/opt/homebrew/opt/openssl@" + n + "/lib");
            dirs.push_back("/usr/local/opt/openssl@" + n + "/lib");
            dirs.push_back("/opt/local/lib/openssl-" + n);
            dirs.push_back("/opt/local/libexec/openssl" + n + "/lib");
        }
        dirs.push_back("/opt/homebrew/opt/openssl/lib");
        dirs.push_back("/usr/local/opt/openssl/lib");
        dirs.push_back("/opt/local/lib");
        reason = "OpenSSL 3 or later not found; install it with \"brew install openssl\""
                 " or \"sudo port install openssl\"";
#else
        // Where the system finds it, by libssl.so.N, and by the names some
        // systems give OpenSSL 3: FreeBSD's own, libssl.so.30; NetBSD's,
        // libssl.so.16 (11) and libssl.so.15 (10); then plain libssl.so.
        dirs.push_back("");
        names.push_back("libssl.so.30");
        names.push_back("libssl.so.16");
        names.push_back("libssl.so.15");
        names.push_back("libssl.so");
        reason = "OpenSSL 3 or later not found; install it with the system's package manager";
#ifdef __OpenBSD__
        // The package openssl (3.5, ...) puts each version in a directory of
        // its own, out of the system's search (measured, OpenBSD 8.0:
        // eopenssl35/libssl.so.37.0, which libssl.so finds).
        glob_t found;
        memset(&found, 0, sizeof(found));
        if (glob("/usr/local/lib/eopenssl*", 0, nullptr, &found) == 0)
        {
            for (size_t i = 0; i < (size_t)found.gl_pathc; i++)
            {
                dirs.push_back(found.gl_pathv[i]);
            }
        }
        globfree(&found);
        reason = "OpenSSL 3 or later not found; install it with \"pkg_add openssl\"";
#endif
#endif
        if (own)
        {
#ifdef __APPLE__
            names.push_back("libssl.dylib");
#endif
            dirs = {env};
            reason = std::string("OpenSSL 3 or later not found in ") + env + " (OOSOCKETS_OPENSSL)";
        }
        for (const auto &d : dirs)
        {
            for (const auto &n : names)
            {
                candidates.push_back({d.empty() ? n : d + "/" + n, 0});
            }
        }
#endif
        // Every candidate that loads is asked; the newest that qualifies
        // stays loaded for good, the others are closed again.
        OsslHandle best = nullptr;
        OsslTable bestTable;
        unsigned long bestVersion = 0;
        std::string rejected;                     // with OOSOCKETS_OPENSSL: why what was there was not taken
        for (const auto &c : candidates)
        {
#ifdef _WIN32
            OsslHandle h = osslOpen(c.dir, c.name);
#else
            OsslHandle h = osslOpen(c.path);
#endif
            if (h == nullptr)
            {
#ifndef _WIN32
                // There, but it does not load: say why (OOSOCKETS_OPENSSL).
                const char *err = dlerror();
                if (own && rejected.empty() && err != nullptr && access(c.path.c_str(), F_OK) == 0)
                {
                    rejected = "a " + c.path.substr(c.path.rfind('/') + 1) + " that does not load (" + err + ")";
                }
#endif
                continue;
            }
            OsslTable t;
            std::string missing;
#define OSSL_LOAD(f) \
            t.f = (decltype(t.f))osslSymbol(h, #f, c.major); \
            if (t.f == nullptr && missing.empty()) missing = #f;
            OSSL_FUNCTIONS(OSSL_LOAD)
#undef OSSL_LOAD
            t.set1_host_input_validation = (decltype(t.set1_host_input_validation))
                osslSymbol(h, "X509_VERIFY_PARAM_set1_host_input_validation", c.major);
            unsigned long v = 0;
            if (t.OpenSSL_version_num != nullptr)
            {
                v = t.OpenSSL_version_num();
            }
            if (v >= 0x30000000UL && missing.empty() && v > bestVersion)
            {
                if (best != nullptr)
                {
                    osslClose(best);
                }
                best = h;
                bestTable = t;
                bestVersion = v;
                continue;
            }
            if (rejected.empty())
            {
                if (v != 0 && v < 0x30000000UL)
                {
                    char text[16];
                    snprintf(text, sizeof(text), "%lu.%lu", v >> 28, (v >> 20) & 0xFF);
                    rejected = std::string("OpenSSL ") + text + ", older than 3.0";
                }
                else if (!missing.empty())
                {
                    rejected = "an OpenSSL without " + missing;
                }
            }
            if (h != best)
            {
                osslClose(h);
            }
        }
        if (best != nullptr)
        {
            ossl = bestTable;                     // best stays open for good
            const char *text = ossl.OpenSSL_version(OPENSSL_VERSION);
            osslVersionText = text != nullptr ? text : "";
            loaded = true;
            return;
        }
        if (own && !rejected.empty())
        {
            reason = std::string("the OpenSSL in ") + env + " (OOSOCKETS_OPENSSL) is " + rejected +
                     "; ooSockets needs OpenSSL 3 or later";
        }
    });
    if (!loaded)
    {
        why = reason;
    }
    return loaded;
}

// From here on, the names are the table's.
#define BIO_ADDR_free (ossl.BIO_ADDR_free)
#define BIO_ADDR_new (ossl.BIO_ADDR_new)
#define BIO_ADDR_rawmake (ossl.BIO_ADDR_rawmake)
#define BIO_clear_flags (ossl.BIO_clear_flags)
#define BIO_free (ossl.BIO_free)
#define BIO_get_data (ossl.BIO_get_data)
#define BIO_get_new_index (ossl.BIO_get_new_index)
#define BIO_meth_new (ossl.BIO_meth_new)
#define BIO_meth_set_create (ossl.BIO_meth_set_create)
#define BIO_meth_set_ctrl (ossl.BIO_meth_set_ctrl)
#define BIO_meth_set_read (ossl.BIO_meth_set_read)
#define BIO_meth_set_write (ossl.BIO_meth_set_write)
#define BIO_new (ossl.BIO_new)
#define BIO_new_mem_buf (ossl.BIO_new_mem_buf)
#define BIO_set_data (ossl.BIO_set_data)
#define BIO_set_flags (ossl.BIO_set_flags)
#define BIO_set_init (ossl.BIO_set_init)
#define BIO_test_flags (ossl.BIO_test_flags)
#define CRYPTO_free (ossl.CRYPTO_free)
#define CRYPTO_get_ex_new_index (ossl.CRYPTO_get_ex_new_index)
#define CRYPTO_memcmp (ossl.CRYPTO_memcmp)
#define DTLS_client_method (ossl.DTLS_client_method)
#define DTLS_server_method (ossl.DTLS_server_method)
#define DTLSv1_listen (ossl.DTLSv1_listen)
#define ERR_clear_error (ossl.ERR_clear_error)
#define ERR_error_string_n (ossl.ERR_error_string_n)
#define ERR_get_error (ossl.ERR_get_error)
#define ERR_peek_last_error (ossl.ERR_peek_last_error)
#define ERR_reason_error_string (ossl.ERR_reason_error_string)
#define EVP_Digest (ossl.EVP_Digest)
#define EVP_PKEY_free (ossl.EVP_PKEY_free)
#define EVP_sha256 (ossl.EVP_sha256)
#define EVP_PKEY_Q_keygen (ossl.EVP_PKEY_Q_keygen)
#define i2d_PrivateKey (ossl.i2d_PrivateKey)
#define i2d_PUBKEY (ossl.i2d_PUBKEY)
#define d2i_AutoPrivateKey (ossl.d2i_AutoPrivateKey)
#define EVP_MD_CTX_new (ossl.EVP_MD_CTX_new)
#define EVP_MD_CTX_free (ossl.EVP_MD_CTX_free)
#define EVP_DigestSignInit (ossl.EVP_DigestSignInit)
#define EVP_DigestSign (ossl.EVP_DigestSign)
#define HMAC (ossl.HMAC)
#define OPENSSL_sk_free (ossl.OPENSSL_sk_free)
#define OPENSSL_sk_num (ossl.OPENSSL_sk_num)
#define OPENSSL_sk_shift (ossl.OPENSSL_sk_shift)
#define OPENSSL_sk_value (ossl.OPENSSL_sk_value)
#define OpenSSL_version (ossl.OpenSSL_version)
#define OpenSSL_version_num (ossl.OpenSSL_version_num)
#define PEM_read_bio_PrivateKey (ossl.PEM_read_bio_PrivateKey)
#define PEM_read_bio_X509 (ossl.PEM_read_bio_X509)
#define PKCS12_free (ossl.PKCS12_free)
#define PKCS12_parse (ossl.PKCS12_parse)
#define RAND_bytes (ossl.RAND_bytes)
#define SSL_CIPHER_get_name (ossl.SSL_CIPHER_get_name)
#define SSL_CTX_callback_ctrl (ossl.SSL_CTX_callback_ctrl)
#define SSL_CTX_check_private_key (ossl.SSL_CTX_check_private_key)
#define SSL_CTX_ctrl (ossl.SSL_CTX_ctrl)
#define SSL_CTX_free (ossl.SSL_CTX_free)
#define SSL_CTX_get_cert_store (ossl.SSL_CTX_get_cert_store)
#define SSL_CTX_get_ex_data (ossl.SSL_CTX_get_ex_data)
#define SSL_CTX_new (ossl.SSL_CTX_new)
#define SSL_CTX_set_alpn_protos (ossl.SSL_CTX_set_alpn_protos)
#define SSL_CTX_set_alpn_select_cb (ossl.SSL_CTX_set_alpn_select_cb)
#define SSL_CTX_set_cert_cb (ossl.SSL_CTX_set_cert_cb)
#define SSL_CTX_set_cert_verify_callback (ossl.SSL_CTX_set_cert_verify_callback)
#define SSL_CTX_set_cookie_generate_cb (ossl.SSL_CTX_set_cookie_generate_cb)
#define SSL_CTX_set_cookie_verify_cb (ossl.SSL_CTX_set_cookie_verify_cb)
#define SSL_CTX_set_default_verify_paths (ossl.SSL_CTX_set_default_verify_paths)
#define SSL_CTX_set_ex_data (ossl.SSL_CTX_set_ex_data)
#define SSL_CTX_set_num_tickets (ossl.SSL_CTX_set_num_tickets)
#define SSL_CTX_set_options (ossl.SSL_CTX_set_options)
#define SSL_CTX_set_session_id_context (ossl.SSL_CTX_set_session_id_context)
#define SSL_CTX_add_client_CA (ossl.SSL_CTX_add_client_CA)
#define SSL_CTX_set_verify (ossl.SSL_CTX_set_verify)
#define SSL_CTX_up_ref (ossl.SSL_CTX_up_ref)
#define SSL_CTX_use_PrivateKey (ossl.SSL_CTX_use_PrivateKey)
#define SSL_CTX_use_certificate (ossl.SSL_CTX_use_certificate)
#define SSL_ctrl (ossl.SSL_ctrl)
#define SSL_do_handshake (ossl.SSL_do_handshake)
#define SSL_free (ossl.SSL_free)
#define SSL_get0_alpn_selected (ossl.SSL_get0_alpn_selected)
#define SSL_get0_param (ossl.SSL_get0_param)
#define SSL_get1_peer_certificate (ossl.SSL_get1_peer_certificate)
#define SSL_get_peer_cert_chain (ossl.SSL_get_peer_cert_chain)
#define SSL_get_client_CA_list (ossl.SSL_get_client_CA_list)
#define SSL_get_current_cipher (ossl.SSL_get_current_cipher)
#define SSL_get_error (ossl.SSL_get_error)
#define SSL_get_ex_data (ossl.SSL_get_ex_data)
#define SSL_get_ex_data_X509_STORE_CTX_idx (ossl.SSL_get_ex_data_X509_STORE_CTX_idx)
#define SSL_get_servername (ossl.SSL_get_servername)
#define SSL_get_verify_result (ossl.SSL_get_verify_result)
#define SSL_get_version (ossl.SSL_get_version)
#define SSL_is_init_finished (ossl.SSL_is_init_finished)
#define SSL_new (ossl.SSL_new)
#define SSL_pending (ossl.SSL_pending)
#define SSL_session_reused (ossl.SSL_session_reused)
#define SSL_set_session (ossl.SSL_set_session)
#define SSL_CTX_sess_set_new_cb (ossl.SSL_CTX_sess_set_new_cb)
#define SSL_SESSION_dup (ossl.SSL_SESSION_dup)
#define SSL_CTX_sess_set_get_cb (ossl.SSL_CTX_sess_set_get_cb)
#define SSL_SESSION_get_id (ossl.SSL_SESSION_get_id)
#define SSL_new_session_ticket (ossl.SSL_new_session_ticket)
#define SSL_get_SSL_CTX (ossl.SSL_get_SSL_CTX)
#define SSL_CTX_set_client_hello_cb (ossl.SSL_CTX_set_client_hello_cb)
#define SSL_client_hello_get0_ext (ossl.SSL_client_hello_get0_ext)
#define SSL_SESSION_free (ossl.SSL_SESSION_free)
#define SSL_SESSION_get_protocol_version (ossl.SSL_SESSION_get_protocol_version)
#define SSL_SESSION_get_timeout (ossl.SSL_SESSION_get_timeout)
#define SSL_SESSION_get_ticket_lifetime_hint (ossl.SSL_SESSION_get_ticket_lifetime_hint)
#define SSL_SESSION_is_resumable (ossl.SSL_SESSION_is_resumable)
#define SSL_peek_ex (ossl.SSL_peek_ex)
#define SSL_read_ex (ossl.SSL_read_ex)
#define SSL_set1_host (ossl.SSL_set1_host)
#define SSL_set_SSL_CTX (ossl.SSL_set_SSL_CTX)
#define SSL_set_accept_state (ossl.SSL_set_accept_state)
#define SSL_set_bio (ossl.SSL_set_bio)
#define SSL_set_connect_state (ossl.SSL_set_connect_state)
#define SSL_set_ex_data (ossl.SSL_set_ex_data)
#define SSL_shutdown (ossl.SSL_shutdown)
#define SSL_use_PrivateKey (ossl.SSL_use_PrivateKey)
#define SSL_use_certificate (ossl.SSL_use_certificate)
#define SSL_write_ex (ossl.SSL_write_ex)
#define TLS_client_method (ossl.TLS_client_method)
#define TLS_server_method (ossl.TLS_server_method)
#define X509_STORE_CTX_get0_cert (ossl.X509_STORE_CTX_get0_cert)
#define X509_STORE_CTX_get0_untrusted (ossl.X509_STORE_CTX_get0_untrusted)
#define X509_STORE_CTX_get_ex_data (ossl.X509_STORE_CTX_get_ex_data)
#define X509_STORE_CTX_set_error (ossl.X509_STORE_CTX_set_error)
#define X509_STORE_add_cert (ossl.X509_STORE_add_cert)
#define X509_STORE_set_flags (ossl.X509_STORE_set_flags)
#define X509_VERIFY_PARAM_set1_ip_asc (ossl.X509_VERIFY_PARAM_set1_ip_asc)
#define X509_cmp (ossl.X509_cmp)
#define X509_free (ossl.X509_free)
#define X509_get_issuer_name (ossl.X509_get_issuer_name)
#define X509_get_subject_name (ossl.X509_get_subject_name)
#define X509_verify_cert_error_string (ossl.X509_verify_cert_error_string)
#define d2i_PKCS12 (ossl.d2i_PKCS12)
#define d2i_X509 (ossl.d2i_X509)
#define i2d_X509 (ossl.i2d_X509)
#define i2d_X509_NAME (ossl.i2d_X509_NAME)
#define X509_STORE_CTX_get0_chain (ossl.X509_STORE_CTX_get0_chain)
#define X509_verify_cert (ossl.X509_verify_cert)
#define X509_verify (ossl.X509_verify)
#define X509_get0_pubkey (ossl.X509_get0_pubkey)
#define d2i_X509_CRL (ossl.d2i_X509_CRL)
#define EVP_sha1 (ossl.EVP_sha1)
#define CRYPTO_malloc (ossl.CRYPTO_malloc)
#define EVP_sha384 (ossl.EVP_sha384)
#define EVP_sha512 (ossl.EVP_sha512)
#define OPENSSL_sk_new_null (ossl.OPENSSL_sk_new_null)
#define OPENSSL_sk_push (ossl.OPENSSL_sk_push)
#define OPENSSL_sk_pop_free (ossl.OPENSSL_sk_pop_free)
#define d2i_OCSP_BASICRESP (ossl.d2i_OCSP_BASICRESP)
#define OCSP_BASICRESP_free (ossl.OCSP_BASICRESP_free)
#define OCSP_basic_verify (ossl.OCSP_basic_verify)
#define d2i_OCSP_RESPONSE (ossl.d2i_OCSP_RESPONSE)
#define i2d_OCSP_RESPONSE (ossl.i2d_OCSP_RESPONSE)
#define OCSP_RESPONSE_free (ossl.OCSP_RESPONSE_free)
#define X509_CRL_free (ossl.X509_CRL_free)
#define X509_CRL_verify (ossl.X509_CRL_verify)
#define X509_STORE_CTX_set0_untrusted (ossl.X509_STORE_CTX_set0_untrusted)
#define X509_STORE_CTX_get_error (ossl.X509_STORE_CTX_get_error)
#define X509_STORE_CTX_get_current_cert (ossl.X509_STORE_CTX_get_current_cert)
#define X509_VERIFY_PARAM_set_time (ossl.X509_VERIFY_PARAM_set_time)
#define X509_STORE_CTX_new (ossl.X509_STORE_CTX_new)
#define X509_STORE_CTX_free (ossl.X509_STORE_CTX_free)
#define X509_STORE_CTX_init (ossl.X509_STORE_CTX_init)
#define X509_STORE_CTX_set_default (ossl.X509_STORE_CTX_set_default)
#define X509_STORE_CTX_get0_param (ossl.X509_STORE_CTX_get0_param)
#define X509_VERIFY_PARAM_set1 (ossl.X509_VERIFY_PARAM_set1)

#endif // OOSOCKETS_OSSL_H
