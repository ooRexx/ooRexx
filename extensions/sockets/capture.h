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
 * capture.h: the TCP and UDP packets that arrive, for a RawSocket, where the
 * system gives a raw socket none (all but Linux), or only those that no other
 * socket takes (Windows). Included by oosockets.cpp, once, in "RawSocket".
 *
 * Where they come from (measured: branches p12-capture-probe and
 * rcvall-receiver-probe, probes/capture/README.md):
 *
 * - macOS and the BSDs: BPF, a device for each interface. It gives link
 *   frames, fragments as fragments, and what the machine sends too.
 * - Solaris and illumos: ipnet, through libdlpi, a handle for each interface:
 *   IP packets, fragments as fragments, in both directions.
 * - Windows: SIO_RCVALL on a raw socket for each interface. What arrives
 *   comes whole; IPv6 without its header. The firewall counts.
 * - Linux, only to run this code in a test (OOSOCKETS_RAW_CAPTURE): PF_PACKET.
 *
 * What a program gets is made the same as a raw socket of Linux gives it:
 * the packets for this machine, each once, whole. So: only what is sent to
 * an address of this machine, or to a group or to everybody by another; what the
 * machine sends to itself, only as it is seen on one interface; fragments put
 * together, within FRAGMENT_SECONDS, FRAGMENT_DATAGRAMS and FRAGMENT_BYTES.
 *
 * What the machine itself sends to a group or to everybody arrives once (Linux:
 * a broadcast always, to a group if the machine is in it on the interface it
 * leaves by). Each system shows it its own way (measured: branch
 * own-multicast-probe, probes/capture/OWN.md), so (OWN_...):
 *
 * - macOS, DragonFly: the copy that comes back is what the system gives its
 *   own sockets, and only it is seen (BIOCSSEESENT 0): it arrives.
 * - Solaris, illumos: seen as it goes, and the same again if it comes back:
 *   the second arrives (or the one, with a hop limit of 0).
 * - FreeBSD, NetBSD, OpenBSD, Windows, Linux's PF_PACKET: what goes is seen,
 *   but not always what comes back (Windows: often twice, broadcasts on every
 *   interface): it arrives once, if it is a broadcast or the machine is in the
 *   group on that interface (member()).
 *
 * Who receives reads the interfaces, under mu, into one queue; nobody reads
 * while nobody receives, and then the system's own buffers keep what comes
 * (and drop what does not fit), as a socket's.
 */

#ifndef OOSOCKETS_CAPTURE_H
#define OOSOCKETS_CAPTURE_H

#if defined(_WIN32)
  #ifndef SIO_RCVALL
    #define SIO_RCVALL _WSAIOW(IOC_VENDOR, 1)
  #endif
#elif defined(__sun)
  #include <dlfcn.h>
  #include <libdlpi.h>
#elif defined(__linux__)
  #include <netpacket/packet.h>
  #include <net/ethernet.h>
#else
  #include <sys/time.h>
  #include <net/bpf.h>
  #include <net/if_dl.h>
#endif

#if defined(__APPLE__) || defined(__DragonFly__)
  #define OWN_COMES_BACK 1
#elif defined(__sun)
  #define OWN_TWICE 1
#else
  #define OWN_BY_MEMBERSHIP 1
  #if !defined(_WIN32) && !defined(__FreeBSD__)
    #define OWN_MEMBERSHIP_BY_ECHO 1     // no list of the groups joined
  #endif
#endif

// The Internet checksum, not complemented (oosockets.cpp, "RawSocket").
static unsigned long rawAdd(const unsigned char *p, size_t n, unsigned long sum);
#ifdef _WIN32
static long rawReceive6(sock_t fd, char *buf, size_t size, int flags, struct sockaddr_storage &from,
                        socklen_type &fromLen, Dest &dest, int &hops);
#endif

// A packet that arrived: over IPv4 with its header, as on the wire; over
// IPv6 without it.
struct CapturedPacket
{
    std::string bytes;
    struct sockaddr_storage from;
    Dest dest;
    int hops = -1;
};

class RawCapture
{
public:
    // only: the one address to receive for (an adopted socket that is bound
    // to one); nullptr: all.
    RawCapture(int protocol, int family, const struct sockaddr *only)
        : protocol(protocol), six(family == AF_INET6)
    {
        if (only != nullptr)
        {
            onlyTo = addressBytes(only);
        }
        std::lock_guard<std::mutex> guard(mu);
        scan();
    }

    ~RawCapture()
    {
        for (Port &p : ports)
        {
            closePort(p);
        }
    }

    // Reads what has arrived. false: nothing can be captured, and why.
    bool pump(int &err, std::string &text)
    {
        std::lock_guard<std::mutex> guard(mu);
        if (Clock::now() >= nextScan)
        {
            scan();
        }
        for (size_t i = 0; i < ports.size();)
        {
            if (readPort(ports[i]))
            {
                i++;
            }
            else                             // the interface has gone
            {
                closePort(ports[i]);
                ports.erase(ports.begin() + i);
            }
        }
        if (queue.empty() && ports.empty() && openErr != 0)
        {
            err = openErr;
            text = openText;
            return false;
        }
        return true;
    }

    // The next packet that keep wants; those before it go. Not taken: it
    // stays the next.
    template <typename Keep> bool next(Keep keep, bool take, CapturedPacket &out)
    {
        std::lock_guard<std::mutex> guard(mu);
        while (!queue.empty())
        {
            if (keep(queue.front().from))
            {
                if (take)
                {
                    queued -= queue.front().bytes.size();
                    out = std::move(queue.front());
                    queue.pop_front();
                }
                else
                {
                    out = queue.front();
                }
                return true;
            }
            queued -= queue.front().bytes.size();
            queue.pop_front();
        }
        return false;
    }

