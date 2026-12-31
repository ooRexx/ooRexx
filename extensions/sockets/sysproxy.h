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

/* sysproxy.h: which proxy the system's settings give for a URL (R11). No
   ooRexx in it, and nothing to link: winhttp.dll and CFNetwork are loaded
   when first asked.

   systemProxy(url, ms, discover) gives a list of texts:
     "NONE"                       no settings, or none that give a proxy
     "LIST", entry...             what to try, in order: "http HOST PORT",
                                  "https HOST PORT", "socks HOST PORT" (the
                                  settings': macOS's SOCKS5), "socks4 HOST PORT"
                                  (a script's "SOCKS", as browsers take it), "direct"
     "SETTINGS", proxies, bypass  as Windows writes them ("a:1", or
                                  "http=a:1;https=b:2;ftp=c:3;socks=d:4";
                                  "*.local;<local>"),
                                  which Windows leaves to the program to read
     "DESKTOP", http, https, ftp, socks, except, reversed [, user, password]
                                  what a desktop of another Unix system has: for
                                  each kind "", or "[SCHEME://][USER@]HOST[:PORT]",
                                  the port also after a blank; the hosts without a
                                  proxy, or, if reversed is "1", the only ones with
                                  it; and the http one's user, if it is apart
     "SCRIPT", address            a desktop's script, for the program to fetch and
                                  run: a URL or a path
     "DISCOVER"                   a desktop's: ask the network for a script
   A URL is "http://", "https://" or, for both FTP and FTPS, "ftp://": the FTP
   proxy of the settings, or the HTTPS one if there is none (Rony, 22/12/2026).
   The settings may name a script (PAC), or say that the network is to be asked
   for one (WPAD: not looked at if discover is false). Windows and macOS find it,
   fetch it and run it (Rony, 21/12/2026: no code of ours for that), in ms at
   most; the desktops leave that to each program (oosockets.cls, with pac.cls).
   One that cannot be had counts as if there were none, as for the
   browsers: a portable computer has its company's settings at home too.

   Measured on GitHub (branch system-proxy-probe, 21/12/2026): on Windows
   WinHttpGetProxyForUrl says nothing of a script's SOCKS proxies, and cannot
   be interrupted; WinHttpGetProxyForUrlEx (Windows 8) does and can. macOS'
   CFNetworkCopyProxiesForURL has looked at the exceptions already. Neither
   knows a script's "SOCKS5 host:port" ("SOCKS" it is), nor file:// scripts. */

#ifndef OOSOCKETS_SYSPROXY_H
#define OOSOCKETS_SYSPROXY_H

#include <string>
#include <vector>

typedef std::vector<std::string> ProxyAnswer;

#if defined(_WIN32)

#include <winhttp.h>