    // What to wait on.
    std::vector<sock_t> handles()
    {
        std::lock_guard<std::mutex> guard(mu);
        std::vector<sock_t> all;
        for (const Port &p : ports)
        {
            all.push_back(p.fd);
        }
        return all;
    }

private:
    static const int FRAGMENT_SECONDS = 30;      // Linux's ipfrag_time
    static const size_t FRAGMENT_DATAGRAMS = 64;
    static const size_t FRAGMENT_BYTES = 4 << 20;  // Linux's ipfrag_high_thresh
    static const size_t QUEUE_BYTES = 1 << 20;
    static const int SCAN_MS = 1000;             // how often the interfaces are looked at
    static const int READS = 64;                 // at most, of one interface in a pump
    static const int OWN_MS = 1000;              // the machine's own copies of one packet: within
    static const size_t OWN_PACKETS = 1024;      // ... and of so many at a time
    static const int MEMBER_MS = 100;            // what member() says, for so long
    static const int ECHO_MS = 20;               // what member() waits for its echo

    struct Port
    {
        sock_t fd = BAD_SOCKET;
        std::string name;                        // the interface; Windows: its address
        unsigned index = 0;
        bool loopback = false;
        size_t link = 0;                         // BPF: the link header's length
        size_t size = 0;                         // ... and its buffer's
        int protocol = 0;                        // Windows: the socket's
#ifdef __sun
        dlpi_handle_t dlpi = nullptr;
#endif
    };

    struct Local                                 // an address of this machine
    {
        std::string bytes;
        unsigned index;
        bool loopback;
        std::string broadcast;
    };

    struct Wanted                                // an interface to capture on
    {
        std::string name;
        unsigned index;
        bool loopback;
        struct sockaddr_storage address;
    };

    struct Fragments
    {
        Clock::time_point born;
        std::map<size_t, std::string> parts;     // by offset
        size_t total = 0;                        // 0: the last has not come
        size_t held = 0;
        bool bad = false;                        // they overlap: the rest goes too (RFC 5722)
        std::string header;                      // IPv4: the first's
        int next = -1;                           // IPv6: what the first says comes after
        int hops = -1;
    };

    const int protocol;
    const bool six;
    std::string onlyTo;
    std::mutex mu;
    std::vector<Port> ports;
    std::vector<Local> locals;
    std::vector<std::string> useless;            // interfaces of a kind of link not known here
    std::deque<CapturedPacket> queue;
    size_t queued = 0;
    std::map<std::string, Fragments> pending;
    size_t pendingBytes = 0;
    Clock::time_point nextScan;
    std::map<std::string, Clock::time_point> own;   // the machine's own, by ownKey()
    std::map<std::string, std::pair<Clock::time_point, bool>> groups;   // member(), by group and index
    int openErr = 0;
    std::string openText;
    std::vector<char> buffer;

    static std::string addressBytes(const struct sockaddr *a)
    {
        if (a->sa_family == AF_INET6)
        {
            std::string b((const char *)&((const struct sockaddr_in6 *)a)->sin6_addr, 16);
            return withoutScope(b);
        }
        return std::string((const char *)&((const struct sockaddr_in *)a)->sin_addr, 4);
    }

    // The BSDs keep a link-local address's interface inside it.
    static std::string withoutScope(std::string b)
    {
        if (b.size() == 16 && (unsigned char)b[0] == 0xfe && ((unsigned char)b[1] & 0xc0) == 0x80)
        {
            b[2] = b[3] = 0;
        }
        return b;
    }

    void failed(int err, const std::string &text)
    {
        if (openErr == 0)
        {
            openErr = err;
            openText = text;
        }
    }

    /* ---- the interfaces -------------------------------------------------- */

    // Those that are up and have an address of the family, and every address.
    void interfaces(std::vector<Wanted> &wanted)
    {
        locals.clear();
        int family = six ? AF_INET6 : AF_INET;
#ifdef _WIN32
        ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG size = 16384;
        std::vector<char> buf(size);
        ULONG rc = GetAdaptersAddresses(family, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
        if (rc == ERROR_BUFFER_OVERFLOW)
        {
            buf.resize(size);
            rc = GetAdaptersAddresses(family, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
        }
        if (rc != NO_ERROR)
        {
            failed((int)rc, systemText((int)rc));
            return;
        }
        for (IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a != nullptr; a = a->Next)
        {
            if (a->OperStatus != IfOperStatusUp)
            {
                continue;
            }
            unsigned index = six ? a->Ipv6IfIndex : a->IfIndex;
            bool loop = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u != nullptr; u = u->Next)
            {
                const struct sockaddr *sa = u->Address.lpSockaddr;
                if (sa == nullptr || sa->sa_family != family)
                {
                    continue;
                }
                Local l;
                l.bytes = addressBytes(sa);
                l.index = index;
                l.loopback = loop;
                if (!six && u->OnLinkPrefixLength > 0 && u->OnLinkPrefixLength < 31)
                {
                    l.broadcast = l.bytes;
                    for (int bit = u->OnLinkPrefixLength; bit < 32; bit++)
                    {
                        l.broadcast[bit / 8] = (char)(l.broadcast[bit / 8] | 0x80 >> bit % 8);
                    }
                }
                locals.push_back(l);
                Wanted w;
                w.name = l.bytes;
                w.index = index;
                w.loopback = loop;
                memset(&w.address, 0, sizeof(w.address));
                memcpy(&w.address, sa, u->Address.iSockaddrLength);
                wanted.push_back(w);
            }
        }
#else
        struct ifaddrs *ifs = nullptr;
        if (getifaddrs(&ifs) != 0)
        {
            failed(errno, systemText(errno));
            return;
        }
        for (struct ifaddrs *a = ifs; a != nullptr; a = a->ifa_next)
        {
            if (a->ifa_addr == nullptr || a->ifa_addr->sa_family != family || (a->ifa_flags & IFF_UP) == 0)
            {
                continue;
            }
            std::string name = a->ifa_name;
            name = name.substr(0, name.find(':'));   // Solaris: net0:1, an address more of net0
            Local l;
            l.bytes = addressBytes(a->ifa_addr);
            l.index = if_nametoindex(name.c_str());
            l.loopback = (a->ifa_flags & IFF_LOOPBACK) != 0;
            if (!six && (a->ifa_flags & IFF_BROADCAST) != 0 && a->ifa_broadaddr != nullptr)
            {
                l.broadcast = std::string((const char *)&((struct sockaddr_in *)a->ifa_broadaddr)->sin_addr, 4);
            }
            locals.push_back(l);
            bool known = false;
            for (const Wanted &w : wanted)
            {
                known = known || w.name == name;
            }
            if (!known)
            {
                Wanted w;
                w.name = name;
                w.index = l.index;
                w.loopback = l.loopback;
                memset(&w.address, 0, sizeof(w.address));
                wanted.push_back(w);
            }
        }
        freeifaddrs(ifs);
#endif
    }

    // Captures on the interfaces there are now: those that have come since
    // the last time, and no more on those that have gone.
    void scan()
    {
        nextScan = Clock::now() + std::chrono::milliseconds((int)SCAN_MS);
        openErr = 0;
        std::vector<Wanted> wanted;
        interfaces(wanted);
        if (openErr != 0)
        {
            return;
        }
        for (size_t i = 0; i < ports.size();)
        {
            bool stays = false;
            for (const Wanted &w : wanted)
            {
                stays = stays || (w.name == ports[i].name && w.index == ports[i].index);
            }
            if (stays)
            {
                i++;
            }
            else
            {
                closePort(ports[i]);
                ports.erase(ports.begin() + i);
            }
        }
        for (const Wanted &w : wanted)
        {
            bool has = std::find(useless.begin(), useless.end(), w.name) != useless.end();
            for (const Port &p : ports)
            {
                has = has || p.index == w.index;     // Windows: by another of its addresses
            }
            if (has)
            {
                continue;
            }
            Port p;
            p.name = w.name;
            p.index = w.index;
            p.loopback = w.loopback;
            if (openPort(p, w))
            {
                ports.push_back(p);
            }
        }
    }

    const Local *localOf(const std::string &bytes) const
    {
        for (const Local &l : locals)
        {
            if (l.bytes == bytes)
            {
                return &l;
            }
        }
        return nullptr;
    }

    bool toEverybody(const std::string &to) const
    {
        if (six)
        {
            return (unsigned char)to[0] == 0xff;
        }
        if (((unsigned char)to[0] & 0xf0) == 0xe0 || to == "\xff\xff\xff\xff")
        {
            return true;
        }
        for (const Local &l : locals)
        {
            if (l.broadcast == to)
            {
                return true;
            }
        }
        return false;
    }

    enum Arrival { NOT, ARRIVES, OWN };

    // Whether a packet seen on p is one that arrives, seen where it counts;
    // OWN: the machine's own to a group or to everybody (ownArrives decides).
    Arrival arrives(const Port &p, const std::string &from, const std::string &to) const
    {
        if (!onlyTo.empty() && to != onlyTo)
        {
            return NOT;
        }
        const Local *mine = localOf(to);
        bool ours = localOf(from) != nullptr;
#ifdef _WIN32
        // Every 127.x.y.z is this machine's, though only 127.0.0.1 is listed.
        if (!six && from[0] == 127)
        {
            ours = true;
        }
        if (!six && mine == nullptr && to[0] == 127)
        {
            return p.loopback ? ARRIVES : NOT;
        }
#endif
        if (mine == nullptr)
        {
            return !toEverybody(to) ? NOT : ours ? OWN : ARRIVES;
        }
        if (!ours)
        {
            return ARRIVES;
        }
        // From this machine to itself: on the loopback interface, but on
        // Solaris, illumos and Windows, on the one that has the address.
#if defined(_WIN32) || defined(__sun)
        return p.index == mine->index ? ARRIVES : NOT;
#else
        return p.loopback ? ARRIVES : NOT;
#endif
    }

    // What tells the copies of one packet of the machine's own: all of it but
    // the checksums, which may be filled in on one copy only.
    std::string ownKey(const unsigned char *b, size_t n, size_t header) const
    {
        std::string key((const char *)b, n);
        if (!six && n >= 20)
        {
            key[10] = key[11] = 0;
        }
        bool first = six || (n >= 8 && (get16(b + 6) & 0x1fff) == 0);
        size_t sum = header + (protocol == IPPROTO_UDP ? 6 : 16);
        if (first && sum + 2 <= n)
        {
            key[sum] = key[sum + 1] = 0;
        }
        return key;
    }

    // Whether a packet of the machine's own to a group or to everybody (b,
    // its header first, header long; Windows' IPv6: none) arrives, seen on p.
    bool ownArrives(const Port &p, const std::string &from, const std::string &to, const unsigned char *b, size_t n,
                    size_t header, int hops)
    {
#ifdef _WIN32
        const Local *source = localOf(from);     // broadcasts are seen on every interface
        if (source == nullptr || source->index != p.index)
        {
            return false;
        }
#else
        (void)from;
#endif
        Clock::time_point now = Clock::now();
        for (std::map<std::string, Clock::time_point>::iterator it = own.begin(); it != own.end();)
        {
            std::map<std::string, Clock::time_point>::iterator old = it++;
            if (now - old->second >= std::chrono::milliseconds((int)OWN_MS))
            {
                own.erase(old);
            }
        }
        if (own.size() >= OWN_PACKETS)
        {
            own.clear();
        }
        std::string key = ownKey(b, n, header);
        bool seen = own.find(key) != own.end();
#if defined(OWN_TWICE)
        if (hops == 0 || p.loopback)             // it did not go out: what is seen came back
        {
            return true;
        }
        if (!seen)
        {
            own[key] = now;
            return false;
        }
        own.erase(key);
        return true;
#else
        (void)hops;
        if (seen)
        {
            return false;
        }
        own[key] = now;
  #ifdef OWN_BY_MEMBERSHIP
        return !isGroup(to) || member(to, p);
  #else
        return true;
  #endif
#endif
    }

    bool isGroup(const std::string &to) const
    {
        return six ? (unsigned char)to[0] == 0xff : ((unsigned char)to[0] & 0xf0) == 0xe0;
    }

#ifdef OWN_BY_MEMBERSHIP
    // Whether the machine is in a group on p's interface. Asked again after
    // MEMBER_MS, not at every packet: the system may be slow to say.
    bool member(const std::string &group, const Port &p)
    {
        Clock::time_point now = Clock::now();
        std::string key = group + std::to_string(p.index);
        std::map<std::string, std::pair<Clock::time_point, bool>>::iterator it = groups.find(key);
        if (it != groups.end() && now - it->second.first < std::chrono::milliseconds((int)MEMBER_MS))
        {
            return it->second.second;
        }
        if (groups.size() >= 256)
        {
            groups.clear();
        }
        bool in = askMember(group, p);
        groups[key] = std::make_pair(now, in);
        return in;
    }

    // A link-local group's interface, which the BSDs keep inside it, out.
    static std::string plainGroup(std::string g)
    {
        if (g.size() == 16 && (unsigned char)g[0] == 0xff && ((unsigned char)g[1] & 0x0f) <= 2)
        {
            g[2] = g[3] = 0;
        }
        return g;
    }

  #if defined(_WIN32)
    bool askMember(const std::string &group, const Port &p)
    {
        ULONG flags = GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_DNS_SERVER;
        ULONG size = 16384;
        std::vector<char> buf(size);
        ULONG rc = GetAdaptersAddresses(six ? AF_INET6 : AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
        if (rc == ERROR_BUFFER_OVERFLOW)
        {
            buf.resize(size);
            rc = GetAdaptersAddresses(six ? AF_INET6 : AF_INET, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
        }
        for (IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)buf.data(); rc == NO_ERROR && a != nullptr; a = a->Next)
        {
            if ((six ? a->Ipv6IfIndex : a->IfIndex) != p.index)
            {
                continue;
            }
            for (IP_ADAPTER_MULTICAST_ADDRESS *m = a->FirstMulticastAddress; m != nullptr; m = m->Next)
            {
                if (m->Address.lpSockaddr != nullptr && m->Address.lpSockaddr->sa_family == (six ? AF_INET6 : AF_INET)
                    && addressBytes(m->Address.lpSockaddr) == group)
                {
                    return true;
                }
            }
        }
        return false;
    }
  #elif !defined(OWN_MEMBERSHIP_BY_ECHO)
    bool askMember(const std::string &group, const Port &p)
    {
        struct ifmaddrs *all = nullptr;
        if (getifmaddrs(&all) != 0)
        {
            return false;
        }
        bool in = false;
        for (struct ifmaddrs *m = all; m != nullptr && !in; m = m->ifma_next)
        {
            if (m->ifma_addr == nullptr || m->ifma_addr->sa_family != (six ? AF_INET6 : AF_INET)
                || m->ifma_name == nullptr || m->ifma_name->sa_family != AF_LINK)
            {
                continue;
            }
            std::string g = six ? std::string((const char *)&((struct sockaddr_in6 *)m->ifma_addr)->sin6_addr, 16)
                                : std::string((const char *)&((struct sockaddr_in *)m->ifma_addr)->sin_addr, 4);
            in = ((struct sockaddr_dl *)m->ifma_name)->sdl_index == p.index && plainGroup(g) == plainGroup(group);
        }
        freeifmaddrs(all);
        return in;
    }
  #else
    // NetBSD and OpenBSD tell no program the groups joined. A packet sent to
    // the group with a hop limit of 0 does not leave the machine, and comes
    // back to a raw socket only if the machine is in the group on that
    // interface (measured there and on Linux; not on FreeBSD, where it always
    // comes back). Protocol 253, for experiments: a raw socket of it elsewhere
    // on this machine may see it.
    bool askMember(const std::string &group, const Port &p)
    {
        static const int PROBE = 253;
        int family = six ? AF_INET6 : AF_INET;
        int r = socket(family, SOCK_RAW, PROBE);
        int s = socket(family, SOCK_RAW, PROBE);
        bool in = false;
        if (r >= 0 && s >= 0)
        {
            fcntl(r, F_SETFL, O_NONBLOCK);
            struct sockaddr_storage to;
            memset(&to, 0, sizeof(to));
            socklen_t toLen;
            if (six)
            {
                struct sockaddr_in6 *a = (struct sockaddr_in6 *)&to;
                a->sin6_family = AF_INET6;
                memcpy(&a->sin6_addr, group.data(), 16);
                if (((unsigned char)group[1] & 0x0f) <= 2)
                {
                    a->sin6_scope_id = p.index;
                }
                toLen = sizeof(*a);
                unsigned index = p.index;
                int zero = 0, one = 1;
                setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_IF, &index, sizeof(index));
                setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &zero, sizeof(zero));
                setsockopt(s, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, &one, sizeof(one));
            }
            else
            {
                struct sockaddr_in *a = (struct sockaddr_in *)&to;
                a->sin_family = AF_INET;
                memcpy(&a->sin_addr, group.data(), 4);
                toLen = sizeof(*a);
                struct in_addr via;
                via.s_addr = htonl(INADDR_ANY);
                for (const Local &l : locals)
                {
                    if (l.index == p.index)
                    {
                        memcpy(&via, l.bytes.data(), 4);
                        break;
                    }
                }
                unsigned char zero = 0, one = 1;     // a byte: OpenBSD wants no int
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, &via, sizeof(via));
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &zero, sizeof(zero));
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, &one, sizeof(one));
            }
            static unsigned counter = 0;
            std::string mark = "ooSockets member? " + std::to_string((unsigned long)getpid()) + " "
                               + std::to_string(++counter);
            if (sendto(s, mark.data(), mark.size(), 0, (struct sockaddr *)&to, toLen) == (ssize_t)mark.size())
            {
                Clock::time_point end = Clock::now() + std::chrono::milliseconds((int)ECHO_MS);
                while (!in && Clock::now() < end)
                {
                    struct pollfd w;
                    w.fd = r;
                    w.events = POLLIN;
                    w.revents = 0;
                    int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count();
                    if (poll(&w, 1, left < 1 ? 1 : left) <= 0)
                    {
                        break;
                    }
                    char got[512];
                    ssize_t k;
                    while (!in && (k = recv(r, got, sizeof(got), 0)) > 0)
                    {
                        in = std::string(got, (size_t)k).find(mark) != std::string::npos;
                    }
                }
            }
        }
        if (r >= 0)
        {
            close(r);
        }
        if (s >= 0)
        {
            close(s);
        }
        return in;
    }
  #endif