namespace sysproxy
{

inline std::string narrow(const wchar_t *w)
{
    if (w == nullptr || *w == 0)
    {
        return "";
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
    {
        return "";
    }
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    s.resize((size_t)n - 1);
    return s;
}

// What a script's run says when it ends. After a run given up it may still
// say so, so then this is left where it is.
struct Run
{
    HANDLE ended;
    DWORD error;
};

inline void CALLBACK runEnded(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD)
{
    Run *run = (Run *)context;
    if (run == nullptr)
    {
        return;
    }
    if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
    {
        run->error = ((WINHTTP_ASYNC_RESULT *)info)->dwError;
        SetEvent(run->ended);
    }
    else if (status == WINHTTP_CALLBACK_STATUS_GETPROXYFORURL_COMPLETE)
    {
        SetEvent(run->ended);
    }
}

#define OOSOCKETS_WINHTTP(name) \
    decltype(&::name) p##name = (decltype(&::name))(void *)GetProcAddress(dll, #name)

// script nullptr: none is named; detect: the network is asked first. unknown:
// WinHTTP does not take the URL's scheme (ftp).
inline bool runScript(HMODULE dll, const wchar_t *script, bool detect, const std::string &url, int ms, ProxyAnswer &out, bool &unknown)
{
    unknown = false;
    OOSOCKETS_WINHTTP(WinHttpOpen);
    OOSOCKETS_WINHTTP(WinHttpCloseHandle);
    OOSOCKETS_WINHTTP(WinHttpSetStatusCallback);
    OOSOCKETS_WINHTTP(WinHttpCreateProxyResolver);
    OOSOCKETS_WINHTTP(WinHttpGetProxyForUrlEx);
    OOSOCKETS_WINHTTP(WinHttpGetProxyResult);
    OOSOCKETS_WINHTTP(WinHttpFreeProxyResult);
    if (!pWinHttpOpen || !pWinHttpCloseHandle || !pWinHttpSetStatusCallback || !pWinHttpCreateProxyResolver ||
        !pWinHttpGetProxyForUrlEx || !pWinHttpGetProxyResult || !pWinHttpFreeProxyResult)
    {
        return false;                  // before Windows 8
    }
    HINTERNET session = pWinHttpOpen(L"ooSockets", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC);
    if (session == nullptr)
    {
        return false;
    }
    bool ok = false;
    HINTERNET resolver = nullptr;
    pWinHttpSetStatusCallback(session, runEnded,
                              WINHTTP_CALLBACK_FLAG_REQUEST_ERROR | WINHTTP_CALLBACK_FLAG_GETPROXYFORURL_COMPLETE, 0);
    if (pWinHttpCreateProxyResolver(session, &resolver) == ERROR_SUCCESS)
    {
        std::wstring wurl(url.begin(), url.end());         // ASCII
        WINHTTP_AUTOPROXY_OPTIONS options;
        memset(&options, 0, sizeof(options));
        if (script != nullptr)
        {
            options.dwFlags |= WINHTTP_AUTOPROXY_CONFIG_URL;
            options.lpszAutoConfigUrl = script;
        }
        if (detect)
        {
            options.dwFlags |= WINHTTP_AUTOPROXY_AUTO_DETECT;
            options.dwAutoDetectFlags = WINHTTP_AUTO_DETECT_TYPE_DHCP | WINHTTP_AUTO_DETECT_TYPE_DNS_A;
        }
        Run *run = new Run;
        run->ended = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        run->error = 0;
        DWORD rc = pWinHttpGetProxyForUrlEx(resolver, wurl.c_str(), &options, (DWORD_PTR)run);
        unknown = rc == ERROR_WINHTTP_UNRECOGNIZED_SCHEME || rc == ERROR_WINHTTP_INVALID_URL || rc == ERROR_INVALID_PARAMETER;
        bool over = true;
        if (rc == ERROR_IO_PENDING)
        {
            over = WaitForSingleObject(run->ended, (DWORD)ms) == WAIT_OBJECT_0;
            unknown = over && (run->error == ERROR_WINHTTP_UNRECOGNIZED_SCHEME || run->error == ERROR_WINHTTP_INVALID_URL);
            WINHTTP_PROXY_RESULT result;
            memset(&result, 0, sizeof(result));
            if (over && run->error == 0 && pWinHttpGetProxyResult(resolver, &result) == ERROR_SUCCESS)
            {
                ok = true;
                for (DWORD i = 0; i < result.cEntries; i++)
                {
                    const WINHTTP_PROXY_RESULT_ENTRY &e = result.pEntries[i];
                    if (!e.fProxy)
                    {
                        out.push_back("direct");
                        continue;
                    }
                    // only a script's: "SOCKS" there is SOCKS4 (Chromium, Firefox)
                    const char *kind = e.ProxyScheme == INTERNET_SCHEME_SOCKS ? "socks4"
                                     : e.ProxyScheme == INTERNET_SCHEME_HTTPS ? "https" : "http";
                    out.push_back(std::string(kind) + " " + narrow(e.pwszProxy) + " " + std::to_string((int)e.ProxyPort));
                }
                pWinHttpFreeProxyResult(&result);
            }
        }
        if (over)
        {
            CloseHandle(run->ended);
            delete run;
        }
        pWinHttpCloseHandle(resolver);
    }
    pWinHttpCloseHandle(session);
    return ok;
}

} // namespace sysproxy

inline ProxyAnswer systemProxy(const std::string &url, int ms, bool discover)
{
    using namespace sysproxy;
    wchar_t path[MAX_PATH + 16];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
    {
        return ProxyAnswer(1, "NONE");
    }
    wcscat(path, L"\\winhttp.dll");
    HMODULE dll = LoadLibraryW(path);              // never freed
    if (dll == nullptr)
    {
        return ProxyAnswer(1, "NONE");
    }
    OOSOCKETS_WINHTTP(WinHttpGetIEProxyConfigForCurrentUser);
    OOSOCKETS_WINHTTP(WinHttpGetDefaultProxyConfiguration);
    ProxyAnswer out;
    std::string proxies, bypass;
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG user;
    memset(&user, 0, sizeof(user));
    if (pWinHttpGetIEProxyConfigForCurrentUser != nullptr && pWinHttpGetIEProxyConfigForCurrentUser(&user))
    {
        const wchar_t *script = user.lpszAutoConfigUrl;
        if (script != nullptr && *script == 0)
        {
            script = nullptr;
        }
        bool detect = discover && user.fAutoDetect;
        if (script != nullptr || detect)
        {
            out.push_back("LIST");
            bool unknown;
            bool ran = runScript(dll, script, detect, url, ms, out, unknown);
            if (!ran && unknown && url.compare(0, 4, "ftp:") == 0)
            {
                ran = runScript(dll, script, detect, "https" + url.substr(3), ms, out, unknown);
            }
            if (!ran)
            {
                out.clear();
            }
        }
        proxies = narrow(user.lpszProxy);
        bypass = narrow(user.lpszProxyBypass);
        if (user.lpszAutoConfigUrl != nullptr) { GlobalFree(user.lpszAutoConfigUrl); }
        if (user.lpszProxy != nullptr) { GlobalFree(user.lpszProxy); }
        if (user.lpszProxyBypass != nullptr) { GlobalFree(user.lpszProxyBypass); }
    }
    if (!out.empty())
    {
        return out;
    }
    // A service has no user's settings: the machine's ("netsh winhttp").
    WINHTTP_PROXY_INFO machine;
    memset(&machine, 0, sizeof(machine));
    if (proxies.empty() && pWinHttpGetDefaultProxyConfiguration != nullptr &&
        pWinHttpGetDefaultProxyConfiguration(&machine))
    {
        if (machine.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY)
        {
            proxies = narrow(machine.lpszProxy);
            bypass = narrow(machine.lpszProxyBypass);
        }
        if (machine.lpszProxy != nullptr) { GlobalFree(machine.lpszProxy); }
        if (machine.lpszProxyBypass != nullptr) { GlobalFree(machine.lpszProxyBypass); }
    }
    if (proxies.empty())
    {
        return ProxyAnswer(1, "NONE");
    }
    out.push_back("SETTINGS");
    out.push_back(proxies);
    out.push_back(bypass);
    return out;
}

#undef OOSOCKETS_WINHTTP

#elif defined(__APPLE__)

#include <CFNetwork/CFNetwork.h>
#include <dlfcn.h>

namespace sysproxy
{

struct Net
{
    decltype(&::CFNetworkCopySystemProxySettings) settings;
    decltype(&::CFNetworkCopyProxiesForURL) proxies;
    decltype(&::CFNetworkExecuteProxyAutoConfigurationURL) run;
    void *lib;