#endif

    /* ---- the packets ----------------------------------------------------- */

    static unsigned get16(const unsigned char *p)
    {
        return (unsigned)(p[0] << 8 | p[1]);
    }

    void address(struct sockaddr_storage &a, const std::string &bytes, unsigned index) const
    {
        memset(&a, 0, sizeof(a));
        if (six)
        {
            struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)&a;
            s6->sin6_family = AF_INET6;
            memcpy(&s6->sin6_addr, bytes.data(), 16);
            if (IN6_IS_ADDR_LINKLOCAL(&s6->sin6_addr))
            {
                s6->sin6_scope_id = index;
            }
        }
        else
        {
            struct sockaddr_in *s4 = (struct sockaddr_in *)&a;
            s4->sin_family = AF_INET;
            memcpy(&s4->sin_addr, bytes.data(), 4);
        }
    }

    void deliver(const Port &p, const std::string &from, const std::string &to, int hops, std::string bytes)
    {
        CapturedPacket c;
        address(c.from, from, p.index);
        if (six)
        {
            destSix(c.dest, to.data(), p.index);
        }
        else
        {
            destFour(c.dest, to.data(), p.index);
        }
        c.hops = hops;
        c.bytes.swap(bytes);
        queued += c.bytes.size();
        queue.push_back(std::move(c));
    }

    void forget(std::map<std::string, Fragments>::iterator it)
    {
        pendingBytes -= it->second.held;
        pending.erase(it);
    }

    // One more fragment; true if its datagram is whole: all, its data.
    bool fragment(const std::string &key, size_t offset, bool more, const unsigned char *data, size_t n,
                  const std::string &header, int next, int hops, Fragments &whole, std::string &all)
    {
        Clock::time_point now = Clock::now();
        for (std::map<std::string, Fragments>::iterator it = pending.begin(); it != pending.end();)
        {
            std::map<std::string, Fragments>::iterator old = it++;
            if (now - old->second.born >= std::chrono::seconds((int)FRAGMENT_SECONDS))
            {
                forget(old);
            }
        }
        if (n == 0 || (more && n % 8 != 0) || offset + n > 65535)
        {
            return false;
        }
        std::map<std::string, Fragments>::iterator at = pending.find(key);
        if (at == pending.end())
        {
            at = pending.insert(std::make_pair(key, Fragments())).first;
            at->second.born = now;
        }
        Fragments &f = at->second;
        if (f.bad)
        {
            return false;
        }
        std::map<size_t, std::string>::iterator after = f.parts.lower_bound(offset);
        if (after != f.parts.end() && after->first == offset && after->second.size() == n
            && memcmp(after->second.data(), data, n) == 0)
        {
            return false;                        // the same one again
        }
        bool overlaps = (after != f.parts.end() && after->first < offset + n)
                        || (f.total != 0 && (offset + n > f.total || !more));
        if (after != f.parts.begin())
        {
            std::map<size_t, std::string>::iterator before = after;
            --before;
            overlaps = overlaps || before->first + before->second.size() > offset;
        }
        if (overlaps || (!more && after != f.parts.end()))
        {
            pendingBytes -= f.held;
            f.held = 0;
            f.parts.clear();
            f.bad = true;
            return false;
        }
        f.parts[offset] = std::string((const char *)data, n);
        f.held += n + 64;                        // what keeping it costs, too
        pendingBytes += n + 64;
        if (!more)
        {
            f.total = offset + n;
        }
        if (offset == 0)
        {
            f.header = header;
            f.next = next;
            f.hops = hops;
        }
        size_t end = 0;
        if (f.total != 0)
        {
            for (const std::pair<const size_t, std::string> &part : f.parts)
            {
                if (part.first != end)
                {
                    break;
                }
                end += part.second.size();
            }
        }
        if (f.total != 0 && end == f.total)
        {
            all.reserve(end);
            for (const std::pair<const size_t, std::string> &part : f.parts)
            {
                all += part.second;
            }
            whole.header = f.header;
            whole.next = f.next;
            whole.hops = f.hops;
            forget(at);
            return true;
        }
        while (pending.size() > FRAGMENT_DATAGRAMS || pendingBytes > FRAGMENT_BYTES)
        {
            std::map<std::string, Fragments>::iterator oldest = pending.begin();
            for (std::map<std::string, Fragments>::iterator it = pending.begin(); it != pending.end(); ++it)
            {
                if (it->second.born < oldest->second.born)
                {
                    oldest = it;
                }
            }
            forget(oldest);
        }
        return false;
    }

    // An IP packet, with its header, as seen on p.
    void packet(const Port &p, const unsigned char *b, size_t n)
    {
        if (six)
        {
            packet6(p, b, n);
            return;
        }
        size_t header = n >= 20 && b[0] >> 4 == 4 ? (size_t)(b[0] & 15) * 4 : 0;
        if (header < 20 || header > n || b[9] != protocol)
        {
            return;
        }
        size_t length = get16(b + 2);
        if (length != 0)                         // 0: more than the field holds (offload)
        {
            if (length < header || length > n)
            {
                return;                          // cut short
            }
            n = length;                          // without Ethernet's padding
        }
        std::string from((const char *)b + 12, 4), to((const char *)b + 16, 4);
        Arrival a = arrives(p, from, to);
        if (a == NOT || (a == OWN && !ownArrives(p, from, to, b, n, header, b[8])))
        {
            return;
        }
        unsigned field = get16(b + 6);
        if ((field & 0x3fff) == 0)
        {
            deliver(p, from, to, b[8], std::string((const char *)b, n));
            return;
        }
        Fragments whole;
        std::string data;
        std::string key = from + to + std::string((const char *)b + 4, 2);
        if (fragment(key, (size_t)(field & 0x1fff) * 8, (field & 0x2000) != 0, b + header, n - header,
                     std::string((const char *)b, header), -1, b[8], whole, data)
            && whole.header.size() + data.size() <= 65535)
        {
            whole.header[6] = whole.header[7] = 0;
            deliver(p, from, to, whole.hops, whole.header + data);
        }
    }

    void packet6(const Port &p, const unsigned char *b, size_t n)
    {
        if (n < 40 || b[0] >> 4 != 6)
        {
            return;
        }
        size_t length = get16(b + 4);
        if (length != 0)
        {
            if (40 + length > n)
            {
                return;
            }
            n = 40 + length;
        }
        std::string from = withoutScope(std::string((const char *)b + 8, 16));
        std::string to = withoutScope(std::string((const char *)b + 24, 16));
        Arrival a = arrives(p, from, to);
        if (a == ARRIVES || (a == OWN && ownArrives(p, from, to, b, n, 40, b[7])))
        {
            after6(p, from, to, b[7], b[6], b + 40, n - 40, true);
        }
    }

    // What follows an IPv6 header, or a fragment header (then, no other).
    void after6(const Port &p, const std::string &from, const std::string &to, int hops, int next,
                const unsigned char *b, size_t n, bool mayBeFragment)
    {
        while (next != protocol)
        {
            size_t length;
            if (n < 8)
            {
                return;
            }
            if (next == 0 || next == 43 || next == 60)
            {
                length = ((size_t)b[1] + 1) * 8;
            }
            else if (next == 51)
            {
                length = ((size_t)b[1] + 2) * 4;
            }
            else if (next == 44 && mayBeFragment)
            {
                length = 8;
                unsigned field = get16(b + 2);
                if ((field & 0xfff9) != 0)       // else a fragment that is all of it
                {
                    Fragments whole;
                    std::string data;
                    std::string key = from + to + std::string((const char *)b + 4, 4);
                    if (fragment(key, field & 0xfff8, (field & 1) != 0, b + 8, n - 8, "", b[0], hops, whole, data))
                    {
                        after6(p, from, to, whole.hops, whole.next, (const unsigned char *)data.data(), data.size(),
                               false);
                    }
                    return;
                }
                mayBeFragment = false;
            }
            else
            {
                return;
            }
            if (length > n)
            {
                return;
            }
            next = b[0];
            b += length;
            n -= length;
        }
        deliver(p, from, to, hops, std::string((const char *)b, n));
    }

    /* ---- each system's way ----------------------------------------------- */

    static void closePort(Port &p)
    {
#ifdef __sun
        if (p.dlpi != nullptr)
        {
            Dlpi::functions().close(p.dlpi);
            p.dlpi = nullptr;
            p.fd = BAD_SOCKET;
        }
#else
        if (p.fd != BAD_SOCKET)
        {
            closesock(p.fd);
            p.fd = BAD_SOCKET;
        }
#endif
    }

    bool enough() const
    {
        return queued >= QUEUE_BYTES;
    }