    Net()
    {
        lib = dlopen("/System/Library/Frameworks/CFNetwork.framework/CFNetwork", RTLD_NOW);
        settings = lib ? (decltype(settings))dlsym(lib, "CFNetworkCopySystemProxySettings") : nullptr;
        proxies = lib ? (decltype(proxies))dlsym(lib, "CFNetworkCopyProxiesForURL") : nullptr;
        run = lib ? (decltype(run))dlsym(lib, "CFNetworkExecuteProxyAutoConfigurationURL") : nullptr;
    }

    bool ok() const { return settings != nullptr && proxies != nullptr && run != nullptr; }

    // One of CFNetwork's constants, by its name; nullptr if it has none.
    CFStringRef name(const char *constant) const
    {
        const CFStringRef *p = (const CFStringRef *)dlsym(lib, constant);
        return p != nullptr ? *p : nullptr;
    }

    CFTypeRef value(CFDictionaryRef d, const char *key) const
    {
        CFStringRef k = name(key);
        return k != nullptr ? CFDictionaryGetValue(d, k) : nullptr;
    }

    bool is(CFDictionaryRef d, const char *type) const
    {
        CFTypeRef v = value(d, "kCFProxyTypeKey");
        CFStringRef t = name(type);
        return v != nullptr && t != nullptr && CFEqual(v, t);
    }
};

inline std::string text(CFTypeRef t)
{
    char buf[2048];
    if (t == nullptr || CFGetTypeID(t) != CFStringGetTypeID() ||
        !CFStringGetCString((CFStringRef)t, buf, sizeof(buf), kCFStringEncodingUTF8))
    {
        return "";
    }
    return buf;
}

// The entries of a list of CFNetwork's, but its scripts. A SOCKS proxy is
// "socks4" if a script gave it (its "SOCKS" is SOCKS4 for the browsers),
// "socks" if the settings did (SOCKS5, the only one macOS knows).
inline void entries(const Net &net, CFArrayRef list, ProxyAnswer &out, bool fromScript)
{
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++)
    {
        CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
        if (net.is(d, "kCFProxyTypeNone"))
        {
            out.push_back("direct");
            continue;
        }
        // kCFProxyTypeHTTPS: an HTTP proxy, for https:// URLs. A script's
        // "HTTPS h:p" (TLS to the proxy) does not come at all (measured, macOS 15).
        // kCFProxyTypeFTP: the settings' FTP proxy, which comes twice, first as
        // an HTTP one, which it is. (macOS 15 keeps one that is set, but leaves it
        // out of what CFNetworkCopySystemProxySettings gives: measured, v89b.)
        bool http = net.is(d, "kCFProxyTypeHTTP") || net.is(d, "kCFProxyTypeHTTPS") || net.is(d, "kCFProxyTypeFTP");
        if (!http && !net.is(d, "kCFProxyTypeSOCKS"))
        {
            continue;
        }
        std::string host = text(net.value(d, "kCFProxyHostNameKey"));
        CFTypeRef n = net.value(d, "kCFProxyPortNumberKey");
        int port = 0;
        if (n != nullptr && CFGetTypeID(n) == CFNumberGetTypeID())
        {
            CFNumberGetValue((CFNumberRef)n, kCFNumberIntType, &port);
        }
        if (!host.empty())
        {
            std::string proxy = std::string(http ? "http " : fromScript ? "socks4 " : "socks ") + host + " " + std::to_string(port);
            if (out.empty() || out.back() != proxy)
            {
                out.push_back(proxy);
            }
        }
    }
}

struct Run
{
    CFArrayRef list;
    bool ended;
};

inline void runEnded(void *client, CFArrayRef list, CFErrorRef)
{
    Run *run = (Run *)client;
    run->list = list != nullptr ? (CFArrayRef)CFRetain(list) : nullptr;
    run->ended = true;
    CFRunLoopStop(CFRunLoopGetCurrent());
}

inline bool runScript(const Net &net, CFURLRef script, CFURLRef url, int ms, ProxyAnswer &out)
{
    Run run = {nullptr, false};
    CFStreamClientContext context = {0, &run, nullptr, nullptr, nullptr};
    CFRunLoopSourceRef source = net.run(script, url, runEnded, &context);
    if (source == nullptr)
    {
        return false;
    }
    CFStringRef mode = CFSTR("ooSockets");
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, mode);
    CFAbsoluteTime end = CFAbsoluteTimeGetCurrent() + ms / 1000.0;
    while (!run.ended)
    {
        CFTimeInterval left = end - CFAbsoluteTimeGetCurrent();
        if (left <= 0)
        {
            break;
        }
        CFRunLoopRunInMode(mode, left, true);
    }
    CFRunLoopRemoveSource(CFRunLoopGetCurrent(), source, mode);
    CFRunLoopSourceInvalidate(source);             // it says nothing more
    CFRelease(source);
    if (run.list == nullptr)
    {
        return false;
    }
    entries(net, run.list, out, true);
    CFRelease(run.list);
    return true;
}

} // namespace sysproxy