#if defined(_WIN32)

    bool openPort(Port &p, const Wanted &w)
    {
        // TCP's own socket cannot be bound on a desktop Windows: protocol 0
        // gives every packet there.
        int kinds[2] = {protocol, 0};
        int err = 0;
        for (int kind : kinds)
        {
            sock_t fd = socket(six ? AF_INET6 : AF_INET, SOCK_RAW, kind);
            if (fd == BAD_SOCKET)
            {
                err = err != 0 ? err : lastError();
                continue;
            }
            int big = (int)QUEUE_BYTES;
            setsockopt(fd, SOL_SOCKET, SO_RCVBUF, (const char *)&big, sizeof(big));
            if (six)
            {
                int one = 1;
                setsockopt(fd, IPPROTO_IPV6, IPV6_PKTINFO, (const char *)&one, sizeof(one));
                setsockopt(fd, IPPROTO_IPV6, IPV6_HOPLIMIT, (const char *)&one, sizeof(one));
            }
            DWORD on = 1;                        // RCVALL_ON
            DWORD got = 0;
            if (bind(fd, (const struct sockaddr *)&w.address,
                     six ? (int)sizeof(struct sockaddr_in6) : (int)sizeof(struct sockaddr_in)) == 0
                && WSAIoctl(fd, SIO_RCVALL, &on, sizeof(on), nullptr, 0, &got, nullptr, nullptr) == 0)
            {
                setBlocking(fd, false);
                p.fd = fd;
                p.protocol = kind;
                return true;
            }
            err = err != 0 ? err : lastError();
            closesock(fd);
        }
        failed(err, systemText(err));
        return false;
    }

    // IPv6 on a socket of protocol 0: nothing says what a packet is but its
    // checksum.
    bool isOurs6(const std::string &from, const std::string &to, const unsigned char *b, size_t n) const
    {
        static const int others[2] = {IPPROTO_UDP, IPPROTO_ICMPV6};
        unsigned long addresses = rawAdd((const unsigned char *)to.data(), 16,
                                         rawAdd((const unsigned char *)from.data(), 16, 0));
        unsigned long all = rawAdd(b, n, addresses + (unsigned long)n);
        if (rawAdd(nullptr, 0, all + (unsigned long)protocol) == 0xffff)
        {
            return true;
        }
        for (int other : others)
        {
            if (other != protocol && rawAdd(nullptr, 0, all + (unsigned long)other) == 0xffff)
            {
                return false;
            }
        }
        // A wrong checksum, or one not filled in: what looks like TCP.
        return protocol == IPPROTO_TCP && n >= 20 && (b[12] >> 4) >= 5 && (size_t)(b[12] >> 4) * 4 <= n;
    }

    bool readPort(Port &p)
    {
        buffer.resize(65536 + 64);
        for (int i = 0; i < READS && !enough(); i++)
        {
            struct sockaddr_storage a;
            socklen_type aLen = sizeof(a);
            memset(&a, 0, sizeof(a));
            Dest dest;
            int hops = -1;
            long n = six ? rawReceive6(p.fd, buffer.data(), buffer.size(), 0, a, aLen, dest, hops)
                         : (long)recvfrom(p.fd, buffer.data(), (int)buffer.size(), 0, (struct sockaddr *)&a, &aLen);
            if (n < 0)
            {
                int e = lastError();
                if (wouldBlock(e))
                {
                    return true;
                }
                if (interrupted(e) || e == WSAEMSGSIZE || e == WSAECONNRESET)
                {
                    continue;
                }
                return false;
            }
            const unsigned char *b = (const unsigned char *)buffer.data();
            if (!six)
            {
                packet(p, b, (size_t)n);
                continue;
            }
            if (!dest.known)
            {
                continue;
            }
            std::string from = addressBytes((struct sockaddr *)&a);
            std::string to = addressBytes((struct sockaddr *)&dest.addr);
            Arrival arrival = arrives(p, from, to);
            if (arrival != NOT && (p.protocol == protocol || isOurs6(from, to, b, (size_t)n))
                && (arrival == ARRIVES || ownArrives(p, from, to, b, (size_t)n, 0, hops)))
            {
                deliver(p, from, to, hops, std::string(buffer.data(), (size_t)n));
            }
        }
        return true;
    }

#elif defined(__sun)

    // libdlpi, loaded when first used: nothing more to link.
    struct Dlpi
    {
        int (*open)(const char *, dlpi_handle_t *, uint_t) = nullptr;
        void (*close)(dlpi_handle_t) = nullptr;
        int (*bind)(dlpi_handle_t, uint_t, uint_t *) = nullptr;
        int (*promiscon)(dlpi_handle_t, uint_t) = nullptr;
        int (*fd)(dlpi_handle_t) = nullptr;
        int (*recv)(dlpi_handle_t, void *, size_t *, void *, size_t *, int, dlpi_recvinfo_t *) = nullptr;
        const char *(*strerror)(int) = nullptr;
        bool loaded = false;

        static const Dlpi &functions()
        {
            static const Dlpi it = load();
            return it;
        }

        static Dlpi load()
        {
            Dlpi d;
            void *lib = dlopen("libdlpi.so.1", RTLD_NOW);
            if (lib != nullptr)
            {
                *(void **)&d.open = dlsym(lib, "dlpi_open");
                *(void **)&d.close = dlsym(lib, "dlpi_close");
                *(void **)&d.bind = dlsym(lib, "dlpi_bind");
                *(void **)&d.promiscon = dlsym(lib, "dlpi_promiscon");
                *(void **)&d.fd = dlsym(lib, "dlpi_fd");
                *(void **)&d.recv = dlsym(lib, "dlpi_recv");
                *(void **)&d.strerror = dlsym(lib, "dlpi_strerror");
                d.loaded = d.open != nullptr && d.close != nullptr && d.bind != nullptr && d.promiscon != nullptr
                           && d.fd != nullptr && d.recv != nullptr && d.strerror != nullptr;
            }
            return d;
        }
    };

    bool openPort(Port &p, const Wanted &w)
    {
        const Dlpi &d = Dlpi::functions();
        if (!d.loaded)
        {
            failed(ENOENT, "libdlpi is not on this system");
            return false;
        }
        dlpi_handle_t h = nullptr;
        errno = 0;
        int rc = d.open(w.name.c_str(), &h, DLPI_DEVIPNET | DLPI_RAW);
        if (rc == DLPI_SUCCESS)
        {
            rc = d.bind(h, DLPI_ANY_SAP, nullptr);
            rc = rc == DLPI_SUCCESS ? d.promiscon(h, DL_PROMISC_SAP) : rc;
            rc = rc == DLPI_SUCCESS ? d.promiscon(h, DL_PROMISC_PHYS) : rc;
            if (rc == DLPI_SUCCESS)
            {
                p.dlpi = h;
                p.fd = d.fd(h);
                fcntl(p.fd, F_SETFD, FD_CLOEXEC);
                return true;
            }
        }
        int e = errno;
        std::string text = d.strerror(rc);
        if (h != nullptr)
        {
            d.close(h);
        }
        failed(e != 0 ? e : EIO, text);
        return false;
    }

    bool readPort(Port &p)
    {
        buffer.resize(1 << 17);
        for (int i = 0; i < READS && !enough(); i++)
        {
            size_t n = buffer.size();
            int rc = Dlpi::functions().recv(p.dlpi, nullptr, nullptr, buffer.data(), &n, 0, nullptr);
            if (rc == DLPI_ETIMEDOUT)
            {
                return true;
            }
            if (rc != DLPI_SUCCESS)
            {
                return errno == EINTR || errno == EAGAIN;
            }
            packet(p, (const unsigned char *)buffer.data(), n);
        }
        return true;
    }