inline ProxyAnswer systemProxy(const std::string &url, int ms, bool discover)
{
    using namespace sysproxy;
    static const Net net;
    ProxyAnswer out(1, "NONE");
    CFDictionaryRef settings = net.ok() ? net.settings() : nullptr;
    if (settings == nullptr)
    {
        return out;
    }
    CFURLRef target = CFURLCreateWithBytes(nullptr, (const UInt8 *)url.data(), (CFIndex)url.size(),
                                           kCFStringEncodingUTF8, nullptr);
    CFArrayRef list = target != nullptr ? net.proxies(target, settings) : nullptr;
    bool script = false;
    if (list != nullptr)
    {
        // With discovery on, the script is the one the network is asked for, and
        // the settings have its URL ("http://wpad/wpad.dat") as if it were theirs.
        int found = 0;
        CFTypeRef on = net.value(settings, "kCFNetworkProxiesProxyAutoDiscoveryEnable");
        if (on != nullptr && CFGetTypeID(on) == CFNumberGetTypeID())
        {
            CFNumberGetValue((CFNumberRef)on, kCFNumberIntType, &found);
        }
        out[0] = "LIST";
        for (CFIndex i = 0; i < CFArrayGetCount(list); i++)
        {
            CFDictionaryRef d = (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
            if (!net.is(d, "kCFProxyTypeAutoConfigurationURL"))
            {
                continue;
            }
            script = true;
            CFTypeRef where = net.value(d, "kCFProxyAutoConfigurationURLKey");
            if (where == nullptr || CFGetTypeID(where) != CFURLGetTypeID() ||
                (found != 0 && !discover))
            {
                continue;
            }
            if (runScript(net, (CFURLRef)where, target, ms, out))
            {
                break;
            }
        }
        if (out.size() == 1)
        {
            entries(net, list, out, false);
        }
        CFRelease(list);
    }
    if (target != nullptr)
    {
        CFRelease(target);
    }
    CFRelease(settings);
    // no FTP proxy: the HTTPS one
    bool direct = true;
    for (size_t i = 1; i < out.size(); i++)
    {
        direct = direct && out[i] == "direct";
    }
    if (direct && !script && url.compare(0, 4, "ftp:") == 0)
    {
        return systemProxy("https" + url.substr(3), ms, discover);
    }
    return out;
}

#else

// The other Unix systems have no settings of the system's own: the desktops
// have them (Rony, 22/12/2026: read by us, as Chromium does, not by libproxy,
// whose versions differ; Chromium's proxy_config_service_linux.cc). Which
// desktop, XDG_CURRENT_DESKTOP says: without one (a service, cron), none.
// GNOME, and those that keep its settings: GSettings, libgio, loaded when first
// asked. KDE Plasma 5 and 6: the file kioslaverc.

#include <dlfcn.h>
#include <stdlib.h>
#include <fstream>
#include <map>

namespace sysproxy
{

inline std::string environment(const char *name)
{
    const char *v = getenv(name);
    return v != nullptr ? v : "";
}

inline std::string trimmed(const std::string &s)
{
    size_t from = s.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? "" : s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

// 'G', GNOME's settings; 'K', KDE's; 0, none known.
inline char desktop()
{
    std::string all = environment("XDG_CURRENT_DESKTOP") + ":";
    size_t from = 0, colon;
    while ((colon = all.find(':', from)) != std::string::npos)
    {
        std::string name = all.substr(from, colon - from);
        from = colon + 1;
        if (name == "KDE")
        {
            return 'K';
        }
        for (const char *g : {"GNOME", "Unity", "X-Cinnamon", "Cinnamon", "Deepin", "DDE", "Pantheon", "UKUI", "COSMIC", "MATE"})
        {
            if (name == g)
            {
                return 'G';
            }
        }
    }
    return 0;
}

// The part of GIO that reads settings, its types all pointers here (no header
// of GLib's to build). g_settings_new and the reading of a key that a schema
// has not end the program: each is asked for first.
struct Gio
{
    void *(*sourceDefault)();
    void *(*sourceLookup)(void *, const char *, int);
    int (*hasKey)(void *, const char *);
    void *(*settingsNew)(void *, void *, const char *);
    char *(*getString)(void *, const char *);
    int (*getInt)(void *, const char *);
    int (*getBoolean)(void *, const char *);
    char **(*getStrings)(void *, const char *);
    void (*strfreev)(char **);
    void (*free)(void *);
    void (*unref)(void *);
    void (*schemaUnref)(void *);
    bool ok;

    template <typename F> void find(void *lib, F &f, const char *name)
    {
        f = lib != nullptr ? (F)dlsym(lib, name) : nullptr;
        ok = ok && f != nullptr;
    }

    Gio() : ok(true)
    {
        void *lib = nullptr;                       // never closed
        // OpenBSD's has a number of its own; NetBSD's packages are not looked in
        for (const char *name : {"libgio-2.0.so.0", "libgio-2.0.so", "/usr/pkg/lib/libgio-2.0.so.0"})
        {
            if (lib == nullptr)
            {
                lib = dlopen(name, RTLD_LAZY | RTLD_LOCAL);
            }
        }
        find(lib, sourceDefault, "g_settings_schema_source_get_default");
        find(lib, sourceLookup, "g_settings_schema_source_lookup");
        find(lib, hasKey, "g_settings_schema_has_key");
        find(lib, settingsNew, "g_settings_new_full");
        find(lib, getString, "g_settings_get_string");
        find(lib, getInt, "g_settings_get_int");
        find(lib, getBoolean, "g_settings_get_boolean");
        find(lib, getStrings, "g_settings_get_strv");
        find(lib, strfreev, "g_strfreev");
        find(lib, free, "g_free");
        find(lib, unref, "g_object_unref");
        find(lib, schemaUnref, "g_settings_schema_unref");
    }
};

// One of GNOME's groups of settings; what it has not is "", 0, false.
class GnomeSettings
{
public:
    GnomeSettings(const Gio &g, const char *id) : gio(g), schema(nullptr), settings(nullptr)
    {
        void *source = gio.sourceDefault();
        schema = source != nullptr ? gio.sourceLookup(source, id, 1) : nullptr;
        settings = schema != nullptr ? gio.settingsNew(schema, nullptr, nullptr) : nullptr;
    }
    ~GnomeSettings()
    {
        if (settings != nullptr) { gio.unref(settings); }
        if (schema != nullptr) { gio.schemaUnref(schema); }
    }
    GnomeSettings(const GnomeSettings &) = delete;
    GnomeSettings &operator=(const GnomeSettings &) = delete;

    bool has(const char *key) const { return settings != nullptr && gio.hasKey(schema, key); }
    std::string text(const char *key) const
    {
        char *v = has(key) ? gio.getString(settings, key) : nullptr;
        std::string s = v != nullptr ? v : "";
        gio.free(v);
        return trimmed(s);
    }
    bool on(const char *key) const { return has(key) && gio.getBoolean(settings, key); }
    std::string list(const char *key) const
    {
        char **v = has(key) ? gio.getStrings(settings, key) : nullptr;
        std::string s;
        for (char **p = v; p != nullptr && *p != nullptr; p++)
        {
            s += (s.empty() ? "" : ",") + std::string(*p);
        }
        if (v != nullptr) { gio.strfreev(v); }
        return s;
    }
    // host and port; port 0: none
    std::string proxy() const
    {
        std::string host = text("host");
        int port = has("port") ? gio.getInt(settings, "port") : 0;
        return host.empty() || port == 0 ? host : host + " " + std::to_string(port);
    }

private:
    const Gio &gio;
    void *schema;
    void *settings;
};

// A script's address, or, if there is none, that the network be asked for one.
inline ProxyAnswer script(const std::string &address, bool discover)
{
    if (!address.empty())
    {
        return ProxyAnswer({"SCRIPT", address});
    }
    return ProxyAnswer(1, discover ? "DISCOVER" : "NONE");
}

inline ProxyAnswer gnomeProxy(bool discover)
{
    static const Gio gio;
    ProxyAnswer none(1, "NONE");
    if (!gio.ok)
    {
        return none;
    }
    // "none"; "auto", a script, named (autoconfig-url) or for the network to
    // name; "manual"
    GnomeSettings all(gio, "org.gnome.system.proxy");
    std::string mode = all.text("mode");
    if (mode == "auto")
    {
        return script(all.text("autoconfig-url"), discover);
    }
    if (mode != "manual")
    {
        return none;
    }
    GnomeSettings http(gio, "org.gnome.system.proxy.http");
    GnomeSettings https(gio, "org.gnome.system.proxy.https");
    GnomeSettings ftp(gio, "org.gnome.system.proxy.ftp");
    GnomeSettings socks(gio, "org.gnome.system.proxy.socks");
    // (use-same-proxy and http's "enabled" are not used, says the schema)
    ProxyAnswer out = {"DESKTOP", http.proxy(), https.proxy(), ftp.proxy(), socks.proxy(), all.list("ignore-hosts"), "0"};
    if (http.on("use-authentication"))             // the HTTP proxy's, for http:// alone
    {
        out.push_back(http.text("authentication-user"));
        out.push_back(http.text("authentication-password"));
    }
    return out;
}

// The group "Proxy Settings" of one of KDE's files; what is there already, of
// a file that comes first, stays.
inline void readKde(const std::string &path, std::map<std::string, std::string> &keys)
{
    std::ifstream f(path.c_str());
    std::string line;
    bool ours = false;
    while (std::getline(f, line))
    {
        line = trimmed(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        if (line[0] == '[')
        {
            // "[Proxy Settings]", or with "[$i]" after it; not a group inside it
            ours = line == "[Proxy Settings]" || line.compare(0, 18, "[Proxy Settings][$") == 0;
            continue;
        }
        size_t eq = line.find('=');
        if (!ours || eq == std::string::npos)
        {
            continue;
        }
        std::string key = line.substr(0, eq);
        key = trimmed(key.substr(0, key.find('[')));      // "key[$e]"
        keys.insert(std::make_pair(key, trimmed(line.substr(eq + 1))));
    }
}

inline ProxyAnswer kdeProxy(bool discover)
{
    std::map<std::string, std::string> keys;
    std::string dir = environment("XDG_CONFIG_HOME");
    if (dir.empty() && !environment("HOME").empty())
    {
        dir = environment("HOME") + "/.config";
    }
    if (!dir.empty())
    {
        readKde(dir + "/kioslaverc", keys);
    }
    std::string dirs = environment("XDG_CONFIG_DIRS");
    dirs = (dirs.empty() ? "/etc/xdg" : dirs) + ":";
    size_t from = 0, colon;
    while ((colon = dirs.find(':', from)) != std::string::npos)
    {
        if (colon > from)
        {
            readKde(dirs.substr(from, colon - from) + "/kioslaverc", keys);
        }
        from = colon + 1;
    }
    // 1, proxies; 4, the names of the environment's variables that have them;
    // 0, none; 2 and 3, a script, named or for the network to name
    std::string type = keys["ProxyType"];
    if (type == "2" || type == "3")
    {
        return script(type == "2" ? keys["Proxy Config Script"] : "", discover);
    }
    if (type != "1" && type != "4")
    {
        return ProxyAnswer(1, "NONE");
    }
    ProxyAnswer out(1, "DESKTOP");
    for (const char *name : {"httpProxy", "httpsProxy", "ftpProxy", "socksProxy", "NoProxyFor"})
    {
        std::string v = keys[name];
        if (type == "4")
        {
            v = v.empty() ? "" : trimmed(environment(v.c_str()));
        }
        out.push_back(v.compare(0, 3, "//:") == 0 ? "" : v);     // KDE's way to write none
    }
    std::string reversed = keys["ReversedException"];
    out.push_back(reversed == "true" || atoi(reversed.c_str()) != 0 ? "1" : "0");
    return out;
}

} // namespace sysproxy

inline ProxyAnswer systemProxy(const std::string &, int, bool discover)
{
    switch (sysproxy::desktop())
    {
        case 'G': return sysproxy::gnomeProxy(discover);
        case 'K': return sysproxy::kdeProxy(discover);
        default:  return ProxyAnswer(1, "NONE");
    }
}

#endif

#endif