#elif defined(__linux__)

    bool openPort(Port &p, const Wanted &w)
    {
        // ETH_P_ALL: only it is given what goes out too (readPort takes the family's)
        int fd = socket(PF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, htons(ETH_P_ALL));
        struct sockaddr_ll a;
        memset(&a, 0, sizeof(a));
        a.sll_family = AF_PACKET;
        a.sll_protocol = htons(ETH_P_ALL);
        a.sll_ifindex = (int)w.index;
        if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0)
        {
            int e = errno;
            failed(e, systemText(e));
            if (fd >= 0)
            {
                closesock(fd);
            }
            return false;
        }
        p.fd = fd;
        return true;
    }

    bool readPort(Port &p)
    {
        buffer.resize(1 << 17);
        for (int i = 0; i < READS && !enough(); i++)
        {
            struct sockaddr_ll a;
            socklen_t aLen = sizeof(a);
            ssize_t n = recvfrom(p.fd, buffer.data(), buffer.size(), 0, (struct sockaddr *)&a, &aLen);
            if (n < 0)
            {
                return errno == EAGAIN || errno == EINTR;
            }
            if (a.sll_protocol == htons(six ? ETH_P_IPV6 : ETH_P_IP)
                && (a.sll_pkttype != PACKET_OUTGOING || !p.loopback))    // loopback: each packet comes twice
            {
                packet(p, (const unsigned char *)buffer.data(), (size_t)n);
            }
        }
        return true;
    }

#else                                            // BPF

    static int openDevice()
    {
        int fd = open("/dev/bpf", O_RDONLY | O_CLOEXEC);
        if (fd >= 0 || (errno != ENOENT && errno != ENXIO))
        {
            return fd;
        }
        bool busy = false;                       // macOS: /dev/bpf0, /dev/bpf1...
        for (int i = 0; i < 1024; i++)
        {
            std::string name = "/dev/bpf" + std::to_string(i);
            fd = open(name.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0)
            {
                return fd;
            }
            if (errno != EBUSY)
            {
                break;
            }
            busy = true;
        }
        if (busy && errno == ENOENT)
        {
            errno = EBUSY;
        }
        return -1;
    }

    // Only the family's packets of the protocol (IPv6: or with a header more).
    bool setFilter(int fd, bool ethernet, size_t link)
    {
        static const int extensions[5] = {0, 43, 44, 51, 60};
        std::vector<struct bpf_insn> code;
        auto add = [&](unsigned short op, unsigned char jt, unsigned char jf, unsigned k)
        {
            struct bpf_insn i;
            memset(&i, 0, sizeof(i));
            i.code = op;
            i.jt = jt;
            i.jf = jf;
            i.k = k;
            code.push_back(i);
        };
        const unsigned short equal = BPF_JMP | BPF_JEQ | BPF_K;
        // The IP packet at, of the family and the protocol: kept; else not.
        auto ip = [&](size_t at)
        {
            add(BPF_LD | BPF_B | BPF_ABS, 0, 0, (unsigned)at);
            add(BPF_ALU | BPF_AND | BPF_K, 0, 0, 0xf0);
            add(equal, 1, 0, six ? 0x60 : 0x40);
            add(BPF_RET | BPF_K, 0, 0, 0);
            add(BPF_LD | BPF_B | BPF_ABS, 0, 0, (unsigned)at + (six ? 6 : 9));
            add(equal, 0, 1, (unsigned)protocol);
            add(BPF_RET | BPF_K, 0, 0, 0xffffffffu);
            for (int extension : extensions)
            {
                if (six)
                {
                    add(equal, 0, 1, (unsigned)extension);
                    add(BPF_RET | BPF_K, 0, 0, 0xffffffffu);
                }
            }
            add(BPF_RET | BPF_K, 0, 0, 0);
        };
        if (ethernet)
        {
            // DragonFly: the machine's own multicast that comes back has no
            // Ethernet header (measured, branch own-multicast-probe): ip(0).
            add(BPF_LD | BPF_H | BPF_ABS, 0, 0, 12);
            size_t test = code.size();
            add(equal, 0, 0, six ? 0x86dd : 0x0800);
            size_t start = code.size();
            ip(link);
            code[test].jf = (unsigned char)(code.size() - start);
            ip(0);
        }
        else
        {
            ip(link);
        }
        struct bpf_program program;
        memset(&program, 0, sizeof(program));
        program.bf_len = (unsigned)code.size();
        program.bf_insns = code.data();
        return ioctl(fd, BIOCSETF, &program) == 0;
    }

    bool openPort(Port &p, const Wanted &w)
    {
        int fd = openDevice();
        if (fd < 0)
        {
            int e = errno;
            failed(e, systemText(e));
            return false;
        }
        struct ifreq r;
        memset(&r, 0, sizeof(r));
        strncpy(r.ifr_name, w.name.c_str(), sizeof(r.ifr_name) - 1);
        unsigned size = 1 << 19;                 // FreeBSD's and macOS's most; the system may give less
        unsigned one = 1, dlt = 0;
        ioctl(fd, BIOCSBLEN, &size);
        bool good = ioctl(fd, BIOCSETIF, &r) == 0 && ioctl(fd, BIOCIMMEDIATE, &one) == 0
                    && ioctl(fd, BIOCGDLT, &dlt) == 0 && ioctl(fd, BIOCGBLEN, &size) == 0;
        if (good && dlt != DLT_NULL && dlt != DLT_LOOP && dlt != DLT_EN10MB && dlt != DLT_RAW)
        {
            useless.push_back(w.name);
            failed(EOPNOTSUPP, "link type " + std::to_string(dlt) + " of " + w.name);
            closesock(fd);
            return false;
        }
        p.link = dlt == DLT_EN10MB ? 14 : dlt == DLT_RAW ? 0 : 4;
        p.size = size;
        good = good && setFilter(fd, dlt == DLT_EN10MB, p.link);
        if (!good)
        {
            int e = errno;
            failed(e, systemText(e));
            closesock(fd);
            return false;
        }
#if defined(BIOCSSEESENT) && defined(OWN_COMES_BACK)
        if (!w.loopback)                         // there, what is sent is what arrives
        {
            unsigned zero = 0;
            ioctl(fd, BIOCSSEESENT, &zero);      // what goes: see OWN_COMES_BACK
        }
#endif
        fcntl(fd, F_SETFL, O_NONBLOCK);
        p.fd = fd;
        return true;
    }

    bool readPort(Port &p)
    {
        buffer.resize(p.size);                   // BPF wants its buffer's size, exactly
        for (int i = 0; i < READS && !enough(); i++)
        {
            ssize_t n = read(p.fd, buffer.data(), p.size);
            if (n < 0)
            {
                return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
            }
            if (n == 0)
            {
                return true;
            }
            for (size_t at = 0; at + sizeof(struct bpf_hdr) <= (size_t)n;)
            {
                struct bpf_hdr h;
                memcpy(&h, &buffer[at], sizeof(h));
                size_t start = at + h.bh_hdrlen;
                if (h.bh_hdrlen == 0 || start + h.bh_caplen > (size_t)n)
                {
                    break;
                }
                const unsigned char *frame = (const unsigned char *)&buffer[start];
                size_t link = p.link;
                if (link == 14 && h.bh_caplen >= 14 && get16(frame + 12) != (six ? 0x86ddu : 0x0800u)
                    && frame[0] >> 4 == (six ? 6 : 4))
                {
                    link = 0;                    // see setFilter
                }
                if (h.bh_caplen > link)
                {
                    packet(p, frame + link, h.bh_caplen - link);
                }
                at += BPF_WORDALIGN(h.bh_hdrlen + h.bh_caplen);
            }
        }
        return true;
    }

#endif
};

#endif
