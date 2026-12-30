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
 * oosockets: the native layer of oosockets.cls.
 *
 * Deliberately small. It opens, connects, listens, accepts, sends and
 * receives bytes (and UDP datagrams), with optional timeouts, on IPv4 and IPv6, on Linux,
 * macOS and Windows. Everything a Rexx programmer sees (streams, lines,
 * NOTREADY, SYNTAX 48.3 or 48.4 and its message) is done in oosockets.cls.
 *
 * Results that can fail come back as an array whose first item is a
 * status word:
 *   "OK"       [, value]
 *   "EOF"                       (recv: the peer closed its side)
 *   "TIMEOUT"
 *   "AGAIN", ...                (the call waited SLICE_MS and must be made
 *                                again: see waitSlice)
 *   "ERROR", text, name, number, system's text, layer
 *                               (text in English, the same on the three
 *                                systems for the common errors; name as
 *                                POSIX's, e.g. "ECONNREFUSED"; number and
 *                                text the system's own; layer "SOCKET" or
 *                                "TLS", where it failed: Rony, 29/10/2026)
 *
 * The OS handle lives in a heap Sock, reached through CSELF.
 */

// macOS declares RFC 3542's IPV6_RECVPKTINFO and IPV6_PKTINFO (P26) only
// when asked, before its headers.
#if defined(__APPLE__) && !defined(__APPLE_USE_RFC_3542)
  #define __APPLE_USE_RFC_3542 1
#endif

#include <string>
#include <algorithm>
#include <vector>
#include <cstring>
#include <cstddef>
#include <cctype>
#include <cstdio>
#include <cerrno>
#include <chrono>
#include <mutex>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <random>                           // (not for randomness: systemRandom)
#include <ctime>

#ifdef _WIN32
  // Schannel's SCH_CREDENTIALS and TLS 1.3 are declared for Windows 10 and
  // later only; ooRexx's own build asks for Vista's API (_WIN32_WINNT
  // 0x0600).
  #if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0A00
    #undef _WIN32_WINNT
    #define _WIN32_WINNT 0x0A00
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  #include <windows.h>
  #include <wincrypt.h>                    // before OpenSSL, which undoes its X509_NAME
  #define SECURITY_WIN32
  #define SCHANNEL_USE_BLACKLISTS          // SCH_CREDENTIALS, TLS_PARAMETERS
  #include <subauth.h>                     // UNICODE_STRING, for schannel.h
  #include <schannel.h>                    // Schannel, Windows' own TLS
  #include <security.h>
  #include <sspi.h>
  #include <ncrypt.h>
  #include <mstcpip.h>
  #include <mswsock.h>                     // WSARecvMsg (P26)
  #include <sddl.h>                        // ConvertSidToStringSidA: the peer's user (P16's rest)
  #ifndef SIO_AF_UNIX_GETPEERPID
    #define SIO_AF_UNIX_GETPEERPID _WSAIOR(IOC_VENDOR, 256)
  #endif
  #ifndef SIO_UDP_CONNRESET
    #define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
  #endif
  // Unix domain sockets (P16): afunix.h's sockaddr_un, declared here, so that
  // no SDK of Windows 10 1803 or later is needed to build.
  struct UnixAddr
  {
      ADDRESS_FAMILY sun_family;
      char sun_path[108];
  };
  #ifndef IO_REPARSE_TAG_AF_UNIX
    #define IO_REPARSE_TAG_AF_UNIX 0x80000023L
  #endif
  typedef SOCKET sock_t;
  typedef int socklen_type;
  #define BAD_SOCKET INVALID_SOCKET
  #define closesock closesocket
  #define pollsock WSAPoll
  static int lastError() { return WSAGetLastError(); }
  #define SEND_FLAGS 0
#else
  #include <sys/types.h>
  #include <sys/socket.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <arpa/inet.h>
  #include <netdb.h>
  #include <poll.h>
  #include <fcntl.h>
  #include <unistd.h>
  #include <sys/un.h>
  #include <sys/ioctl.h>                 // SIOCATMARK (P5)
  #if defined(__sun)
    #include <sys/sockio.h>               // SIOCATMARK there
  #endif
  #include <sys/stat.h>
  #include <cstdlib>                       // arc4random_buf (macOS, the BSDs)
  #if defined(__linux__) || defined(__sun)
    #include <sys/random.h>                // getrandom
  #endif
  #include <pwd.h>                         // getpwuid_r: the peer's user (P16's rest)
  #if defined(__APPLE__) || defined(__FreeBSD__) || defined(__DragonFly__)
    #include <sys/param.h>                 // __FreeBSD_version
    #include <sys/ucred.h>                 // xucred, LOCAL_PEERCRED
  #endif
  #if defined(__sun)
    #include <ucred.h>                     // getpeerucred
  #endif
  typedef struct sockaddr_un UnixAddr;     // Unix domain sockets (P16)
  typedef int sock_t;
  typedef socklen_t socklen_type;
  #define BAD_SOCKET (-1)
  #define closesock ::close
  #define pollsock ::poll
  static int lastError() { return errno; }
  #ifdef MSG_NOSIGNAL
    #define SEND_FLAGS MSG_NOSIGNAL          // Linux: no SIGPIPE
  #else
    #define SEND_FLAGS 0                     // macOS: SO_NOSIGPIPE instead
  #endif
#endif

// After winsock2.h: oorexxapi.h includes windows.h, which would otherwise
// bring the old winsock.h first.
#include "oorexxapi.h"

#include "ossl_decl.h"                      // OpenSSL's interface, without its headers
#include "ossl.h"                           // OpenSSL loaded when first used
#include "idna.h"                           // internationalized host names (R3)
#include "sysproxy.h"                       // the system's proxy settings (R11)
#include "digest.h"                         // HTTP Digest's hashes, for proxies
#include "proxyauth.h"                      // Negotiate and NTLM, for proxies

#ifdef __APPLE__
  #include <AvailabilityMacros.h>          // MAC_OS_X_VERSION_MAX_ALLOWED: the SDK's age
  #include <libproc.h>                     // proc_pidfdinfo: whether a socket listens (P13)
  #include <sys/select.h>                  // select: urgent data (P5)
  #include <Security/Security.h>
  // An older SDK (SourceForge's macOS 10 builder) does not declare what came
  // with macOS 10.14: SecTrustEvaluateWithError. It is called only when the SDK
  // has it and the system is 10.14 or later; else the older call is used.
  #if defined(MAC_OS_X_VERSION_MAX_ALLOWED) && MAC_OS_X_VERSION_MAX_ALLOWED >= 101400
    #define OOSOCKETS_HAVE_SECTRUSTEVALUATEWITHERROR 1
  #endif
  // errSecCertificateValidityPeriodTooLong (-67901) is in newer SDKs only.
  #define OOSOCKETS_ERR_VALIDITY_TOO_LONG (-67901)
#endif


// Why a certificate was refused: our text, the system's name and number.
struct TrustError
{
    bool set = false;
    std::string text;            // ours, the same on the three systems
    std::string name;
    long long code = 0;
    std::string sys;             // the system's own text for it
    std::vector<std::string> more;   // further items of the condition's additional (a revoked certificate's)
};

// Something that online checking, or a missing intermediate, needs fetched
// over HTTP before the handshake can go on (revocation, step 3): what it is
// ("OCSP", "CRL", "CERT"), where, the OCSP request (DER; "" for the others),
// and its key: its name in the process's cache and in PeerCheck::tried.
struct FetchJob
{
    std::string kind, url, body, key;
};

struct SessionWork;              // a client's that resumes (see "Resumed sessions")

// Whom a TLS (or DTLS) connection must be with: the host name verified
// (client) and why the system refused its certificate. SSL_get_app_data
// of every SSL is one.
struct PeerCheck
{
    std::string host;            // the name verified (client)
    TrustError trust;            // why the system refused the certificate
    bool peerIsClient = false;   // this end is the server's: the certificate
                                 // checked, if it asks for one, is a client's
    // Once the handshake has ended (peerKept), the certificates the peer
    // presented in it, each as DER, its own first: for peerCertificate,
    // also once the connection has failed or is closed.
    bool peerKept = false;
    // A DTLS server's: its client's cookie has not come back yet (see "the
    // cookie of DTLS 1.3"): nothing is refused that can be refused later.
    bool cookieDue = false;
    std::vector<std::string> peerDers;
    // ... and, for a client, the names of the authorities the server named
    // when it asked for a certificate, each as DER (acceptedIssuers).
    std::vector<std::string> issuerNames;
    // The chain as built when the peer's certificate was accepted (its own
    // first), and, for a client that asked for stapling, the OCSP response
    // the server stapled for each certificate it presented ("" none; as
    // peerDers, or shorter): stapledResponses.
    std::vector<std::string> built;
    std::vector<std::string> stapled;
    // ... and the issuer each was checked with (DER, "" none): so that
    // OCSPResponse~statusOf answers without one (Rony's (k), 14/12/2026).
    std::vector<std::string> stapledIssuers;
    // Online checking and missing intermediates (step 3), for one handshake
    // (a client's): what is to be fetched before it can go on ("REVOCATION";
    // see "Online checking"), what has been fetched or tried (by key: "" if
    // fetched, else why not), whether the time for it is up, and why an
    // intermediate could not be fetched (added to the error).
    std::vector<FetchJob> fetch;
    std::map<std::string, std::string> tried;
    bool fetchTimeUp = false;
    std::string intermediateWhy;
    // What is left for after the handshake (see "Checks after the
    // handshake"): POST_* bits; the certificates the peer sent, for a
    // chain to be verified again; whether those checks have failed (the
    // connection is then refused, as if its handshake had failed).
    int post = 0;
    std::vector<std::string> postSent;
    bool postFailed = false;
    std::shared_ptr<SessionWork> session;   // TLSOptions~resumption; else none
    // A server's that gives sessions (see "A server's sessions"): the name
    // its client asked for, and whether a TLS 1.3 ticket goes with the
    // first data it sends.
    std::string helloName;
    bool ticketDue = false;
};

// What PeerCheck::post may say is left for after the handshake.
enum
{
    POST_VERIFY = 1,             // a server's: the chain, with its missing issuers fetched
    POST_ONLINE = 2,             // a server's: the chain's online check
    POST_LEAF = 4                // a TLS 1.2 client's that asked for stapling: the server's certificate's
};

static void sslPeerCertificates(SSL *ssl, std::vector<std::string> &ders);
static void sslIssuerNames(SSL *ssl, std::vector<std::string> &names);

#ifdef _WIN32
struct Sch;                      // a Schannel connection (see "Schannel")
struct SchCred;                  // Schannel's credentials
#endif

// Lookups (P21): see "Lookups" below.
// One address a lookup found.
struct Found
{
    int family;
    int socktype;
    int protocol;
    struct sockaddr_storage addr;
    socklen_type len;
};

// The question of a lookup.
struct Question
{
    bool reverse = false;              // getnameinfo of sa; else getaddrinfo
    bool hasHost = false;
    bool hasPort = false;
    std::string host;                  // in its ASCII form (idna.h)
    int badName = 0;                   // why it has none (IdnaError)
    std::string port;
    int socktype = 0;
    int protocol = 0;
    int flags = 0;
    int family = AF_UNSPEC;            // AF_INET6 or AF_INET: one family's (RFC 8305)
    bool retryPlain = false;           // without AI_ADDRCONFIG if nothing is found with it
    struct sockaddr_storage sa;
    socklen_type saLen = 0;
    int delayMs = 0;                   // the tests': see lookupTestDelay
};

struct Lookup;

// The lookups of a host to connect to (see connectLookups). A name is looked
// up for each family at the same time (RFC 8305, section 3): part 0 asks for
// its IPv6 addresses, part 1 for its IPv4 ones, and part 2, if neither has
// any with AI_ADDRCONFIG, for both without it. An address, or a name that
// is not split, has part 0 alone, the question as it is.
struct HostLookup
{
    bool split = false;
    Question q[3];
    std::shared_ptr<Lookup> a[3];
    // each part: 0 not asked, 1 under way, 2 answered (in a), 3 ended: its
    // addresses taken, or its error in rc
    int state[3] = {0, 0, 0};
    int rc[3] = {0, 0, 0};
    bool waiting = false;              // IPv4's answer waits for IPv6's (until waitEnd)
    std::chrono::steady_clock::time_point waitEnd;
    // when this connect asked its questions: a kept answer (LOOKUP_KEEP_MS)
    // came before it, and the resolution delay counts from here then
    std::chrono::steady_clock::time_point asked = std::chrono::steady_clock::now();
    bool done = false;                 // every part has ended
    bool hadAddr = false;
    int err = 0;                       // when done without addresses: the error
};

struct Lookup
{
    Question q;
    // the answer: written by the lookup's thread before done is set, and
    // only read from then on
    int rc = 0;                        // getaddrinfo's, or getnameinfo's
    std::vector<Found> found;
    std::string canonical;             // with AI_CANONNAME
    std::string name;                  // reverse
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    std::chrono::steady_clock::time_point doneAt;
};

// Where a datagram was sent to, as the system says (P26: see "Where a
// datagram was sent to"): its destination address (port 0) and the index
// of the interface it came in on.
struct Dest
{
    bool known = false;
    struct sockaddr_storage addr;
    unsigned ifindex = 0;
    // A UnixDatagramSocket's datagram: its sender, as the system told it
    // with the datagram (dgramCreds); -1 and false: not told.
    long long senderPid = -1;
    bool senderHasUid = false;
    unsigned long long senderUid = 0;
    Dest() { memset(&addr, 0, sizeof(addr)); }
};

// A UDPSocket's memory of a peer (cameTo): the index of its socket its last
// datagram came to (on a name), and where that datagram was sent to (on
// every address: P26).
struct Arrival
{
    size_t index = 0;
    Dest dest;
};

class RawCapture;
struct UdpRelay;
struct TlsOutcome;
#ifdef _WIN32
struct SchOutcome;
#endif

struct Sock : PeerCheck
{
    sock_t fd;
    // TLS, once started: the connection's own context and SSL. OpenSSL
    // does not allow two threads in one SSL at once, and a socket may be
    // read in one activity and written in another; so every SSL call is
    // made under mu, and mu is never held while waiting for the network.
    SSL_CTX *ctx = nullptr;
    SSL *ssl = nullptr;
    BIO *bio = nullptr;          // the SSL's, freed with it
    // Why the handshake failed (OpenSSL's), once it has: whoever asks again (a
    // read, then peerCertificate) is told the same. OpenSSL, asked to go on
    // with it, would say that the peer has closed the connection.
    std::shared_ptr<TlsOutcome> handshakeEnd;
    // Through an https:// proxy: the TLS connection to the proxy, which all
    // that this Sock sends and receives goes through (see "Through a TLS
    // proxy"). Its fd is this one's; its lock is taken after this one's.
    Sock *outer = nullptr;
    struct Kerberized *messages = nullptr;   // outer's: a SOCKS5 proxy's messages by Kerberos, not TLS
    short wireWants = 0;         // what outer waits for, when it could not go on
    bool tlsSaid = false;        // data has been sent over TLS (see FirstAtOnce)
    bool noDelaySaid = false;    // the program has set noDelay since then
#ifdef _WIN32
    Sch *sch = nullptr;          // Windows: TLS by Schannel instead (also under mu)
    std::shared_ptr<SchOutcome> schEnd;   // as handshakeEnd
    std::shared_ptr<SchCred> schCred;  // TLSServerSocket with Schannel: for those it accepts
#endif
    std::mutex mu;
    int ioError = 0;             // the last socket error the BIO met
    std::atomic<bool> closing{false};  // close has started (UDP: a recv it
                                       // wakes must not read as a datagram)
    bool through = false;        // TCPServerSocket behind a proxy: it has no socket of its own
    bool connected = false;      // UDP: connect was made
    UdpRelay *relay = nullptr;   // UDP: through a SOCKS5 proxy (see "Datagrams through a SOCKS5 proxy")
    // TCPServerSocket~receiveBufferSize and sendBufferSize, as set (0: not set):
    // for the sockets it accepts (macOS does not pass the listener's on).
    std::atomic<int> rcvSize{0};
    std::atomic<int> sndSize{0};
    // MulticastSocket: other sockets may share the port; on macOS, an
    // IPv4 socket on the same port that sends to IPv4 groups for an IPv6
    // one (see "MulticastSocket"), and the options it is to send with.
    bool shared = false;
    sock_t helper = BAD_SOCKET;
    // TCPServerSocket on a name (P15): fd listens on the name's first
    // address, these on the others (see server_listen). Made before the
    // Sock is in use and never resized; closed, an entry is BAD_SOCKET.
    // A UDPSocket (and a MulticastSocket) on a name the same: fd is bound to
    // the name's first address, these to the others (see "UDPSocket on a
    // name"). A socket's index is 0 for fd and k for listeners[k - 1].
    std::vector<sock_t> listeners;
    // TCPServerSocket on every address where no socket takes IPv6 and IPv4
    // (OpenBSD, DragonFly: server_listen): fd is IPv6's, listeners[0] IPv4's;
    // a program sees one, but in handles.
    bool everyPair = false;
    // where accept (one at a time) or receive (several may) looks first
    std::atomic<size_t> nextListener{0};
    // UDP on a name: once connected, the index of the socket the peer is
    // on, the only one read and sent on until disconnect; and the socket
    // each peer's last datagram came to (its index, by peerKey), so that an
    // answer leaves from the address the question was sent to, for the last
    // REPLY_PEERS peers, under mu.
    // A UDPSocket (or MulticastSocket) on every address the same, by where
    // the datagram was sent to (P26: wantDest, see "Where a datagram was
    // sent to").
    size_t connIndex = 0;
    std::map<std::string, Arrival> cameTo;
    std::deque<std::string> cameOrder;
    bool wantDest = false;
    // UDP: the last peek found its datagram on the helper, so the next
    // receive looks there first and returns that datagram (P6)
    bool peekedHelper = false;
    int mcTtl = 1;
    int mcLoop = 1;
    unsigned mcIf = 0;
    // NetBSD (see "MulticastSocket", MCAST_SPLIT): split, fd takes IPv6 only
    // and the helper, made with it, all of IPv4; only, once connected, the
    // one of the two the peer is on (4 the helper, 6 fd; 0 both are read);
    // filter, the datagrams of a group not joined here are dropped; groups,
    // those joined (4 or 16 bytes each, as often as joined), under mu.
    bool split = false;
    int only = 0;
    bool filter = false;
    std::vector<std::string> groups;
    // TCP connect in progress (socket_connect, socket_connect_more)
    bool lookingUp = false;            // the hosts are still being looked up (connectLookups)
    bool hostList = false;             // several hosts, tried in the order given
    std::vector<HostLookup> hosts;     // their lookups, and the local address's
    bool hasLocalQ = false;
    Question localQ;
    std::shared_ptr<Lookup> localA;
    std::string localName;
    // The local address's lookup: answered and its address taken. The
    // attempts start with the first host that has addresses; the others'
    // join them as they come (P21, Rony's point 5).
    bool localDone = false;
    bool hadAddr = false;              // some host had an address
    // Without a connectTimeout, the lookups have until here
    // (Network~lookupTimeout), if hasLookupLimit.
    bool hasLookupLimit = false;
    std::chrono::steady_clock::time_point lookupLimit;
    std::vector<struct sockaddr_storage> addrs;
    std::vector<socklen_type> addrLens;
    std::vector<size_t> addrHost;      // the host (its index) each address is of
    size_t nextAddr = 0;
    std::vector<sock_t> trying;  // the attempts under way (see connectStep)
    std::chrono::steady_clock::time_point nextStart;  // when the next address may be tried
    int connectErr = 0;
    // The client's local address and port (P7): localFamily 0 when no
    // address was given (each attempt binds its own family's "any" address,
    // and only if localPort is not 0).
    struct sockaddr_storage local;
    int localFamily = 0;
    int localPort = 0;
    // With a local port, one attempt at a time (see connectStep): the index
    // of the address being tried, the addresses whose attempt was given up
    // for the next one, and where in addrs the second round of those starts
    // (0 until it has).
    size_t tryingAddr = 0;
    std::vector<size_t> givenUp;
    size_t retryFrom = 0;
    // Why the system refused an attempt of the second round at once (0: it
    // has not): the error is then the first attempt's timeout, with this
    // (secondRefused).
    int retryErr = 0;
    // UDP (P8): the socket's own end as bound, before connect chose a source
    // address for it; disconnect binds it again where a system let it go.
    struct sockaddr_storage bound;
    socklen_type boundLen = 0;
    struct sockaddr_storage helperBound;   // the same, of the helper (NetBSD)
    socklen_type helperBoundLen = 0;
    // Unix domain sockets (P16): a UnixServerSocket's file, as a full path,
    // removed when it is closed if it is still the one it made (on Unix,
    // its device and inode); a UnixSocket's connect in progress (unixStep).
    std::string unixPath;
    unsigned long long unixDev = 0;
    unsigned long long unixIno = 0;
    std::string unixTarget;            // the client's: the path it connects to
    bool unixTargetAbstract = false;   // ... an abstract name (Linux), without its NUL
    bool unixWaiting = false;          // its connect is under way (EINPROGRESS)
    bool unixDgram = false;            // a UnixDatagramSocket's (P16's rest)
    // A RawSocket's (P12): its IP protocol, its family, headerIncluded.
    int rawProtocol = -1;
    int rawFamily = 0;
    std::atomic<bool> rawHeader{false};
    // Its peer, once connected, under mu. The system's socket is not (see
    // "RawSocket"), but one adopted that was (rawBySystem).
    struct sockaddr_storage rawPeer;
    socklen_type rawPeerLen = 0;
    bool rawBySystem = false;
    // Where the system gives it none of the packets that arrive (TCP's and
    // UDP's, all but Linux): what captures them (capture.h), under mu.
    std::shared_ptr<RawCapture> rawCapture;
    bool dgramCreds = false;           // ... that asked the system for each datagram's sender (b)
    // One end of a pair (UnixSocket~pair): the process and user that made
    // it, the peer's credentials where the system does not tell them
    // (NetBSD's LOCAL_PEEREID: EINVAL for a socketpair). As Linux tells
    // them: the maker's, also after an end was handed to another process.
    bool pairMade = false;
    long long pairPid = -1;
    unsigned long long pairUid = 0;
#ifdef __APPLE__
    // A UnixSocket's peer process, read when the connection was made (connect,
    // accept, adopt): macOS forgets it once the peer has gone, while the
    // other systems keep it (Rony, 11/12/2026).
    long long peerPid = -1;
#endif
#ifdef _WIN32
    // When it was made (FILETIME's 100 ns): a UnixSocket's peer process must
    // have been created before, or its id has gone to another (unix_peer).
    unsigned long long madeAt = 0;
    Sock(sock_t f) : fd(f)
    {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        madeAt = ((unsigned long long)now.dwHighDateTime << 32) | now.dwLowDateTime;
    }
#else
    Sock(sock_t f) : fd(f) { }
#endif
};

// A connected Unix domain stream socket's peer process, kept now where the
// system forgets it later (macOS: see peerPid). Not one of AF_UNIX: nothing.
static void rememberPeer(Sock *s)
{
#ifdef __APPLE__
    pid_t pid = 0;
    socklen_t len = sizeof(pid);
    if (getsockopt(s->fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &len) == 0 && pid > 0)
    {
        s->peerPid = (long long)pid;
    }
#else
    (void)s;
#endif
}

// NetBSD: a socket bound to every address also gets the datagrams of the
// groups that other sockets on its port joined, and a socket of IPv6 that
// takes IPv4 is not told where an IPv4 datagram was sent to (measured:
// probes/platforms, B). So there a MulticastSocket without an address is
// two sockets from the start: fd takes IPv6 only, and the helper, on the
// same port, all of IPv4 (groups, and what is sent to the port alone); each
// asks the system for every datagram's destination, and receive drops the
// datagrams of a group that was not joined on this MulticastSocket. A
// MulticastSocket with an address is one socket, and drops them the same
// way: MCAST_FILTER. FreeBSD 14 needs only that, for IPv6 groups: there a
// socket of IPv6 gets the IPv6 groups other sockets on its port joined,
// and is told where a datagram was sent to (measured: platforms.yml,
// test_only_the_ipv6_groups_joined). (OOSOCKETS_MCAST_SPLIT: to compile
// all of this elsewhere, for a check.)
//
// macOS, FreeBSD, DragonFly and Solaris/illumos split too (Rony's B,
// 15/12/2026): a socket of IPv6 that takes IPv4 is told where an IPv4
// datagram was sent to, but ignores the source an answer gives with
// IPV6_PKTINFO and a mapped address whenever its routes would choose
// another, and answers from that one: from 127.0.0.1 to a client on
// 127.0.0.1 that sent to 127.0.0.2 (measured: probe 3, branch
// macos-every-address-probe, on GitHub's Macs; UDPSocket's
// test_every_address_replies_from_there_to_a_client_elsewhere on FreeBSD
// 14, Solaris 11.4 and OpenIndiana). So a UDPSocket, a MulticastSocket and
// a DTLSServerSocket on every address are two sockets there too, and an
// IPv4 answer chooses its source on IPv4's own socket (IP_PKTINFO, or
// IP_SENDSRCADDR), which holds. Linux answers from the address given
// (measured: the same test); Windows cannot be asked (see the tests'
// everyAddressPairs).
//
// OpenBSD and DragonFly have no socket of both at all: IPV6_V6ONLY is always
// 1 there (measured on OpenBSD 8.0; DragonFly 6.4's in6_pcb.c refuses a
// mapped address). A TCPServerSocket on every address is two sockets there
// too (server_listen, which asks the system).
#if defined(__NetBSD__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__DragonFly__) || defined(__sun) \
    || defined(__OpenBSD__) || defined(OOSOCKETS_MCAST_SPLIT)
  #define MCAST_SPLIT 1
#endif
#if defined(MCAST_SPLIT) || defined(__FreeBSD__)
  #define MCAST_FILTER 1
#endif

// The socket a connected UDPSocket's peer is on: fd, or the IPv4 half of
// a MulticastSocket in two (MCAST_SPLIT), or, of a UDPSocket on a name, the
// one of the peer's family (connIndex).
static sock_t peerSocket(Sock *s)
{
    if (s->connected && s->connIndex > 0 && s->connIndex <= s->listeners.size())
    {
        return s->listeners[s->connIndex - 1];
    }
#ifdef MCAST_SPLIT
    if (s->only == 4 && s->helper != BAD_SOCKET)
    {
        return s->helper;
    }
#endif
    return s->fd;
}


/*----------------------------------------------------------------------------*/
/* Errors                                                                     */
/*----------------------------------------------------------------------------*/

struct ErrInfo
{
    const char *name;
    const char *text;
};

// One entry per error a program is likely to meet; the text is ours, so
// that a message reads the same on the three systems.
static ErrInfo errInfo(int code)
{
#ifdef _WIN32
    switch (code)
    {
        case WSAECONNREFUSED:  return {"ECONNREFUSED",  "connection refused"};
        case WSAETIMEDOUT:     return {"ETIMEDOUT",     "timed out"};
        case WSAEHOSTUNREACH:  return {"EHOSTUNREACH",  "host unreachable"};
        case WSAENETUNREACH:   return {"ENETUNREACH",   "network unreachable"};
        case WSAEADDRINUSE:    return {"EADDRINUSE",    "address already in use"};
        case WSAEADDRNOTAVAIL: return {"EADDRNOTAVAIL", "address not available"};
        case WSAEACCES:        return {"EACCES",        "permission denied"};
        case WSAECONNRESET:    return {"ECONNRESET",    "connection reset by peer"};
        case WSAECONNABORTED:  return {"ECONNABORTED",  "connection aborted"};
        case WSAENOTCONN:      return {"ENOTCONN",      "not connected"};
        case WSAESHUTDOWN:     return {"EPIPE",         "connection closed for writing"};
        case WSAEAFNOSUPPORT:  return {"EAFNOSUPPORT",  "address family not supported"};
        case WSAENOTSOCK:      return {"ENOTSOCK",      "socket is closed"};
        case WSAEINVAL:        return {"EINVAL",        "invalid argument"};
        case WSAEMSGSIZE:      return {"EMSGSIZE",      "message too long"};
        case WSAENOPROTOOPT:   return {"ENOPROTOOPT",   "option not supported"};
        case WSAEOPNOTSUPP:    return {"EOPNOTSUPP",    "operation not supported"};
    }
#else
    switch (code)
    {
        case ECONNREFUSED:  return {"ECONNREFUSED",  "connection refused"};
        case ETIMEDOUT:     return {"ETIMEDOUT",     "timed out"};
        case EHOSTUNREACH:  return {"EHOSTUNREACH",  "host unreachable"};
        case ENETUNREACH:   return {"ENETUNREACH",   "network unreachable"};
        case EADDRINUSE:    return {"EADDRINUSE",    "address already in use"};
        case EADDRNOTAVAIL: return {"EADDRNOTAVAIL", "address not available"};
        case EACCES:        return {"EACCES",        "permission denied"};
        case ECONNRESET:    return {"ECONNRESET",    "connection reset by peer"};
        case ECONNABORTED:  return {"ECONNABORTED",  "connection aborted"};
        case ENOTCONN:      return {"ENOTCONN",      "not connected"};
        case EPIPE:         return {"EPIPE",         "connection closed for writing"};
        case EAFNOSUPPORT:  return {"EAFNOSUPPORT",  "address family not supported"};
        case EBADF:         return {"EBADF",         "socket is closed"};
        case ENOTSOCK:      return {"ENOTSOCK",      "socket is closed"};
        case EINVAL:        return {"EINVAL",        "invalid argument"};
        case EMSGSIZE:      return {"EMSGSIZE",      "message too long"};
        case ENOPROTOOPT:   return {"ENOPROTOOPT",   "option not supported"};
        case EOPNOTSUPP:    return {"EOPNOTSUPP",    "operation not supported"};
        case EPERM:         return {"EPERM",         "operation not permitted"};
    }
#endif
    return {"", nullptr};
}

// The system's own text for an error number, without a final period.
static std::string systemText(int code)
{
#ifdef _WIN32
    char buf[512] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, (DWORD)code, 0, buf, sizeof(buf), nullptr);
    std::string text = buf;
#else
    std::string text = strerror(code);
#endif
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '.'))
    {
        text.pop_back();
    }
    return text;
}

// The error result: "ERROR", text, name, number, the system's text, layer.
static RexxArrayObject errorArray(RexxMethodContext *context, const std::string &text,
                                  const std::string &name, long long code,
                                  const std::string &sys = "", const char *layer = "TLS")
{
    RexxArrayObject r = context->NewArray(6);
    context->ArrayAppendString(r, "ERROR", 5);
    context->ArrayAppendString(r, text.c_str(), text.size());
    context->ArrayAppendString(r, name.c_str(), name.size());
    context->ArrayAppend(r, context->Int64ToObject(code));
    context->ArrayAppendString(r, sys.c_str(), sys.size());
    context->ArrayAppendString(r, layer, strlen(layer));
    return r;
}

// The text for an error number: ours, or the system's.
static std::string errorText(int code)
{
    ErrInfo e = errInfo(code);
    std::string text = e.text != nullptr ? std::string(e.text) : systemText(code);
    if (e.text == nullptr && !text.empty())
    {
        text[0] = (char)tolower((unsigned char)text[0]);
    }
    return text;
}

static RexxArrayObject errorResult(RexxMethodContext *context, int code)
{
    return errorArray(context, errorText(code), errInfo(code).name, code, systemText(code), "SOCKET");
}

// What a lookup that was refused because too many are under way has as its
// rc (no getaddrinfo's error is this number): EAI_AGAIN to the program, with
// a text of its own, so that it does not read like a resolver's failure.
static const int LOOKUP_TOO_MANY = -21212122;
static const int MAX_LOOKUPS = 64;
// The rc of a lookup never made, of a name that cannot be one (R3): this
// less what is wrong with it (IdnaError). EAI_NONAME to the program.
static const int LOOKUP_BAD_NAME = -21213000;
static bool isBadName(int code)
{
    return code < LOOKUP_BAD_NAME && code > LOOKUP_BAD_NAME - 1000;
}

// getaddrinfo's own errors
static RexxArrayObject gaiErrorResult(RexxMethodContext *context, int code)
{
    const char *name = "";
    std::string text;
    if (code == LOOKUP_TOO_MANY)
    {
        std::string sys =
#ifdef _WIN32
            gai_strerrorA(EAI_AGAIN);
#else
            gai_strerror(EAI_AGAIN);
#endif
        return errorArray(context, "too many lookups under way (" + std::to_string(MAX_LOOKUPS) + ")", "EAI_AGAIN",
                          EAI_AGAIN, sys, "SOCKET");
    }
    if (isBadName(code))
    {
        return errorArray(context, std::string("not a host name: ") + idnaErrorText(LOOKUP_BAD_NAME - code), "EAI_NONAME",
                          EAI_NONAME, "", "SOCKET");
    }
    switch (code)
    {
        case EAI_NONAME: name = "EAI_NONAME"; text = "unknown host"; break;
        case EAI_AGAIN:  name = "EAI_AGAIN";  text = "temporary failure in name resolution"; break;
#if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
        case EAI_NODATA: name = "EAI_NODATA"; text = "unknown host"; break;
#endif
        case EAI_SERVICE: name = "EAI_SERVICE"; text = "unknown port or service"; break;
        default:
#ifdef _WIN32
            text = gai_strerrorA(code);
#else
            text = gai_strerror(code);
#endif
            if (!text.empty())
            {
                text[0] = (char)tolower((unsigned char)text[0]);
            }
    }
#ifdef _WIN32
    std::string sys = gai_strerrorA(code);
#else
    std::string sys = gai_strerror(code);
#endif
    return errorArray(context, text, name, code, sys, "SOCKET");
}

static RexxArrayObject statusResult(RexxMethodContext *context, const char *status, RexxObjectPtr value = NULLOBJECT)
{
    RexxArrayObject r = context->NewArray(2);
    context->ArrayAppendString(r, status, strlen(status));
    if (value != NULLOBJECT)
    {
        context->ArrayAppend(r, value);
    }
    return r;
}

// "AGAIN", the bytes sent so far, the seconds left: a send to be made
// again with the rest.
static RexxArrayObject againSent(RexxMethodContext *context, size_t sent, double left)
{
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "AGAIN", 5);
    context->ArrayAppend(r, context->StringSize(sent));
    context->ArrayAppend(r, context->DoubleToObject(left));
    return r;
}

// n bytes from the system's own randomness, never from a library's that may
// throw (Rony, 22/12/2026): BCryptGenRandom on Windows, arc4random_buf on
// macOS and the BSDs, getrandom on Linux and Solaris/illumos, else
// /dev/urandom. False if none answers.
static bool systemRandom(void *buf, size_t n)
{
#ifdef _WIN32
    return BCryptGenRandom(nullptr, (PUCHAR)buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
    arc4random_buf(buf, n);
    return true;
#else
    unsigned char *p = (unsigned char *)buf;
    size_t have = 0;
  #if defined(__linux__) || defined(__sun)
    while (have < n)
    {
        ssize_t r = getrandom(p + have, n - have, 0);
        if (r > 0)
        {
            have += (size_t)r;
        }
        else if (r < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            break;                     // ENOSYS: an old kernel; the file below
        }
    }
  #endif
    if (have < n)
    {
        int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd < 0)
        {
            return false;
        }
        while (have < n)
        {
            ssize_t r = read(fd, p + have, n - have);
            if (r > 0)
            {
                have += (size_t)r;
            }
            else if (!(r < 0 && errno == EINTR))
            {
                break;
            }
        }
        close(fd);
    }
    return have == n;
#endif
}

// A random number for a file's name, where nothing depends on it being
// secret: the system's, or the clock's if it has none.
static unsigned nameRandom()
{
    unsigned u = 0;
    if (!systemRandom(&u, sizeof(u)))
    {
        static std::atomic<unsigned> count{0};
        u = (unsigned)std::chrono::steady_clock::now().time_since_epoch().count() ^ (++count * 2654435761u);
    }
    return u;
}

static RexxArrayObject closedResult(RexxMethodContext *context)
{
#ifdef _WIN32
    return errorResult(context, WSAENOTSOCK);
#else
    return errorResult(context, EBADF);
#endif
}


/*----------------------------------------------------------------------------*/
/* Helpers                                                                    */
/*----------------------------------------------------------------------------*/

// Not inherited by programs started with ADDRESS SYSTEM; on macOS, no
// SIGPIPE when writing to a closed connection.
static void prepareSocket(sock_t fd)
{
#ifdef _WIN32
    SetHandleInformation((HANDLE)fd, HANDLE_FLAG_INHERIT, 0);
#else
    fcntl(fd, F_SETFD, FD_CLOEXEC);
  #ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
  #endif
#endif
}

static void setBlocking(sock_t fd, bool blocking)
{
#ifdef _WIN32
    u_long mode = blocking ? 0 : 1;
    ioctlsocket(fd, FIONBIO, &mode);
#else
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK));
#endif
}

static bool inProgress(int code)
{
#ifdef _WIN32
    return code == WSAEWOULDBLOCK;
#else
    return code == EINPROGRESS;
#endif
}

static bool interrupted(int code)
{
#ifdef _WIN32
    (void)code;
    return false;
#else
    return code == EINTR;
#endif
}

typedef std::chrono::steady_clock Clock;

// Milliseconds left until the deadline, for poll: -1 means no deadline.
static int msLeft(bool hasDeadline, Clock::time_point deadline)
{
    if (!hasDeadline)
    {
        return -1;
    }
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (left < 0)
    {
        return 0;
    }
    if (left > 0x7fffffff)
    {
        return 0x7fffffff;
    }
    return (int)left;
}

// Waits until the socket is ready for events, or the deadline. Returns 1
// ready, 0 timeout, -1 error (code in *err).
static int waitFor(sock_t fd, short events, bool hasDeadline, Clock::time_point deadline, int *err)
{
    for (;;)
    {
        struct pollfd p;
        p.fd = fd;
        p.events = events;
        p.revents = 0;
        int rc = pollsock(&p, 1, msLeft(hasDeadline, deadline));
        if (rc > 0)
        {
            return 1;
        }
        if (rc == 0)
        {
            return 0;
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        *err = e;
        return -1;
    }
}

static Clock::time_point deadlineFrom(double seconds)
{
    return Clock::now() + std::chrono::milliseconds((long long)(seconds * 1000.0 + 0.5));
}

// HALT. ooRexx's HALT (Ctrl-C, SIGTERM, a HALT from the API) is a flag on
// the Rexx activation that called a native method, seen only when that
// activation runs its next clause: a native call that waits for the
// network until something arrives would keep it waiting forever. So no
// native call waits more than SLICE_MS: it returns "AGAIN" (with the time
// left), and oosockets.cls calls it again, running a clause in between,
// where a HALT is raised. On Unix, a signal also ends the wait at once
// (poll is interrupted).
// Nor does a call that need not wait, because the network goes on a little at
// a time, last more than that: a write of much data to a peer that reads
// slowly, a TLS record that comes byte by byte. It returns "AGAIN" too, once
// SLICE_MS have gone by (sliceEnd).
static const int SLICE_MS = 100;

static Clock::time_point sliceFromNow()
{
    return Clock::now() + std::chrono::milliseconds(SLICE_MS);
}

// As waitFor, but for SLICE_MS at most: 1 ready, 0 the deadline came, 2
// the slice ended first (or a signal came), -1 error (code in *err).
// fd2, if there is one, is waited for too.
static int waitSlice(sock_t fd, short events, bool hasDeadline, Clock::time_point deadline, int *err,
                     sock_t fd2 = BAD_SOCKET)
{
    int ms = msLeft(hasDeadline, deadline);
    bool sliced = false;
    if (ms < 0 || ms > SLICE_MS)
    {
        ms = SLICE_MS;
        sliced = true;
    }
    struct pollfd p[2];
    p[0].fd = fd;
    p[0].events = events;
    p[0].revents = 0;
    p[1].fd = fd2;
    p[1].events = events;
    p[1].revents = 0;
    int rc = pollsock(p, fd2 != BAD_SOCKET ? 2 : 1, ms);
    if (rc > 0)
    {
        return 1;
    }
    if (rc == 0)
    {
        return sliced ? 2 : 0;
    }
    int e = lastError();
    if (interrupted(e))
    {
        return 2;
    }
    *err = e;
    return -1;
}

// As waitSlice, for any number of sockets (a TCPServerSocket on a name's
// several addresses, P15): 1 when one of them is ready.
static int waitSliceAll(const std::vector<sock_t> &fds, short events, bool hasDeadline, Clock::time_point deadline,
                        int *err)
{
    int ms = msLeft(hasDeadline, deadline);
    bool sliced = false;
    if (ms < 0 || ms > SLICE_MS)
    {
        ms = SLICE_MS;
        sliced = true;
    }
    std::vector<struct pollfd> p(fds.size());
    for (size_t i = 0; i < fds.size(); i++)
    {
        p[i].fd = fds[i];
        p[i].events = events;
        p[i].revents = 0;
    }
    int rc = pollsock(p.data(), (unsigned)p.size(), ms);
    if (rc > 0)
    {
        return 1;
    }
    if (rc == 0)
    {
        return sliced ? 2 : 0;
    }
    int e = lastError();
    if (interrupted(e))
    {
        return 2;
    }
    *err = e;
    return -1;
}

// Seconds left until the deadline (never negative); -1 without one.
static double secondsLeft(bool hasDeadline, Clock::time_point deadline)
{
    if (!hasDeadline)
    {
        return -1;
    }
    double left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count() / 1000.0;
    return left < 0 ? 0 : left;
}

/*----------------------------------------------------------------------------*/
/* Lookups (P21)                                                              */
/*                                                                            */
/* getaddrinfo and getnameinfo cannot be limited or interrupted: a name whose */
/* servers do not answer keeps them for as long as the system's resolver      */
/* goes on trying (five seconds an attempt on Linux, several attempts), and   */
/* a HALT is not seen meanwhile (see "HALT"). So a lookup that may ask the    */
/* network is made in a thread of its own, and the native method that needs   */
/* its answer waits for it a slice at a time, as for a socket: it answers     */
/* "LOOKUP" (or "AGAIN") and is called again with the same arguments, and     */
/* finds the lookup it started in the table below, by its question. A lookup  */
/* nobody waits for any more (a timeout, a HALT) ends on its own; the same    */
/* question asked meanwhile joins it. What never asks the network is          */
/* answered at once, without a thread: an address, or no host at all.         */
/*----------------------------------------------------------------------------*/

// The lookups under way, and those just answered, by their question.
static std::mutex lookupsMu;
static std::map<std::string, std::shared_ptr<Lookup> > lookups;
static std::atomic<int> lookupThreads{0};
// The lookups' threads that have ended, counted, and a condition each one
// signals as it ends: so that a connect that waits for a name's lookups
// wakes when any of them answers, not only the one it waits on (RFC 8305's
// resolution delay: see connectLookups).
static std::mutex lookupsEndedMu;
static std::condition_variable lookupsEndedCv;
static unsigned long lookupsEnded = 0;
// More lookups than MAX_LOOKUPS at a time are refused (EAI_AGAIN, "too many
// lookups under way"): each has a thread, and the threads of lookups that
// were given up are still there.
// An answer is good for the same question for this long: a native method
// that is called again finds the answer of the lookup it waited for (and
// one that asks twice, as DTLS's, asks the network once); a burst of
// datagrams sent to a name is one lookup, not a thread for each.
static const int LOOKUP_KEEP_MS = 1000;

// The question, asked: this is where a lookup waits.
static void lookupRun(Lookup &l)
{
    if (l.q.reverse)
    {
        char name[NI_MAXHOST] = "";
        l.rc = getnameinfo((const struct sockaddr *)&l.q.sa, l.q.saLen, name, sizeof(name), nullptr, 0, NI_NAMEREQD);
        if (l.rc == 0)
        {
            l.name = name;
        }
        return;
    }
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = l.q.family;
    hints.ai_socktype = l.q.socktype;
    hints.ai_protocol = l.q.protocol;
    hints.ai_flags = l.q.flags;
    const char *host = l.q.hasHost ? l.q.host.c_str() : nullptr;
    const char *port = l.q.hasPort ? l.q.port.c_str() : nullptr;
    struct addrinfo *list = nullptr;
    int rc = getaddrinfo(host, port, &hints, &list);
    if (l.q.retryPlain && (rc == EAI_NONAME || rc == EAI_AGAIN || rc == EAI_FAIL
#ifdef EAI_ADDRFAMILY
        || rc == EAI_ADDRFAMILY
#endif
       ))
    {
        // AI_ADDRCONFIG hides loopback addresses on a machine with no other
        // address of that family; try again without it.
        hints.ai_flags = l.q.flags & ~AI_ADDRCONFIG;
        list = nullptr;
        int rc2 = getaddrinfo(host, port, &hints, &list);
        if (rc2 == 0)
        {
            rc = 0;
        }
    }
    if (rc == 0)
    {
        for (struct addrinfo *ai = list; ai != nullptr; ai = ai->ai_next)
        {
            if (ai->ai_addr == nullptr || ai->ai_addrlen > sizeof(struct sockaddr_storage))
            {
                continue;
            }
            Found f;
            f.family = ai->ai_family;
            f.socktype = ai->ai_socktype;
            f.protocol = ai->ai_protocol;
            memset(&f.addr, 0, sizeof(f.addr));
            memcpy(&f.addr, ai->ai_addr, ai->ai_addrlen);
            f.len = (socklen_type)ai->ai_addrlen;
            l.found.push_back(f);
        }
        if (list != nullptr && list->ai_canonname != nullptr)
        {
            l.canonical = list->ai_canonname;
        }
        if (list != nullptr)
        {
            freeaddrinfo(list);
        }
    }
    l.rc = rc;
}

static void lookupThread(std::shared_ptr<Lookup> l)
{
    if (l->q.delayMs > 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(l->q.delayMs));
    }
    lookupRun(*l);
    {
        std::lock_guard<std::mutex> guard(l->mu);
        l->done = true;
        l->doneAt = Clock::now();
    }
    l->cv.notify_all();
    {
        std::lock_guard<std::mutex> guard(lookupsEndedMu);
        lookupsEnded++;
    }
    lookupsEndedCv.notify_all();
    lookupThreads--;
}

// The number of lookups ended so far (see lookupsEnded).
static unsigned long lookupsEndedSoFar()
{
    std::lock_guard<std::mutex> guard(lookupsEndedMu);
    return lookupsEnded;
}

// Waits until a lookup ends after seen lookups had ended, or until the time
// given.
static void waitLookupEnded(unsigned long seen, Clock::time_point until)
{
    std::unique_lock<std::mutex> lock(lookupsEndedMu);
    lookupsEndedCv.wait_until(lock, until, [seen] { return lookupsEnded != seen; });
}

// A lookup's thread may outlive the interpreter that started it (a program
// that embeds ooRexx and ends it while a lookup that was given up still
// waits): the library stays in memory from the first thread on.
static void keepLibraryLoaded()
{
    static std::atomic<bool> kept{false};
    if (kept.exchange(true))
    {
        return;
    }
#ifdef _WIN32
    HMODULE h = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                       (LPCSTR)&lookupThreads, &h);
#else
    Dl_info info;
    if (dladdr((void *)&lookupThreads, &info) != 0 && info.dli_fname != nullptr)
    {
        dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
    }
#endif
}

// A number of milliseconds (1 to 60000) in an environment variable of the
// tests', or 0.
// The tests' switches (OOSOCKETS_TEST_*, read from the environment) are
// compiled only where OOSOCKETS_TEST_SWITCHES is defined: the repository's
// own builds (its CMakeLists.txt), never ooRexx's. Read elsewhere, whoever
// sets a program's environment could make it accept expired certificates
// (Rony's F1, 13/12/2026). The tests that need one ask testSwitches.
static int testMs(const char *variable)
{
#ifndef OOSOCKETS_TEST_SWITCHES
    (void)variable;
    return 0;
#else
    char buf[32] = "";
#ifdef _WIN32
    DWORD n = GetEnvironmentVariableA(variable, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf))
    {
        return 0;
    }
#else
    const char *v = getenv(variable);
    if (v == nullptr || strlen(v) >= sizeof(buf))
    {
        return 0;
    }
    strcpy(buf, v);
#endif
    int ms = atoi(buf);
    return ms > 0 && ms <= 60000 ? ms : 0;
#endif
}

// OOSOCKETS_TEST_LOOKUP_DELAY: for the tests only, the milliseconds a lookup
// that has a thread waits before it asks, so that a slow lookup can be had
// on any machine ("localhost" takes no time); OOSOCKETS_TEST_LOOKUP_DELAY_IPV6,
// the milliseconds more of a lookup of IPv6 addresses alone (RFC 8305's
// resolution delay: see connectLookups).
static int lookupTestDelay(int family)
{
    int ms = testMs("OOSOCKETS_TEST_LOOKUP_DELAY");
    if (family == AF_INET6)
    {
        ms += testMs("OOSOCKETS_TEST_LOOKUP_DELAY_IPV6");
    }
    return ms;
}

// One step of a lookup, SLICE_MS at most, or maxWaitMs if it is less (no
// wait at all if wait is false): 1 answered (out has the answer: rc, found,
// canonical, name); 2 not yet, to be called again with the same question; 0
// the deadline came.
static int lookupStep(const Question &question, bool wait, bool hasDeadline, Clock::time_point deadline,
                      std::shared_ptr<Lookup> &out, int maxWaitMs = SLICE_MS)
{
    std::shared_ptr<Lookup> l = std::make_shared<Lookup>();
    l->q = question;
    const Question &q = l->q;
    if (q.badName != 0)
    {
        l->rc = LOOKUP_BAD_NAME - q.badName;
        out = l;
        return 1;
    }
    if (!q.reverse)
    {
        // What asks nobody: no host, or an address.
        if (!q.hasHost)
        {
            lookupRun(*l);
            out = l;
            return 1;
        }
        Lookup n;
        n.q = q;
        n.q.flags = (q.flags | AI_NUMERICHOST) & ~(AI_ADDRCONFIG | AI_CANONNAME);
        n.q.retryPlain = false;
        lookupRun(n);
        if (n.rc == 0)
        {
            l->rc = 0;
            l->found = n.found;
            out = l;
            return 1;
        }
    }
    l->q.delayMs = lookupTestDelay(q.family);
    std::string key = (q.reverse ? "R" : "A");
    if (q.reverse)
    {
        key += std::to_string(q.delayMs) + ",";
        key.append((const char *)&q.sa, sizeof(q.sa));
    }
    else
    {
        key += std::to_string(q.family) + "," +
               std::to_string(q.socktype) + "," + std::to_string(q.protocol) + "," + std::to_string(q.flags) + "," +
               (q.retryPlain ? "1" : "0") + "," + std::to_string(q.delayMs) + "," + q.port + "," +
               (q.hasPort ? "1" : "0") + "," + q.host;
    }
    {
        std::lock_guard<std::mutex> guard(lookupsMu);
        Clock::time_point now = Clock::now();
        for (auto it = lookups.begin(); it != lookups.end(); )
        {
            bool stale;
            {
                std::lock_guard<std::mutex> g2(it->second->mu);
                stale = it->second->done && now - it->second->doneAt > std::chrono::milliseconds(LOOKUP_KEEP_MS);
            }
            if (stale)
            {
                it = lookups.erase(it);
            }
            else
            {
                ++it;
            }
        }
        auto at = lookups.find(key);
        if (at != lookups.end())
        {
            l = at->second;
        }
        else
        {
            if (lookupThreads >= MAX_LOOKUPS)
            {
                l->rc = LOOKUP_TOO_MANY;
                out = l;
                return 1;
            }
            keepLibraryLoaded();
            lookupThreads++;
            bool started = true;
            try
            {
                std::thread(lookupThread, l).detach();
            }
            catch (...)
            {
                started = false;
            }
            if (!started)
            {
                // No thread to be had: as before P21, in this one.
                lookupThreads--;
                lookupRun(*l);
                out = l;
                return 1;
            }
            lookups[key] = l;
        }
    }
    bool done;
    {
        std::unique_lock<std::mutex> lock(l->mu);
        if (!l->done && wait)
        {
            int ms = msLeft(hasDeadline, deadline);
            int most = maxWaitMs < SLICE_MS ? (maxWaitMs < 1 ? 1 : maxWaitMs) : SLICE_MS;
            if (ms < 0 || ms > most)
            {
                ms = most;
            }
            l->cv.wait_for(lock, std::chrono::milliseconds(ms), [&l] { return l->done; });
        }
        done = l->done;
    }
    if (done)
    {
        out = l;                       // it stays in the table: see LOOKUP_KEEP_MS
        return 1;
    }
    if (hasDeadline && Clock::now() >= deadline)
    {
        return 0;
    }
    return 2;
}

// The question of a getaddrinfo. host nullptr: none (with AI_PASSIVE, every
// address). Every name a program gives is asked for through here, and is
// made ASCII here (R3).
static Question addressQuestion(const char *host, const char *port, int socktype, int protocol, int flags,
                                bool retryPlain = false)
{
    Question q;
    memset(&q.sa, 0, sizeof(q.sa));
    q.hasHost = host != nullptr;
    if (host != nullptr)
    {
        q.badName = idnaToAscii(host, q.host);
    }
    q.hasPort = port != nullptr;
    q.port = port != nullptr ? port : "";
    q.socktype = socktype;
    q.protocol = protocol;
    q.flags = flags;
    q.retryPlain = retryPlain;
    return q;
}

// What a function that answers with an error code answers while its lookup
// is under way (no system's error and no getaddrinfo's is this number).
static const int LOOKUP_PENDING = -21212121;
// The same, when the lookup's limit ran out first.
static const int LOOKUP_TIMED_OUT = -21212123;

// "LOOKUP": the native method is to be called again with the same
// arguments (and, where it has one, the timeout that is left).
static RexxArrayObject lookupAgain(RexxMethodContext *context, bool hasDeadline, Clock::time_point deadline)
{
    RexxArrayObject r = context->NewArray(2);
    context->ArrayAppendString(r, "LOOKUP", 6);
    context->ArrayAppend(r, context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    return r;
}

// What a lookup's step says when it has no answer: "TIMEOUT", or "LOOKUP"
// and the seconds left (the method is called again with them).
static RexxArrayObject lookupWaits(RexxMethodContext *context, int step, bool hasDeadline,
                                   Clock::time_point deadline)
{
    if (step == 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    return lookupAgain(context, hasDeadline, deadline);
}

// An address as text: IPv6 as "::1", IPv4-mapped IPv6 as plain IPv4.
static void addressText(const struct sockaddr *sa, std::string &host, int &port)
{
    char buf[INET6_ADDRSTRLEN + 32] = "";
    host = "";
    port = 0;
    if (sa->sa_family == AF_INET6)
    {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)sa;
        port = ntohs(s6->sin6_port);
        const unsigned char *b = (const unsigned char *)&s6->sin6_addr;
        static const unsigned char mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
        if (memcmp(b, mapped, 12) == 0)
        {
            snprintf(buf, sizeof(buf), "%u.%u.%u.%u", b[12], b[13], b[14], b[15]);
            host = buf;
            return;
        }
        if (getnameinfo(sa, sizeof(struct sockaddr_in6), buf, sizeof(buf), nullptr, 0, NI_NUMERICHOST) == 0)
        {
            host = buf;
        }
    }
    else if (sa->sa_family == AF_INET)
    {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)sa;
        port = ntohs(s4->sin_port);
        if (getnameinfo(sa, sizeof(struct sockaddr_in), buf, sizeof(buf), nullptr, 0, NI_NUMERICHOST) == 0)
        {
            host = buf;
        }
    }
    else if (sa->sa_family == AF_UNIX)
    {
        // A Unix domain socket's path; "" for a socket without one (a
        // client's own end; on Linux, a server's peer). The caller has
        // cleared the structure: a system may fill in only the family.
        const UnixAddr *u = (const UnixAddr *)sa;
        size_t n = 0;
        while (n < sizeof(u->sun_path) && u->sun_path[n] != '\0')
        {
            n++;
        }
        host.assign(u->sun_path, n);
        if (n == 0 && sizeof(u->sun_path) > 1 && u->sun_path[1] != '\0')
        {
            // Linux's abstract name: a NUL, then the name (ours have no NUL
            // in them; the rest of the structure was cleared)
            n = 1;
            while (n < sizeof(u->sun_path) && u->sun_path[n] != '\0')
            {
                n++;
            }
            host.assign(u->sun_path, n);
        }
    }
}

static void setCself(RexxMethodContext *context, Sock *s)
{
    context->SetObjectVariable("CSELF", context->NewPointer(s));
}

#ifdef _WIN32
static void schSayGoodbye(Sock *s, Sch *c);
  #define TLS_BY_SCHANNEL(s) ((s)->sch != nullptr)
#else
  #define TLS_BY_SCHANNEL(s) false
#endif

// How a socket is closed. CLOSE_NORMAL: TLS says goodbye, and the system
// goes on sending what it has. CLOSE_ABORT (TCPSocket~abort): the connection
// is reset at once, nothing more is sent, not even TLS's goodbye.
enum CloseMode { CLOSE_NORMAL, CLOSE_ABORT };

static void removeUnixFile(Sock *s);
static void outerGoodbye(Sock *s);
static void outerClosed(Sock *s);

static void relayClose(UdpRelay *r);
#ifdef _WIN32
static void schRelease(Sock *s);
#endif
static void closeSock(Sock *s, CloseMode mode = CLOSE_NORMAL)
{
    if (s == nullptr)
    {
        return;
    }
    s->closing = true;
    std::lock_guard<std::mutex> guard(s->mu);
    relayClose(s->relay);            // the association ends with its connection to the proxy
    struct UnixFile                  // a UnixServerSocket's file goes when its socket has
    {
        Sock *s;
        ~UnixFile() { removeUnixFile(s); }
    } unixFile{s};
#ifdef _WIN32
    struct Release
    {
        Sock *s;
        ~Release() { schRelease(s); }
    } release{s};
#endif
    for (sock_t t : s->trying)
    {
        closesock(t);
    }
    s->trying.clear();
    s->rawCapture.reset();           // who receives has it still, until it sees closing
    if (s->helper != BAD_SOCKET)
    {
        closesock(s->helper);
        s->helper = BAD_SOCKET;
    }
    for (sock_t &l : s->listeners)
    {
        if (l != BAD_SOCKET)
        {
            // shutdown first, as below: it wakes an accept on Linux
#ifdef _WIN32
            shutdown(l, SD_BOTH);
#else
            shutdown(l, SHUT_RDWR);
#endif
            closesock(l);
            l = BAD_SOCKET;
        }
    }
    if (s->fd != BAD_SOCKET && mode == CLOSE_ABORT)
    {
        // SO_LINGER on, zero seconds: close drops what is still to be sent
        // and resets the connection. No shutdown before it: that would send
        // the end of the stream first, and the peer could read it as a
        // normal close. (A wait in another activity ends with its slice.)
        struct linger l;
        memset(&l, 0, sizeof(l));
        l.l_onoff = 1;
        l.l_linger = 0;
        setsockopt(s->fd, SOL_SOCKET, SO_LINGER, (const char *)&l, sizeof(l));
        outerClosed(s);
        closesock(s->fd);
        s->fd = BAD_SOCKET;
        return;
    }
    if (s->fd != BAD_SOCKET)
    {
        // TLS: tell the peer (close_notify), if the socket takes it now.
#ifdef _WIN32
        if (s->sch != nullptr)
        {
            schSayGoodbye(s, s->sch);
        }
#endif
        if (s->ssl != nullptr || TLS_BY_SCHANNEL(s) || s->outer != nullptr)
        {
            if (s->ssl != nullptr)
            {
                ERR_clear_error();
                SSL_shutdown(s->ssl);
                ERR_clear_error();
            }
            outerGoodbye(s);
            // What has arrived and was not read (TLS 1.3 session tickets,
            // typically) would make the close a reset (RST), and the peer
            // could lose what it has not read yet: drop it first.
            char junk[16384];
            for (int i = 0; i < 64; i++)
            {
                long n = (long)recv(s->fd, junk, sizeof(junk), 0);   // non-blocking
                if (n <= 0)
                {
                    break;
                }
            }
        }
        // shutdown first: on Linux, close alone does not wake a recv or an
        // accept blocked in another activity on this socket.
#ifdef _WIN32
        shutdown(s->fd, SD_BOTH);
#else
        shutdown(s->fd, SHUT_RDWR);
#endif
        outerClosed(s);
        closesock(s->fd);
        s->fd = BAD_SOCKET;
    }
}


/*----------------------------------------------------------------------------*/
/* TLS                                                                        */
/*                                                                            */
/* OpenSSL does the TLS (loaded when first used, ossl.h; on Windows only for  */
/* DTLS and OOSOCKETS_TLS=openssl: see "Schannel" below). Who                 */
/* decides whether the server's certificate is good:                          */
/*   - when the program trusts certificates explicitly (TLSOptions~trust),    */
/*     OpenSSL, with those as its only anchors, and the host name;            */
/*   - otherwise the system: Linux, OpenSSL with the system's store; macOS,   */
/*     SecTrustEvaluateWithError; Windows, CertGetCertificateChain and        */
/*     CertVerifyCertificateChainPolicy (both from inside the handshake, so   */
/*     that a refused certificate ends it with an alert).                     */
/* Revocation is checked only when the program asks: lists it gives, or      */
/* stapled OCSP responses (see "Revocation lists" and "OCSP responses").      */
/*                                                                            */
/* Once TLS starts, the socket is non-blocking: each SSL call is made under   */
/* the Sock's lock, and the waiting (poll) is done outside it, so that one    */
/* activity can read while another writes.                                    */
/*----------------------------------------------------------------------------*/

static bool wouldBlock(int code)
{
#ifdef _WIN32
    return code == WSAEWOULDBLOCK;
#else
    return code == EAGAIN || code == EWOULDBLOCK;
#endif
}

// The wire under a Sock's TLS: its socket or, through a TLS proxy, the TLS
// connection to the proxy (see "Through a TLS proxy"). As send and recv on a
// non-blocking socket: how many bytes; 0 from wireRecv, the end; -1 and the
// error in err. Under the Sock's lock.
static long wireSend(Sock *s, const char *data, size_t len, int &err);
static long wireRecv(Sock *s, char *data, size_t len, int &err);

// What to wait for on the socket, when TLS wants to read or to write.
static short wireWait(Sock *s, short wanted)
{
    return s->outer != nullptr && s->wireWants != 0 ? s->wireWants : wanted;
}

// Our BIO: send and recv on the Sock's socket. Not OpenSSL's socket BIO,
// which writes with write(): on Linux, a SIGPIPE when the peer is gone.
static int bioWrite(BIO *b, const char *data, int len)
{
    Sock *s = (Sock *)BIO_get_data(b);
    BIO_clear_retry_flags(b);
    for (;;)
    {
        int e = 0;
        long n = wireSend(s, data, (size_t)len, e);
        if (n >= 0)
        {
            return (int)n;
        }
        if (interrupted(e))
        {
            continue;
        }
        s->ioError = e;
        if (wouldBlock(e))
        {
            s->ioError = 0;
            BIO_set_retry_write(b);
        }
        return -1;
    }
}

static int bioRead(BIO *b, char *data, int len)
{
    Sock *s = (Sock *)BIO_get_data(b);
    BIO_clear_retry_flags(b);
    for (;;)
    {
        int e = 0;
        long n = wireRecv(s, data, (size_t)len, e);
        if (n > 0)
        {
            return (int)n;
        }
        if (n == 0)
        {
#ifdef BIO_FLAGS_IN_EOF
            BIO_set_flags(b, BIO_FLAGS_IN_EOF);
#endif
            return 0;
        }
        if (interrupted(e))
        {
            continue;
        }
        s->ioError = e;
        if (wouldBlock(e))
        {
            s->ioError = 0;
            BIO_set_retry_read(b);
        }
        return -1;
    }
}

static long bioCtrl(BIO *b, int cmd, long num, void *ptr)
{
    (void)num; (void)ptr;
    switch (cmd)
    {
        case BIO_CTRL_FLUSH:
            return 1;
#ifdef BIO_FLAGS_IN_EOF
        case BIO_CTRL_EOF:
            return BIO_test_flags(b, BIO_FLAGS_IN_EOF) != 0;
#endif
        default:
            (void)b;
            return 0;
    }
}

static int bioCreate(BIO *b)
{
    BIO_set_init(b, 1);
    return 1;
}

static BIO_METHOD *sockBioMethod()
{
    static std::once_flag once;
    static BIO_METHOD *method = nullptr;
    std::call_once(once, []()
    {
        method = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "oosockets");
        BIO_meth_set_write(method, bioWrite);
        BIO_meth_set_read(method, bioRead);
        BIO_meth_set_ctrl(method, bioCtrl);
        BIO_meth_set_create(method, bioCreate);
    });
    return method;
}

// What a TLS operation came to.
// TLS_FETCH: a client's handshake waits for something to be fetched (see
// "Online checking and missing intermediates").
enum TlsStatus { TLS_OK, TLS_EOF, TLS_TIMEOUT, TLS_AGAIN, TLS_CLOSED, TLS_SOCKET_ERROR, TLS_SSL_ERROR, TLS_FETCH };

struct TlsOutcome
{
    TlsStatus status = TLS_OK;
    int socketError = 0;          // TLS_SOCKET_ERROR
    unsigned long sslError = 0;   // TLS_SSL_ERROR: ERR_get_error()'s
    long verifyResult = X509_V_OK;
    bool handshaking = false;     // the handshake had not finished
    long schStatus = 0;           // Windows: Schannel's status, when it failed
    bool peerIsClient = false;    // the server's side (PeerCheck)
    TrustError trust;             // why the system refused the peer's certificate
};

// What a TLSOptions says, as oosockets.cls hands it over (TLSOptions~settings):
// an array of [1] the certificates trusted, each as DER (none: the system
// decides), [2] minVersion, [3] the file with this end's certificate and
// key ("": none), [4] its password, [5] clientCertificate ("none",
// "request", "require": a server's), [6] the application protocols (ALPN),
// [7] every certificate given, each an array of its file, its password,
// the names it is for (SNI: a server's; [3] and [4] are the first's), and
// the file's bytes as last read well (TLSOptions reads its files again when
// they change, and keeps the last good ones); [8] the revocation lists, each
// an array of a RevocationList and the text of its file's problem ("" if
// none); [9] the certificates in the lists' files (issuers of indirect
// lists). See "Revocation lists". [10] ocspStapling ("none", "request",
// "require": a client's), [11] ocspMaxAge (seconds); each certificate of [7]
// has a fifth item, the OCSP responses to staple (DER: the certificate's,
// then its chain's, "" where there is none; an empty array, none). See
// "OCSP responses".
struct TlsIdentity
{
    std::string file;
    std::string password;
    std::string data;                  // the file's bytes as last read well (TLSOptions); "": read the file
    std::vector<std::string> names;    // lowercase; "*.example.org" for any one label
    std::vector<std::string> staple;   // OCSP responses to staple: its own, its chain's ("" none)
    bool fetch = false;                // the server fetches them itself ("fetch", step 4)
};

struct RevocationSet;

// Windows: why the last attempt to put a file's intermediate certificates
// where Schannel looks for them failed, by file; none: it did not (or was
// not made). TLSOptions~problems shows it (tls_store_problem; see
// schIntermediates).
static std::mutex storeProblemsMu;
static std::map<std::string, std::string> storeProblems;

// What a client asks of stapling (TLSOptions~ocspStapling, ocspMaxAge).
struct OcspWay
{
    int mode = 0;                    // 0 none, 1 request, 2 require
    long long maxAge = 86400;        // seconds, for a response without nextUpdate
    // Checking a responder's own certificate online: a response about it
    // counts only if signed by its issuer or by a responder that needs no
    // check (id-pkix-ocsp-nocheck), so that the check ends (a responder
    // cannot vouch for itself).
    bool responderCheck = false;
};

// What a client asks of online checking (TLSOptions~onlineRevocation) and
// whether it fetches missing intermediates (TLSOptions~fetchIntermediates).
struct OnlineWay
{
    int mode = 0;                    // 0 none, 1 soft, 2 hard
    bool intermediates = true;
};

struct TlsSettings
{
    std::shared_ptr<RevocationSet> rev;   // nullptr: no lists, no check
    OcspWay ocsp;
    OnlineWay online;
    RexxArrayObject trusted = NULLOBJECT;
    std::string minVersion = "1.2";
    std::string maxVersion = "1.3";    // TLSOptions~maxVersion (Rony's (g), 13/12/2026)
    std::string file;
    std::string password;
    int clientCert = 0;           // 0 none, 1 request, 2 require
    std::vector<std::string> protocols;
    std::vector<TlsIdentity> ids;
    std::string session;          // resumption: what its sessions are kept by ("": off)
};

// The strings of a Rexx array (none for anything else).
static std::vector<std::string> stringsOf(RexxMethodContext *context, RexxObjectPtr o)
{
    std::vector<std::string> v;
    if (o == NULLOBJECT || !context->IsArray(o))
    {
        return v;
    }
    RexxArrayObject a = (RexxArrayObject)o;
    size_t count = context->ArrayItems(a);
    for (size_t i = 1; i <= count; i++)
    {
        RexxObjectPtr item = context->ArrayAt(a, i);
        if (item != NULLOBJECT)
        {
            RexxStringObject str = context->ObjectToString(item);
            v.push_back(std::string(context->StringData(str), context->StringLength(str)));
        }
    }
    return v;
}

static std::shared_ptr<RevocationSet> revocationSettings(RexxMethodContext *context, RexxArrayObject a);

static std::string sessionSettings(RexxMethodContext *context, const TlsSettings &t, const std::string &where);

static TlsSettings tlsSettings(RexxMethodContext *context, RexxArrayObject a)
{
    TlsSettings t;
    auto text = [&](size_t i)
    {
        RexxObjectPtr o = context->ArrayAt(a, i);
        if (o == NULLOBJECT)
        {
            return std::string();
        }
        RexxStringObject str = context->ObjectToString(o);
        return std::string(context->StringData(str), context->StringLength(str));
    };
    RexxObjectPtr trusted = context->ArrayAt(a, 1);
    t.trusted = trusted != NULLOBJECT ? (RexxArrayObject)trusted : context->NewArray(0);
    t.minVersion = text(2);
    t.file = text(3);
    t.password = text(4);
    std::string mode = text(5);
    t.clientCert = mode == "require" ? 2 : mode == "request" ? 1 : 0;
    t.protocols = stringsOf(context, context->ArrayAt(a, 6));
    RexxObjectPtr ids = context->ArrayAt(a, 7);
    if (ids != NULLOBJECT && context->IsArray(ids))
    {
        size_t count = context->ArrayItems((RexxArrayObject)ids);
        for (size_t i = 1; i <= count; i++)
        {
            RexxObjectPtr one = context->ArrayAt((RexxArrayObject)ids, i);
            if (one == NULLOBJECT || !context->IsArray(one))
            {
                continue;
            }
            std::vector<std::string> parts = stringsOf(context, one);
            TlsIdentity id;
            id.file = parts.size() > 0 ? parts[0] : "";
            id.password = parts.size() > 1 ? parts[1] : "";
            id.names = stringsOf(context, context->ArrayAt((RexxArrayObject)one, 3));
            id.data = parts.size() > 3 ? parts[3] : "";
            id.staple = stringsOf(context, context->ArraySize((RexxArrayObject)one) >= 5
                                               ? context->ArrayAt((RexxArrayObject)one, 5) : NULLOBJECT);
            id.fetch = parts.size() > 5 && parts[5] == "1";
            t.ids.push_back(id);
        }
    }
    if (t.ids.empty() && !t.file.empty())
    {
        TlsIdentity id;
        id.file = t.file;
        id.password = t.password;
        t.ids.push_back(id);
    }
    t.rev = revocationSettings(context, a);
    if (context->ArraySize(a) >= 11)
    {
        std::string stapling = text(10);
        t.ocsp.mode = stapling == "require" ? 2 : stapling == "request" ? 1 : 0;
        std::string age = text(11);
        if (!age.empty())
        {
            t.ocsp.maxAge = atoll(age.c_str());
        }
    }
    if (context->ArraySize(a) >= 13)
    {
        std::string online = text(12);
        t.online.mode = online == "hard" ? 2 : online == "soft" ? 1 : 0;
        t.online.intermediates = text(13) != "0";
    }
    if (context->ArraySize(a) >= 14 && text(14) == "1.2")
    {
        t.maxVersion = "1.2";
    }
    if (context->ArraySize(a) >= 15 && !text(15).empty())
    {
        t.session = sessionSettings(context, t, text(15));
    }
    return t;
}

// The application protocols as ALPN sends them (RFC 7301): each name after
// its length in a byte. Names of 1 to 255 bytes (TLSOptions~protocols).
static std::string alpnWire(const std::vector<std::string> &protocols)
{
    std::string w;
    for (const std::string &p : protocols)
    {
        if (!p.empty() && p.size() <= 255)
        {
            w += (char)p.size();
            w += p;
        }
    }
    return w;
}

// The names in an ALPN list (wire form, as alpnWire makes it); false if it
// is not well formed.
static bool alpnNames(const unsigned char *p, size_t n, std::vector<std::string> &names)
{
    size_t i = 0;
    while (i < n)
    {
        size_t len = p[i];
        if (len == 0 || i + 1 + len > n)
        {
            return false;
        }
        names.push_back(std::string((const char *)p + i + 1, len));
        i += 1 + len;
    }
    return true;
}

// The protocol a server chooses (ALPN): the first of its own (ours, in
// its order) that the client offers (theirs). "" if none.
static std::string alpnChoose(const std::vector<std::string> &ours, const std::vector<std::string> &theirs)
{
    for (const std::string &p : ours)
    {
        if (std::find(theirs.begin(), theirs.end(), p) != theirs.end())
        {
            return p;
        }
    }
    return "";
}

// Whether host is an IP address, not a name.
static bool isAddress(const std::string &host);

// A host name as SNI sends it and a certificate has it: in its ASCII form
// (R3), and without the dot a fully qualified name may end with
// ("www.example.org."), which RFC 6066 (3) leaves out of SNI and
// certificates never have. (A name that has no ASCII form stays as it is,
// and no certificate is for it; oosockets.cls refuses it before.)
static std::string sniName(const std::string &h)
{
    std::string n;
    if (idnaToAscii(h, n) != IDNA_OK)
    {
        n = h;
    }
    while (n.size() > 1 && n.back() == '.')
    {
        n.pop_back();
    }
    return n;
}

// Whether a certificate's name (lowercase; "*.example.org" for any one
// label) is for host, the name a client asked for (SNI).
static bool sniMatches(const std::string &pattern, const std::string &host)
{
    std::string h;
    for (char ch : host)
    {
        h += (char)tolower((unsigned char)ch);
    }
    while (!h.empty() && h.back() == '.')
    {
        h.pop_back();
    }
    if (pattern.size() > 2 && pattern.compare(0, 2, "*.") == 0)
    {
        size_t dot = h.find('.');
        return dot != std::string::npos && dot > 0 && h.compare(dot + 1, std::string::npos, pattern, 2,
                                                                std::string::npos) == 0;
    }
    return h == pattern;
}

// Which of a client's certificates (P20 (e)) to present to a server that
// asks for one: the first whose chain (each certificate's issuer and
// subject, DER: names) has one of the authorities the server named (DER);
// the first one when none has, or the server named none (Schannel shows a
// TLS 1.3 server's none).
static size_t clientChoose(const std::vector<std::vector<std::string>> &names, const std::vector<std::string> &named)
{
    for (size_t i = 0; i < names.size(); i++)
    {
        for (const std::string &n : names[i])
        {
            if (std::find(named.begin(), named.end(), n) != named.end())
            {
                return i;
            }
        }
    }
    return 0;
}

#ifdef _WIN32
// HELLO-PARSER-BEGIN
// What a client's first flight says that a Schannel server must know before
// Schannel reads it (P20): the name it asks for (SNI) and the application
// protocols it offers (ALPN); and whether it can do the extended master
// secret (ems, RFC 7627). in: what has arrived, from its first byte.
// 1 when the ClientHello is all there and has been read; 0 when more must
// arrive; -1 when it is not one (Schannel says why). sessionId: the session
// it offers (TLS 1.2), if any.
static int readClientHello(const std::string &in, std::string &serverName, bool &offersAlpn,
                           std::vector<std::string> &alpn, bool *ems = nullptr, std::string *sessionId = nullptr)
{
    serverName.clear();
    offersAlpn = false;
    alpn.clear();
    // The handshake message, from the records it may span (type 22 each).
    std::string hs;
    size_t pos = 0;
    size_t need = 0;                   // the message's length, once known
    for (;;)
    {
        if (need > 0 && hs.size() >= need)
        {
            break;
        }
        if (in.size() < pos + 5)
        {
            return 0;
        }
        const unsigned char *r = (const unsigned char *)in.data() + pos;
        if (r[0] != 22 || r[1] != 3)
        {
            return -1;
        }
        size_t len = ((size_t)r[3] << 8) | r[4];
        if (len == 0 || len > 16384 + 2048)
        {
            return -1;
        }
        if (in.size() < pos + 5 + len)
        {
            return 0;
        }
        hs.append(in, pos + 5, len);
        pos += 5 + len;
        if (need == 0 && hs.size() >= 4)
        {
            const unsigned char *h = (const unsigned char *)hs.data();
            if (h[0] != 1)             // client_hello
            {
                return -1;
            }
            need = 4 + (((size_t)h[1] << 16) | ((size_t)h[2] << 8) | h[3]);
            if (need > 65536)
            {
                return -1;
            }
        }
    }
    const unsigned char *p = (const unsigned char *)hs.data();
    size_t end = need, i = 4;
    auto skip8 = [&](void) { if (i + 1 > end) return false; size_t n = p[i]; i += 1 + n; return i <= end; };
    auto skip16 = [&](void) { if (i + 2 > end) return false; size_t n = ((size_t)p[i] << 8) | p[i + 1]; i += 2 + n; return i <= end; };
    i += 2 + 32;                       // client_version, random
    if (sessionId != nullptr && i < end && i + 1 + p[i] <= end)
    {
        sessionId->assign((const char *)p + i + 1, p[i]);
    }
    if (i > end || !skip8() || !skip16() || !skip8())   // session_id, cipher_suites, compression_methods
    {
        return -1;
    }
    if (i == end)
    {
        return 1;                      // no extensions
    }
    if (i + 2 > end)
    {
        return -1;
    }
    size_t extEnd = i + 2 + (((size_t)p[i] << 8) | p[i + 1]);
    i += 2;
    if (extEnd > end)
    {
        return -1;
    }
    while (i + 4 <= extEnd)
    {
        unsigned type = ((unsigned)p[i] << 8) | p[i + 1];
        size_t len = ((size_t)p[i + 2] << 8) | p[i + 3];
        size_t d = i + 4;
        if (d + len > extEnd)
        {
            return -1;
        }
        if (type == 0 && len >= 2)     // server_name
        {
            size_t listEnd = d + 2 + (((size_t)p[d] << 8) | p[d + 1]);
            size_t j = d + 2;
            while (listEnd <= d + len && j + 3 <= listEnd)
            {
                size_t n = ((size_t)p[j + 1] << 8) | p[j + 2];
                if (j + 3 + n > listEnd)
                {
                    break;
                }
                if (p[j] == 0 && serverName.empty())   // host_name
                {
                    serverName.assign((const char *)p + j + 3, n);
                }
                j += 3 + n;
            }
        }
        else if (type == 16 && len >= 2)   // application_layer_protocol_negotiation
        {
            size_t n = ((size_t)p[d] << 8) | p[d + 1];
            if (2 + n <= len)
            {
                offersAlpn = alpnNames(p + d + 2, n, alpn) && !alpn.empty();
                if (!offersAlpn)
                {
                    alpn.clear();
                }
            }
        }
        else if (type == 23 && ems != nullptr)   // extended_master_secret
        {
            *ems = true;
        }
        i = d + len;
    }
    return 1;
}
// HELLO-PARSER-END
#endif

// Which of a server's certificates (ids) is for host: the first whose names
// have it (an exact name before a wildcard's); 0, the first given, when
// none has, or no name was asked for.
static size_t sniChoose(const std::vector<TlsIdentity> &ids, const std::string &host)
{
    if (host.empty())
    {
        return 0;
    }
    for (int wild = 0; wild < 2; wild++)
    {
        for (size_t i = 0; i < ids.size(); i++)
        {
            for (const std::string &n : ids[i].names)
            {
                bool isWild = n.compare(0, 2, "*.") == 0;
                if (isWild == (wild == 1) && sniMatches(n, host))
                {
                    return i;
                }
            }
        }
    }
    return 0;
}

#ifdef _WIN32
// The certificates trusted explicitly, as DER strings (for Schannel).
static std::vector<std::string> trustedDers(RexxMethodContext *context, RexxArrayObject trusted)
{
    std::vector<std::string> ders;
    size_t count = context->ArrayItems(trusted);
    for (size_t i = 1; i <= count; i++)
    {
        RexxObjectPtr item = context->ArrayAt(trusted, i);
        if (item != NULLOBJECT)
        {
            RexxStringObject der = context->ObjectToString(item);
            ders.push_back(std::string(context->StringData(der), context->StringLength(der)));
        }
    }
    return ders;
}
#endif

// Runs call(ssl) until it succeeds, retrying when OpenSSL wants to read or
// write, waiting outside the lock (until the deadline, if there is one;
// TLS_AGAIN after SLICE_MS of waiting: see waitSlice; calling it again
// goes on where it was).
// call returns what SSL_xxx returns: > 0 success.
// The checks left for after the handshake (see "Checks after the
// handshake"), under s's lock: 0 none left, 1 something to fetch (s->fetch),
// 2 failed (s->trust; the connection refused from now on).
static int sslAfterHandshake(Sock *s);
static void sessionResumed(SSL *ssl, SSL_CTX *ctx, PeerCheck *s);
static void serverSessionGood(SSL *ssl, PeerCheck *s);
static void serverSessionBad(SSL *ssl, PeerCheck *s);
static void serverTicket(SSL *ssl, PeerCheck *s);

// The outcome of a connection whose checks after the handshake failed: as a
// failed handshake's.
static void postFailedOutcome(PeerCheck *s, TlsOutcome &out)
{
    out.status = TLS_SSL_ERROR;
    out.handshaking = true;
    out.peerIsClient = s->peerIsClient;
    out.trust = s->trust;
    out.verifyResult = X509_V_ERR_APPLICATION_VERIFICATION;
}

template <class Call>
static TlsOutcome tlsRun(Sock *s, bool hasDeadline, Clock::time_point deadline, Call call)
{
    Clock::time_point sliceEnd = sliceFromNow();
    TlsOutcome out;
    for (;;)
    {
        int rc, sslErr;
        sock_t fd;
        short wants;
        {
            std::lock_guard<std::mutex> guard(s->mu);
            if (s->fd == BAD_SOCKET || s->ssl == nullptr)
            {
                out.status = TLS_CLOSED;
                return out;
            }
            if (s->handshakeEnd)
            {
                return *s->handshakeEnd;
            }
            if (s->postFailed)
            {
                postFailedOutcome(s, out);
                return out;
            }
            fd = s->fd;
            ERR_clear_error();
            s->ioError = 0;
            // Until the handshake has been made, and the checks after it
            // passed, a read or a write makes only the handshake.
            bool handshake = !s->peerKept || s->post != 0;
            rc = handshake ? SSL_do_handshake(s->ssl) : call(s->ssl);
            if (!s->peerKept && SSL_is_init_finished(s->ssl))
            {
                sslPeerCertificates(s->ssl, s->peerDers);
                if (!s->peerIsClient)
                {
                    sslIssuerNames(s->ssl, s->issuerNames);
                }
                s->peerKept = true;
                sessionResumed(s->ssl, s->ctx, s);
            }
            if (rc > 0 && s->post != 0)
            {
                int a = sslAfterHandshake(s);
                if (a == 1)
                {
                    out.status = TLS_FETCH;
                    return out;
                }
                if (a == 2)
                {
                    postFailedOutcome(s, out);
                    return out;
                }
            }
            if (rc > 0 && handshake)
            {
                serverSessionGood(s->ssl, s);
                continue;                        // now the call itself
            }
            if (rc > 0)
            {
                out.status = TLS_OK;
                return out;
            }
            sslErr = SSL_get_error(s->ssl, rc);
            wants = wireWait(s, sslErr == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT);
            out.handshaking = !SSL_is_init_finished(s->ssl);
            out.socketError = s->ioError;
            out.sslError = ERR_peek_last_error();
            out.verifyResult = SSL_get_verify_result(s->ssl);
            out.peerIsClient = s->peerIsClient;
            out.trust = s->trust;
            ERR_clear_error();
            out.status = sslErr == SSL_ERROR_ZERO_RETURN ? TLS_EOF
                         // A socket error; or none: the peer closed without close_notify.
                         : sslErr == SSL_ERROR_SYSCALL ? (out.socketError != 0 ? TLS_SOCKET_ERROR : TLS_EOF)
                         : TLS_SSL_ERROR;
            if (handshake && sslErr != SSL_ERROR_WANT_RETRY_VERIFY && sslErr != SSL_ERROR_WANT_READ
                && sslErr != SSL_ERROR_WANT_WRITE)
            {
                s->handshakeEnd = std::make_shared<TlsOutcome>(out);
            }
        }
        if (sslErr == SSL_ERROR_WANT_RETRY_VERIFY)
        {
            out.status = TLS_FETCH;
            return out;
        }
        if (sslErr == SSL_ERROR_WANT_READ || sslErr == SSL_ERROR_WANT_WRITE)
        {
            int err = 0;
            int w = waitSlice(fd, wants, hasDeadline, deadline, &err);
            if (w == 0)
            {
                out.status = TLS_TIMEOUT;
                return out;
            }
            if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
            {
                out.status = TLS_AGAIN;
                return out;
            }
            if (w < 0)
            {
                out.status = TLS_SOCKET_ERROR;
                out.socketError = err;
                return out;
            }
            continue;
        }
        return out;
    }
}


/* ---- is OpenSSL there? -------------------------------------------------- */

// OpenSSL is loaded the first time it is needed (ossl.h): from
// OOSOCKETS_OPENSSL's directory if it is set; else the system's (Linux), the
// OpenSSL of Homebrew or MacPorts (macOS; Rony, 29/10/2026: the package
// manager keeps it current, ooSockets ships none), or the DLLs next to
// oosockets.dll (Windows, where only DTLS and OOSOCKETS_TLS=openssl need
// it). Without it the plain sockets work, and every way into OpenSSL's
// TLS or DTLS asks this first.
static bool opensslHere()
{
    std::string why;
    return osslLoad(why);
}

// .TLSOptions~openSSLVersion: the version string of the OpenSSL that
// ooSockets has loaded, or loads now ("OpenSSL 3.5.1 1 Jul 2025"); .nil if
// there is none (Rony, 6/12/2026: a program can see which one was taken).
RexxMethod0(RexxObjectPtr, tls_openssl_version)
{
    std::string why;
    if (!osslLoad(why))
    {
        return context->Nil();
    }
    return (RexxObjectPtr)context->String(osslVersionText.c_str());
}

// The error for a way into TLS when OpenSSL is not there.
static RexxArrayObject opensslMissing(RexxMethodContext *context)
{
    std::string why;
    osslLoad(why);
    return errorArray(context, why, "OPENSSL", 0);
}

// TLS and DTLS need Windows 10 or Windows Server 2016: on an older Windows
// every way into them says so, as it does on a system without OpenSSL, and
// all the rest works (Rony, 30/12/2026; Schannel's errors there point
// elsewhere, such as "wrong password for the PKCS#12 file"). NULLOBJECT on
// any other system. RtlGetVersion, since GetVersionEx says 6.2 to a program
// whose manifest does not name the later ones.
// OOSOCKETS_TEST_WINDOWS_VERSION: for the tests only, on every system, the
// version times ten (63 is 6.3, Windows 8.1).
static RexxArrayObject windowsTooOld(RexxMethodContext *context)
{
    unsigned long major = 10, minor = 0;
#ifdef _WIN32
    typedef LONG (WINAPI *GetVersionFunction)(OSVERSIONINFOW *);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    GetVersionFunction getVersion =
        ntdll == nullptr ? nullptr : (GetVersionFunction)(void *)GetProcAddress(ntdll, "RtlGetVersion");
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    if (getVersion != nullptr && getVersion(&v) == 0)
    {
        major = v.dwMajorVersion;
        minor = v.dwMinorVersion;
    }
#endif
    int test = testMs("OOSOCKETS_TEST_WINDOWS_VERSION");
    if (test > 0)
    {
        major = (unsigned long)(test / 10);
        minor = (unsigned long)(test % 10);
    }
    if (major >= 10)
    {
        return NULLOBJECT;
    }
    return errorArray(context, "TLS and DTLS need Windows 10, Windows Server 2016 or later (this is Windows version " +
                      std::to_string(major) + "." + std::to_string(minor) + ")", "WINDOWS", 0);
}

// OpenSSL's reason for an error, without its library prefix.
static std::string sslReason(unsigned long e)
{
    const char *r = e != 0 ? ERR_reason_error_string(e) : nullptr;
    if (r != nullptr)
    {
        return r;
    }
    char buf[256];
    ERR_error_string_n(e, buf, sizeof(buf));
    return buf;
}

// OpenSSL's whole text for an error ("error:0A000086:SSL routines::certificate
// verify failed"), the system's own.
static std::string sslText(unsigned long e)
{
    if (e == 0)
    {
        return "";
    }
    char buf[256];
    ERR_error_string_n(e, buf, sizeof(buf));
    return buf;
}

static TrustError opensslTrustError(long v);
static RexxArrayObject trustResult(RexxMethodContext *context, const TrustError &t);
static void usageOf(TrustError &t, bool client);
static bool noClientCertificate(const TlsOutcome &o);
// A server that must have its clients' certificate (clientCertificate
// "require") and got none.
static const char *const NO_CLIENT_CERT = "the client sent no certificate";
// The name and the number (OpenSSL's reason) of a peer that sent none, the
// same with every TLS (Rony, 19/12/2026).
static const char *const NO_PEER_CERT_NAME = "TLS_NO_PEER_CERTIFICATE";
static const int NO_PEER_CERT_NUMBER = 199;

static void noPeerCertificate(TrustError &t, bool client)
{
    t = TrustError();
    t.set = true;
    t.name = NO_PEER_CERT_NAME;
    t.code = NO_PEER_CERT_NUMBER;
    t.text = client ? NO_CLIENT_CERT : "the server sent no certificate";
}
// ALPN (TLSOptions~protocols): the client offered protocols, none of them
// the server's; both ends say so.
static const char *const NO_ALPN = "handshake failed: no application protocol in common";
static bool noAlpn(const TlsOutcome &o);
#ifdef _WIN32
static RexxArrayObject secResult(RexxMethodContext *context, SECURITY_STATUS st, const char *prefix,
                                 const char *name = nullptr);
#endif

// The result of a TLS read or write that failed on an established connection.
static RexxArrayObject tlsIoResult(RexxMethodContext *context, const TlsOutcome &o)
{
    switch (o.status)
    {
        case TLS_EOF:     return statusResult(context, "EOF");
        case TLS_TIMEOUT: return statusResult(context, "TIMEOUT");
        case TLS_CLOSED:  return closedResult(context);
        case TLS_SOCKET_ERROR: return errorResult(context, o.socketError);
        default:
#ifdef _WIN32
            if (o.schStatus != 0)
            {
                return secResult(context, (SECURITY_STATUS)o.schStatus, o.handshaking ? "handshake failed: " : "", "TLS");
            }
#endif
            // "ERROR:TLS handshake failed: tlsv1 alert unknown ca" as the
            // description (the handshake of an accepted socket happens on
            // its first read or write).
            if (o.handshaking && noAlpn(o))
            {
                return errorArray(context, NO_ALPN, "TLS", (long long)ERR_GET_REASON(o.sslError), sslText(o.sslError));
            }
            if (o.handshaking && o.peerIsClient)
            {
                // ... and what a server found wrong with its client's
                // certificate (TLSOptions~clientCertificate)
                if (noClientCertificate(o))
                {
                    return errorArray(context, std::string("handshake failed: ") + NO_CLIENT_CERT, NO_PEER_CERT_NAME,
                                      (long long)ERR_GET_REASON(o.sslError), sslText(o.sslError));
                }
                TrustError t = o.trust;
                if (!t.set && o.verifyResult != X509_V_OK && o.verifyResult != X509_V_ERR_APPLICATION_VERIFICATION)
                {
                    t = opensslTrustError(o.verifyResult);
                    usageOf(t, true);
                }
                if (t.set)
                {
                    t.text = "handshake failed: " + t.text;
                    return trustResult(context, t);
                }
            }
            if (o.handshaking && o.verifyResult != X509_V_OK && o.verifyResult != X509_V_ERR_APPLICATION_VERIFICATION)
            {
                TrustError t = o.trust.set ? o.trust : opensslTrustError(o.verifyResult);
                return trustResult(context, t);
            }
            return errorArray(context, (o.handshaking ? "handshake failed: " : "") + sslReason(o.sslError),
                              "TLS", (long long)ERR_GET_REASON(o.sslError), sslText(o.sslError));
    }
}

/* ---- why a certificate was refused ---------------------------------------- */

// The common reasons read the same on the three systems.
static const char *CERT_EXPIRED   = "certificate has expired";
static const char *CERT_NOT_YET   = "certificate is not yet valid";
static const char *CERT_HOST      = "certificate does not match the host name";
static const char *CERT_UNTRUSTED = "certificate is not trusted";
static const char *CERT_REVOKED   = "certificate has been revoked";
static const char *CERT_USAGE     = "certificate is not for a TLS server";
static const char *CERT_USAGE_CLIENT = "certificate is not for a TLS client";
// A client's certificate is for a TLS client, or not.
static void usageOf(TrustError &t, bool client)
{
    if (client && t.text == CERT_USAGE)
    {
        t.text = CERT_USAGE_CLIENT;
    }
}

// OpenSSL's server, which must have a certificate of its client, got none.
static bool noAlpn(const TlsOutcome &o)
{
    int r = ERR_GET_REASON(o.sslError);
    return o.status == TLS_SSL_ERROR
           && (r == SSL_R_NO_APPLICATION_PROTOCOL || r == SSL_AD_REASON_OFFSET + TLS1_AD_NO_APPLICATION_PROTOCOL);
}

static bool noClientCertificate(const TlsOutcome &o)
{
    return o.peerIsClient && o.status == TLS_SSL_ERROR
           && ERR_GET_REASON(o.sslError) == SSL_R_PEER_DID_NOT_RETURN_A_CERTIFICATE;
}

static TrustError opensslTrustError(long v)
{
    TrustError t;
    t.sys = X509_verify_cert_error_string(v);
    t.set = true;
    t.code = v;
    switch (v)
    {
        case X509_V_ERR_CERT_HAS_EXPIRED:
            t.name = "X509_V_ERR_CERT_HAS_EXPIRED"; t.text = CERT_EXPIRED; break;
        case X509_V_ERR_CERT_NOT_YET_VALID:
            t.name = "X509_V_ERR_CERT_NOT_YET_VALID"; t.text = CERT_NOT_YET; break;
        case X509_V_ERR_HOSTNAME_MISMATCH:
            t.name = "X509_V_ERR_HOSTNAME_MISMATCH"; t.text = CERT_HOST; break;
        case X509_V_ERR_IP_ADDRESS_MISMATCH:
            t.name = "X509_V_ERR_IP_ADDRESS_MISMATCH"; t.text = CERT_HOST; break;
        case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
            t.name = "X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
            t.name = "X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
            t.name = "X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
            t.name = "X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
            t.name = "X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_CERT_UNTRUSTED:
            t.name = "X509_V_ERR_CERT_UNTRUSTED"; t.text = CERT_UNTRUSTED; break;
        case X509_V_ERR_CERT_REVOKED:
            t.name = "X509_V_ERR_CERT_REVOKED"; t.text = CERT_REVOKED; break;
        case X509_V_ERR_INVALID_PURPOSE:
            t.name = "X509_V_ERR_INVALID_PURPOSE"; t.text = CERT_USAGE; break;
        default:
            t.name = "X509_V_ERR";
            t.text = X509_verify_cert_error_string(v);
    }
    return t;
}

// Ours, and the system's own reason after it when it says more ("certificate
// is not trusted: self-signed certificate"; not "timed out" after "connection
// timed out"): Rony, 29/10/2026.
static std::string withReason(const std::string &ours, const std::string &sys)
{
    auto lower = [](std::string x)
    {
        for (char &ch : x)
        {
            ch = (char)tolower((unsigned char)ch);
        }
        return x;
    };
    std::string a = lower(ours), b = lower(sys);
    if (b.empty() || a.find(b) != std::string::npos || b.find(a) != std::string::npos)
    {
        return ours;
    }
    return ours + ": " + sys;
}

// A certificate the system (or OpenSSL) refused, as an error result.
static RexxArrayObject trustResult(RexxMethodContext *context, const TrustError &t)
{
    RexxArrayObject r = errorArray(context, withReason(t.text, t.sys), t.name, t.code, t.sys, "TLS");
    for (const std::string &m : t.more)
    {
        context->ArrayAppendString(r, m.data(), m.size());
    }
    return r;
}

/*----------------------------------------------------------------------------*/
/* Revocation lists (revocation, step 1; Rony, 11 and 12/12/2026)             */
/*                                                                            */
/* A program gives revocation lists (TLSOptions~revocationList); giving one   */
/* asks for the check. ooSockets checks them itself, the same on every        */
/* system, after the chain has been accepted (by OpenSSL, macOS or Windows),  */
/* inside the handshake, against the chain as built: every certificate but    */
/* the anchor (RFC 5280, 6.3). The lists are read here by our own DER reader, */
/* so that 100,000 entries cost a tenth of a second once, not 22 seconds in   */
/* Rexx; a list's header is read in Rexx too (RevocationList), for the       */
/* program. A list's signature is checked by OpenSSL, or by CryptoAPI on      */
/* Windows, once per list and issuer.                                         */
/*                                                                            */
/* What a list covers: its issuer's certificates (complete lists); with an    */
/* issuing distribution point, only those whose CRL distribution points name  */
/* it, of the kind it says (partitioned lists); a delta adds to a complete    */
/* list of the same issuer and scope whose number is at least its base        */
/* (given, it counts, freshestCRL or not), and its removeFromCRL takes a      */
/* certificate on hold off; an indirect list's entries belong to the issuer   */
/* named in their certificateIssuer (or the one before), and it covers        */
/* certificates whose distribution points name its issuer as cRLIssuer, its   */
/* signature checked with a certificate of that issuer that chains to the     */
/* same anchor (the peer's chain, the certificates trusted, or those in the   */
/* list's file). Names are compared in OpenSSL's canonical form (nameKey).    */
/*----------------------------------------------------------------------------*/

// One item of DER: its tag (one byte: no list or certificate has others),
// where its value is and how long it is, where the whole item is.
struct DerPart
{
    unsigned tag = 0;
    const unsigned char *v = nullptr;
    size_t n = 0;
    const unsigned char *at = nullptr;
    size_t whole = 0;
    std::string bytes() const { return std::string((const char *)at, whole); }
    std::string value() const { return std::string((const char *)v, n); }
};

// The item at p (before end): false if there is none whole. p moves past it.
static bool derNext(const unsigned char *&p, const unsigned char *end, DerPart &d)
{
    if (p >= end || end - p < 2)
    {
        return false;
    }
    d.at = p;
    d.tag = p[0];
    if ((d.tag & 0x1F) == 0x1F)
    {
        return false;
    }
    size_t len = p[1];
    const unsigned char *q = p + 2;
    if (len & 0x80)
    {
        size_t k = len & 0x7F;
        if (k == 0 || k > 4 || (size_t)(end - q) < k)
        {
            return false;
        }
        len = 0;
        for (size_t i = 0; i < k; i++)
        {
            len = len * 256 + q[i];
        }
        q += k;
    }
    if ((size_t)(end - q) < len)
    {
        return false;
    }
    d.v = q;
    d.n = len;
    d.whole = (size_t)(q - p) + len;
    p = q + len;
    return true;
}

// The items inside d, in order; false if they do not fill it exactly.
static bool derInside(const DerPart &d, std::vector<DerPart> &items)
{
    items.clear();
    const unsigned char *p = d.v, *end = d.v + d.n;
    while (p < end)
    {
        DerPart x;
        if (!derNext(p, end, x))
        {
            return false;
        }
        items.push_back(x);
    }
    return true;
}

// An INTEGER's value in hexadecimal, uppercase, as Certificate~serial
// writes it (the sign's byte "00" left out); and as a key, with no zeros
// before the first digit that is not one.
static std::string serialHex(const DerPart &d)
{
    static const char *hex = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < d.n; i++)
    {
        s += hex[d.v[i] >> 4];
        s += hex[d.v[i] & 15];
    }
    if (s.size() > 2 && s.compare(0, 2, "00") == 0)
    {
        s.erase(0, 2);
    }
    return s;
}

static std::string serialKey(std::string s)
{
    std::string k;
    for (char c : s)
    {
        if (isxdigit((unsigned char)c))
        {
            k += (char)toupper((unsigned char)c);
        }
    }
    size_t i = k.find_first_not_of('0');
    return i == std::string::npos ? std::string("0") : k.substr(i);
}

// A time of a list or certificate (UTCTime, GeneralizedTime; Z only), as
// seconds since 1970 and as GeneralizedTime's text ("YYYYMMDDHHMMSSZ");
// false if it is neither.
static bool derTimeOf(const DerPart &d, long long &t, std::string &text)
{
    char v[16];
    if (d.tag == 0x17 && d.n == 13)
    {
        if (!isdigit(d.v[0]) || !isdigit(d.v[1]))
        {
            return false;
        }
        bool old = (d.v[0] - '0') * 10 + (d.v[1] - '0') >= 50;
        v[0] = old ? '1' : '2';
        v[1] = old ? '9' : '0';
        memcpy(v + 2, d.v, 13);
    }
    else if (d.tag == 0x18 && d.n == 15)
    {
        memcpy(v, d.v, 15);
    }
    else
    {
        return false;
    }
    if (v[14] != 'Z')
    {
        return false;
    }
    for (int i = 0; i < 14; i++)
    {
        if (!isdigit((unsigned char)v[i]))
        {
            return false;
        }
    }
    auto num = [&](int at, int len)
    {
        int n = 0;
        for (int i = 0; i < len; i++)
        {
            n = n * 10 + (v[at + i] - '0');
        }
        return n;
    };
    long long y = num(0, 4);
    unsigned m = (unsigned)num(4, 2), dd = (unsigned)num(6, 2);
    int hh = num(8, 2), mi = num(10, 2), ss = num(12, 2);
    if (m < 1 || m > 12 || dd < 1 || dd > 31)
    {
        return false;
    }
    // days from 1970-01-01 (Howard Hinnant's days_from_civil)
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + dd - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + (long long)doe - 719468;
    t = days * 86400 + hh * 3600 + mi * 60 + ss;
    text.assign(v, 15);
    return true;
}

// "2026-12-10 12:00:00 UTC", or "2026-12-10", from GeneralizedTime's text.
static std::string timeText(const std::string &g, bool dateOnly = false)
{
    if (g.size() < 14)
    {
        return g;
    }
    std::string d = g.substr(0, 4) + "-" + g.substr(4, 2) + "-" + g.substr(6, 2);
    return dateOnly ? d : d + " " + g.substr(8, 2) + ":" + g.substr(10, 2) + ":" + g.substr(12, 2) + " UTC";
}

// An attribute's name, as Certificate's distinguishedName in oosockets.cls
// writes it (RFC 4514's, and OpenSSL's for the other types); else its
// object identifier in numbers.
static std::string attributeNameOf(const std::string &oid)
{
    static const struct { const char *hex; const char *name; } known[] = {
        { "550403", "CN" }, { "550406", "C" }, { "550407", "L" }, { "550408", "ST" }, { "55040A", "O" },
        { "55040B", "OU" }, { "550409", "STREET" }, { "550405", "serialNumber" }, { "550404", "SN" },
        { "55042A", "GN" }, { "55040C", "title" }, { "0992268993F22C640119", "DC" },
        { "0992268993F22C640101", "UID" }, { "2A864886F70D010901", "emailAddress" }, { "550411", "postalCode" },
        { "55040F", "businessCategory" }, { "550441", "pseudonym" }, { "55042B", "initials" },
        { "550461", "organizationIdentifier" }, { "2B0601040182373C020103", "jurisdictionC" },
        { "2B0601040182373C020102", "jurisdictionST" }, { "2B0601040182373C020101", "jurisdictionL" } };
    static const char *digits = "0123456789ABCDEF";
    std::string hex;
    for (unsigned char c : oid)
    {
        hex += digits[c >> 4];
        hex += digits[c & 15];
    }
    for (const auto &k : known)
    {
        if (hex == k.hex)
        {
            return k.name;
        }
    }
    if (oid.empty())
    {
        return "";
    }
    // Each number in base 128, the last byte without the top bit; in
    // decimal digits (the last first), since one may be a UUID, of 128 bits.
    std::string text;
    std::string n = "0";
    for (unsigned char c : oid)
    {
        unsigned carry = c & 127;
        for (char &d : n)
        {
            unsigned v = (unsigned)(d - '0') * 128 + carry;
            d = (char)('0' + v % 10);
            carry = v / 10;
        }
        for (; carry > 0; carry /= 10)
        {
            n += (char)('0' + carry % 10);
        }
        if (c >= 128)
        {
            continue;
        }
        if (text.empty())
        {
            // 40 times the first arc (0, 1 or 2), and the second
            unsigned a = 2;
            if (n.size() < 3)
            {
                a = std::min((unsigned)atoi(std::string(n.rbegin(), n.rend()).c_str()) / 40, 2u);
            }
            int borrow = (int)(40 * a);
            for (char &d : n)
            {
                int v = (d - '0') - borrow % 10;
                borrow /= 10;
                if (v < 0)
                {
                    v += 10;
                    borrow++;
                }
                d = (char)('0' + v);
            }
            while (n.size() > 1 && n.back() == '0')
            {
                n.pop_back();
            }
            text = std::to_string(a);
        }
        text += "." + std::string(n.rbegin(), n.rend());
        n = "0";
    }
    return text;
}

// The characters of v, each of size bytes (big-endian), as UTF-8.
static std::string utf8From(const std::string &v, size_t size)
{
    std::string out;
    for (size_t i = 0; i + size <= v.size(); i += size)
    {
        unsigned long n = 0;
        for (size_t k = 0; k < size; k++)
        {
            n = n * 256 + (unsigned char)v[i + k];
        }
        if (n < 0x80)
        {
            out += (char)n;
        }
        else if (n < 0x800)
        {
            out += (char)(0xC0 | (n >> 6));
            out += (char)(0x80 | (n & 63));
        }
        else if (n < 0x10000)
        {
            out += (char)(0xE0 | (n >> 12));
            out += (char)(0x80 | ((n >> 6) & 63));
            out += (char)(0x80 | (n & 63));
        }
        else
        {
            out += (char)(0xF0 | ((n >> 18) & 7));
            out += (char)(0x80 | ((n >> 12) & 63));
            out += (char)(0x80 | ((n >> 6) & 63));
            out += (char)(0x80 | (n & 63));
        }
    }
    return out;
}

static std::string hexOf(const std::string &b)
{
    static const char *digits = "0123456789ABCDEF";
    std::string h;
    for (unsigned char c : b)
    {
        h += digits[c >> 4];
        h += digits[c & 15];
    }
    return h;
}

// A Name (its DER) as RFC 4514 writes it, the last first, as
// distinguishedName in oosockets.cls: "CN=Example CA,O=Example".
static std::string nameText(const std::string &der)
{
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart name;
    std::vector<DerPart> sets;
    if (!derNext(p, end, name) || name.tag != 0x30 || !derInside(name, sets))
    {
        return "#" + hexOf(der);
    }
    std::vector<std::string> out;
    for (const DerPart &set : sets)
    {
        std::vector<DerPart> pairs;
        if (set.tag != 0x31 || !derInside(set, pairs))
        {
            return "#" + hexOf(der);
        }
        std::string joined;
        for (const DerPart &pair : pairs)
        {
            std::vector<DerPart> av;
            if (!derInside(pair, av) || av.size() != 2 || av[0].tag != 0x06)
            {
                return "#" + hexOf(der);
            }
            std::string type = attributeNameOf(av[0].value());
            std::string text;
            bool asString = true;
            std::string v = av[1].value();
            switch (av[1].tag)
            {
                case 0x0C: case 0x13: case 0x16: case 0x12: case 0x1A: text = v; break;
                case 0x14: text = utf8From(v, 1); break;
                case 0x1E: text = utf8From(v, 2); break;
                case 0x1C: text = utf8From(v, 4); break;
                default: asString = false;
            }
            if (type.find_first_not_of("0123456789.") == std::string::npos || !asString)
            {
                text = "#" + hexOf(av[1].bytes());
            }
            else
            {
                std::string esc;
                for (size_t i = 0; i < text.size(); i++)
                {
                    unsigned char c = (unsigned char)text[i];
                    if (strchr("\"+,;<>\\", c) != nullptr && c != 0)
                    {
                        esc += '\\';
                        esc += (char)c;
                    }
                    else if (c < 32 || c == 127)
                    {
                        esc += "\\" + hexOf(std::string(1, (char)c));
                    }
                    else if (c == ' ' && (i == 0 || i == text.size() - 1))
                    {
                        esc += "\\ ";
                    }
                    else if (c == '#' && i == 0)
                    {
                        esc += "\\#";
                    }
                    else
                    {
                        esc += (char)c;
                    }
                }
                text = esc;
            }
            if (!joined.empty())
            {
                joined += "+";
            }
            joined += type + "=" + text;
        }
        out.push_back(joined);
    }
    std::string text;
    for (size_t i = out.size(); i > 0; i--)
    {
        text += out[i - 1];
        if (i > 1)
        {
            text += ",";
        }
    }
    return text;
}

// Names compared as RFC 5280 7.1 wants, in OpenSSL's canonical form (its
// x509_name_canon, which openssl verify compares): a string of the types a
// name's strings have (UTF8String, PrintableString, IA5String,
// VisibleString, T61String, BMPString, UniversalString) is taken as UTF-8,
// its leading and trailing spaces removed, each inner run of spaces made
// one, its ASCII letters in lower case; any other value is kept as its DER;
// the attributes of one RDN in any order. Two names are the same if their
// keys (nameKey) are: a list whose issuer is written as a PrintableString,
// or in other case, is the issuer of a certificate whose issuer is a
// UTF8String (Rony, 13/12/2026: compared as bytes, such a list was not
// used, and the certificate it revoked was accepted).
static bool canonText(const DerPart &v, std::string &out)
{
    std::string s = v.value();
    switch (v.tag)
    {
        case 0x0C: case 0x13: case 0x16: case 0x1A: break;
        case 0x14: s = utf8From(s, 1); break;
        case 0x1E: s = utf8From(s, 2); break;
        case 0x1C: s = utf8From(s, 4); break;
        default: return false;
    }
    auto space = [](unsigned char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    out.clear();
    size_t i = 0, n = s.size();
    while (i < n && space(s[i]))
    {
        i++;
    }
    while (n > i && space(s[n - 1]))
    {
        n--;
    }
    for (; i < n; i++)
    {
        unsigned char c = (unsigned char)s[i];
        if (space(c))
        {
            while (i + 1 < n && space(s[i + 1]))
            {
                i++;
            }
            out += ' ';
        }
        else
        {
            out += (char)(c < 0x80 ? tolower(c) : c);
        }
    }
    return true;
}

// The key of the attributes between p and end (one RDN's), in any order:
// false if they are not attributes.
static bool rdnKey(const unsigned char *p, const unsigned char *end, std::string &key)
{
    std::vector<std::string> avas;
    while (p < end)
    {
        DerPart pair;
        std::vector<DerPart> av;
        if (!derNext(p, end, pair) || pair.tag != 0x30 || !derInside(pair, av) || av.size() != 2 || av[0].tag != 0x06)
        {
            return false;
        }
        std::string text, one = hexOf(av[0].value()) + "=";
        if (canonText(av[1], text))
        {
            one += "s" + text;
        }
        else
        {
            one += "t" + hexOf(av[1].bytes());
        }
        avas.push_back(one);
    }
    std::sort(avas.begin(), avas.end());
    key = "{";
    for (const std::string &a : avas)
    {
        key += std::to_string(a.size()) + ":" + a;
    }
    key += "}";
    return true;
}

// A Name's key (its DER): see canonText. A Name that cannot be read is its
// bytes.
static std::string nameKey(const std::string &der)
{
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart name;
    std::vector<DerPart> sets;
    if (!derNext(p, end, name) || name.tag != 0x30 || p != end || !derInside(name, sets))
    {
        return "#" + hexOf(der);
    }
    std::string key = "N";
    for (const DerPart &set : sets)
    {
        std::string one;
        if (set.tag != 0x31 || !rdnKey(set.v, set.v + set.n, one))
        {
            return "#" + hexOf(der);
        }
        key += one;
    }
    return key;
}

// A GeneralName's key: a directoryName ([4]) by its Name's key, any other
// kind (a URI, say) by its bytes.
static std::string generalNameKey(const std::string &der)
{
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart g, n;
    if (derNext(p, end, g) && g.tag == 0xA4)
    {
        const unsigned char *q = g.v, *qend = g.v + g.n;
        if (derNext(q, qend, n) && n.tag == 0x30)
        {
            return "D" + nameKey(n.bytes());
        }
    }
    return "G" + hexOf(der);
}

// A distribution point (of a certificate's CRL distribution points, or a
// list's issuing distribution point): its full names (each GeneralName's
// key), or the name relative to its CRL issuer (the RDN's key), the
// reasons it is for (bits of ReasonFlags, 0: all), and its CRL issuers
// (GeneralName's keys).
struct DistPoint
{
    std::vector<std::string> names;
    std::string relative;
    unsigned reasons = 0;
    std::vector<std::string> crlIssuers;
    std::vector<std::string> uris;   // the full names that are URIs, as written (online checking, step 3)
};

// The URI a GeneralName holds (uniformResourceIdentifier, [6]); "" if it is
// another kind.
static std::string generalNameUri(const DerPart &n)
{
    return n.tag == 0x86 ? std::string((const char *)n.v, n.n) : std::string();
}

// ReasonFlags (a BIT STRING) as bits: bit n of the string is 1 << n.
static unsigned reasonBits(const DerPart &d)
{
    unsigned bits = 0;
    for (size_t i = 1; i < d.n && i < 4; i++)
    {
        for (int b = 0; b < 8; b++)
        {
            if (d.v[i] & (0x80 >> b))
            {
                bits |= 1u << ((i - 1) * 8 + b);
            }
        }
    }
    return bits;
}

// DistributionPointName ([0] in both): fullName [0] or nameRelativeToCRLIssuer [1].
static bool distPointName(const DerPart &d, DistPoint &dp)
{
    std::vector<DerPart> choice;
    if (!derInside(d, choice) || choice.size() != 1)
    {
        return false;
    }
    if (choice[0].tag == 0xA0)
    {
        std::vector<DerPart> names;
        if (!derInside(choice[0], names))
        {
            return false;
        }
        for (const DerPart &n : names)
        {
            dp.names.push_back(generalNameKey(n.bytes()));
            std::string uri = generalNameUri(n);
            if (!uri.empty())
            {
                dp.uris.push_back(uri);
            }
        }
        return true;
    }
    if (choice[0].tag == 0xA1)
    {
        if (!rdnKey(choice[0].v, choice[0].v + choice[0].n, dp.relative))
        {
            dp.relative = "#" + hexOf(choice[0].value());
        }
        return true;
    }
    return false;
}

// What a certificate of the chain says that the check needs.
struct CertFacts
{
    bool ok = false;
    std::string der;
    std::string tbsIssuer;           // Names, as DER
    std::string subject;
    std::string issuerKey;           // their keys (nameKey)
    std::string subjectKey;
    std::string serial;              // as Certificate~serial
    std::string serialDer;           // the INTEGER, as DER (an OCSP request's)
    bool isCA = false;
    bool hasKeyUsage = false;
    bool crlSign = false;
    bool hasCdp = false;
    std::vector<DistPoint> cdps;
    bool freshest = false;           // it names where its delta lists are (freshestCRL)
    std::vector<DistPoint> freshestDps;   // ... these (online checking fetches them)
    // For OCSP (step 2): the subject's public key (the BIT STRING's bits, as
    // a CertID hashes them), the validity, and whether it demands stapling
    // (TLS feature status_request, RFC 7633) or may sign OCSP responses
    // (extKeyUsage id-kp-OCSPSigning).
    std::string keyBits;
    long long notBefore = 0, notAfter = 0;
    bool mustStaple = false;
    bool ocspSigning = false;
    bool ocspNoCheck = false;        // id-pkix-ocsp-nocheck: a responder not to be checked online (RFC 6960 4.2.2.2.1)
    // For online checking and missing intermediates (step 3): the URIs of
    // its authority information access, OCSP responders and caIssuers.
    std::vector<std::string> ocspUris;
    std::vector<std::string> caIssuerUris;
};

// The distribution points of a cRLDistributionPoints or freshestCRL
// extension's value (the same syntax, RFC 5280 4.2.1.13 and 4.2.1.15),
// appended to out; false if it is not one.
static bool distPointsRead(const DerPart &val, std::vector<DistPoint> &out)
{
    std::vector<DerPart> dps;
    if (val.tag != 0x30 || !derInside(val, dps))
    {
        return false;
    }
    for (const DerPart &d : dps)
    {
        std::vector<DerPart> f;
        if (d.tag != 0x30 || !derInside(d, f))
        {
            continue;
        }
        DistPoint dp;
        for (const DerPart &x : f)
        {
            if (x.tag == 0xA0)
            {
                distPointName(x, dp);
            }
            else if (x.tag == 0x81)
            {
                DerPart bits = x;
                dp.reasons = reasonBits(bits);
            }
            else if (x.tag == 0xA2)
            {
                std::vector<DerPart> names;
                if (derInside(x, names))
                {
                    for (const DerPart &n : names)
                    {
                        dp.crlIssuers.push_back(generalNameKey(n.bytes()));
                    }
                }
            }
        }
        out.push_back(dp);
    }
    return true;
}

static CertFacts certFacts(const std::string &der)
{
    CertFacts c;
    c.der = der;
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart cert, tbs;
    std::vector<DerPart> top, items;
    if (!derNext(p, end, cert) || cert.tag != 0x30 || !derInside(cert, top) || top.size() < 3 || top[0].tag != 0x30
        || !derInside(top[0], items))
    {
        return c;
    }
    size_t i = !items.empty() && items[0].tag == 0xA0 ? 1 : 0;
    if (items.size() < i + 6 || items[i].tag != 0x02)
    {
        return c;
    }
    c.serial = serialHex(items[i]);
    c.serialDer = items[i].bytes();
    c.tbsIssuer = items[i + 2].bytes();
    c.subject = items[i + 4].bytes();
    c.issuerKey = nameKey(c.tbsIssuer);
    c.subjectKey = nameKey(c.subject);
    std::vector<DerPart> validity, spki;
    if (derInside(items[i + 3], validity) && validity.size() == 2)
    {
        std::string text;
        derTimeOf(validity[0], c.notBefore, text);
        derTimeOf(validity[1], c.notAfter, text);
    }
    if (derInside(items[i + 5], spki) && spki.size() == 2 && spki[1].tag == 0x03 && spki[1].n >= 1)
    {
        c.keyBits.assign((const char *)spki[1].v + 1, spki[1].n - 1);
    }
    for (size_t j = i + 6; j < items.size(); j++)
    {
        if (items[j].tag != 0xA3)
        {
            continue;
        }
        std::vector<DerPart> wrap, exts;
        if (!derInside(items[j], wrap) || wrap.size() != 1 || !derInside(wrap[0], exts))
        {
            return c;
        }
        for (const DerPart &e : exts)
        {
            std::vector<DerPart> parts;
            if (!derInside(e, parts) || parts.size() < 2 || parts[0].tag != 0x06 || parts.back().tag != 0x04)
            {
                continue;
            }
            std::string oid = hexOf(parts[0].value());
            const unsigned char *q = parts.back().v, *qend = q + parts.back().n;
            DerPart val;
            if (!derNext(q, qend, val))
            {
                continue;
            }
            if (oid == "551D13" && val.tag == 0x30)              // basicConstraints
            {
                std::vector<DerPart> bc;
                if (derInside(val, bc) && !bc.empty() && bc[0].tag == 0x01 && bc[0].n == 1 && bc[0].v[0] != 0)
                {
                    c.isCA = true;
                }
            }
            else if (oid == "551D0F" && val.tag == 0x03)         // keyUsage
            {
                c.hasKeyUsage = true;
                c.crlSign = val.n >= 2 && (val.v[1] & 0x02) != 0;   // bit 6
            }
            else if (oid == "551D2E")                            // freshestCRL
            {
                c.freshest = true;
                distPointsRead(val, c.freshestDps);
            }
            else if (oid == "551D25" && val.tag == 0x30)         // extKeyUsage
            {
                std::vector<DerPart> uses;
                if (derInside(val, uses))
                {
                    for (const DerPart &u : uses)
                    {
                        if (u.tag == 0x06 && hexOf(u.value()) == "2B06010505070309")   // id-kp-OCSPSigning
                        {
                            c.ocspSigning = true;
                        }
                    }
                }
            }
            else if (oid == "2B0601050507300105")                 // id-pkix-ocsp-nocheck
            {
                c.ocspNoCheck = true;
            }
            else if (oid == "2B06010505070118" && val.tag == 0x30)   // TLS feature (RFC 7633)
            {
                std::vector<DerPart> features;
                if (derInside(val, features))
                {
                    for (const DerPart &f : features)
                    {
                        if (f.tag == 0x02 && f.n == 1 && f.v[0] == 5)          // status_request
                        {
                            c.mustStaple = true;
                        }
                    }
                }
            }
            else if (oid == "2B06010505070101" && val.tag == 0x30)   // authorityInfoAccess
            {
                std::vector<DerPart> ads;
                if (derInside(val, ads))
                {
                    for (const DerPart &ad : ads)
                    {
                        std::vector<DerPart> two;
                        if (ad.tag != 0x30 || !derInside(ad, two) || two.size() != 2 || two[0].tag != 0x06)
                        {
                            continue;
                        }
                        std::string method = hexOf(two[0].value());
                        std::string uri = generalNameUri(two[1]);
                        if (uri.empty())
                        {
                            continue;
                        }
                        if (method == "2B06010505073001")         // id-ad-ocsp
                        {
                            c.ocspUris.push_back(uri);
                        }
                        else if (method == "2B06010505073002")    // id-ad-caIssuers
                        {
                            c.caIssuerUris.push_back(uri);
                        }
                    }
                }
            }
            else if (oid == "551D1F" && val.tag == 0x30)         // cRLDistributionPoints
            {
                c.hasCdp = distPointsRead(val, c.cdps) || c.hasCdp;
            }
        }
    }
    c.ok = true;
    return c;
}

// The Name inside a GeneralName that is a directoryName ([4], explicit);
// "" for any other kind.
static std::string directoryNameOf(const std::string &generalName)
{
    const unsigned char *p = (const unsigned char *)generalName.data(), *end = p + generalName.size();
    DerPart g;
    if (!derNext(p, end, g) || g.tag != 0xA4)
    {
        return "";
    }
    const unsigned char *q = g.v, *qend = g.v + g.n;
    DerPart n;
    if (!derNext(q, qend, n) || n.tag != 0x30)
    {
        return "";
    }
    return n.bytes();
}

// One entry of a list: whose certificate (its issuer's Name's key, "" for
// the list's own issuer; then its serial as serialKey), when and why it was
// revoked, from when the key is held compromised.
struct CrlEntry
{
    std::string issuer;
    std::string issuerName;           // that Name's DER, as the list writes it ("" for the list's own issuer)
    std::string serial;               // as the list writes it (Certificate~serial's way)
    size_t skip = 0;                  // its zeros before the first other digit: serialKey is the rest
    std::string date;                 // GeneralizedTime's text
    int reason = -1;                  // CRLReason; -1: none given
    std::string invalidity;           // GeneralizedTime's text, "" if none
};

static size_t keyLength(const CrlEntry &e)
{
    return e.serial.size() - e.skip;
}

static bool entryBefore(const CrlEntry &a, const CrlEntry &b)
{
    if (a.issuer != b.issuer)
    {
        return a.issuer < b.issuer;
    }
    size_t la = keyLength(a), lb = keyLength(b);
    return la != lb ? la < lb : a.serial.compare(a.skip, la, b.serial, b.skip, lb) < 0;
}

// The zeros before a serial's first other digit (its key: serialKey).
static size_t serialSkip(const std::string &s)
{
    size_t i = s.find_first_not_of('0');
    return i == std::string::npos ? (s.empty() ? 0 : s.size() - 1) : i;
}

// A revocation list, read (crlRead). Shared by every RevocationList and
// TLSOptions that has it, and by the connections checking with it.
struct Crl
{
    std::string der;
    std::string tbs;                  // what is signed
    std::string issuer;               // Name, DER
    std::string issuerKey;            // its key (nameKey)
    long long thisUpdate = 0;
    std::string thisUpdateText;
    bool hasNext = false;
    long long nextUpdate = 0;
    std::string nextUpdateText;
    std::string number;               // cRLNumber, hexadecimal ("" if none)
    bool delta = false;
    std::string deltaBase;            // deltaCRLIndicator's base number, hexadecimal
    bool hasIdp = false;
    std::string idp;                  // its scope: the issuing distribution point's, as keys ("" if none)
    DistPoint idpPoint;
    bool onlyUser = false, onlyCA = false, onlyAttr = false, indirect = false;
    unsigned someReasons = 0;
    bool freshest = false;            // it names where its delta lists are (freshestCRL)
    std::vector<DistPoint> freshestDps;   // ... these (online checking fetches them)
    std::vector<CrlEntry> entries;    // sorted (entryBefore)
    // whether its signature verifies with an issuer's certificate (DER): 1, 0
    std::mutex mu;
    std::map<std::string, int> signedWith;
};

// The entry for a certificate of issuer (its Name's key) and serial; nullptr
// if none.
static const CrlEntry *crlFind(const Crl &l, const std::string &issuerKey, const std::string &serial)
{
    CrlEntry want;
    want.issuer = issuerKey == l.issuerKey ? std::string() : issuerKey;
    want.serial = serialKey(serial);
    want.skip = 0;
    auto it = std::lower_bound(l.entries.begin(), l.entries.end(), want, entryBefore);
    if (it != l.entries.end() && !entryBefore(want, *it))
    {
        return &*it;
    }
    return nullptr;
}

static const char *reasonName(int r)
{
    static const char *names[] = { "unspecified", "keyCompromise", "cACompromise", "affiliationChanged",
                                   "superseded", "cessationOfOperation", "certificateHold", "unspecified",
                                   "removeFromCRL", "privilegeWithdrawn", "aACompromise" };
    return r >= 0 && r <= 10 ? names[r] : "unspecified";
}

// Reads a list's DER (RFC 5280, 5.1): false and why if it is not one.
//   CertificateList ::= SEQUENCE { tbsCertList, signatureAlgorithm, signatureValue }
//   TBSCertList ::= SEQUENCE { version OPTIONAL, signature, issuer, thisUpdate,
//     nextUpdate OPTIONAL, revokedCertificates OPTIONAL, [0] crlExtensions OPTIONAL }
static bool crlRead(const std::string &der, Crl &l, std::string &why)
{
    why = "not a revocation list";
    l.der = der;
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart whole;
    std::vector<DerPart> top, items;
    if (!derNext(p, end, whole) || whole.tag != 0x30 || p != end || !derInside(whole, top) || top.size() != 3
        || top[0].tag != 0x30 || top[2].tag != 0x03 || !derInside(top[0], items))
    {
        return false;
    }
    l.tbs = top[0].bytes();
    size_t i = !items.empty() && items[0].tag == 0x02 ? 1 : 0;
    if (items.size() < i + 3 || items[i].tag != 0x30 || items[i + 1].tag != 0x30)
    {
        return false;
    }
    l.issuer = items[i + 1].bytes();
    l.issuerKey = nameKey(l.issuer);
    if (!derTimeOf(items[i + 2], l.thisUpdate, l.thisUpdateText))
    {
        return false;
    }
    size_t j = i + 3;
    if (j < items.size() && (items[j].tag == 0x17 || items[j].tag == 0x18))
    {
        if (!derTimeOf(items[j], l.nextUpdate, l.nextUpdateText))
        {
            return false;
        }
        l.hasNext = true;
        j++;
    }
    const DerPart *revoked = nullptr, *exts = nullptr;
    if (j < items.size() && items[j].tag == 0x30)
    {
        revoked = &items[j];
        j++;
    }
    if (j < items.size() && items[j].tag == 0xA0)
    {
        exts = &items[j];
        j++;
    }
    if (j != items.size())
    {
        return false;
    }
    // the list's extensions first: whether it is indirect
    if (exts != nullptr)
    {
        std::vector<DerPart> wrap, list;
        if (!derInside(*exts, wrap) || wrap.size() != 1 || !derInside(wrap[0], list))
        {
            return false;
        }
        for (const DerPart &e : list)
        {
            std::vector<DerPart> parts;
            if (!derInside(e, parts) || parts.size() < 2 || parts[0].tag != 0x06 || parts.back().tag != 0x04)
            {
                return false;
            }
            std::string oid = hexOf(parts[0].value());
            bool critical = parts.size() == 3 && parts[1].tag == 0x01 && parts[1].n == 1 && parts[1].v[0] != 0;
            const unsigned char *q = parts.back().v, *qend = q + parts.back().n;
            DerPart val;
            if (!derNext(q, qend, val))
            {
                return false;
            }
            if (oid == "551D14" && val.tag == 0x02)              // cRLNumber
            {
                l.number = serialKey(serialHex(val));
            }
            else if (oid == "551D1B" && val.tag == 0x02)         // deltaCRLIndicator
            {
                l.delta = true;
                l.deltaBase = serialKey(serialHex(val));
            }
            else if (oid == "551D1C" && val.tag == 0x30)         // issuingDistributionPoint
            {
                l.hasIdp = true;
                std::vector<DerPart> f;
                if (!derInside(val, f))
                {
                    return false;
                }
                for (const DerPart &x : f)
                {
                    bool yes = x.n == 1 && x.v[0] != 0;
                    switch (x.tag)
                    {
                        case 0xA0: if (!distPointName(x, l.idpPoint)) { return false; } break;
                        case 0x81: l.onlyUser = yes; break;
                        case 0x82: l.onlyCA = yes; break;
                        case 0x83: l.someReasons = reasonBits(x); break;
                        case 0x84: l.indirect = yes; break;
                        case 0x85: l.onlyAttr = yes; break;
                        default: break;
                    }
                }
                // the scope, for a delta's complete list: what the issuing
                // distribution point says, its names by their keys
                l.idp = std::string("I") + (l.onlyUser ? "u" : "") + (l.onlyCA ? "c" : "") + (l.onlyAttr ? "a" : "")
                        + (l.indirect ? "i" : "") + std::to_string(l.someReasons) + "|" + l.idpPoint.relative;
                for (const std::string &n : l.idpPoint.names)
                {
                    l.idp += "|" + std::to_string(n.size()) + ":" + n;
                }
            }
            else if (oid == "551D2E")                            // freshestCRL
            {
                l.freshest = true;
                distPointsRead(val, l.freshestDps);
            }
            else if (critical)                                   // one we do not know: RFC 5280 says not to use it
            {
                why = "an extension it marks critical is not known (" + attributeNameOf(parts[0].value()) + ")";
                return false;
            }
        }
    }
    if (revoked != nullptr)
    {
        static const unsigned char REASON[] = { 0x55, 0x1D, 0x15 }, INVALIDITY[] = { 0x55, 0x1D, 0x18 },
                                    CERT_ISSUER[] = { 0x55, 0x1D, 0x1D };
        auto oidIs = [](const DerPart &o, const unsigned char *want)
        {
            return o.n == 3 && memcmp(o.v, want, 3) == 0;
        };
        const unsigned char *q = revoked->v, *qend = revoked->v + revoked->n;
        std::string current, currentName;     // the issuer of the entries (indirect lists): key, DER
        l.entries.reserve(revoked->n / 32);
        while (q < qend)
        {
            // SEQUENCE { userCertificate INTEGER, revocationDate Time, crlEntryExtensions OPTIONAL }
            DerPart e, serial, date, exts;
            if (!derNext(q, qend, e) || e.tag != 0x30)
            {
                return false;
            }
            const unsigned char *r = e.v, *rend = e.v + e.n;
            if (!derNext(r, rend, serial) || serial.tag != 0x02 || !derNext(r, rend, date))
            {
                return false;
            }
            l.entries.emplace_back();
            CrlEntry &x = l.entries.back();
            x.serial = serialHex(serial);
            x.skip = serialSkip(x.serial);
            long long t;
            if (!derTimeOf(date, t, x.date))
            {
                return false;
            }
            if (r < rend && derNext(r, rend, exts) && exts.tag == 0x30)
            {
                const unsigned char *u = exts.v, *uend = exts.v + exts.n;
                while (u < uend)
                {
                    DerPart ext, oid, val, inner;
                    if (!derNext(u, uend, ext) || ext.tag != 0x30)
                    {
                        return false;
                    }
                    const unsigned char *w = ext.v, *wend = ext.v + ext.n;
                    if (!derNext(w, wend, oid) || oid.tag != 0x06 || !derNext(w, wend, val))
                    {
                        return false;
                    }
                    if (val.tag == 0x01 && !derNext(w, wend, val))          // critical
                    {
                        return false;
                    }
                    if (val.tag != 0x04)
                    {
                        return false;
                    }
                    const unsigned char *z = val.v, *zend = val.v + val.n;
                    if (!derNext(z, zend, inner))
                    {
                        return false;
                    }
                    if (oidIs(oid, REASON) && inner.tag == 0x0A && inner.n == 1)
                    {
                        x.reason = inner.v[0];
                    }
                    else if (oidIs(oid, INVALIDITY) && inner.tag == 0x18)
                    {
                        long long u2;
                        derTimeOf(inner, u2, x.invalidity);
                    }
                    else if (oidIs(oid, CERT_ISSUER) && inner.tag == 0x30 && l.indirect)
                    {
                        std::vector<DerPart> names;
                        if (derInside(inner, names))
                        {
                            for (const DerPart &n : names)
                            {
                                std::string d = directoryNameOf(n.bytes());
                                if (!d.empty())
                                {
                                    std::string k = nameKey(d);
                                    current = k == l.issuerKey ? std::string() : k;
                                    currentName = current.empty() ? std::string() : d;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            x.issuer = current;
            x.issuerName = currentName;
        }
    }
    std::sort(l.entries.begin(), l.entries.end(), entryBefore);
    why.clear();
    return true;
}

// Whether signedDer (a list, or a certificate) verifies with the key of
// issuerDer, a certificate. Windows: CryptoAPI (with Schannel or OpenSSL);
// elsewhere OpenSSL, which TLS there is.
static bool signedBy(const std::string &signedDer, bool list, const std::string &issuerDer)
{
#ifdef _WIN32
    (void)list;
    PCCERT_CONTEXT issuer = CertCreateCertificateContext(X509_ASN_ENCODING, (const BYTE *)issuerDer.data(),
                                                         (DWORD)issuerDer.size());
    if (issuer == nullptr)
    {
        return false;
    }
    CRYPT_DATA_BLOB blob;
    blob.pbData = (BYTE *)signedDer.data();
    blob.cbData = (DWORD)signedDer.size();
    BOOL ok = CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_BLOB, &blob,
                                                CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (void *)issuer, 0, nullptr);
    CertFreeCertificateContext(issuer);
    return ok != FALSE;
#else
    if (!opensslHere())
    {
        return false;
    }
    const unsigned char *ip = (const unsigned char *)issuerDer.data();
    X509 *issuer = d2i_X509(nullptr, &ip, (long)issuerDer.size());
    if (issuer == nullptr)
    {
        return false;
    }
    EVP_PKEY *key = X509_get0_pubkey(issuer);
    bool ok = false;
    const unsigned char *sp = (const unsigned char *)signedDer.data();
    if (key != nullptr && list)
    {
        struct X509_crl_st *crl = d2i_X509_CRL(nullptr, &sp, (long)signedDer.size());
        if (crl != nullptr)
        {
            ok = X509_CRL_verify(crl, key) == 1;
            X509_CRL_free(crl);
        }
    }
    else if (key != nullptr)
    {
        X509 *x = d2i_X509(nullptr, &sp, (long)signedDer.size());
        if (x != nullptr)
        {
            ok = X509_verify(x, key) == 1;
            X509_free(x);
        }
    }
    X509_free(issuer);
    ERR_clear_error();
    return ok;
#endif
}

static bool crlSignedBy(Crl &l, const std::string &issuerDer)
{
    {
        std::lock_guard<std::mutex> guard(l.mu);
        auto it = l.signedWith.find(issuerDer);
        if (it != l.signedWith.end())
        {
            return it->second == 1;
        }
    }
    bool ok = signedBy(l.der, true, issuerDer);
    std::lock_guard<std::mutex> guard(l.mu);
    l.signedWith[issuerDer] = ok ? 1 : 0;
    return ok;
}

// What a connection checks with: the lists given (each with the text of the
// problem its file has, "" if none: TLSOptions~problems), and certificates
// that may be the issuers of indirect lists (those trusted, and those in
// the lists' files).
struct RevocationSet
{
    std::vector<std::shared_ptr<Crl>> lists;
    std::vector<std::string> problems;
    std::vector<std::string> certs;
};

// Whether two lists of GeneralNames have one in common.
static bool shareName(const std::vector<std::string> &a, const std::vector<std::string> &b)
{
    for (const std::string &x : a)
    {
        for (const std::string &y : b)
        {
            if (x == y)
            {
                return true;
            }
        }
    }
    return false;
}

// A certificate of the indirect list's issuer (its Name's key) that may sign
// lists and chains, signature by signature, to a certificate of chain (at
// most eight steps): among chain and rs.certs. "" if there is none.
static std::string listIssuerCert(const RevocationSet &rs, const std::vector<CertFacts> &chain, const std::string &nameKey)
{
    std::vector<CertFacts> pool(chain.begin(), chain.end());
    for (const std::string &d : rs.certs)
    {
        CertFacts f = certFacts(d);
        if (f.ok)
        {
            pool.push_back(f);
        }
    }
    auto inChain = [&](const CertFacts &f)
    {
        for (const CertFacts &c : chain)
        {
            if (c.der == f.der)
            {
                return true;
            }
        }
        return false;
    };
    for (const CertFacts &k : pool)
    {
        if (k.subjectKey != nameKey || (k.hasKeyUsage && !k.crlSign))
        {
            continue;
        }
        const CertFacts *at = &k;
        for (int step = 0; step < 8; step++)
        {
            if (inChain(*at))
            {
                return k.der;
            }
            const CertFacts *up = nullptr;
            for (const CertFacts &p : pool)
            {
                if (p.subjectKey == at->issuerKey && p.der != at->der && signedBy(at->der, false, p.der))
                {
                    up = &p;
                    break;
                }
            }
            if (up == nullptr)
            {
                break;
            }
            at = up;
        }
    }
    return "";
}

// Whether list l covers certificate c, issued by issuer (the next in the
// chain), and the certificate its signature is checked with (issuerDer).
// RFC 5280, 6.3.3 (b).
static bool listCovers(const RevocationSet &rs, const std::vector<CertFacts> &chain, Crl &l, const CertFacts &c,
                       const CertFacts &issuer, std::string &issuerDer)
{
    if (l.onlyAttr || (l.onlyUser && c.isCA) || (l.onlyCA && !c.isCA))
    {
        return false;
    }
    // whose list it is: the certificate's issuer, or (indirect) the CRL
    // issuer one of its distribution points names
    bool byIssuer = l.issuerKey == c.issuerKey;
    const DistPoint *through = nullptr;           // the distribution point naming l's issuer
    if (l.indirect)
    {
        for (const DistPoint &dp : c.cdps)
        {
            for (const std::string &n : dp.crlIssuers)
            {
                if (n == "D" + l.issuerKey)
                {
                    through = &dp;
                }
            }
        }
    }
    if (!byIssuer && through == nullptr)
    {
        return false;
    }
    // its scope: a list with a distribution point's name covers only the
    // certificates whose distribution points name it
    if (!l.idpPoint.names.empty() || !l.idpPoint.relative.empty())
    {
        bool match = false;
        for (const DistPoint &dp : c.cdps)
        {
            if (shareName(dp.names, l.idpPoint.names)
                || (!dp.relative.empty() && dp.relative == l.idpPoint.relative)
                || (dp.names.empty() && dp.relative.empty() && shareName(dp.crlIssuers, l.idpPoint.names)))
            {
                match = true;
            }
        }
        if (!match)
        {
            return false;
        }
    }
    if (byIssuer && issuer.subjectKey == l.issuerKey)
    {
        issuerDer = issuer.der;
    }
    else
    {
        issuerDer = listIssuerCert(rs, chain, l.issuerKey);
    }
    return true;
}

// Whether number a (hexadecimal, as serialKey) is at least b.
static bool numberAtLeast(const std::string &a, const std::string &b)
{
    return a.size() != b.size() ? a.size() > b.size() : a >= b;
}

// The extra items of a revoked certificate's error (Rony's [6]-[10]).
static void revokedError(TrustError &why, const CertFacts &c, const CrlEntry &e, size_t place)
{
    std::string subject = nameText(c.subject);
    why = TrustError();
    why.set = true;
    why.name = "CERT_REVOKED";
    why.text = std::string(CERT_REVOKED) + ": " + subject + ", serial " + c.serial + " (" + reasonName(e.reason)
               + ", " + timeText(e.date, true) + ")";
    why.more = { subject, c.serial, reasonName(e.reason),
                 e.date.substr(0, 4) + "-" + e.date.substr(4, 2) + "-" + e.date.substr(6, 2) + "T"
                     + e.date.substr(8, 2) + ":" + e.date.substr(10, 2) + ":" + e.date.substr(12, 2) + "Z",
                 std::to_string(place) };
}

static bool listError(TrustError &why, const std::string &text)
{
    why = TrustError();
    why.set = true;
    why.name = "CRL";
    why.text = text;
    return false;
}

// The time revocation is checked at: now, plus OOSOCKETS_TEST_CLOCK
// (seconds, read here only, for the tests; test builds only: testMs).
static long long revocationNow()
{
    long long now = (long long)time(nullptr);
#ifdef OOSOCKETS_TEST_SWITCHES
    char shift[32] = "";
#ifdef _WIN32
    DWORD n = GetEnvironmentVariableA("OOSOCKETS_TEST_CLOCK", shift, sizeof(shift));
    if (n == 0 || n >= sizeof(shift))
    {
        shift[0] = '\0';
    }
#else
    const char *v = getenv("OOSOCKETS_TEST_CLOCK");
    if (v != nullptr && strlen(v) < sizeof(shift))
    {
        strcpy(shift, v);
    }
#endif
    now += atoll(shift);
#endif
    return now;
}

// The check (see above): true if no certificate of chain (DER, the peer's
// own first, the anchor last) is revoked by a list of rs; else false and
// why. A list that covers one of them and cannot be used (expired, its
// signature) fails too.
static bool revocationCheck(const RevocationSet &rs, const std::vector<std::string> &chainDers, TrustError &why)
{
    if (rs.lists.empty() || chainDers.size() < 2)
    {
        return true;
    }
    std::vector<CertFacts> chain;
    for (const std::string &d : chainDers)
    {
        chain.push_back(certFacts(d));
    }
    long long now = revocationNow();
    for (size_t i = 0; i + 1 < chain.size(); i++)
    {
        const CertFacts &c = chain[i];
        if (!c.ok)
        {
            continue;
        }
        const CrlEntry *found = nullptr;
        bool removed = false;
        std::vector<Crl *> bases;
        auto usable = [&](size_t k, Crl &l, const std::string &issuerDer)
        {
            std::string who = nameText(l.issuer);
            if (issuerDer.empty())
            {
                return listError(why, "revocation list is not valid: " + who + ": no certificate of its issuer; trust "
                                      + who + "'s certificate, or put it in the list's file");
            }
            CertFacts signer = certFacts(issuerDer);
            if (signer.hasKeyUsage && !signer.crlSign)
            {
                return listError(why, "revocation list is not valid: " + who
                                      + ": its issuer's certificate is not for signing revocation lists");
            }
            if (!crlSignedBy(l, issuerDer))
            {
                return listError(why, "revocation list is not valid: " + who + ": its signature does not verify");
            }
            if (l.hasNext && l.nextUpdate < now)
            {
                std::string text = "revocation list has expired: " + who + ", next update " + timeText(l.nextUpdateText);
                if (k < rs.problems.size() && !rs.problems[k].empty())
                {
                    text += "; " + rs.problems[k];
                }
                return listError(why, text);
            }
            return true;
        };
        for (size_t k = 0; k < rs.lists.size(); k++)
        {
            Crl &l = *rs.lists[k];
            std::string issuerDer;
            if (l.delta || !listCovers(rs, chain, l, c, chain[i + 1], issuerDer))
            {
                continue;
            }
            if (!usable(k, l, issuerDer))
            {
                return false;
            }
            bases.push_back(&l);
            const CrlEntry *e = crlFind(l, c.issuerKey, c.serial);
            if (e != nullptr && e->reason != 8 && found == nullptr)
            {
                found = e;
            }
        }
        for (size_t k = 0; k < rs.lists.size(); k++)
        {
            Crl &d = *rs.lists[k];
            std::string issuerDer;
            if (!d.delta || !listCovers(rs, chain, d, c, chain[i + 1], issuerDer))
            {
                continue;
            }
            // a complete list of its issuer and scope, new enough. Whether
            // the certificate or that list names where the deltas are
            // (freshestCRL, RFC 5280 6.3.3 (c)) does not matter: that is
            // how a client finds deltas, and a delta the program gave has
            // been found (Rony, 13/12/2026: ignoring it would accept a
            // certificate the program's own lists revoke)
            bool based = false;
            for (Crl *b : bases)
            {
                if (b->issuerKey == d.issuerKey && b->idp == d.idp && numberAtLeast(b->number, d.deltaBase))
                {
                    based = true;
                }
            }
            if (!based)
            {
                continue;                      // RFC 5280: not used without its complete list
            }
            if (!usable(k, d, issuerDer))
            {
                return false;
            }
            const CrlEntry *e = crlFind(d, c.issuerKey, c.serial);
            if (e == nullptr)
            {
                continue;
            }
            if (e->reason == 8)                // removeFromCRL: off hold
            {
                removed = true;
            }
            else
            {
                found = e;
                removed = false;
            }
        }
        if (found != nullptr && !(removed && found->reason == 6))
        {
            revokedError(why, c, *found, i + 1);
            return false;
        }
    }
    return true;
}


/*----------------------------------------------------------------------------*/
/* OCSP responses (revocation, step 2: stapling; Rony, 11 and 12/12/2026)     */
/*                                                                            */
/* A client whose TLSOptions~ocspStapling is "request" or "require" asks the  */
/* server for its certificate's status (status_request), and checks what it   */
/* staples here, the same on every system: the response is read by our DER    */
/* reader; it must be for the certificate (its CertID: the issuer's name and  */
/* key hashed, and the serial), signed by the issuer or by a responder the    */
/* issuer made for it (id-kp-OCSPSigning), and current (thisUpdate and        */
/* nextUpdate, five minutes' leeway; without nextUpdate, at most ocspMaxAge   */
/* seconds old). "revoked" fails as a list's entry does; "unknown" counts as  */
/* no response. "require", or a certificate that demands it (must-staple,     */
/* RFC 7633) with "request", fails without one. TLS 1.3 lets a server send    */
/* responses for its chain too: checked the same, where OpenSSL gives them    */
/* (3.6 on). Signatures: OpenSSL's, or CryptoAPI's on Windows.                */
/*----------------------------------------------------------------------------*/

static const char *OCSP_NONE    = "the server sent no OCSP response";
#ifdef _WIN32
static const char *DTLS_STAPLING_OPENSSL = "DTLS with OCSP stapling needs OpenSSL";   // Schannel's DTLS client
#endif
static const char *OCSP_INVALID = "OCSP response is not valid";

// One response of an OCSP response's list (SingleResponse, RFC 6960 4.2.1).
struct OcspSingle
{
    std::string hashOid;             // the CertID's hash, its OID in hexadecimal
    std::string nameHash, keyHash;
    std::string serial;              // as Certificate~serial
    int status = 2;                  // 0 good, 1 revoked, 2 unknown
    std::string revokedAt;           // GeneralizedTime's text
    int reason = -1;
    long long thisUpdate = 0, nextUpdate = -1;
    std::string thisText, nextText;
};

// An OCSP response, read (RFC 6960 4.2.1).
struct OcspResp
{
    int status = -1;                 // responseStatus: 0 successful
    std::string tbs;                 // tbsResponseData, as DER
    std::string sigAlg, sig;         // the signature's algorithm and BIT STRING, as DER
    std::string basic;               // BasicOCSPResponse, as DER
    std::vector<std::string> certs;  // those it carries
    std::vector<OcspSingle> singles;
};

static const char *ocspStatusName(int s)
{
    switch (s)
    {
        case 0: return "successful";
        case 1: return "malformedRequest";
        case 2: return "internalError";
        case 3: return "tryLater";
        case 5: return "sigRequired";
        case 6: return "unauthorized";
        default: return "unknown";
    }
}

// Reads der; false and why if it is not an OCSP response ooSockets can use.
static bool ocspRead(const std::string &der, OcspResp &r, std::string &why)
{
    why = "not an OCSP response";
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart top;
    std::vector<DerPart> parts;
    if (!derNext(p, end, top) || p != end || top.tag != 0x30 || !derInside(top, parts) || parts.empty()
        || parts[0].tag != 0x0A || parts[0].n != 1)
    {
        return false;
    }
    r.status = parts[0].v[0];
    if (r.status != 0)
    {
        return true;                                      // no more to read: it says only that
    }
    std::vector<DerPart> wrap, bytes, basic, data;
    if (parts.size() < 2 || parts[1].tag != 0xA0 || !derInside(parts[1], wrap) || wrap.size() != 1
        || !derInside(wrap[0], bytes) || bytes.size() != 2 || bytes[0].tag != 0x06 || bytes[1].tag != 0x04)
    {
        return false;
    }
    if (hexOf(bytes[0].value()) != "2B0601050507300101")   // id-pkix-ocsp-basic
    {
        why = "not a basic OCSP response";
        return false;
    }
    const unsigned char *q = bytes[1].v, *qend = q + bytes[1].n;
    DerPart b;
    if (!derNext(q, qend, b) || q != qend || b.tag != 0x30 || !derInside(b, basic) || basic.size() < 3
        || basic[0].tag != 0x30 || basic[1].tag != 0x30 || basic[2].tag != 0x03)
    {
        return false;
    }
    r.basic = b.bytes();
    r.tbs = basic[0].bytes();
    r.sigAlg = basic[1].bytes();
    r.sig = basic[2].bytes();
    if (basic.size() > 3 && basic[3].tag == 0xA0)
    {
        std::vector<DerPart> cw, cs;
        if (derInside(basic[3], cw) && cw.size() == 1 && derInside(cw[0], cs))
        {
            for (const DerPart &c : cs)
            {
                r.certs.push_back(c.bytes());
            }
        }
    }
    if (!derInside(basic[0], data))
    {
        return false;
    }
    size_t i = !data.empty() && data[0].tag == 0xA0 ? 1 : 0;   // version
    if (data.size() < i + 3 || (data[i].tag != 0xA1 && data[i].tag != 0xA2) || data[i + 1].tag != 0x18
        || data[i + 2].tag != 0x30)
    {
        return false;
    }
    std::vector<DerPart> list;
    if (!derInside(data[i + 2], list))
    {
        return false;
    }
    for (const DerPart &one : list)
    {
        std::vector<DerPart> f, id, alg;
        if (one.tag != 0x30 || !derInside(one, f) || f.size() < 3 || f[0].tag != 0x30 || !derInside(f[0], id)
            || id.size() != 4 || id[0].tag != 0x30 || !derInside(id[0], alg) || alg.empty() || alg[0].tag != 0x06
            || id[1].tag != 0x04 || id[2].tag != 0x04 || id[3].tag != 0x02)
        {
            return false;
        }
        OcspSingle s;
        s.hashOid = hexOf(alg[0].value());
        s.nameHash = id[1].value();
        s.keyHash = id[2].value();
        s.serial = serialHex(id[3]);
        if (f[1].tag == 0x80)
        {
            s.status = 0;
        }
        else if (f[1].tag == 0xA1)
        {
            s.status = 1;
            std::vector<DerPart> info;
            long long t;
            if (!derInside(f[1], info) || info.empty() || !derTimeOf(info[0], t, s.revokedAt))
            {
                return false;
            }
            if (info.size() > 1 && info[1].tag == 0xA0)
            {
                std::vector<DerPart> rw;
                if (derInside(info[1], rw) && rw.size() == 1 && rw[0].tag == 0x0A && rw[0].n == 1)
                {
                    s.reason = rw[0].v[0];
                }
            }
        }
        else if (f[1].tag == 0x82)
        {
            s.status = 2;
        }
        else
        {
            return false;
        }
        if (f[2].tag != 0x18 || !derTimeOf(f[2], s.thisUpdate, s.thisText))
        {
            return false;
        }
        if (f.size() > 3 && f[3].tag == 0xA0)
        {
            std::vector<DerPart> nw;
            if (!derInside(f[3], nw) || nw.size() != 1 || !derTimeOf(nw[0], s.nextUpdate, s.nextText))
            {
                return false;
            }
        }
        r.singles.push_back(s);
    }
    return true;
}

// The digest of data with the hash whose OID (in hexadecimal) is given:
// SHA-1, SHA-256, SHA-384, SHA-512. False for another, or without the
// means. Windows' own; elsewhere OpenSSL's.
static bool digestOf(const std::string &oid, const std::string &data, std::string &out)
{
#ifdef _WIN32
    ALG_ID alg = oid == "2B0E03021A" ? CALG_SHA1 : oid == "608648016503040201" ? CALG_SHA_256
               : oid == "608648016503040202" ? CALG_SHA_384 : oid == "608648016503040203" ? CALG_SHA_512 : 0;
    if (alg == 0)
    {
        return false;
    }
    BYTE md[64];
    DWORD size = sizeof(md);
    if (!CryptHashCertificate(0, alg, 0, (const BYTE *)data.data(), (DWORD)data.size(), md, &size))
    {
        return false;
    }
    out.assign((const char *)md, size);
    return true;
#else
    if (!opensslHere())
    {
        return false;
    }
    const EVP_MD *md = oid == "2B0E03021A" ? EVP_sha1() : oid == "608648016503040201" ? EVP_sha256()
                     : oid == "608648016503040202" ? EVP_sha384() : oid == "608648016503040203" ? EVP_sha512()
                     : nullptr;
    if (md == nullptr)
    {
        return false;
    }
    unsigned char buf[64];
    unsigned int n = 0;
    if (EVP_Digest(data.data(), data.size(), buf, &n, md, nullptr) != 1)
    {
        return false;
    }
    out.assign((const char *)buf, n);
    return true;
#endif
}

// The response's entry for the certificate c, issued by issuer; nullptr if
// it has none. The CertID's name hash may be over the issuer's subject (as
// OpenSSL makes it) or over c's own issuer field (as RFC 6960 4.1.1 says,
// and pyca/cryptography makes it): the two differ when their encodings do
// (Rony's (h), 13/12/2026); the key hash binds the issuer either way.
static const OcspSingle *ocspFind(const OcspResp &r, const CertFacts &c, const CertFacts &issuer)
{
    for (const OcspSingle &s : r.singles)
    {
        if (serialKey(s.serial) != serialKey(c.serial))
        {
            continue;
        }
        std::string nameHash, fieldHash, keyHash;
        if (!digestOf(s.hashOid, issuer.keyBits, keyHash) || keyHash != s.keyHash)
        {
            continue;
        }
        if ((digestOf(s.hashOid, issuer.subject, nameHash) && nameHash == s.nameHash)
            || (digestOf(s.hashOid, c.tbsIssuer, fieldHash) && fieldHash == s.nameHash))
        {
            return &s;
        }
    }
    return nullptr;
}

// Whether the response has an entry for c by what c itself says: its serial
// and its issuer field's hash (no issuer needed).
static bool ocspNames(const OcspResp &r, const CertFacts &c)
{
    for (const OcspSingle &s : r.singles)
    {
        std::string fieldHash;
        if (serialKey(s.serial) == serialKey(c.serial) && digestOf(s.hashOid, c.tbsIssuer, fieldHash)
            && fieldHash == s.nameHash)
        {
            return true;
        }
    }
    return false;
}

// Whether the response's signature verifies with signer's key.
static bool ocspSignedBy(const OcspResp &r, const std::string &signerDer)
{
#ifdef _WIN32
    // what CryptoAPI checks: SEQUENCE { tbs, algorithm, signature }, as a
    // certificate's is signed
    std::string inner = r.tbs + r.sigAlg + r.sig;
    std::string len;
    size_t n = inner.size();
    if (n < 128)
    {
        len.push_back((char)n);
    }
    else
    {
        std::string b;
        while (n > 0)
        {
            b.insert(b.begin(), (char)(n & 0xFF));
            n >>= 8;
        }
        len.push_back((char)(0x80 | b.size()));
        len += b;
    }
    return signedBy(std::string(1, '\x30') + len + inner, false, signerDer);
#else
    if (!opensslHere())
    {
        return false;
    }
    const unsigned char *bp = (const unsigned char *)r.basic.data();
    OCSP_BASICRESP *bs = d2i_OCSP_BASICRESP(nullptr, &bp, (long)r.basic.size());
    const unsigned char *sp = (const unsigned char *)signerDer.data();
    X509 *signer = d2i_X509(nullptr, &sp, (long)signerDer.size());
    bool ok = false;
    if (bs != nullptr && signer != nullptr)
    {
        OPENSSL_STACK *certs = OPENSSL_sk_new_null();
        if (certs != nullptr && OPENSSL_sk_push(certs, signer) > 0)
        {
            // the signer looked for by the response's responderID among
            // certs only; its signature checked; nothing else (our own checks)
            ok = OCSP_basic_verify(bs, (STACK_OF(X509) *)certs, nullptr, OCSP_NOINTERN | OCSP_NOVERIFY) == 1;
        }
        OPENSSL_sk_free(certs);
    }
    if (signer != nullptr)
    {
        X509_free(signer);
    }
    if (bs != nullptr)
    {
        OCSP_BASICRESP_free(bs);
    }
    ERR_clear_error();
    return ok;
#endif
}

static bool ocspError(TrustError &why, const char *name, const std::string &text)
{
    why = TrustError();
    why.set = true;
    why.name = name;
    why.text = text;
    return false;
}

// Checks the response r for c (place in the chain), issued by issuer, at
// now: what it says of c (0 good, 1 revoked, 2 unknown) in status; false
// and why if it cannot be used, or says c is revoked. responder (if not
// nullptr): the certificate (DER) of the delegated responder that signed
// it, "" if the issuer did. rs (if not nullptr): the lists given, which a
// delegated responder's certificate is checked against too, with or
// without id-pkix-ocsp-nocheck (Rony's (e), 13/12/2026: a list that names
// it is the CA's word); its online check is onlineCheck's.
static bool ocspCheckOne(const OcspWay &w, const OcspResp &r, const CertFacts &c, const CertFacts &issuer,
                         size_t place, long long now, int &status, TrustError &why,
                         std::string *responder = nullptr, const RevocationSet *rs = nullptr)
{
    if (responder != nullptr)
    {
        responder->clear();
    }
    status = 2;
    std::string subject = nameText(c.subject);
    if (r.status != 0)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": its status is " +
                                              ocspStatusName(r.status) + " (" + subject + ")");
    }
    const OcspSingle *s = ocspFind(r, c, issuer);
    if (s == nullptr)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": it is not for " + subject +
                                              ", serial " + c.serial);
    }
    bool signedOk = ocspSignedBy(r, issuer.der);
    std::string delegate;
    if (!signedOk)
    {
        // a responder its issuer made for OCSP (RFC 6960 4.2.2.2), current
        for (const std::string &d : r.certs)
        {
            CertFacts x = certFacts(d);
            if (x.ok && x.ocspSigning && x.issuerKey == issuer.subjectKey && x.notBefore <= now + 300
                && now - 300 <= x.notAfter && (!w.responderCheck || x.ocspNoCheck)
                && signedBy(d, false, issuer.der) && ocspSignedBy(r, d))
            {
                signedOk = true;
                delegate = d;
                break;
            }
        }
    }
    if (!signedOk)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": not signed by " +
                                              nameText(issuer.subject) + " or a responder of its (" + subject + ")");
    }
    if (!delegate.empty() && rs != nullptr)
    {
        TrustError e;
        if (!revocationCheck(*rs, { delegate, issuer.der }, e))
        {
            if (e.name != "CERT_REVOKED")
            {
                why = e;                             // a list that cannot be used: as for the chain
                return false;
            }
            return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": its responder " +
                                                  nameText(certFacts(delegate).subject) + " has been revoked (" +
                                                  subject + ")");
        }
    }
    if (responder != nullptr)
    {
        *responder = delegate;
    }
    if (s->thisUpdate > now + 300)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": made in the future, " +
                                              timeText(s->thisText) + " (" + subject + ")");
    }
    if (s->nextUpdate >= 0 && s->nextUpdate < now - 300)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": it expired on " +
                                              timeText(s->nextText) + " (" + subject + ")");
    }
    if (s->nextUpdate < 0 && now - s->thisUpdate > w.maxAge)
    {
        return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": made " + timeText(s->thisText) +
                                              ", older than ocspMaxAge (" + subject + ")");
    }
    status = s->status;
    if (s->status == 1)
    {
        CrlEntry e;
        e.date = s->revokedAt;
        e.reason = s->reason;
        revokedError(why, c, e, place);             // as a list's: CERT_REVOKED
        return false;
    }
    return true;
}

// The client's check of what the server stapled: responses (DER, as they
// came: TLS 1.2 has one, the server's; TLS 1.3 may have one for each
// certificate it sent), against the chain as built (built: the peer's own
// first, the anchor last). Each response is taken for the certificate it
// names (not by its place: OpenSSL puts them one after the other). True if
// the connection may go on; else false and why. issuers (if not nullptr):
// the issuer each response of byPresented was checked with. byPresented: for each
// certificate the peer presented (presented), its response, "" if none.
static bool ocspCheck(const OcspWay &w, const std::vector<std::string> &presented,
                      const std::vector<std::string> &built, const std::vector<std::string> &responses,
                      std::vector<std::string> &byPresented, TrustError &why, const RevocationSet *rs,
                      std::vector<std::string> *issuers = nullptr)
{
    byPresented.assign(presented.size(), std::string());
    if (issuers != nullptr)
    {
        issuers->assign(presented.size(), std::string());
    }
    if (w.mode == 0 || built.empty())
    {
        return true;
    }
    long long now = revocationNow();
    std::vector<CertFacts> chain;
    for (const std::string &d : built)
    {
        chain.push_back(certFacts(d));
    }
    int leafStatus = -1;                                // -1: no response for it
    std::string leafSays = "unknown";                   // what a response that counts as none says
    for (size_t k = 0; k < responses.size(); k++)
    {
        OcspResp r;
        std::string text;
        std::string leaf = chain[0].ok ? nameText(chain[0].subject) : std::string("the server's certificate");
        if (!ocspRead(responses[k], r, text))
        {
            return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": " + text + " (" + leaf + ")");
        }
        if (r.status != 0)
        {
            // not successful (tryLater, internalError...): unsigned, so it
            // counts as no response, as "unknown" does (Rony's (b),
            // 13/12/2026: Apache staples a made-up tryLater when its
            // responder is down)
            if (k == 0 && leafStatus < 0)
            {
                leafStatus = 2;
                leafSays = ocspStatusName(r.status);
            }
            continue;
        }
        size_t j = 0;
        while (j + 1 < chain.size() && !(chain[j].ok && chain[j + 1].ok && ocspFind(r, chain[j], chain[j + 1])))
        {
            j++;
        }
        if (j + 1 >= chain.size())
        {
            // for a certificate the server sent that the chain as built does
            // not use (a cross-signed intermediate): not ours to judge (Rony's
            // (a), 13/12/2026)
            bool sentUnused = false;
            for (const std::string &d : presented)
            {
                if (std::find(built.begin(), built.end(), d) == built.end())
                {
                    CertFacts x = certFacts(d);
                    if (x.ok && ocspNames(r, x))
                    {
                        sentUnused = true;
                    }
                }
            }
            if (sentUnused)
            {
                continue;
            }
            return ocspError(why, "OCSP_INVALID", std::string(OCSP_INVALID) + ": it is not for " +
                                                  (k == 0 && chain[0].ok ? leaf + ", serial " + chain[0].serial
                                                                         : std::string("a certificate of the chain")));
        }
        int status;
        if (!ocspCheckOne(w, r, chain[j], chain[j + 1], j + 1, now, status, why, nullptr, rs))
        {
            return false;
        }
        if (j == 0)
        {
            leafStatus = status;
        }
        for (size_t i = 0; i < presented.size(); i++)
        {
            if (presented[i] == built[j])
            {
                byPresented[i] = responses[k];
                if (issuers != nullptr)
                {
                    (*issuers)[i] = built[j + 1];
                }
            }
        }
    }
    if (leafStatus != 0 && leafStatus != 1 && (w.mode == 2 || (chain[0].ok && chain[0].mustStaple)))
    {
        return ocspError(why, "OCSP_NONE", leafStatus == 2 ? std::string(OCSP_NONE) + " (its response says " + leafSays + ")"
                                                            : std::string(OCSP_NONE));
    }
    return true;
}

/*----------------------------------------------------------------------------*/
/* Online checking and missing intermediates (revocation, step 3; Rony,      */
/* 11 and 12/12/2026)                                                         */
/*                                                                            */
/* A client whose TLSOptions~onlineRevocation is "soft" or "hard" asks, for   */
/* each certificate of the chain but the anchor that no list given and no    */
/* response stapled speaks for, the OCSP responders its authority information */
/* access names, then the lists its CRL distribution points name: http://    */
/* only. A client whose TLSOptions~fetchIntermediates is on (the default)    */
/* fetches, where OpenSSL builds the chain, an intermediate the server did    */
/* not send from the caIssuers address of the certificate that needs it (as  */
/* macOS and Windows do themselves).                                          */
/*                                                                            */
/* The fetching is oosockets.cls's (plain HTTP over a TCPSocket, the same on  */
/* every system, with TLSOptions~onlineRevocationTimeout for one handshake's  */
/* fetching): the check, inside the handshake, says what it needs            */
/* (PeerCheck::fetch) and stops it (OpenSSL: SSL_set_retry_verify, a client's */
/* only; Schannel: before our next flight); the native method answers        */
/* "REVOCATION", the seconds left and the jobs (kind, URL, OCSP request);     */
/* oosockets.cls fetches them, gives what it got (fetchedRecord: into the    */
/* process's cache, or why not into PeerCheck::tried), and calls the method   */
/* again, which runs the check again. Each source is tried once per           */
/* handshake, in order, so it ends.                                           */
/*                                                                            */
/* The cache is the process's, shared by every connection: a list until its   */
/* nextUpdate, a response until its nextUpdate (or a day after thisUpdate:    */
/* ocspMaxAge is checked at use), an intermediate for a day, and a source     */
/* that failed for a minute (Rony's (f): "soft" goes on, "hard" fails, as if  */
/* it had been asked again).                                                  */
/* .TLSOptions~clearRevocationCache empties it.                               */
/*----------------------------------------------------------------------------*/

static const char *REVOCATION_UNKNOWN = "revocation status not known";

struct Fetched
{
    long long until = 0;
    std::shared_ptr<Crl> crl;            // "CRL"
    std::string ocsp;                    // "OCSP": the response, DER
    std::vector<std::string> certs;      // "CERT": DER
    // a source that failed (Rony's (f), 13/12/2026): why, and when; kept
    // for FAILED_KEEP seconds, so that a responder that does not answer
    // costs one timeout a minute, not one for every connection
    std::string failed;
    long long at = 0;
};

static const long long FAILED_KEEP = 60;

static std::mutex fetchedMu;
static std::map<std::string, Fetched> fetchedCache;

// What the cache has for key, if it is still current.
static bool fetchedGet(const std::string &key, Fetched &f)
{
    std::lock_guard<std::mutex> guard(fetchedMu);
    auto it = fetchedCache.find(key);
    if (it == fetchedCache.end())
    {
        return false;
    }
    if (it->second.until < revocationNow())
    {
        fetchedCache.erase(it);
        return false;
    }
    f = it->second;
    return true;
}

// An http:// URI (the scheme in any case): the only ones fetched.
static bool httpUri(const std::string &u)
{
    if (u.size() < 8)
    {
        return false;
    }
    std::string scheme = u.substr(0, 7);
    for (auto &ch : scheme)
    {
        ch = (char)tolower((unsigned char)ch);
    }
    return scheme == "http://";
}

// An ldap:// or ldaps:// URI: never fetched (Active Directory's usually
// want an authenticated bind; Rony, 12/12/2026), but named in the error.
static bool ldapUri(const std::string &u)
{
    std::string scheme = u.substr(0, 6);
    for (auto &ch : scheme)
    {
        ch = (char)tolower((unsigned char)ch);
    }
    return scheme == "ldap:/" || scheme == "ldaps:";
}

// DER: tag, length, value.
static std::string derTlv(unsigned char tag, const std::string &v)
{
    std::string out(1, (char)tag);
    size_t n = v.size();
    if (n < 128)
    {
        out.push_back((char)n);
    }
    else
    {
        std::string b;
        while (n > 0)
        {
            b.insert(b.begin(), (char)(n & 0xFF));
            n >>= 8;
        }
        out.push_back((char)(0x80 | b.size()));
        out += b;
    }
    return out + v;
}

// The OCSP request for certificate c, issued by issuer (RFC 6960 4.1.1): one
// CertID with SHA-1, as CAs' responders expect; no nonce, so that it may be
// asked with GET and kept. The name hash is over c's own issuer field, as
// 4.1.1 says, not over the issuer's subject: the two differ when their
// encodings do, and a responder answers with the CertID it was asked, which
// OpenSSL 3.6 and later staple only if it is the field's (Rony's S4,
// 15/12/2026). "" without the means to hash.
static std::string ocspRequest(const CertFacts &c, const CertFacts &issuer)
{
    std::string nameHash, keyHash;
    if (!digestOf("2B0E03021A", c.tbsIssuer, nameHash) || !digestOf("2B0E03021A", issuer.keyBits, keyHash)
        || c.serialDer.empty())
    {
        return "";
    }
    std::string alg = derTlv(0x30, std::string("\x06\x05\x2B\x0E\x03\x02\x1A\x05\x00", 9));
    std::string certId = derTlv(0x30, alg + derTlv(0x04, nameHash) + derTlv(0x04, keyHash) + c.serialDer);
    std::string request = derTlv(0x30, certId);
    std::string tbs = derTlv(0x30, derTlv(0x30, request));
    return derTlv(0x30, tbs);
}

// A short-lived subscriber certificate (CA/Browser Forum's Baseline
// Requirements, 1.6.1; checked 12/12/2026): issued from 2026-03-15, valid
// for at most 7 days (604,800 s); from 2024-03-15, at most 10 days (864,000
// s); the validity counts both ends (6.3.2). It needs no revocation
// information, and with "hard" one that names none is accepted (Rony,
// 12/12/2026).
static bool shortLived(const CertFacts &c)
{
    if (c.isCA)
    {
        return false;
    }
    long long span = c.notAfter - c.notBefore + 1;
    if (c.notBefore >= 1773532800LL)
    {
        return span <= 604800;
    }
    if (c.notBefore >= 1710460800LL)
    {
        return span <= 864000;
    }
    return false;
}

// What one source said of certificate c: 0 good, 1 revoked (why set),
// 2 nothing usable (note: why not), 3 to be fetched (job).
enum { SAID_GOOD, SAID_REVOKED, SAID_NOTHING, SAID_FETCH };

// Whether u has only what RFC 3986 allows in a URI: unreserved and reserved
// characters and '%'. A certificate's address is the server's to choose
// (caIssuers is fetched before the chain is trusted): CR LF in it would
// write a request of its own (Rony's F2, 13/12/2026). oosockets.cls's
// httpFetch checks the same, for the address and every Location.
static bool uriClean(const std::string &u)
{
    static const char *allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
                                 "-._~:/?#[]@!$&'()*+,;=%";
    for (char ch : u)
    {
        if (ch == '\0' || strchr(allowed, ch) == nullptr)
        {
            return false;
        }
    }
    return true;
}

// u as error texts show it: what RFC 3986 does not allow, percent-encoded.
static std::string uriShown(const std::string &u)
{
    static const char *allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
                                 "-._~:/?#[]@!$&'()*+,;=%";
    std::string out;
    for (char ch : u)
    {
        if (ch != '\0' && strchr(allowed, ch) != nullptr)
        {
            out += ch;
        }
        else
        {
            char hex[4];
            snprintf(hex, sizeof(hex), "%%%02X", (unsigned char)ch);
            out += hex;
        }
    }
    return out;
}

// A source given by its key and URL: what the cache, or the handshake's
// earlier tries, say of it; SAID_FETCH if neither has it (and the time is
// not up). An address RFC 3986 does not allow is never fetched.
static int fetchState(PeerCheck *s, const std::string &key, const std::string &url, Fetched &f, std::string &note)
{
    if (!uriClean(url))
    {
        note = uriShown(url) + ": not a valid address";
        return SAID_NOTHING;
    }
    auto mine = s->tried.find(key);
    if (mine != s->tried.end() && !mine->second.empty())
    {
        // failed in this very handshake: no "(N seconds ago)", which tells
        // of a failure kept from an earlier one (Rony's (j), 14/12/2026)
        note = uriShown(url) + ": " + mine->second;
        return SAID_NOTHING;
    }
    if (fetchedGet(key, f))
    {
        if (!f.failed.empty())
        {
            long long ago = revocationNow() - f.at;
            note = uriShown(url) + ": " + f.failed + " (" + std::to_string(ago < 0 ? 0 : ago)
                   + (ago == 1 ? " second ago)" : " seconds ago)");
            return SAID_NOTHING;
        }
        return -1;                                     // the caller reads f
    }
    auto t = s->tried.find(key);
    if (t != s->tried.end())
    {
        note = uriShown(url) + ": " + (t->second.empty() ? std::string("nothing usable") : t->second);
        return SAID_NOTHING;
    }
    if (s->fetchTimeUp)
    {
        note = uriShown(url) + ": timed out";
        return SAID_NOTHING;
    }
    return SAID_FETCH;
}

// The OCSP responder at url, for c (place in the chain), issued by issuer.
static int onlineOcsp(PeerCheck *s, const OcspWay &ow, const std::string &url, const CertFacts &c,
                      const CertFacts &issuer, size_t place, long long now, FetchJob &job, std::string &note,
                      TrustError &why, std::string &responder, const RevocationSet *rs)
{
    std::string req = ocspRequest(c, issuer);
    if (req.empty())
    {
        note = uriShown(url) + ": cannot make the request";
        return SAID_NOTHING;
    }
    std::string key = "OCSP " + hexOf(req);
    Fetched f;
    int st = fetchState(s, key, url, f, note);
    if (st == SAID_FETCH)
    {
        job.kind = "OCSP";
        job.url = url;
        job.body = req;
        job.key = key;
        return SAID_FETCH;
    }
    if (st != -1)
    {
        return st;
    }
    OcspResp r;
    std::string text;
    if (!ocspRead(f.ocsp, r, text))
    {
        note = uriShown(url) + ": " + text;
        return SAID_NOTHING;
    }
    int status;
    TrustError e;
    if (!ocspCheckOne(ow, r, c, issuer, place, now, status, e, &responder, rs))
    {
        if (e.name == "CERT_REVOKED")
        {
            why = e;
            return SAID_REVOKED;
        }
        note = uriShown(url) + ": " + e.text;
        return SAID_NOTHING;
    }
    if (status == 0)
    {
        return SAID_GOOD;
    }
    note = uriShown(url) + ": the responder does not know the certificate";
    return SAID_NOTHING;
}

// The list at url, for c (place in the chain), issued by issuer.
static int onlineCrl(PeerCheck *s, const std::vector<std::string> &certs, const std::string &url,
                     const std::vector<CertFacts> &chain, size_t i, long long now, FetchJob &job, std::string &note,
                     TrustError &why)
{
    std::string key = "CRL " + url;
    Fetched f;
    int st = fetchState(s, key, url, f, note);
    if (st == SAID_FETCH)
    {
        job.kind = "CRL";
        job.url = url;
        job.key = key;
        return SAID_FETCH;
    }
    if (st != -1)
    {
        return st;
    }
    Crl &l = *f.crl;
    RevocationSet rs;
    rs.certs = certs;
    std::string issuerDer;
    if (l.delta || !listCovers(rs, chain, l, chain[i], chain[i + 1], issuerDer))
    {
        note = uriShown(url) + ": the list is not for the certificate";
        return SAID_NOTHING;
    }
    std::string who = nameText(l.issuer);
    CertFacts signer = certFacts(issuerDer);
    if (issuerDer.empty() || (signer.hasKeyUsage && !signer.crlSign) || !crlSignedBy(l, issuerDer))
    {
        note = uriShown(url) + ": revocation list is not valid: " + who + ": its signature does not verify";
        return SAID_NOTHING;
    }
    if (l.hasNext && l.nextUpdate < now)
    {
        note = uriShown(url) + ": revocation list has expired: " + who + ", next update " + timeText(l.nextUpdateText);
        return SAID_NOTHING;
    }
    const CrlEntry *e = crlFind(l, chain[i].issuerKey, chain[i].serial);
    if (e != nullptr && e->reason != 8)              // on hold too, while it is
    {
        revokedError(why, chain[i], *e, i + 1);
        return SAID_REVOKED;
    }
    // Its delta lists (Rony's (d), 13/12/2026): where the certificate says
    // they are (freshestCRL), or else the list; each point's http://
    // addresses in turn. A delta that cannot be had leaves the list alone
    // not enough: nothing usable from this source.
    const std::vector<DistPoint> &deltas = !chain[i].freshestDps.empty() ? chain[i].freshestDps : l.freshestDps;
    for (const DistPoint &dp : deltas)
    {
        std::string dnote;
        bool had = false;
        for (const std::string &u : dp.uris)
        {
            if (!httpUri(u))
            {
                continue;
            }
            std::string dkey = "CRL " + u;
            Fetched df;
            int ds = fetchState(s, dkey, u, df, dnote);
            if (ds == SAID_FETCH)
            {
                job.kind = "CRL";
                job.url = u;
                job.body.clear();
                job.key = dkey;
                return SAID_FETCH;
            }
            if (ds != -1)
            {
                continue;                                   // the point's next address
            }
            Crl &d = *df.crl;
            if (!d.delta || d.issuerKey != l.issuerKey || d.idp != l.idp || !numberAtLeast(l.number, d.deltaBase))
            {
                dnote = uriShown(u) + ": not a delta list of that list";
                continue;
            }
            if (!crlSignedBy(d, issuerDer))
            {
                dnote = uriShown(u) + ": revocation list is not valid: " + who + ": its signature does not verify";
                continue;
            }
            if (d.hasNext && d.nextUpdate < now)
            {
                dnote = uriShown(u) + ": revocation list has expired: " + who + ", next update "
                        + timeText(d.nextUpdateText);
                continue;
            }
            const CrlEntry *de = crlFind(d, chain[i].issuerKey, chain[i].serial);
            if (de != nullptr && de->reason != 8)
            {
                revokedError(why, chain[i], *de, i + 1);
                return SAID_REVOKED;
            }
            had = true;
            break;
        }
        if (!had)
        {
            note = uriShown(url) + ": its delta list: " + (dnote.empty() ? std::string("no http:// address") : dnote);
            return SAID_NOTHING;
        }
    }
    return SAID_GOOD;
}

// Whether a response stapled (responses, DER) says c is good; responder:
// the delegated responder that signed it ("" the issuer).
static bool stapledGood(const OcspWay &ow, const std::vector<std::string> &responses, const CertFacts &c,
                        const CertFacts &issuer, size_t place, long long now, std::string &responder,
                        const RevocationSet *rs)
{
    for (const std::string &d : responses)
    {
        OcspResp r;
        std::string text;
        if (!ocspRead(d, r, text) || r.status != 0 || ocspFind(r, c, issuer) == nullptr)
        {
            continue;
        }
        int status;
        TrustError e;
        if (ocspCheckOne(ow, r, c, issuer, place, now, status, e, &responder, rs) && status == 0)
        {
            return true;
        }
    }
    return false;
}

enum { ONLINE_OK, ONLINE_FAIL, ONLINE_FETCH };

// The sources of chain[i] (issued by chain[i + 1]), in turn: its OCSP
// responders, then each distribution point's http:// addresses (RFC 5280
// 4.2.1.13: a point's addresses are alternatives). A SAID_ value; job:
// what to fetch (SAID_FETCH); note: why nothing usable (SAID_NOTHING);
// responder: the delegated responder of a good OCSP answer. any: it names
// a source at all; ldap: an LDAP one; none: no http:// one (note then says
// which of the three).
static int sourcesSay(PeerCheck *s, const OcspWay &ow, const RevocationSet *rs, const std::vector<std::string> &certs,
                      const std::vector<CertFacts> &chain, size_t i, long long now, FetchJob &job, std::string &note,
                      std::string &responder, bool &any, bool &ldap, bool &none)
{
    const CertFacts &c = chain[i];
    const CertFacts &issuer = chain[i + 1];
    responder.clear();
    std::vector<std::string> ocsp;
    std::vector<std::vector<std::string>> points;  // each point's http:// addresses
    any = !c.ocspUris.empty();
    ldap = false;
    for (const std::string &u : c.ocspUris)
    {
        if (httpUri(u))
        {
            ocsp.push_back(u);
        }
        ldap = ldap || ldapUri(u);
    }
    for (const DistPoint &dp : c.cdps)
    {
        std::vector<std::string> addresses;
        for (const std::string &u : dp.uris)
        {
            any = true;
            ldap = ldap || ldapUri(u);
            if (httpUri(u))
            {
                addresses.push_back(u);       // alternatives, tried in turn (RFC 5280 4.2.1.13)
            }
        }
        if (!addresses.empty())
        {
            points.push_back(addresses);
        }
    }
    int said = SAID_NOTHING;
    for (const std::string &u : ocsp)
    {
        said = onlineOcsp(s, ow, u, c, issuer, i + 1, now, job, note, s->trust, responder, rs);
        if (said != SAID_NOTHING)
        {
            break;
        }
    }
    if (said != SAID_GOOD)
    {
        responder.clear();                         // only a good answer's responder matters
    }
    for (size_t k = 0; said == SAID_NOTHING && k < points.size(); k++)
    {
        for (size_t a = 0; said == SAID_NOTHING && a < points[k].size(); a++)
        {
            said = onlineCrl(s, certs, points[k][a], chain, i, now, job, note, s->trust);
        }
    }
    none = ocsp.empty() && points.empty();
    if (none)
    {
        note = !any ? "it names no source of revocation information"
               : ldap ? "only LDAP addresses" : "no http:// address";
    }
    return said;
}

// A job to fetch, once (two certificates may name the same source).
static void fetchAdd(PeerCheck *s, const FetchJob &job)
{
    for (const FetchJob &j : s->fetch)
    {
        if (j.key == job.key)
        {
            return;
        }
    }
    s->fetch.push_back(job);
}

// A delegated responder's own certificate (responderDer, issued by issuer),
// whose response spoke for c: online, as a certificate of the chain, unless
// it has id-pkix-ocsp-nocheck or a list given covers it (lists given are
// applied to it in ocspCheckOne, with or without nocheck); its own status
// only from its issuer or a responder that needs no check
// (OcspWay::responderCheck). ONLINE_OK; ONLINE_FETCH (the job added to
// s->fetch); ONLINE_FAIL with s->trust: revoked, or with "hard" not known
// (Rony's (e), 13/12/2026, and his two texts).
static int responderOnline(PeerCheck *s, const OnlineWay &w, const OcspWay &ow, const RevocationSet *rs,
                           const std::vector<std::string> &certs, const std::string &responderDer,
                           const CertFacts &issuer, const CertFacts &c, long long now)
{
    CertFacts r = certFacts(responderDer);
    if (!r.ok || r.ocspNoCheck || w.mode == 0)
    {
        return ONLINE_OK;
    }
    std::vector<CertFacts> two = { r, issuer };
    for (size_t k = 0; rs != nullptr && k < rs->lists.size(); k++)
    {
        std::string issuerDer;
        if (!rs->lists[k]->delta && listCovers(*rs, two, *rs->lists[k], r, issuer, issuerDer))
        {
            return ONLINE_OK;
        }
    }
    OcspWay strict = ow;
    strict.responderCheck = true;
    FetchJob job;
    std::string note, itsResponder;
    bool any = false, ldap = false, none = false;
    TrustError keep = s->trust;
    int said = sourcesSay(s, strict, rs, certs, two, 0, now, job, note, itsResponder, any, ldap, none);
    std::string tail = " (" + nameText(c.subject) + ")";
    if (said == SAID_REVOKED)
    {
        s->fetch.clear();
        s->trust = TrustError();
        s->trust.set = true;
        s->trust.name = "OCSP_INVALID";
        s->trust.text = std::string(OCSP_INVALID) + ": its responder " + nameText(r.subject) + " has been revoked" + tail;
        return ONLINE_FAIL;
    }
    s->trust = keep;
    if (said == SAID_FETCH)
    {
        fetchAdd(s, job);
        return ONLINE_FETCH;
    }
    if (said == SAID_GOOD || w.mode != 2 || (none && !any && shortLived(r)))
    {
        return ONLINE_OK;
    }
    s->fetch.clear();
    s->trust = TrustError();
    s->trust.set = true;
    s->trust.name = "OCSP_INVALID";
    s->trust.text = std::string(OCSP_INVALID) + ": the revocation of its responder " + nameText(r.subject)
                    + " cannot be checked: " + note + tail;
    return ONLINE_FAIL;
}


// The check (see above), once the chain (built: the peer's own first, the
// anchor last) has been accepted and the lists given checked: ONLINE_OK;
// ONLINE_FAIL, with s->trust saying why; ONLINE_FETCH, with s->fetch saying
// what. rs: the lists given (nullptr none); staples: responses the server
// has stapled so far (TLS 1.3 and Schannel have them here; TLS 1.2's come
// after the chain, and are checked as ever: a certificate they speak for is
// asked online too).
// part: ONLINE_ALL, every certificate; ONLINE_NOT_LEAF, all but the peer's
// own; ONLINE_LEAF, the peer's own only (see "Checks after the handshake").
enum { ONLINE_ALL, ONLINE_NOT_LEAF, ONLINE_LEAF };

static int onlineCheck(PeerCheck *s, const OnlineWay &w, const OcspWay &ow, const RevocationSet *rs,
                       const std::vector<std::string> &built, const std::vector<std::string> &staples,
                       int part = ONLINE_ALL)
{
    s->fetch.clear();
    if (w.mode == 0 || built.size() < 2)
    {
        return ONLINE_OK;
    }
    std::vector<CertFacts> chain;
    for (const std::string &d : built)
    {
        chain.push_back(certFacts(d));
    }
    std::vector<std::string> certs = rs != nullptr ? rs->certs : std::vector<std::string>();
    long long now = revocationNow();
    for (size_t i = 0; i + 1 < chain.size(); i++)
    {
        const CertFacts &c = chain[i];
        const CertFacts &issuer = chain[i + 1];
        if (!c.ok || !issuer.ok || (part == ONLINE_NOT_LEAF && i == 0) || (part == ONLINE_LEAF && i > 0))
        {
            continue;
        }
        bool covered = false;
        for (size_t k = 0; rs != nullptr && k < rs->lists.size() && !covered; k++)
        {
            std::string issuerDer;
            covered = !rs->lists[k]->delta && listCovers(*rs, chain, *rs->lists[k], c, issuer, issuerDer);
        }
        if (covered)
        {
            continue;
        }
        std::string responder;
        int said = SAID_NOTHING;
        std::string note;
        bool any = false, ldap = false, none = false;
        if (stapledGood(ow, staples, c, issuer, i + 1, now, responder, rs))
        {
            said = SAID_GOOD;
        }
        else
        {
            FetchJob job;
            said = sourcesSay(s, ow, rs, certs, chain, i, now, job, note, responder, any, ldap, none);
            if (said == SAID_REVOKED)
            {
                s->fetch.clear();
                return ONLINE_FAIL;
            }
            if (said == SAID_FETCH)
            {
                fetchAdd(s, job);
                continue;
            }
        }
        if (said == SAID_GOOD)
        {
            // signed by a delegated responder: its own certificate too
            // (Rony's (e), 13/12/2026)
            if (!responder.empty() && responderOnline(s, w, ow, rs, certs, responder, issuer, c, now) == ONLINE_FAIL)
            {
                return ONLINE_FAIL;
            }
            continue;
        }
        if (w.mode != 2)
        {
            continue;
        }
        // "hard": nothing known of c
        if (none)
        {
            if (!any && i == 0 && shortLived(c))
            {
                continue;                             // needs none (Rony, 12/12/2026)
            }
        }
        s->fetch.clear();
        s->trust = TrustError();
        s->trust.set = true;
        s->trust.name = "REVOCATION_UNKNOWN";
        s->trust.text = std::string(REVOCATION_UNKNOWN) + ": " + nameText(c.subject) + ": " + note;
        return ONLINE_FAIL;
    }
    return s->fetch.empty() ? ONLINE_OK : ONLINE_FETCH;
}

// The certificates a caIssuers address answered with (RFC 5280 4.2.2.1: one
// certificate, DER, or a certs-only CMS SignedData, "PKCS #7"); none if
// neither.
static std::vector<std::string> fetchedCertificates(const std::string &data)
{
    std::vector<std::string> out;
    if (certFacts(data).ok)
    {
        out.push_back(data);
        return out;
    }
    // ContentInfo { contentType signedData, [0] SignedData { version,
    // digestAlgorithms, encapContentInfo, [0] IMPLICIT certificates ... } }
    const unsigned char *p = (const unsigned char *)data.data(), *end = p + data.size();
    DerPart ci;
    std::vector<DerPart> parts, wrap, sd;
    if (!derNext(p, end, ci) || ci.tag != 0x30 || !derInside(ci, parts) || parts.size() < 2 || parts[0].tag != 0x06
        || hexOf(parts[0].value()) != "2A864886F70D010702" || parts[1].tag != 0xA0 || !derInside(parts[1], wrap)
        || wrap.size() != 1 || !derInside(wrap[0], sd))
    {
        return out;
    }
    for (const DerPart &x : sd)
    {
        std::vector<DerPart> certs;
        if (x.tag == 0xA0 && derInside(x, certs))
        {
            for (const DerPart &one : certs)
            {
                if (one.tag == 0x30 && certFacts(one.bytes()).ok)
                {
                    out.push_back(one.bytes());
                }
            }
        }
    }
    return out;
}

// What oosockets.cls fetched for a job: data, or why it could not. Kept in
// the cache when usable; tried, either way.
static void fetchedRecord(PeerCheck *s, const std::string &kind, const std::string &key, bool ok,
                          const std::string &data, const std::string &whyNot, bool tried = true)
{
    std::string why = whyNot;
    long long now = revocationNow();
    Fetched f;
    if (ok)
    {
        if (kind == "CRL")
        {
            auto l = std::make_shared<Crl>();
            if (crlRead(data, *l, why))
            {
                f.crl = l;
                f.until = l->hasNext ? l->nextUpdate : now + 86400;
                why.clear();
            }
        }
        else if (kind == "OCSP")
        {
            OcspResp r;
            if (!ocspRead(data, r, why))
            {
            }
            else if (r.status != 0)
            {
                why = std::string("its status is ") + ocspStatusName(r.status);
            }
            else
            {
                f.ocsp = data;
                f.until = now + 86400;
                for (const OcspSingle &one : r.singles)
                {
                    long long u = one.nextUpdate >= 0 ? one.nextUpdate + 300 : one.thisUpdate + 86400;
                    if (u < f.until || &one == &r.singles[0])
                    {
                        f.until = u;
                    }
                }
                why.clear();
            }
        }
        else
        {
            f.certs = fetchedCertificates(data);
            if (f.certs.empty())
            {
                why = "no certificate in it";
            }
            else
            {
                f.until = now + 86400;
                why.clear();
            }
        }
        if (why.empty())
        {
            std::lock_guard<std::mutex> guard(fetchedMu);
            fetchedCache[key] = f;
        }
    }
    if (!why.empty() && tried)
    {
        // a source that failed (not one the time did not allow to try)
        Fetched failed;
        failed.failed = why;
        failed.at = now;
        failed.until = now + FAILED_KEEP;
        std::lock_guard<std::mutex> guard(fetchedMu);
        fetchedCache[key] = failed;
    }
    s->tried[key] = why;
}

// A new handshake's fetching starts afresh.
static void fetchReset(PeerCheck *s)
{
    s->fetch.clear();
    s->tried.clear();
    s->fetchTimeUp = false;
    s->intermediateWhy.clear();
    s->post = 0;
    s->postSent.clear();
}

// The certificates cached for the caIssuers addresses of those in ders (and
// of those found so, a few levels): what a missing intermediate was fetched
// as. Those not in ders already.
static std::vector<std::string> cachedIntermediates(const std::vector<std::string> &ders)
{
    std::vector<std::string> pool = ders, added;
    for (int level = 0; level < 4; level++)
    {
        bool more = false;
        std::vector<std::string> now = pool;
        for (const std::string &d : now)
        {
            CertFacts c = certFacts(d);
            for (const std::string &u : c.caIssuerUris)
            {
                Fetched f;
                if (!httpUri(u) || !fetchedGet("CERT " + u, f))
                {
                    continue;
                }
                for (const std::string &x : f.certs)
                {
                    if (std::find(pool.begin(), pool.end(), x) == pool.end())
                    {
                        pool.push_back(x);
                        added.push_back(x);
                        more = true;
                    }
                }
            }
        }
        if (!more)
        {
            break;
        }
    }
    return added;
}

// The job that fetches the issuer of certificate der (its caIssuers
// addresses, http:// only, in order): true and job if one is to be fetched;
// false, and why none could be in s->intermediateWhy, if not.
static bool intermediateJob(PeerCheck *s, const std::string &der, FetchJob &job)
{
    CertFacts c = certFacts(der);
    std::string note;
    for (const std::string &u : c.caIssuerUris)
    {
        if (!httpUri(u))
        {
            continue;
        }
        std::string key = "CERT " + u;
        Fetched f;
        int st = fetchState(s, key, u, f, note);
        if (st == SAID_FETCH)
        {
            job.kind = "CERT";
            job.url = u;
            job.key = key;
            return true;
        }
        if (st == -1)
        {
            note = uriShown(u) + ": not its issuer";     // fetched, and it did not help
        }
    }
    s->intermediateWhy = note;
    return false;
}

// .TLSOptions~clearRevocationCache: empties the process's cache.
RexxMethod0(RexxObjectPtr, tls_clear_revocation_cache)
{
    std::lock_guard<std::mutex> guard(fetchedMu);
    fetchedCache.clear();
    return NULLOBJECT;
}

// The jobs of a "REVOCATION" answer: an Array of Arrays (kind, URL, body,
// key).
static RexxArrayObject fetchJobs(RexxMethodContext *context, const std::vector<FetchJob> &jobs)
{
    RexxArrayObject a = context->NewArray(jobs.size());
    for (const FetchJob &j : jobs)
    {
        RexxArrayObject one = context->NewArray(4);
        context->ArrayAppendString(one, j.kind.data(), j.kind.size());
        context->ArrayAppendString(one, j.url.data(), j.url.size());
        context->ArrayAppendString(one, j.body.data(), j.body.size());
        context->ArrayAppendString(one, j.key.data(), j.key.size());
        context->ArrayAppend(a, one);
    }
    return a;
}

// What oosockets.cls fetched for a "REVOCATION" answer, into s: results, an
// Array of Arrays (kind, key, data or .nil, why); timeUp, whether the time
// for fetching is over (the sources not tried yet count as timed out).
static void fetchedAll(RexxMethodContext *context, PeerCheck *s, RexxArrayObject results, logical_t timeUp)
{
    size_t count = context->ArrayItems(results);
    for (size_t i = 1; i <= count; i++)
    {
        RexxObjectPtr o = context->ArrayAt(results, i);
        if (o == NULLOBJECT || !context->IsArray(o))
        {
            continue;
        }
        RexxArrayObject one = (RexxArrayObject)o;
        auto text = [&](size_t k)
        {
            RexxObjectPtr x = context->ArrayAt(one, k);
            if (x == NULLOBJECT || x == context->Nil())
            {
                return std::string();
            }
            RexxStringObject str = context->ObjectToString(x);
            return std::string(context->StringData(str), context->StringLength(str));
        };
        RexxObjectPtr data = context->ArrayAt(one, 3);
        bool ok = data != NULLOBJECT && data != context->Nil();
        fetchedRecord(s, text(1), text(2), ok, text(3), text(4), text(5) != "0");
    }
    if (timeUp)
    {
        s->fetchTimeUp = true;
    }
}

// RevocationList's native half. Its CSELF: a std::shared_ptr<Crl> on the heap
// (deleted by nFree, at uninit).
static std::shared_ptr<Crl> crlOf(void *cself)
{
    return cself != nullptr ? *(std::shared_ptr<Crl> *)cself : std::shared_ptr<Crl>();
}

// nParse(der): reads the list. "OK" and the number of entries; or "ERROR", why.
RexxMethod1(RexxArrayObject, crl_parse, RexxStringObject, der)
{
    std::shared_ptr<Crl> l = std::make_shared<Crl>();
    std::string why;
    if (!crlRead(std::string(context->StringData(der), context->StringLength(der)), *l, why))
    {
        return errorArray(context, why, "", 0);
    }
    context->SetObjectVariable("CSELF", context->NewPointer(new std::shared_ptr<Crl>(l)));
    return statusResult(context, "OK", context->StringSizeToObject(l->entries.size()));
}

// nEntry(serial): the entry for the serial number (hexadecimal), as an
// array: its serial, its date (GeneralizedTime's text), its reason's name
// ("" if none given), its invalidity date ("" if none), its certificate's
// issuer (a Name's DER; "" for the list's own issuer); .nil if none.
RexxMethod2(RexxObjectPtr, crl_entry, CSELF, cself, CSTRING, serial)
{
    std::shared_ptr<Crl> l = crlOf(cself);
    if (!l)
    {
        return context->Nil();
    }
    const CrlEntry *e = crlFind(*l, l->issuerKey, serial);
    if (e == nullptr && l->indirect)
    {
        std::string key = serialKey(serial);
        for (const CrlEntry &x : l->entries)
        {
            if (x.serial.compare(x.skip, std::string::npos, key) == 0)
            {
                e = &x;
                break;
            }
        }
    }
    if (e == nullptr)
    {
        return context->Nil();
    }
    RexxArrayObject r = context->NewArray(5);
    std::string reason = e->reason >= 0 ? reasonName(e->reason) : "";
    context->ArrayAppendString(r, e->serial.data(), e->serial.size());
    context->ArrayAppendString(r, e->date.data(), e->date.size());
    context->ArrayAppendString(r, reason.data(), reason.size());
    context->ArrayAppendString(r, e->invalidity.data(), e->invalidity.size());
    context->ArrayAppendString(r, e->issuerName.data(), e->issuerName.size());
    return r;
}

// nCount: how many entries the list has.
RexxMethod1(size_t, crl_count, CSELF, cself)
{
    std::shared_ptr<Crl> l = crlOf(cself);
    return l ? l->entries.size() : 0;
}

// nSigner(certs): checks the list's signature with the certificates of its
// issuer among certs (DER strings), when the list is given (Rony's (d),
// 13/12/2026): "" if one verifies it, or there is none (the handshake will
// look for one in the chain); else why the list cannot be used.
RexxMethod2(RexxStringObject, crl_signer, CSELF, cself, RexxArrayObject, certs)
{
    std::shared_ptr<Crl> l = crlOf(cself);
#ifndef _WIN32
    if (l && !opensslHere())
    {
        l.reset();                         // nothing to check it with yet
    }
#endif
    bool seen = false, signer = false;
    size_t count = l ? context->ArrayItems(certs) : 0;
    for (size_t i = 1; i <= count; i++)
    {
        RexxObjectPtr o = context->ArrayAt(certs, i);
        if (o == NULLOBJECT || !context->IsString(o))
        {
            continue;
        }
        CertFacts f = certFacts(std::string(context->StringData((RexxStringObject)o),
                                            context->StringLength((RexxStringObject)o)));
        if (!f.ok || f.subjectKey != l->issuerKey)
        {
            continue;
        }
        seen = true;
        if (f.hasKeyUsage && !f.crlSign)
        {
            continue;
        }
        signer = true;
        if (crlSignedBy(*l, f.der))
        {
            return context->NullString();
        }
    }
    if (!seen)
    {
        return context->NullString();
    }
    return context->String(signer ? "its signature does not verify"
                                  : "its issuer's certificate is not for signing revocation lists");
}

// nFree (uninit).
RexxMethod1(RexxObjectPtr, crl_free, CSELF, cself)
{
    if (cself != nullptr)
    {
        delete (std::shared_ptr<Crl> *)cself;
        context->SetObjectVariable("CSELF", context->NewPointer(nullptr));
    }
    return NULLOBJECT;
}

// TLSOptions~settings' [8] and [9] (and [1], the certificates trusted, which
// may be issuers of indirect lists): what a connection checks with; nullptr
// when no list was given.
static std::shared_ptr<RevocationSet> revocationSettings(RexxMethodContext *context, RexxArrayObject a)
{
    RexxObjectPtr lists = context->ArraySize(a) >= 8 ? context->ArrayAt(a, 8) : NULLOBJECT;
    if (lists == NULLOBJECT || !context->IsArray(lists) || context->ArrayItems((RexxArrayObject)lists) == 0)
    {
        return std::shared_ptr<RevocationSet>();
    }
    std::shared_ptr<RevocationSet> rs = std::make_shared<RevocationSet>();
    size_t count = context->ArrayItems((RexxArrayObject)lists);
    for (size_t i = 1; i <= count; i++)
    {
        RexxObjectPtr one = context->ArrayAt((RexxArrayObject)lists, i);
        if (one == NULLOBJECT || !context->IsArray(one))
        {
            continue;
        }
        RexxObjectPtr list = context->ArrayAt((RexxArrayObject)one, 1);
        std::shared_ptr<Crl> l = list != NULLOBJECT ? crlOf(context->ObjectToCSelf(list)) : std::shared_ptr<Crl>();
        if (!l)
        {
            continue;
        }
        RexxObjectPtr problem = context->ArrayAt((RexxArrayObject)one, 2);
        std::string text;
        if (problem != NULLOBJECT)
        {
            RexxStringObject str = context->ObjectToString(problem);
            text.assign(context->StringData(str), context->StringLength(str));
        }
        rs->lists.push_back(l);
        rs->problems.push_back(text);
    }
    rs->certs = stringsOf(context, context->ArraySize(a) >= 9 ? context->ArrayAt(a, 9) : NULLOBJECT);
    std::vector<std::string> trusted = stringsOf(context, context->ArrayAt(a, 1));
    rs->certs.insert(rs->certs.end(), trusted.begin(), trusted.end());
    return rs;
}

#ifdef __APPLE__

static const char *CERT_TOO_LONG  = "certificate is valid for longer than the system allows";

static std::string cfString(CFStringRef s)
{
    char buf[1024] = "";
    if (s != nullptr)
    {
        CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8);
    }
    return buf;
}

static SecCertificateRef toApple(X509 *x)
{
    unsigned char *der = nullptr;
    int len = i2d_X509(x, &der);
    if (len <= 0)
    {
        return nullptr;
    }
    CFDataRef d = CFDataCreate(nullptr, der, len);
    OPENSSL_free(der);
    SecCertificateRef c = SecCertificateCreateWithData(nullptr, d);
    CFRelease(d);
    return c;
}

// macOS decides, with its SSL policy for the host name (a server's
// certificate), or for a client's certificate (client: no name). built:
// the chain macOS built, each as DER, the anchor last (for the revocation
// lists). noFetch: macOS must not fetch a missing intermediate (TLSOptions~
// fetchIntermediates off; it then fetches nothing else either).
static bool systemTrust(const std::vector<X509 *> &chain, const std::string &host, bool client, TrustError &why,
                        std::vector<std::string> &built, bool noFetch)
{
    CFMutableArrayRef certs = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
    for (X509 *x : chain)
    {
        SecCertificateRef c = toApple(x);
        if (c != nullptr)
        {
            CFArrayAppendValue(certs, c);
            CFRelease(c);
        }
    }
    std::string asked = isAddress(host) ? host : sniName(host);
    CFStringRef h = CFStringCreateWithCString(nullptr, asked.c_str(), kCFStringEncodingUTF8);
    SecPolicyRef policy = client ? SecPolicyCreateSSL(false, nullptr) : SecPolicyCreateSSL(true, h);
    SecTrustRef trust = nullptr;
    bool ok = false;
    if (SecTrustCreateWithCertificates(certs, policy, &trust) == errSecSuccess)
    {
        if (noFetch)
        {
            SecTrustSetNetworkFetchAllowed(trust, false);
        }
        CFErrorRef err = nullptr;
#ifdef OOSOCKETS_HAVE_SECTRUSTEVALUATEWITHERROR
        if (__builtin_available(macOS 10.14, *))
        {
            ok = SecTrustEvaluateWithError(trust, &err);
        }
        else
#endif
        {
            // macOS 10.13, which ooRexx's own build still targets (or an SDK
            // that does not know the newer call): the older call, which says
            // only whether, not why.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            SecTrustResultType result = kSecTrustResultInvalid;
            ok = SecTrustEvaluate(trust, &result) == errSecSuccess &&
                 (result == kSecTrustResultUnspecified || result == kSecTrustResultProceed);
#pragma clang diagnostic pop
        }
        if (ok)
        {
            // (SecTrustCopyCertificateChain is macOS 12's; the older calls
            // are still there)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            CFIndex count = SecTrustGetCertificateCount(trust);
            for (CFIndex i = 0; i < count; i++)
            {
                SecCertificateRef c = SecTrustGetCertificateAtIndex(trust, i);
                CFDataRef d = c != nullptr ? SecCertificateCopyData(c) : nullptr;
                if (d != nullptr)
                {
                    built.push_back(std::string((const char *)CFDataGetBytePtr(d), (size_t)CFDataGetLength(d)));
                    CFRelease(d);
                }
            }
#pragma clang diagnostic pop
        }
        if (!ok)
        {
            long code = err != nullptr ? (long)CFErrorGetCode(err) : 0;
            why.set = true;
            why.code = code;
            CFStringRef desc = err != nullptr ? CFErrorCopyDescription(err) : nullptr;
            why.sys = cfString(desc);
            if (desc != nullptr)
            {
                CFRelease(desc);
            }
            switch (code)
            {
                case errSecCertificateExpired:
                    why.name = "errSecCertificateExpired"; why.text = CERT_EXPIRED; break;
                case errSecCertificateNotValidYet:
                    why.name = "errSecCertificateNotValidYet"; why.text = CERT_NOT_YET; break;
                case errSecHostNameMismatch:
                    why.name = "errSecHostNameMismatch"; why.text = CERT_HOST; break;
                case errSecNotTrusted:
                    why.name = "errSecNotTrusted"; why.text = CERT_UNTRUSTED; break;
                case errSecCreateChainFailed:      // no chain to a root (a client's, with only its own: measured)
                    why.name = "errSecCreateChainFailed"; why.text = CERT_UNTRUSTED; break;
                case errSecCertificateRevoked:
                    why.name = "errSecCertificateRevoked"; why.text = CERT_REVOKED; break;
                case errSecInvalidExtendedKeyUsage:
                    why.name = "errSecInvalidExtendedKeyUsage"; why.text = CERT_USAGE; break;
                case OOSOCKETS_ERR_VALIDITY_TOO_LONG:
                    why.name = "errSecCertificateValidityPeriodTooLong"; why.text = CERT_TOO_LONG; break;
                default:
                {
                    why.name = "OSStatus";
                    why.text = why.sys;
                    if (why.text.empty())
                    {
                        why.text = CERT_UNTRUSTED;
                    }
                }
            }
        }
        if (err != nullptr)
        {
            CFRelease(err);
        }
    }
    else
    {
        why.set = true;
        why.name = "OSStatus";
        why.text = "the system could not evaluate the certificate";
    }
    if (trust != nullptr)
    {
        CFRelease(trust);
    }
    CFRelease(policy);
    CFRelease(h);
    CFRelease(certs);
    usageOf(why, client);
    return ok;
}

#elif defined(_WIN32)

static PCCERT_CONTEXT toWindows(X509 *x)
{
    unsigned char *der = nullptr;
    int len = i2d_X509(x, &der);
    if (len <= 0)
    {
        return nullptr;
    }
    PCCERT_CONTEXT c = CertCreateCertificateContext(X509_ASN_ENCODING, der, (DWORD)len);
    OPENSSL_free(der);
    return c;
}

static void windowsTrustError(DWORD code, TrustError &why)
{
    why.set = true;
    why.code = (long long)code;
    char buf[512] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code,
                   MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), buf, sizeof(buf), nullptr);
    why.sys = buf;
    while (!why.sys.empty() && (why.sys.back() == '\n' || why.sys.back() == '\r' || why.sys.back() == ' ' || why.sys.back() == '.'))
    {
        why.sys.pop_back();
    }
    switch (code)
    {
        case (DWORD)CERT_E_EXPIRED:
            why.name = "CERT_E_EXPIRED"; why.text = CERT_EXPIRED; return;
        case (DWORD)CERT_E_CN_NO_MATCH:
            why.name = "CERT_E_CN_NO_MATCH"; why.text = CERT_HOST; return;
        case (DWORD)CERT_E_UNTRUSTEDROOT:
            why.name = "CERT_E_UNTRUSTEDROOT"; why.text = CERT_UNTRUSTED; return;
        case (DWORD)CERT_E_CHAINING:
            why.name = "CERT_E_CHAINING"; why.text = CERT_UNTRUSTED; return;
        case (DWORD)CRYPT_E_REVOKED:
            why.name = "CRYPT_E_REVOKED"; why.text = CERT_REVOKED; return;
        case (DWORD)CERT_E_WRONG_USAGE:
            why.name = "CERT_E_WRONG_USAGE"; why.text = CERT_USAGE; return;
    }
    why.name = "HRESULT";
    why.text = why.sys;
    if (!why.text.empty())
    {
        why.text[0] = (char)tolower((unsigned char)why.text[0]);
    }
    else
    {
        why.text = CERT_UNTRUSTED;
    }
}


// Whether the certificate names the IP address host among its alternative
// names (Windows' SSL policy only matches DNS names).
static bool certHasAddress(PCCERT_CONTEXT leaf, const std::string &host)
{
    std::string h = host.substr(0, host.find('%'));
    unsigned char want[16];
    DWORD wantLen = 0;
    if (inet_pton(AF_INET, h.c_str(), want) == 1)
    {
        wantLen = 4;
    }
    else if (inet_pton(AF_INET6, h.c_str(), want) == 1)
    {
        wantLen = 16;
    }
    PCERT_EXTENSION ext = CertFindExtension(szOID_SUBJECT_ALT_NAME2, leaf->pCertInfo->cExtension,
                                            leaf->pCertInfo->rgExtension);
    if (wantLen == 0 || ext == nullptr)
    {
        return false;
    }
    CERT_ALT_NAME_INFO *info = nullptr;
    DWORD size = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ALTERNATE_NAME, ext->Value.pbData, ext->Value.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, nullptr, &info, &size))
    {
        return false;
    }
    bool found = false;
    for (DWORD i = 0; i < info->cAltEntry; i++)
    {
        CERT_ALT_NAME_ENTRY &e = info->rgAltEntry[i];
        if (e.dwAltNameChoice == CERT_ALT_NAME_IP_ADDRESS && e.IPAddress.cbData == wantLen
            && memcmp(e.IPAddress.pbData, want, wantLen) == 0)
        {
            found = true;
        }
    }
    LocalFree(info);
    return found;
}

#ifndef SECURITY_FLAG_IGNORE_CERT_CN_INVALID
  #define SECURITY_FLAG_IGNORE_CERT_CN_INVALID 0x00001000
#endif

// Windows decides: the chain it builds for the server's certificate (with
// the others the server sent, in extra), and its SSL policy for the host
// name. engine: nullptr, the system's roots; or one whose only anchors are
// the certificates trusted explicitly (Schannel's explicit trust). client:
// the certificate is a client's (a server asked for it): no name to check.
// noFetch: Windows must not fetch a missing intermediate (TLSOptions~
// fetchIntermediates off: CERT_CHAIN_DISABLE_AIA).
// Whether every certificate of a chain Windows built between the peer's own
// and its anchor is in store (the peer's, and those trusted explicitly). Not fetching
// (TLSOptions~fetchIntermediates .false), a chain must be made of what the
// peer sent, as where OpenSSL builds it: Windows keeps an intermediate it
// has fetched in CurrentUser\CA, for every process from then on, and its
// chain engines take it from there, an engine of the verification's own too
// (measured: branch online-engine-probe; Rony's (i), 13/12/2026).
static bool chainFromPeer(PCCERT_CHAIN_CONTEXT ctx, HCERTSTORE store)
{
    if (ctx->cChain == 0)
    {
        return false;
    }
    PCERT_SIMPLE_CHAIN simple = ctx->rgpChain[0];
    for (DWORD i = 1; i + 1 < simple->cElement; i++)         // the peer's own is the peer's
    {
        PCCERT_CONTEXT c = simple->rgpElement[i]->pCertContext;
        PCCERT_CONTEXT found = store != nullptr
                               ? CertFindCertificateInStore(store, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, c, nullptr)
                               : nullptr;
        if (found == nullptr)
        {
            return false;
        }
        CertFreeCertificateContext(found);
    }
    return true;
}

static bool windowsTrust(PCCERT_CONTEXT leaf, HCERTSTORE extra, HCERTCHAINENGINE engine,
                         const std::string &host, bool client, TrustError &why,
                         std::vector<std::string> *built = nullptr, bool noFetch = false)
{
    char serverAuth[] = szOID_PKIX_KP_SERVER_AUTH;
    char clientAuth[] = szOID_PKIX_KP_CLIENT_AUTH;
    char *usage[] = { client ? clientAuth : serverAuth };
    CERT_CHAIN_PARA para;
    memset(&para, 0, sizeof(para));
    para.cbSize = sizeof(para);
    para.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    para.RequestedUsage.Usage.cUsageIdentifier = 1;
    para.RequestedUsage.Usage.rgpszUsageIdentifier = usage;
    PCCERT_CHAIN_CONTEXT ctx = nullptr;
    bool ok = false;
    bool address = !client && isAddress(host);
    if (!CertGetCertificateChain(engine, leaf, nullptr, extra, &para, noFetch ? CERT_CHAIN_DISABLE_AIA : 0, nullptr,
                                 &ctx))
    {
        windowsTrustError(GetLastError(), why);
    }
    else if (noFetch && !chainFromPeer(ctx, extra))
    {
        windowsTrustError((DWORD)CERT_E_CHAINING, why);    // its issuer only where Windows had kept it
        CertFreeCertificateChain(ctx);
    }
    else
    {
        std::string name = address ? host : sniName(host);    // as OpenSSL checks it
        std::wstring whost(name.size() + 1, L'\0');
        int n = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, &whost[0], (int)whost.size());
        whost.resize(n > 0 ? (size_t)n - 1 : 0);
        SSL_EXTRA_CERT_CHAIN_POLICY_PARA sslPara;
        memset(&sslPara, 0, sizeof(sslPara));
        sslPara.cbSize = sizeof(sslPara);
        sslPara.dwAuthType = client ? AUTHTYPE_CLIENT : AUTHTYPE_SERVER;
        sslPara.pwszServerName = client ? nullptr : &whost[0];
        if (address)
        {
            sslPara.fdwChecks = SECURITY_FLAG_IGNORE_CERT_CN_INVALID;   // checked below
        }
        CERT_CHAIN_POLICY_PARA policy;
        memset(&policy, 0, sizeof(policy));
        policy.cbSize = sizeof(policy);
        policy.pvExtraPolicyPara = &sslPara;
        CERT_CHAIN_POLICY_STATUS status;
        memset(&status, 0, sizeof(status));
        status.cbSize = sizeof(status);
        if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, ctx, &policy, &status))
        {
            windowsTrustError(GetLastError(), why);
        }
        else if (status.dwError != 0)
        {
            windowsTrustError(status.dwError, why);
        }
        else if (address && !certHasAddress(leaf, host))
        {
            windowsTrustError((DWORD)CERT_E_CN_NO_MATCH, why);
        }
        else
        {
            ok = true;
            // the chain as Windows built it, the anchor last (for the
            // revocation lists)
            if (built != nullptr && ctx->cChain > 0)
            {
                PCERT_SIMPLE_CHAIN simple = ctx->rgpChain[0];
                for (DWORD i = 0; i < simple->cElement; i++)
                {
                    PCCERT_CONTEXT c = simple->rgpElement[i]->pCertContext;
                    built->push_back(std::string((const char *)c->pbCertEncoded, c->cbCertEncoded));
                }
            }
        }
        CertFreeCertificateChain(ctx);
    }
    usageOf(why, client);
    return ok;
}

// OpenSSL's handshake, Windows deciding: its chain, as Windows' certificates.
static bool systemTrust(const std::vector<X509 *> &chain, const std::string &host, bool client, TrustError &why,
                        std::vector<std::string> &built, bool noFetch)
{
    PCCERT_CONTEXT leaf = toWindows(chain[0]);
    if (leaf == nullptr)
    {
        windowsTrustError((DWORD)CERT_E_CHAINING, why);
        return false;
    }
    HCERTSTORE extra = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    for (size_t i = 1; i < chain.size(); i++)
    {
        PCCERT_CONTEXT c = toWindows(chain[i]);
        if (c != nullptr)
        {
            CertAddCertificateContextToStore(extra, c, CERT_STORE_ADD_ALWAYS, nullptr);
            CertFreeCertificateContext(c);
        }
    }
    bool ok = windowsTrust(leaf, extra, nullptr, host, client, why, &built, noFetch);
    CertCloseStore(extra, 0);
    CertFreeCertificateContext(leaf);
    return ok;
}

#endif

// How a context's peer is verified (an SSL_CTX's ex_data, freed with it,
// and the verify callback's argument): by the system (macOS, Windows, when
// nothing is trusted explicitly) or by OpenSSL; and with which revocation
// lists, if any.
struct VerifyWay
{
    bool bySystem = false;
    std::shared_ptr<RevocationSet> rev;
    OcspWay ocsp;                    // a client's (see "OCSP responses")
    OnlineWay online;                // a client's (see "Online checking")
};

static void verifyWayFree(void *, void *ptr, CRYPTO_EX_DATA *, int, long, void *)
{
    delete (VerifyWay *)ptr;
}

static int verifyWayIndex()
{
    static std::mutex mu;
    static int index = -1;
    std::lock_guard<std::mutex> guard(mu);
    if (index < 0)
    {
        index = CRYPTO_get_ex_new_index(CRYPTO_EX_INDEX_SSL_CTX, 0, nullptr, nullptr, nullptr, verifyWayFree);
    }
    return index;
}

static std::string derOf(X509 *x)
{
    unsigned char *der = nullptr;
    int len = i2d_X509(x, &der);
    if (len <= 0)
    {
        return std::string();
    }
    std::string d((const char *)der, (size_t)len);
    OPENSSL_free(der);
    return d;
}

// The error of OpenSSL's for a certificate that we refused ourselves: it
// makes the alert that tells the other end why, the same as alertFor's
// with Schannel (X509_V_ERR_APPLICATION_VERIFICATION: "handshake failure",
// which says nothing).
static int verifyErrorFor(const TrustError &t)
{
    if (t.name == "CERT_REVOKED" || t.text == CERT_REVOKED)
    {
        return X509_V_ERR_CERT_REVOKED;              // certificate_revoked
    }
    if (t.text == CERT_EXPIRED || t.text == CERT_NOT_YET)
    {
        return X509_V_ERR_CERT_HAS_EXPIRED;          // certificate_expired
    }
    if (t.text == CERT_UNTRUSTED)
    {
        return X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY;     // unknown_ca
    }
    return X509_V_ERR_CERT_REJECTED;                 // bad_certificate
}

#if defined(__APPLE__) || defined(_WIN32)
// The system's verification in place of OpenSSL's (when nothing is trusted
// explicitly), inside the handshake; built: the chain it built.
static int systemVerify(X509_STORE_CTX *store, PeerCheck *s, std::vector<std::string> &built, bool noFetch)
{
    std::vector<X509 *> chain;
    X509 *leaf = X509_STORE_CTX_get0_cert(store);
    if (leaf != nullptr)
    {
        chain.push_back(leaf);
    }
    STACK_OF(X509) *others = X509_STORE_CTX_get0_untrusted(store);
    for (int i = 0; others != nullptr && i < sk_X509_num(others); i++)
    {
        X509 *x = sk_X509_value(others, i);
        if (leaf == nullptr || X509_cmp(x, leaf) != 0)
        {
            chain.push_back(x);
        }
    }
    if (chain.empty())
    {
        noPeerCertificate(s->trust, s->peerIsClient);
        X509_STORE_CTX_set_error(store, X509_V_ERR_APPLICATION_VERIFICATION);
        return 0;
    }
    if (!systemTrust(chain, s->host, s->peerIsClient, s->trust, built, noFetch))
    {
        X509_STORE_CTX_set_error(store, verifyErrorFor(s->trust));
        return 0;
    }
    return 1;
}
#endif

// OpenSSL's verify callback for every context: the chain verified (by the
// system or by OpenSSL), then the revocation lists checked against it.
// OpenSSL's verification of the chain, with the intermediates fetched so
// far (see "Online checking and missing intermediates") among the untrusted
// certificates; when an issuer is missing, a client that fetches them asks
// for it: 2, with s->fetch saying what (the handshake to be stopped).
static int opensslVerify(X509_STORE_CTX *store, PeerCheck *s, bool fetchIssuers)
{
    STACK_OF(X509) *given = X509_STORE_CTX_get0_untrusted(store);
    OPENSSL_STACK *more = nullptr;
    std::vector<X509 *> added;
    if (fetchIssuers)
    {
        std::vector<std::string> ders;
        X509 *leaf = X509_STORE_CTX_get0_cert(store);
        if (leaf != nullptr)
        {
            ders.push_back(derOf(leaf));
        }
        for (int i = 0; given != nullptr && i < sk_X509_num(given); i++)
        {
            ders.push_back(derOf(sk_X509_value(given, i)));
        }
        for (const std::string &d : cachedIntermediates(ders))
        {
            const unsigned char *p = (const unsigned char *)d.data();
            X509 *x = d2i_X509(nullptr, &p, (long)d.size());
            if (x != nullptr)
            {
                added.push_back(x);
            }
        }
        if (!added.empty())
        {
            more = OPENSSL_sk_new_null();
            for (int i = 0; given != nullptr && i < sk_X509_num(given); i++)
            {
                OPENSSL_sk_push(more, sk_X509_value(given, i));
            }
            for (X509 *x : added)
            {
                OPENSSL_sk_push(more, x);
            }
            X509_STORE_CTX_set0_untrusted(store, (STACK_OF(X509) *)more);
        }
    }
    int ok = X509_verify_cert(store);
    if (ok != 1 && fetchIssuers && s != nullptr)
    {
        int err = X509_STORE_CTX_get_error(store);
        X509 *at = X509_STORE_CTX_get_current_cert(store);
        if ((err == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY || err == X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT)
            && at != nullptr)
        {
            FetchJob job;
            if (intermediateJob(s, derOf(at), job))
            {
                s->fetch.assign(1, job);
                ok = 2;
            }
        }
    }
    if (more != nullptr)
    {
        X509_STORE_CTX_set0_untrusted(store, given);
        OPENSSL_sk_free(more);
    }
    for (X509 *x : added)
    {
        X509_free(x);
    }
    return ok;
}

// Stops a client's handshake until what s->fetch names has been fetched
// ("REVOCATION": see "Online checking and missing intermediates"); 1 for
// the verify callback.
static int verifyLater(SSL *ssl)
{
    (void)SSL_set_retry_verify(ssl);
    return 1;
}

// Whether ssl's handshake is TLS 1.2's (or DTLS 1.2's): its responses
// are stapled after the chain (see "Checks after the handshake").
static bool stapleAfterChain(SSL *ssl)
{
    const char *v = SSL_get_version(ssl);
    return v != nullptr && (strcmp(v, "TLSv1.2") == 0 || strcmp(v, "DTLSv1.2") == 0);
}

static int peerVerify(X509_STORE_CTX *store, void *arg)
{
    VerifyWay *way = (VerifyWay *)arg;
    SSL *ssl = (SSL *)X509_STORE_CTX_get_ex_data(store, SSL_get_ex_data_X509_STORE_CTX_idx());
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    // a client's verification can be stopped (OpenSSL's retry_verify); a
    // server's goes on, and what it needs fetched is done after the
    // handshake (see "Checks after the handshake")
    bool client = s != nullptr && !s->peerIsClient;
    bool server = s != nullptr && s->peerIsClient;
    if (s != nullptr)
    {
        s->fetch.clear();
    }
    std::vector<std::string> built;
#if defined(__APPLE__) || defined(_WIN32)
    if (way->bySystem)
    {
        if (systemVerify(store, s, built, !way->online.intermediates) != 1)
        {
            return 0;
        }
    }
    else
#endif
    {
        int ok = opensslVerify(store, s, s != nullptr && way->online.intermediates);
        if (ok == 2 && client)
        {
            return verifyLater(ssl);
        }
        if (ok == 2)
        {
            // a server whose client's chain lacks an issuer: verified
            // again after the handshake, with it fetched
            s->fetch.clear();
            s->postSent.clear();
            X509 *leaf = X509_STORE_CTX_get0_cert(store);
            if (leaf != nullptr)
            {
                s->postSent.push_back(derOf(leaf));
            }
            STACK_OF(X509) *given = X509_STORE_CTX_get0_untrusted(store);
            for (int i = 0; given != nullptr && i < sk_X509_num(given); i++)
            {
                X509 *x = sk_X509_value(given, i);
                if (leaf == nullptr || X509_cmp(x, leaf) != 0)
                {
                    s->postSent.push_back(derOf(x));
                }
            }
            s->post |= POST_VERIFY | (way->online.mode > 0 ? POST_ONLINE : 0);
            return 1;
        }
        if (ok != 1)
        {
            if (s != nullptr && !s->intermediateWhy.empty())
            {
                s->trust = opensslTrustError(X509_STORE_CTX_get_error(store));
                usageOf(s->trust, server);
                s->trust.text += "; its issuer could not be fetched: " + s->intermediateWhy;
            }
            return ok;
        }
        STACK_OF(X509) *chain = X509_STORE_CTX_get0_chain(store);
        for (int i = 0; chain != nullptr && i < sk_X509_num(chain); i++)
        {
            built.push_back(derOf(sk_X509_value(chain, i)));
        }
    }
    if (s != nullptr)
    {
        s->built = built;
    }
    if (way->rev && s != nullptr && !revocationCheck(*way->rev, built, s->trust))
    {
        X509_STORE_CTX_set_error(store, verifyErrorFor(s->trust));
        return 0;
    }
    if (server && way->online.mode > 0)
    {
        s->post |= POST_ONLINE;
        return 1;
    }
    if (client && way->online.mode > 0)
    {
        // TLS 1.2's staple comes after the chain: the server's own
        // certificate waits for it, until after the handshake (Rony's (c))
        int part = way->ocsp.mode > 0 && stapleAfterChain(ssl) ? ONLINE_NOT_LEAF : ONLINE_ALL;
        // what the server has stapled so far (TLS 1.3: with the chain)
        std::vector<std::string> staples;
        unsigned char *p = nullptr;
        long len = way->ocsp.mode > 0 ? SSL_get_tlsext_status_ocsp_resp(ssl, &p) : 0;
        if (len > 0 && p != nullptr)
        {
            staples.push_back(std::string((const char *)p, (size_t)len));
        }
        int r = onlineCheck(s, way->online, way->ocsp, way->rev.get(), built, staples, part);
        if (r == ONLINE_FETCH)
        {
            return verifyLater(ssl);
        }
        if (r == ONLINE_FAIL)
        {
            X509_STORE_CTX_set_error(store, verifyErrorFor(s->trust));
            return 0;
        }
        if (part == ONLINE_NOT_LEAF)
        {
            s->post |= POST_LEAF;
        }
    }
    return 1;
}

/*----------------------------------------------------------------------------*/
/* Checks after the handshake (Rony, 13/12/2026: his (a), (c) and (e) of the  */
/* online checking)                                                           */
/*                                                                            */
/* What needs something fetched and cannot stop the handshake waits until it  */
/* has finished, and is done before the connection is handed over: a          */
/* server's check of its client's certificate (OpenSSL stops only a client's  */
/* verification, and Schannel's server shows the certificate at the end):     */
/* its missing issuers fetched and the chain verified again with them         */
/* (POST_VERIFY), the lists given checked against that chain, and the online  */
/* check (POST_ONLINE); a TLS 1.2 client that asked for stapling: its         */
/* server's own certificate, whose response comes after the chain, is asked   */
/* online only once it is known whether the server stapled one (POST_LEAF;    */
/* the intermediates' checks stay in the handshake); Schannel's DTLS client,  */
/* which shows the server's certificate only at the end.                      */
/*                                                                            */
/* Until those checks pass, the connection gives nothing: every read, write   */
/* and handshake step makes them, and answers "REVOCATION" while something    */
/* is to be fetched (as a client's handshake does); if they fail, the         */
/* connection is refused as if its handshake had failed (PeerCheck::          */
/* postFailed, the socket shut down), and what the peer sent is thrown away.  */
/*----------------------------------------------------------------------------*/

// The peer's chain (postSent) verified again (POST_VERIFY; a resumed
// session's), with the issuers fetched so far, as the handshake verified it:
// 1, and s->built; 2, with s->fetch saying what to fetch; 0, with s->trust
// saying why not.
static int sslReverify(SSL *ssl, SSL_CTX *ctx, PeerCheck *s)
{
    std::vector<X509 *> xs;
    for (const std::string &d : s->postSent)
    {
        const unsigned char *p = (const unsigned char *)d.data();
        X509 *x = d2i_X509(nullptr, &p, (long)d.size());
        if (x != nullptr)
        {
            xs.push_back(x);
        }
    }
    int ok = 0;
    s->fetch.clear();
#if defined(__APPLE__) || defined(_WIN32)
    VerifyWay *way = (VerifyWay *)SSL_CTX_get_ex_data(ctx, verifyWayIndex());
    if (!xs.empty() && way != nullptr && way->bySystem)
    {
        std::vector<std::string> built;
        ok = systemTrust(xs, s->host, s->peerIsClient, s->trust, built, !way->online.intermediates) ? 1 : 0;
        if (ok == 1)
        {
            s->built = built;
        }
        for (X509 *one : xs)
        {
            X509_free(one);
        }
    }
    else
#endif
    if (!xs.empty())
    {
        OPENSSL_STACK *others = OPENSSL_sk_new_null();
        for (size_t i = 1; i < xs.size(); i++)
        {
            OPENSSL_sk_push(others, xs[i]);
        }
        X509_STORE_CTX *x = X509_STORE_CTX_new();
        if (x != nullptr && X509_STORE_CTX_init(x, SSL_CTX_get_cert_store(ctx), xs[0], (STACK_OF(X509) *)others) == 1)
        {
            X509_STORE_CTX_set_default(x, s->peerIsClient ? "ssl_client" : "ssl_server");
            X509_VERIFY_PARAM_set1(X509_STORE_CTX_get0_param(x), SSL_get0_param(ssl));
            ok = opensslVerify(x, s, true);
            if (ok == 1)
            {
                s->built.clear();
                STACK_OF(X509) *chain = X509_STORE_CTX_get0_chain(x);
                for (int i = 0; chain != nullptr && i < sk_X509_num(chain); i++)
                {
                    s->built.push_back(derOf(sk_X509_value(chain, i)));
                }
            }
            else if (ok != 2)
            {
                ok = 0;
                s->trust = opensslTrustError(X509_STORE_CTX_get_error(x));
                usageOf(s->trust, s->peerIsClient);
                if (!s->intermediateWhy.empty())
                {
                    s->trust.text += "; its issuer could not be fetched: " + s->intermediateWhy;
                }
            }
        }
        if (x != nullptr)
        {
            X509_STORE_CTX_free(x);
        }
        OPENSSL_sk_free(others);
        for (X509 *one : xs)
        {
            X509_free(one);
        }
    }
    if (ok == 0 && !s->trust.set)
    {
        s->trust.set = true;
        s->trust.name = "X509_V_ERR";
        s->trust.text = "certificate is not trusted";
    }
    return ok;
}

// The checks left for after the handshake (s->post): ONLINE_OK, and none is
// left; ONLINE_FETCH, with s->fetch saying what; ONLINE_FAIL, with s->trust
// saying why. reverify: POST_VERIFY's (as sslReverify).
template <class Reverify>
static int postChecks(PeerCheck *s, const OnlineWay &w, const OcspWay &ow, const RevocationSet *rs,
                      Reverify reverify)
{
    s->fetch.clear();
    if (s->post & POST_VERIFY)
    {
        int v = reverify();
        if (v == 2)
        {
            return ONLINE_FETCH;
        }
        if (v != 1)
        {
            return ONLINE_FAIL;
        }
        s->post &= ~POST_VERIFY;
        if (rs != nullptr && !revocationCheck(*rs, s->built, s->trust))
        {
            return ONLINE_FAIL;
        }
    }
    if (s->post & (POST_ONLINE | POST_LEAF))
    {
        int r = onlineCheck(s, w, ow, rs, s->built, s->stapled, (s->post & POST_ONLINE) ? ONLINE_ALL : ONLINE_LEAF);
        if (r != ONLINE_OK)
        {
            return r;
        }
    }
    s->post = 0;
    return ONLINE_OK;
}

// postChecks for an OpenSSL connection; ctx, the one its verification was
// set on (setTrust).
static int sslPostChecks(SSL *ssl, SSL_CTX *ctx, PeerCheck *s)
{
    VerifyWay *way = (VerifyWay *)SSL_CTX_get_ex_data(ctx, verifyWayIndex());
    if (way == nullptr)
    {
        s->post = 0;
        return ONLINE_OK;
    }
    return postChecks(s, way->online, way->ocsp, way->rev.get(), [&]() { return sslReverify(ssl, ctx, s); });
}

// The connection refused once its checks after the handshake have failed:
// shut down both ways, so that the peer sees its end (no alert can be sent
// after the handshake).
static void postRefuse(sock_t fd)
{
    if (fd != BAD_SOCKET)
    {
#ifdef _WIN32
        shutdown(fd, SD_BOTH);
#else
        shutdown(fd, SHUT_RDWR);
#endif
    }
}

static int sslAfterHandshake(Sock *s)
{
    int r = sslPostChecks(s->ssl, s->ctx, s);
    if (r == ONLINE_FETCH)
    {
        return 1;
    }
    if (r == ONLINE_FAIL)
    {
        s->postFailed = true;
        serverSessionBad(s->ssl, s);
        postRefuse(s->fd);
        return 2;
    }
    return 0;
}

/*----------------------------------------------------------------------------*/
/* Resumed sessions (R9; Rony, 26/12/2026): TLSOptions~resumption, a client's */
/* (a server's: see "A server's sessions")                                    */
/*                                                                            */
/* A client that has resumption on keeps the sessions its servers give it (in */
/* memory, for the process), and offers one when it connects again: a shorter */
/* handshake. OpenSSL verifies nothing on a resumed one: neither the          */
/* certificate (TLS 1.2: not even its name), nor the lists, nor the stapled   */
/* response. So all of it is checked here again, before a session is offered  */
/* (sessionOffer); one that is no longer good is forgotten, and a full        */
/* handshake decides. What needs something fetched is done after the          */
/* handshake, as POST_*, before the connection gives anything.                */
/*                                                                            */
/* A session is kept by the host, the port, and all that the TLSOptions said  */
/* when it was made (sessionSettings), and only once its connection has       */
/* passed every check, oosockets.cls's too (sessionGood). It is taken out     */
/* when it is offered: TLS 1.3's are good once; TLS 1.2's goes back if its    */
/* connection is good. So one whose connection fails is forgotten, whatever   */
/* the reason. TLS 1.2: only with the extended master secret (RFC 7627, 5.3). */
/* No early data.                                                             */
/*                                                                            */
/* Schannel keeps the sessions itself, by the credentials and the server's    */
/* name (measured, 26/12/2026): so its credentials are what is kept here, in  */
/* the same way (schSessionOffer), and taken out they are nobody else's. With */
/* TLS 1.3 it resumes one only once the connection before it has been closed  */
/* (schRelease): one made meanwhile makes a full handshake. A resumed session */
/* shows the certificate, the chain and the stapled response at the same step */
/* as a full handshake, where schTrust checks them all. Not with several      */
/* certificates of the client's own: one is chosen as the server asks. With   */
/* TLS 1.2 Windows itself resumes only with the extended master secret, since */
/* October 2019 (CVE-2019-1318; Rony measured it, 27/12/2026).                */
/*----------------------------------------------------------------------------*/

struct KeptSession
{
    SSL_SESSION *ses = nullptr;
#ifdef _WIN32
    std::shared_ptr<SchCred> cred;       // Schannel's, in place of ses
#endif
    std::string key;
    long long until = 0;                 // when it ends (revocationNow's clock)
    bool once = false;                   // TLS 1.3's (and DTLS 1.3's)
    std::vector<std::string> ders;       // what the server sent, its own certificate first
    std::string name;                    // a server's: the name the client asked for (SNI)
    std::vector<std::string> staples;    // the responses it stapled, as they came
    KeptSession() {}
    KeptSession(const KeptSession &) = delete;
    KeptSession &operator=(const KeptSession &) = delete;
    ~KeptSession()
    {
        if (ses != nullptr)
        {
            SSL_SESSION_free(ses);
        }
    }
};

// A connection's part in it (PeerCheck::session), under its lock.
struct SessionWork
{
    std::string key;
    std::shared_ptr<KeptSession> offered;
    std::vector<std::string> built, stapled, stapledIssuers;   // the offered one's, checked again
    bool verified = false;               // offered's chain has been (else: an issuer is to be fetched)
    std::vector<std::string> staples;    // as KeptSession's
    std::vector<SSL_SESSION *> fresh;    // given before the connection was known to be good
    bool good = false;
    bool resumed = false;
    ~SessionWork()
    {
        for (SSL_SESSION *one : fresh)
        {
            SSL_SESSION_free(one);
        }
    }
};

static const size_t SESSIONS_KEPT = 500;             // in all; the oldest goes
static const size_t SESSIONS_PER_KEY = 4;
static const size_t SERVER_SESSIONS = 1000;          // each server socket's; the oldest goes
static const long long SESSION_LIFE = 7 * 86400;     // RFC 8446, 4.6.1

static std::mutex sessionsMu;

// The oldest first. Never destroyed: OpenSSL may be gone by then.
static std::deque<std::shared_ptr<KeptSession>> &sessionsKept()
{
    static std::deque<std::shared_ptr<KeptSession>> *kept = new std::deque<std::shared_ptr<KeptSession>>();
    return *kept;
}

// What a TLSOptions says, where (oosockets.cls's: the kind of socket, the
// host, the port and the pins) included, each with its length before it.
static std::string sessionSettings(RexxMethodContext *context, const TlsSettings &t, const std::string &where)
{
    std::string all;
    auto add = [&](const std::string &one)
    {
        all += std::to_string(one.size()) + ":" + one;
    };
    auto addAll = [&](const std::vector<std::string> &many)
    {
        add(std::to_string(many.size()));
        for (const std::string &one : many)
        {
            add(one);
        }
    };
    add(where);
    addAll(stringsOf(context, t.trusted));
    addAll({t.minVersion, t.maxVersion, std::to_string(t.clientCert)});
    addAll(t.protocols);
    add(std::to_string(t.ids.size()));
    for (const TlsIdentity &id : t.ids)
    {
        addAll({id.file, id.password, id.data});
        addAll(id.names);
    }
    addAll({std::to_string(t.ocsp.mode), std::to_string(t.ocsp.maxAge), std::to_string(t.online.mode),
            t.online.intermediates ? "1" : "0"});
    if (t.rev != nullptr)
    {
        std::vector<std::string> lists;
        for (const std::shared_ptr<Crl> &one : t.rev->lists)
        {
            lists.push_back(one != nullptr ? one->der : "");
        }
        addAll(lists);
        addAll(t.rev->problems);
        addAll(t.rev->certs);
    }
    return all;
}

static void sessionKeep(const std::shared_ptr<KeptSession> &k)
{
    std::lock_guard<std::mutex> guard(sessionsMu);
    std::deque<std::shared_ptr<KeptSession>> &kept = sessionsKept();
    kept.push_back(k);
    size_t same = 0;
    for (size_t i = kept.size(); i-- > 0;)
    {
        if (kept[i]->key == k->key && ++same > SESSIONS_PER_KEY)
        {
            kept.erase(kept.begin() + (std::ptrdiff_t)i);
        }
    }
    while (kept.size() > SESSIONS_KEPT)
    {
        kept.pop_front();
    }
}

// The newest of key's, taken out; those that have ended go. nullptr: none.
static std::shared_ptr<KeptSession> sessionTake(const std::string &key)
{
    long long now = revocationNow();
    std::lock_guard<std::mutex> guard(sessionsMu);
    std::deque<std::shared_ptr<KeptSession>> &kept = sessionsKept();
    for (size_t i = kept.size(); i-- > 0;)
    {
        if (kept[i]->key != key)
        {
            continue;
        }
        std::shared_ptr<KeptSession> k = kept[i];
        kept.erase(kept.begin() + (std::ptrdiff_t)i);
        if (now < k->until && (k->ses == nullptr || SSL_SESSION_is_resumable(k->ses)))
        {
            return k;
        }
    }
    return nullptr;
}

// The sessions one server socket keeps (see "A server's sessions"). id: a
// session's (KeptSession::key).
struct SessionStore
{
    std::mutex mu;
    std::string settings;                // a digest of what its TLSOptions said (sessionSettings)
    std::deque<std::shared_ptr<KeptSession>> kept;   // the oldest first
    void keep(const std::shared_ptr<KeptSession> &k)
    {
        std::lock_guard<std::mutex> guard(mu);
        long long now = revocationNow();
        while (!kept.empty() && (kept.size() >= SERVER_SESSIONS || now >= kept.front()->until))
        {
            kept.pop_front();
        }
        kept.push_back(k);
    }
    std::shared_ptr<KeptSession> find(const std::string &id)
    {
        std::lock_guard<std::mutex> guard(mu);
        for (const std::shared_ptr<KeptSession> &k : kept)
        {
            if (k->key == id)
            {
                return revocationNow() < k->until ? k : nullptr;
            }
        }
        return nullptr;
    }
    void forget(const std::shared_ptr<KeptSession> &k)
    {
        std::lock_guard<std::mutex> guard(mu);
        kept.erase(std::remove(kept.begin(), kept.end(), k), kept.end());
    }
    void clear()
    {
        std::lock_guard<std::mutex> guard(mu);
        kept.clear();
    }
};

// A host's name as sessions compare it.
static std::string sessionName(std::string name)
{
    for (char &c : name)
    {
        c = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
    }
    return name;
}

// Every server's store that there is, for clearSessions (under sessionsMu).
static std::vector<std::weak_ptr<SessionStore>> &sessionStores()
{
    static std::vector<std::weak_ptr<SessionStore>> *all = new std::vector<std::weak_ptr<SessionStore>>();
    return *all;
}

// .TLSOptions~clearSessions: forgets them all, the servers' too. (A
// connection made before may still be given one, and keep it.)
RexxMethod0(RexxObjectPtr, tls_clear_sessions)
{
    std::lock_guard<std::mutex> guard(sessionsMu);
    sessionsKept().clear();
    for (const std::weak_ptr<SessionStore> &one : sessionStores())
    {
        std::shared_ptr<SessionStore> store = one.lock();
        if (store != nullptr)
        {
            store->clear();
        }
    }
    return NULLOBJECT;
}

// Keeps ses (ours: freed here if it is not to be kept), given on ssl, whose
// connection is good.
static void sessionStore(SSL *ssl, PeerCheck *s, SSL_SESSION *ses)
{
    std::shared_ptr<KeptSession> k = std::make_shared<KeptSession>();
    k->ses = ses;
    int version = SSL_SESSION_get_protocol_version(ses);
    k->once = version == 0x0304 || version == 0xFEFC;
    if (!k->once && SSL_ctrl(ssl, SSL_CTRL_GET_EXTMS_SUPPORT, 0, nullptr) != 1)
    {
        return;
    }
    long long life = SSL_SESSION_get_timeout(ses);
    long long hint = (long long)SSL_SESSION_get_ticket_lifetime_hint(ses);
    if (hint > 0 && hint < life)
    {
        life = hint;
    }
    k->until = revocationNow() + (life < SESSION_LIFE ? life : SESSION_LIFE);
    k->key = s->session->key;
    k->ders = s->peerDers;
    k->staples = s->session->staples;
    if (!k->ders.empty())
    {
        sessionKeep(k);
    }
}

// OpenSSL's callback: the server has given a session (TLS 1.2, as the
// handshake ends; TLS 1.3, whenever its ticket is read). A copy is kept:
// OpenSSL spoils its own when a connection ends without close_notify.
static int sessionNew(SSL *ssl, SSL_SESSION *ses)
{
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    if (s == nullptr || s->session == nullptr || s->postFailed || !SSL_SESSION_is_resumable(ses))
    {
        return 0;
    }
    SSL_SESSION *copy = SSL_SESSION_dup(ses);
    if (copy == nullptr)
    {
        ERR_clear_error();
    }
    else if (s->session->good)
    {
        sessionStore(ssl, s, copy);
    }
    else
    {
        s->session->fresh.push_back(copy);
    }
    return 0;
}

// The connection has passed every check: its sessions may be kept.
static void sessionGood(SSL *ssl, PeerCheck *s)
{
    SessionWork *w = s->session.get();
    if (w == nullptr || ssl == nullptr || w->good || s->postFailed || !s->peerKept || s->post != 0)
    {
        return;
    }
    w->good = true;
    if (w->resumed && w->fresh.empty() && w->offered != nullptr && !w->offered->once)
    {
        sessionKeep(w->offered);         // with its own end, not a new one
    }
    for (SSL_SESSION *one : w->fresh)
    {
        sessionStore(ssl, s, one);
    }
    w->fresh.clear();
}

// Whether k may still be used, as a new connection's certificate would be
// checked: its chain (at today's date, with the host's name), the lists
// given, what was stapled, and what online checking already knows. Then w
// has what came of it.
static bool sessionStillGood(SSL *ssl, SSL_CTX *ctx, PeerCheck *s, const KeptSession &k, SessionWork &w)
{
    VerifyWay *way = (VerifyWay *)SSL_CTX_get_ex_data(ctx, verifyWayIndex());
    if (way == nullptr)
    {
        return false;
    }
    PeerCheck p;                         // s is left as it is, for a full handshake
    p.host = s->host;
    p.postSent = k.ders;
    int v = sslReverify(ssl, ctx, &p);
    if (v == 2)
    {
        w.verified = false;              // an issuer is to be fetched: after the handshake
        return way->ocsp.mode == 0;      // (what was stapled cannot be checked without it)
    }
    if (v != 1 || (way->rev != nullptr && !revocationCheck(*way->rev, p.built, p.trust)))
    {
        return false;
    }
    if (way->ocsp.mode > 0
        && !ocspCheck(way->ocsp, k.ders, p.built, k.staples, p.stapled, p.trust, way->rev.get(), &p.stapledIssuers))
    {
        return false;
    }
    if (way->online.mode > 0
        && onlineCheck(&p, way->online, way->ocsp, way->rev.get(), p.built, p.stapled, ONLINE_ALL) == ONLINE_FAIL)
    {
        return false;
    }
    w.verified = true;
    w.built = p.built;
    w.stapled = p.stapled;
    w.stapledIssuers = p.stapledIssuers;
    return true;
}

// A client's connection about to begin (its host set, and its name to be
// verified): it keeps the sessions it is given, by settings (sessionSettings;
// "": resumption is off), and offers one if there is one that is still good.
static void sessionOffer(SSL *ssl, SSL_CTX *ctx, PeerCheck *s, const std::string &settings)
{
    s->session = nullptr;
    unsigned char md[64];
    unsigned int n = 0;
    std::string all = std::to_string(s->host.size()) + ":" + s->host + settings;
    if (settings.empty() || EVP_Digest(all.data(), all.size(), md, &n, EVP_sha256(), nullptr) != 1)
    {
        return;
    }
    std::shared_ptr<SessionWork> w = std::make_shared<SessionWork>();
    w->key.assign((const char *)md, n);
    s->session = w;
    std::shared_ptr<KeptSession> k;
    while ((k = sessionTake(w->key)) != nullptr)
    {
        if (!sessionStillGood(ssl, ctx, s, *k, *w))
        {
            continue;
        }
        SSL_SESSION *copy = SSL_SESSION_dup(k->ses);     // (sessionNew says why)
        if (copy != nullptr && SSL_set_session(ssl, copy) == 1)
        {
            w->offered = k;
        }
        if (copy != nullptr)
        {
            SSL_SESSION_free(copy);
        }
        break;
    }
    ERR_clear_error();
}

// The handshake has ended (peerDers set). If it resumed a session, OpenSSL
// has verified nothing: the session's check counts if the certificates are
// those checked; if not, they are verified now.
static void sessionResumed(SSL *ssl, SSL_CTX *ctx, PeerCheck *s)
{
    SessionWork *w = s->session.get();
    if ((s->peerIsClient && w == nullptr) || !SSL_session_reused(ssl))
    {
        return;
    }
    VerifyWay *way = (VerifyWay *)SSL_CTX_get_ex_data(ctx, verifyWayIndex());
    s->postSent = s->peerDers;
    if (w != nullptr && w->offered != nullptr && w->verified && w->offered->ders == s->peerDers)
    {
        s->built = w->built;
        s->stapled = w->stapled;
        s->stapledIssuers = w->stapledIssuers;
    }
    else
    {
        s->post |= POST_VERIFY;
        if (way == nullptr || way->ocsp.mode > 0)
        {
            s->postSent.clear();         // refused: what was stapled is not known (sessionStillGood)
        }
    }
    if (way != nullptr && way->online.mode > 0 && !s->peerDers.empty())
    {
        s->post |= POST_ONLINE;
    }
    if (w != nullptr)
    {
        w->resumed = true;
        if (w->offered != nullptr)
        {
            w->staples = w->offered->staples;
        }
    }
}


/* ---- certificate files -------------------------------------------------- */

static bool readFile(const char *path, std::string &data, std::string &why)
{
    FILE *f = fopen(path, "rb");
    if (f == nullptr)
    {
        why = strerror(errno);
        if (!why.empty())
        {
            why[0] = (char)tolower((unsigned char)why[0]);
        }
        return false;
    }
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
    {
        data.append(buf, n);
    }
    fclose(f);
    return true;
}

// A certificate file's bytes: those TLSOptions last read well (it reads its
// files again when they change, and keeps the last good ones), or the file.
static bool identityData(const TlsIdentity &id, std::string &data, std::string &why)
{
    if (!id.data.empty())
    {
        data = id.data;
        return true;
    }
    return readFile(id.file.c_str(), data, why);
}

// A PEM file's blocks: the label ("CERTIFICATE"), the bytes, and whether it
// is a key encrypted in OpenSSL's old way (a "Proc-Type: 4,ENCRYPTED" header).
struct PemBlock
{
    std::string label;
    std::string der;
    bool oldEncrypted = false;
};

static int base64Value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static std::vector<PemBlock> pemBlocks(const std::string &data)
{
    std::vector<PemBlock> blocks;
    size_t at = 0;
    for (;;)
    {
        size_t begin = data.find("-----BEGIN ", at);
        if (begin == std::string::npos)
        {
            break;
        }
        size_t labelEnd = data.find("-----", begin + 11);
        if (labelEnd == std::string::npos)
        {
            break;
        }
        PemBlock b;
        b.label = data.substr(begin + 11, labelEnd - begin - 11);
        std::string endLine = "-----END " + b.label + "-----";
        size_t end = data.find(endLine, labelEnd + 5);
        if (end == std::string::npos)
        {
            break;
        }
        at = end + endLine.size();
        // The body: header lines ("Name: value") are left out, the rest
        // is base64.
        unsigned bits = 0;
        int nbits = 0;
        size_t line = labelEnd + 5;
        while (line < end)
        {
            size_t eol = data.find('\n', line);
            if (eol == std::string::npos || eol > end)
            {
                eol = end;
            }
            std::string text = data.substr(line, eol - line);
            line = eol + 1;
            if (text.find(':') != std::string::npos)
            {
                b.oldEncrypted = b.oldEncrypted || text.find("ENCRYPTED") != std::string::npos;
                continue;
            }
            for (char c : text)
            {
                int v = base64Value(c);
                if (v < 0)
                {
                    continue;                  // '=', spaces, CR
                }
                bits = (bits << 6) | (unsigned)v;
                nbits += 6;
                if (nbits >= 8)
                {
                    nbits -= 8;
                    b.der.push_back((char)((bits >> nbits) & 0xFF));
                }
            }
        }
        blocks.push_back(b);
    }
    return blocks;
}

// Reads one DER element at p (of what is left, n): its tag, its contents
// (offset and size), and where the next element starts. False if malformed.
static bool derNext(const std::string &d, size_t p, unsigned char &tag, size_t &start, size_t &size, size_t &next)
{
    if (p + 2 > d.size())
    {
        return false;
    }
    tag = (unsigned char)d[p];
    size_t len = (unsigned char)d[p + 1];
    size_t q = p + 2;
    if (len & 0x80)
    {
        size_t k = len & 0x7F;
        if (k == 0 || k > 4 || k > d.size() - q)
        {
            return false;
        }
        len = 0;
        for (size_t i = 0; i < k; i++)
        {
            len = (len << 8) | (unsigned char)d[q + i];
        }
        q += k;
    }
    if (len > d.size() - q)            // (no q + len: it could wrap)
    {
        return false;
    }
    start = q;
    size = len;
    next = q + len;
    return true;
}

// Keys and keystores protected in an old way (Rony, 19/12/2026): OpenSSL 3
// refuses some without its legacy provider and Schannel reads them; here
// they are refused on every system, with the command that converts them.

// The old password-based encryption that data (a PKCS#8 key's or a PKCS#12
// file's bytes) names, or "". By the OID's bytes wherever they are: the
// files of some programs are in BER, with lengths left open. aesOnly (a
// PKCS#12 file): of PBES2's ciphers, only AES is not old.
static std::string oldEncryption(const std::string &data, bool aesOnly)
{
    static const struct { const char *oid; size_t size; const char *name; } old[] =
    {
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x01", 12, "pbeWithSHA1And128BitRC4"},
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x02", 12, "pbeWithSHA1And40BitRC4"},
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x03", 12, "pbeWithSHA1And3-KeyTripleDES-CBC"},
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x04", 12, "pbeWithSHA1And2-KeyTripleDES-CBC"},
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x05", 12, "pbeWithSHA1And128BitRC2-CBC"},
        {"\x06\x0A\x2A\x86\x48\x86\xF7\x0D\x01\x0C\x01\x06", 12, "pbeWithSHA1And40BitRC2-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x01", 11, "pbeWithMD2AndDES-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x03", 11, "pbeWithMD5AndDES-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x04", 11, "pbeWithMD2AndRC2-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x06", 11, "pbeWithMD5AndRC2-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x0A", 11, "pbeWithSHA1AndDES-CBC"},
        {"\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x0B", 11, "pbeWithSHA1AndRC2-CBC"},
    };
    size_t first = std::string::npos;
    std::string name;
    for (const auto &o : old)
    {
        size_t at = data.find(std::string(o.oid, o.size));
        if (at < first)
        {
            first = at;
            name = o.name;
        }
    }
    // PBES2: its parameters are the key derivation and the cipher
    static const std::string pbes2("\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x05\x0D", 11);
    static const std::string aes("\x60\x86\x48\x01\x65\x03\x04\x01", 8);
    static const std::string des3("\x2A\x86\x48\x86\xF7\x0D\x03\x07", 8);
    for (size_t at = data.find(pbes2); at < first; at = data.find(pbes2, at + 1))
    {
        unsigned char tag;
        size_t start, size, next;
        if (!derNext(data, at + pbes2.size(), tag, start, size, next) || tag != 0x30 ||
            !derNext(data, start, tag, start, size, next) ||
            !derNext(data, next, tag, start, size, next) || tag != 0x30 ||
            !derNext(data, start, tag, start, size, next) || tag != 0x06)
        {
            continue;                          // not one it can read: for the reader to say
        }
        std::string cipher = data.substr(start, size);
        if (cipher.compare(0, aes.size(), aes) == 0 || (!aesOnly && cipher == des3))
        {
            continue;
        }
        return cipher == des3 ? "PBES2 with Triple DES" : "PBES2 with a cipher that is not AES";
    }
    return name;
}

static std::string oldKeyText(const std::string &how)
{
    return "cannot read the private key: it is encrypted in an old way (" + how +
           "); to convert it: openssl pkcs8 -topk8 -v2 aes-256-cbc" +
           (how.compare(0, 3, "pbe") == 0 ? " -provider legacy -provider default" : "") + " -in old.pem -out new.pem";
}

// (Not with a pipe: OpenSSL 3.0's pkcs12 -export cannot read its standard input.)
static std::string oldPkcs12Text(const std::string &how)
{
    return "cannot read the PKCS#12 file: it is encrypted in an old way (" + how +
           "); to convert it: openssl pkcs12 -legacy -in old.p12 -out temp.pem, and then "
           "openssl pkcs12 -export -in temp.pem -out new.p12";
}

static bool isKeyLabel(const std::string &label)
{
    return label == "PRIVATE KEY" || label == "ENCRYPTED PRIVATE KEY" ||
           label == "RSA PRIVATE KEY" || label == "EC PRIVATE KEY";
}

// Why a PEM file's key (its first) is refused for how it is encrypted, or "".
static std::string oldPemKey(const std::vector<PemBlock> &blocks)
{
    for (const PemBlock &b : blocks)
    {
        if (isKeyLabel(b.label))
        {
            std::string how = b.oldEncrypted ? "OpenSSL's own, \"Proc-Type: 4,ENCRYPTED\""
                              : b.label == "ENCRYPTED PRIVATE KEY" ? oldEncryption(b.der, false) : "";
            return how.empty() ? "" : oldKeyText(how);
        }
    }
    return "";
}

// The certificates (and the private key, if asked for and there is one) in
// a file: PEM (any number), DER (one), or PKCS#12 with its password.
static bool loadCertificates(const std::string &data, const char *password,
                             std::vector<X509 *> &certs, EVP_PKEY **key, std::string &why)
{
    ERR_clear_error();
    // PEM
    if (data.find("-----BEGIN") != std::string::npos)
    {
        BIO *b = BIO_new_mem_buf(data.data(), (int)data.size());
        X509 *x;
        while ((x = PEM_read_bio_X509(b, nullptr, nullptr, nullptr)) != nullptr)
        {
            certs.push_back(x);
        }
        BIO_free(b);
        ERR_clear_error();
        if (key != nullptr)
        {
            why = oldPemKey(pemBlocks(data));
            if (!why.empty())
            {
                return false;
            }
            b = BIO_new_mem_buf(data.data(), (int)data.size());
            *key = PEM_read_bio_PrivateKey(b, nullptr, nullptr, (void *)password);
            BIO_free(b);
            unsigned long e = ERR_peek_last_error();
            ERR_clear_error();
            if (*key == nullptr && data.find("PRIVATE KEY-----") != std::string::npos)
            {
                // There is one, but it cannot be read (a wrong password).
                why = "cannot read the private key: " + sslReason(e);
                return false;
            }
        }
        if (certs.empty())
        {
            why = "no certificate in the file";
            return false;
        }
        return true;
    }
    // DER: one certificate
    const unsigned char *p = (const unsigned char *)data.data();
    X509 *x = d2i_X509(nullptr, &p, (long)data.size());
    if (x != nullptr)
    {
        certs.push_back(x);
        return true;
    }
    ERR_clear_error();
    // PKCS#12
    p = (const unsigned char *)data.data();
    PKCS12 *p12 = d2i_PKCS12(nullptr, &p, (long)data.size());
    if (p12 == nullptr)
    {
        ERR_clear_error();
        why = "not a certificate file (PEM, DER or PKCS#12)";
        return false;
    }
    std::string how = oldEncryption(data, true);
    if (!how.empty())
    {
        PKCS12_free(p12);
        why = oldPkcs12Text(how);
        return false;
    }
    EVP_PKEY *k = nullptr;
    X509 *cert = nullptr;
    STACK_OF(X509) *ca = nullptr;
    int ok = PKCS12_parse(p12, password, &k, &cert, &ca);
    PKCS12_free(p12);
    if (!ok)
    {
        unsigned long e = ERR_peek_last_error();
        ERR_clear_error();
        why = ERR_GET_REASON(e) == PKCS12_R_MAC_VERIFY_FAILURE
              ? "wrong password for the PKCS#12 file"
              : "cannot read the PKCS#12 file: " + sslReason(e);
        return false;
    }
    if (cert != nullptr)
    {
        certs.push_back(cert);
    }
    while (ca != nullptr && sk_X509_num(ca) > 0)
    {
        certs.push_back(sk_X509_shift(ca));
    }
    sk_X509_free(ca);
    if (key != nullptr)
    {
        *key = k;
    }
    else if (k != nullptr)
    {
        EVP_PKEY_free(k);
    }
    if (certs.empty())
    {
        why = "no certificate in the PKCS#12 file";
        return false;
    }
    return true;
}

static bool isAddress(const std::string &host)
{
    unsigned char buf[16];
    std::string h = host.substr(0, host.find('%'));
    return inet_pton(AF_INET, h.c_str(), buf) == 1 || inet_pton(AF_INET6, h.c_str(), buf) == 1;
}

#ifdef _WIN32
static bool winLoadCertificates(const std::string &data, const char *password, std::vector<std::string> &ders,
                                std::string &why);
static bool winCheckIdentity(const TlsIdentity &one, std::string &der, std::string &why);
static bool schClientChoose(Sch *c, std::string &why);
static bool useSchannel();
#endif

// TLSOptions~nLoad(file, password): "OK" and the certificates in the file,
// each as DER bytes; or an error ("ERROR", text, "", 0). Windows reads the
// file itself (OpenSSL is not needed for it there).
RexxMethod2(RexxArrayObject, tls_load_certificates, CSTRING, file, OPTIONAL_CSTRING, password)
{
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
#ifdef _WIN32
    {
        std::string data, why;
        std::vector<std::string> ders;
        if (!readFile(file, data, why) ||
            !winLoadCertificates(data, password != nullptr ? password : "", ders, why))
        {
            return errorArray(context, why, "", 0);
        }
        RexxArrayObject r = context->NewArray(ders.size());
        for (const std::string &d : ders)
        {
            context->ArrayAppendString(r, d.data(), d.size());
        }
        return statusResult(context, "OK", r);
    }
#endif
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    std::string data, why;
    std::vector<X509 *> certs;
    bool ok = readFile(file, data, why) &&
              loadCertificates(data, password != nullptr ? password : "", certs, nullptr, why);
    if (!ok)
    {
        for (X509 *x : certs)
        {
            X509_free(x);
        }
        return errorArray(context, why, "", 0);
    }
    RexxArrayObject ders = context->NewArray(certs.size());
    for (X509 *x : certs)
    {
        unsigned char *der = nullptr;
        int len = i2d_X509(x, &der);
        if (len > 0)
        {
            context->ArrayAppendString(ders, (const char *)der, (size_t)len);
            OPENSSL_free(der);
        }
        X509_free(x);
    }
    return statusResult(context, "OK", ders);
}

// The handshake's failure, as a result: "ERROR", text, name, number.
static RexxArrayObject handshakeFailure(RexxMethodContext *context, PeerCheck *s, const TlsOutcome &o)
{
    if (o.status == TLS_TIMEOUT)
    {
        return statusResult(context, "TIMEOUT");
    }
    if (o.status == TLS_CLOSED)
    {
        return closedResult(context);
    }
    if (o.status == TLS_SOCKET_ERROR)
    {
        return errorResult(context, o.socketError);
    }
    if (o.status == TLS_EOF)
    {
        return errorArray(context, "the peer closed the connection during the handshake", "EOF", 0);
    }
    if (noClientCertificate(o))
    {
        return errorArray(context, NO_CLIENT_CERT, NO_PEER_CERT_NAME, (long long)ERR_GET_REASON(o.sslError),
                          sslText(o.sslError));
    }
    if (noAlpn(o))
    {
        return errorArray(context, NO_ALPN, "SSL_ERROR_SSL", (long long)ERR_GET_REASON(o.sslError),
                          sslText(o.sslError));
    }
    if (s->trust.set)
    {
        return trustResult(context, s->trust);
    }
#ifdef _WIN32
    if (o.schStatus != 0)
    {
        return secResult(context, (SECURITY_STATUS)o.schStatus, "handshake failed: ");
    }
#endif
    if (o.verifyResult != X509_V_OK)
    {
        TrustError t = opensslTrustError(o.verifyResult);
        usageOf(t, s->peerIsClient);
        return trustResult(context, t);
    }
    return errorArray(context, "handshake failed: " + sslReason(o.sslError), "SSL_ERROR_SSL",
                      (long long)ERR_GET_REASON(o.sslError), sslText(o.sslError));
}

static int minVersionOf(const char *v)
{
    return strcmp(v, "1.3") == 0 ? TLS1_3_VERSION : TLS1_2_VERSION;
}

// The newest version a context may speak (TLSOptions~maxVersion): "1.2"
// stops at TLS 1.2 (or DTLS 1.2, for a DTLS context: minProto tells); "1.3",
// none but the library's own.
static void setMaxVersion(SSL_CTX *ctx, int minProto, const TlsSettings &t)
{
    if (t.maxVersion == "1.2")
    {
        bool dtls = (minProto & 0xFF00) == 0xFE00;      // DTLS1_2_VERSION, DTLS 1.3's 0xFEFC
        SSL_CTX_set_max_proto_version(ctx, dtls ? DTLS1_2_VERSION : TLS1_2_VERSION);
    }
}

// "REVOCATION", the seconds left of the handshake's timeout (-1 none), and
// what is to be fetched (fetchJobs): see "Online checking and missing
// intermediates".
static RexxArrayObject fetchResult(RexxMethodContext *context, const std::vector<FetchJob> &jobs, bool hasDeadline,
                                   Clock::time_point deadline)
{
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "REVOCATION", 10);
    context->ArrayAppend(r, context->DoubleToObject(hasDeadline ? secondsLeft(true, deadline) : -1));
    context->ArrayAppend(r, fetchJobs(context, jobs));
    return r;
}

// fetchResult with what s's handshake, or its checks after it, wait for.
static RexxArrayObject sockFetchResult(RexxMethodContext *context, Sock *s, bool hasDeadline,
                                       Clock::time_point deadline)
{
    std::vector<FetchJob> jobs;
    {
        std::lock_guard<std::mutex> guard(s->mu);
        jobs = s->fetch;
    }
    return fetchResult(context, jobs, hasDeadline, deadline);
}

// Either side's handshake, for SLICE_MS at most: "OK", "AGAIN" and the
// seconds left, "TIMEOUT", "REVOCATION" (see fetchResult), or the failure.
static RexxArrayObject handshakeStep(RexxMethodContext *context, Sock *s, double timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    TlsOutcome o = tlsRun(s, hasDeadline, deadline, [](SSL *ssl) { return SSL_do_handshake(ssl); });
    if (o.status == TLS_OK)
    {
        return statusResult(context, "OK");
    }
    if (o.status == TLS_AGAIN)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    if (o.status == TLS_FETCH)
    {
        return sockFetchResult(context, s, hasDeadline, deadline);
    }
    return handshakeFailure(context, s, o);
}

#ifdef _WIN32

/*----------------------------------------------------------------------------*/
/* Schannel                                                                   */
/*                                                                            */
/* Windows' own TLS, which Windows Update keeps current (Rony, 27 and         */
/* 29/10/2026), for TLS's client and server. DTLS is OpenSSL's: the server    */
/* always (Schannel's cannot be made to work), the client when OpenSSL is     */
/* there (Rony, 30/10/2026: Schannel's cannot send close_notify), else        */
/* Schannel's. Measured in probes/schannel/. OOSOCKETS_TLS=openssl makes      */
/* Windows use OpenSSL for everything (Rony, 29/10/2026), =schannel           */
/* Schannel for the DTLS client too; Windows always decides trust.            */
/*                                                                            */
/* The server's certificate is validated by hand (SCH_CRED_MANUAL_CRED_       */
/* VALIDATION) as soon as Schannel shows it, before our next flight goes if   */
/* it can (TLS 1.3: before our Finished): with Windows' roots and SSL policy  */
/* (as OpenSSL's handshake does on Windows), or, when certificates are        */
/* trusted explicitly, with a chain engine whose only anchors are those. A    */
/* refused certificate ends the handshake with an alert, as OpenSSL's does.   */
/* DTLS: Schannel shows it only at the end (measured), so it is read from     */
/* the server's flight in clear (see "the client by Schannel" under DTLS).    */
/*                                                                            */
/* The model is OpenSSL's in tlsRun: each step is made under the Sock's       */
/* lock, on a non-blocking socket, and says whether it must wait to read or   */
/* to write; the waiting is done outside the lock, a slice at a time.         */
/*----------------------------------------------------------------------------*/

// OOSOCKETS_TLS, lowercase ("" when not set). Read each time a connection
// starts TLS.
static std::string tlsChoice()
{
    char buf[32] = "";
    DWORD n = GetEnvironmentVariableA("OOSOCKETS_TLS", buf, sizeof(buf));
    std::string v = n > 0 && n < sizeof(buf) ? buf : "";
    for (auto &ch : v)
    {
        ch = (char)tolower((unsigned char)ch);
    }
    return v;
}

// Whether Windows does TLS with Schannel: yes, unless OOSOCKETS_TLS is
// "openssl".
static bool useSchannel()
{
    return tlsChoice() != "openssl";
}

// Whether DTLS's client is Schannel's: only when OpenSSL cannot be loaded
// (Rony, 30/10/2026: Schannel's DTLS client cannot send close_notify), or
// when OOSOCKETS_TLS is "schannel"; never when it is "openssl".
static bool dtlsClientBySchannel()
{
    std::string v = tlsChoice();
    if (v == "openssl")
    {
        return false;
    }
    return v == "schannel" || !opensslHere();
}

// The name each TLS 1.2 session of a Schannel server was made for (see "A
// server's sessions"), and with which of its two credentials.
struct SchNames
{
    struct One
    {
        std::string id;
        std::string name;
        bool second;
        long long until;
    };
    std::mutex mu;
    std::deque<One> kept;                  // the oldest first
};

// Schannel's credentials, shared by every connection a TLSServerSocket
// accepts (and freed with the last of them).
struct SchCred
{
    CredHandle h;
    // A server's: whether it asks its clients for a certificate (0 no, 1 it
    // asks, 2 it must have one), and the certificates trusted explicitly.
    int clientCert = 0;
    std::vector<std::string> trusted;
    std::shared_ptr<RevocationSet> rev;    // the revocation lists its clients' are checked with
    OnlineWay online;                      // and online (after the handshake)
    bool resumes = false;                  // Schannel keeps its clients' sessions (see "A server's sessions")
    std::shared_ptr<SchNames> names;       // ... and whose they are
    std::shared_ptr<SchCred> second;       // the same certificate's, which know none of these' sessions
    bool isSecond = false;
    // A server's, on the credentials of its first certificate (P20): the
    // protocols it speaks (ALPN), every certificate's names (SNI; [0] its
    // own), and the credentials of the others (ids[1], ids[2], ...).
    std::vector<std::string> protocols;
    std::vector<TlsIdentity> ids;
    std::vector<std::shared_ptr<SchCred>> others;
    SchCred(const CredHandle &c) : h(c) { }
    ~SchCred() { FreeCredentialsHandle(&h); }
};

struct WinIdentity;                    // a certificate and its key (see "certificate files, read by Windows")

struct Sch
{
    std::shared_ptr<SchCred> cred;
    CtxtHandle ctx;
    bool server = false;               // the server's side
    bool datagram = false;             // DTLS (the client)
    bool haveCtx = false;
    bool released = false;             // ctx has gone (schRelease); what may still be asked of it:
    std::string kProtocol, kCipher, kAlpn;
    std::wstring target;               // the server's name (SNI); empty for an address
    std::vector<std::string> trusted;  // DER; empty: the system decides
    std::shared_ptr<RevocationSet> rev;    // the revocation lists, if any
    OcspWay ocsp;                      // the client: stapling asked for (see "OCSP responses")
    OnlineWay online;                  // the client: see "Online checking and missing intermediates"
    // the client: its next flight and its status, held while what the check
    // of the server's certificate needs is fetched ("REVOCATION")
    bool held = false;
    std::string heldTok;
    SECURITY_STATUS heldSt = SEC_E_OK;
    int clientCert = 0;                // the server: as SchCred's
    std::shared_ptr<WinIdentity> identity;   // the client's own certificate, its key kept
                                       // until the handshake is over
    bool checked = false;              // the peer's certificate has been checked
    bool done = false;                 // the handshake has finished
    bool needMore = false;             // in holds part of a record: read more
    bool postHandshake = false;        // TLS 1.3: a message after the handshake goes to ISC
    bool peerClosed = false;           // close_notify arrived
    bool sentClose = false;            // close_notify has been made
    SECURITY_STATUS failed = SEC_E_OK; // the handshake failed (its alert may be in out)
    bool notTls = false;               // ... because the peer does not speak TLS
    std::string in;                    // received, not yet used
    std::string out;                   // to send
    std::string plain;                 // decrypted, not yet read
    SecPkgContext_StreamSizes sizes;
    std::string sessionId;             // a server's: the session the client offers (TLS 1.2)
    // DTLS: the last flight sent again when nothing comes back in time
    Clock::time_point resendAt;
    int resendMs = 0;
    int resends = 0;
    // DTLS: the server's Certificate message, read from its flight in clear
    // (Schannel shows the certificate only once the handshake is over), and
    // the highest sequence number we have sent in epoch 0 (for our alert)
    std::string certMsg;
    std::vector<bool> certHave;
    int certSeq = -1;
    std::vector<std::string> peerChain;
    unsigned long long sentSeq0 = 0;
    std::string checkedDer;            // the server's certificate as checked
    std::vector<std::string> issuers;  // a client: the authorities the server named (DER)
    // P20. A client: the protocols it offers (ALPN, as alpnWire makes them).
    // A server: the credentials of its first certificate, which say what
    // it speaks and has; whether the client's hello has been read (before
    // Schannel reads it); the name the client asked for (SNI); the protocol
    // chosen for it (ALPN), the only one Schannel is offered.
    std::string alpnWire;
    // P20 (e). A client with several certificates: all of them, none in its
    // credentials until the server asks (schClientChoose); and what its
    // credentials were acquired with, to acquire them again with one.
    std::vector<TlsIdentity> clientIds;
    DWORD credEnabled = 0;
    bool credLegacy = false;
    std::shared_ptr<SchCred> first;
    bool helloRead = false;
    bool helloEms = false;             // the client can do the extended master secret
    std::string ticket;                // TLS 1.3, a server's: made, and not sent yet (schTicketGoes)
    std::string serverName;
    std::string alpnChosen;
    Sch() { memset(&sizes, 0, sizeof(sizes)); }
};

static void schPeerCertificates(Sch *c, std::vector<std::string> &ders);
static void schIssuerNames(Sch *c);

static void schFree(Sch *c)
{
    if (c == nullptr)
    {
        return;
    }
    if (c->haveCtx)
    {
        DeleteSecurityContext(&c->ctx);
    }
    delete c;
}

static const DWORD SCH_CLIENT_FLAGS = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
    ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_USE_SUPPLIED_CREDS |
    ISC_REQ_MANUAL_CRED_VALIDATION;
static const DWORD SCH_DTLS_FLAGS = (SCH_CLIENT_FLAGS & ~(DWORD)ISC_REQ_STREAM) | ISC_REQ_DATAGRAM;
static const DWORD SCH_SERVER_FLAGS = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT | ASC_REQ_CONFIDENTIALITY |
    ASC_REQ_EXTENDED_ERROR | ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM;

// A client's flags. With several certificates Schannel must say when the
// server asks for one (SEC_I_INCOMPLETE_CREDENTIALS), so that it can be
// chosen: with ISC_REQ_USE_SUPPLIED_CREDS it says nothing, and sends none
// (Rony, 27/12/2026: measured).
static DWORD schClientFlags(const Sch *c, DWORD flags)
{
    return !c->clientIds.empty() && !c->identity ? flags & ~(DWORD)ISC_REQ_USE_SUPPLIED_CREDS : flags;
}

// A server's flags: one that asks its clients for a certificate says so.
static DWORD schServerFlags(const Sch *c)
{
    return SCH_SERVER_FLAGS | (c->clientCert > 0 ? ASC_REQ_MUTUAL_AUTH : 0);
}

static const long long SCH_SESSION_LIFE = 7200;      // a server's sessions, seconds
static const size_t SCH_NAMES = 20000;               // as many as Windows keeps for the whole machine
static const DWORD SCH_EVERY_PROTOCOL = SP_PROT_TLS1_0 | SP_PROT_TLS1_1 | SP_PROT_TLS1_2 | SP_PROT_TLS1_3 |
    SP_PROT_SSL3 | SP_PROT_SSL2 | SP_PROT_DTLS1_0 | SP_PROT_DTLS1_2;

// Credentials: SCH_CREDENTIALS (Windows 10 1809 and later), with every
// protocol but those enabled disabled; before that, SCHANNEL_CRED.
static SECURITY_STATUS schCredentials(ULONG direction, DWORD flags, DWORD enabled, PCCERT_CONTEXT cert,
                                      std::shared_ptr<SchCred> &out, bool legacyOnly = false)
{
    TimeStamp expiry;
    CredHandle h;
    SCH_CREDENTIALS sc;
    TLS_PARAMETERS tp;
    memset(&sc, 0, sizeof(sc));
    memset(&tp, 0, sizeof(tp));
    sc.dwVersion = SCH_CREDENTIALS_VERSION;
    sc.dwFlags = flags;
    if (direction == SECPKG_CRED_INBOUND)
    {
        sc.dwSessionLifespan = (DWORD)(SCH_SESSION_LIFE * 1000);     // as OpenSSL's; Schannel's own is ten hours
    }
    if (cert != nullptr)
    {
        sc.cCreds = 1;
        sc.paCred = &cert;
    }
    tp.grbitDisabledProtocols = SCH_EVERY_PROTOCOL & ~enabled;
    sc.cTlsParameters = 1;
    sc.pTlsParameters = &tp;
    SECURITY_STATUS st = SEC_E_UNSUPPORTED_FUNCTION;
    if (!legacyOnly)
    {
        st = AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, direction, nullptr,
                                       &sc, nullptr, nullptr, &h, &expiry);
    }
    if (st != SEC_E_OK)
    {
        SCHANNEL_CRED lc;
        memset(&lc, 0, sizeof(lc));
        lc.dwVersion = SCHANNEL_CRED_VERSION;
        lc.dwFlags = flags;
        if (direction == SECPKG_CRED_INBOUND)
        {
            lc.dwSessionLifespan = (DWORD)(SCH_SESSION_LIFE * 1000);
        }
        if (cert != nullptr)
        {
            lc.cCreds = 1;
            lc.paCred = &cert;
        }
        lc.grbitEnabledProtocols = enabled;
        st = AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, direction, nullptr,
                                       &lc, nullptr, nullptr, &h, &expiry);
    }
    if (st == SEC_E_OK)
    {
        out = std::make_shared<SchCred>(h);
    }
    return st;
}

// The other end's alert about our certificate, where it comes in clear (TLS
// 1.2, DTLS 1.2): Schannel has for it a status that says nothing
// (SEC_E_INVALID_TOKEN for unknown_ca: measured, CI, 19/12/2026), or drops
// it. Read before Schannel does, it is the failure in place of Schannel's
// status, with OpenSSL's number: 1000 and the alert's. 0: not one of them.
static SECURITY_STATUS certificateAlert(const unsigned char *body, size_t size)
{
    if (size != 2 || body[0] != 2)
    {
        return SEC_E_OK;
    }
    return (body[1] >= 42 && body[1] <= 46) || body[1] == 48 || body[1] == 116 ? 1000 + body[1] : SEC_E_OK;
}

// The same for an encrypted one that DecryptMessage has just failed with:
// Schannel decrypts in place, and the two bytes are there (measured, CI,
// 19/12/2026). Its status says the same for most of them, but not for
// certificate_required, which it does not know ("the message received was
// unexpected or badly formatted"). TLS 1.3: the two bytes and the record's
// real type, 21; TLS 1.2 with GCM: after the nonce's eight. Anything else
// (CBC): Schannel's status is the answer.
static SECURITY_STATUS certificateAlertRead(const std::string &in)
{
    const unsigned char *r = (const unsigned char *)in.data();
    if (in.size() >= 24 && r[0] == 21 && r[3] == 0 && r[4] == 19 && r[7] == 21)
    {
        return certificateAlert(r + 5, 2);
    }
    if (in.size() >= 31 && r[0] == 21 && r[3] == 0 && r[4] == 26)
    {
        return certificateAlert(r + 13, 2);
    }
    return SEC_E_OK;
}

static const char *certificateAlertText(SECURITY_STATUS st)
{
    switch (st)
    {
        case 1042: return "alert bad certificate";
        case 1043: return "alert unsupported certificate";
        case 1044: return "alert certificate revoked";
        case 1045: return "alert certificate expired";
        case 1046: return "alert certificate unknown";
        case 1048: return "alert unknown ca";
        case 1116: return "alert certificate required";
    }
    return nullptr;
}

// Schannel's names for the statuses a program may meet.
static const char *secName(SECURITY_STATUS st)
{
    switch (st)
    {
        case SEC_E_ILLEGAL_MESSAGE:       return "SEC_E_ILLEGAL_MESSAGE";
        case SEC_E_ALGORITHM_MISMATCH:    return "SEC_E_ALGORITHM_MISMATCH";
        case SEC_E_UNSUPPORTED_FUNCTION:  return "SEC_E_UNSUPPORTED_FUNCTION";
        case SEC_E_INTERNAL_ERROR:        return "SEC_E_INTERNAL_ERROR";
        case SEC_E_INVALID_TOKEN:         return "SEC_E_INVALID_TOKEN";
        case SEC_E_MESSAGE_ALTERED:       return "SEC_E_MESSAGE_ALTERED";
        case SEC_E_DECRYPT_FAILURE:       return "SEC_E_DECRYPT_FAILURE";
        case SEC_E_CERT_UNKNOWN:          return "SEC_E_CERT_UNKNOWN";
        case SEC_E_CERT_EXPIRED:          return "SEC_E_CERT_EXPIRED";
        case SEC_E_UNTRUSTED_ROOT:        return "SEC_E_UNTRUSTED_ROOT";
        case SEC_E_WRONG_PRINCIPAL:       return "SEC_E_WRONG_PRINCIPAL";
        case SEC_E_NO_CREDENTIALS:        return "SEC_E_NO_CREDENTIALS";
        case SEC_E_UNKNOWN_CREDENTIALS:   return "SEC_E_UNKNOWN_CREDENTIALS";
        case SEC_E_INVALID_HANDLE:        return "SEC_E_INVALID_HANDLE";
        case SEC_E_INVALID_PARAMETER:     return "SEC_E_INVALID_PARAMETER";
        case SEC_E_INSUFFICIENT_MEMORY:   return "SEC_E_INSUFFICIENT_MEMORY";
        case SEC_E_CONTEXT_EXPIRED:       return "SEC_E_CONTEXT_EXPIRED";
        case SEC_E_INCOMPLETE_MESSAGE:    return "SEC_E_INCOMPLETE_MESSAGE";
        case SEC_E_APPLICATION_PROTOCOL_MISMATCH: return "SEC_E_APPLICATION_PROTOCOL_MISMATCH";
        case SEC_E_OUT_OF_SEQUENCE:       return "SEC_E_OUT_OF_SEQUENCE";
    }
    return "SECURITY_STATUS";
}

// The system's text for a status, in English, without a final period.
static std::string secText(SECURITY_STATUS st)
{
    char buf[512] = "";
    if (FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, (DWORD)st,
                       MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), buf, sizeof(buf), nullptr) == 0)
    {
        FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, (DWORD)st,
                       0, buf, sizeof(buf), nullptr);
    }
    std::string text = buf;
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '.'))
    {
        text.pop_back();
    }
    if (text.empty())
    {
        char hex[32];
        snprintf(hex, sizeof(hex), "0x%08lX", (unsigned long)st);
        text = std::string("Schannel status ") + hex;
    }
    return text;
}

// A Schannel failure as an error result; prefix: "handshake failed: " or "".
// name: Schannel's name for it; or, for a connection's read or write,
// "TLS", as OpenSSL's (its description reads "ERROR:TLS handshake failed:
// ..."; Schannel's own text is in the system's text).
static RexxArrayObject secResult(RexxMethodContext *context, SECURITY_STATUS st, const char *prefix,
                                 const char *name)
{
    if (certificateAlertText(st) != nullptr)
    {
        return errorArray(context, std::string(prefix) + certificateAlertText(st), "TLS", (long long)st,
                          "TLS alert " + std::to_string((int)st - 1000), "TLS");
    }
    std::string sys = secText(st);
    if (st == SEC_E_APPLICATION_PROTOCOL_MISMATCH)
    {
        return errorArray(context, NO_ALPN, name != nullptr ? name : secName(st), (long long)(DWORD)st, sys, "TLS");
    }
    std::string text = sys;
    text[0] = (char)tolower((unsigned char)text[0]);
    return errorArray(context, prefix + text, name != nullptr ? name : secName(st), (long long)(DWORD)st, sys, "TLS");
}

static std::wstring wide(const std::string &s)
{
    std::wstring w(s.size() + 1, L'\0');
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], (int)w.size());
    w.resize(n > 0 ? (size_t)n - 1 : 0);
    return w;
}

static std::string narrow(const wchar_t *w)
{
    char buf[256] = "";
    WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof(buf), nullptr, nullptr);
    return buf;
}

// The client's credentials, for the protocols enabled: the server's
// certificate validated by hand; the client's own (t.file), if it has one,
// for a server that asks for it. Not SEC_E_OK, and why if the certificate's
// file is the reason. (Defined after "certificate files, read by Windows".)
static SECURITY_STATUS schClientCredentials(Sch *c, DWORD enabled, bool legacyOnly, const TlsSettings &t,
                                            std::string &why);

// What the peer's certificate is to be checked with: the system, or the
// certificates trusted explicitly (only those, as anchors and as the
// peer's own certificate itself), and the host name (a server's).
static bool schTrustOnly(PeerCheck *s, Sch *c, PCCERT_CONTEXT leaf, std::vector<std::string> &built);
static void schSessionResumed(PeerCheck *s, Sch *c);
static bool schStapled(PeerCheck *s, Sch *c, PCCERT_CONTEXT leaf, const std::vector<std::string> &built,
                       const std::vector<std::string> &responses);

// The peer's certificate verified by Windows, then the revocation lists
// checked against the chain it built, then (a client) what the server
// stapled and what online checking finds: 1 good, 0 refused (s->trust says
// why), 2 something to be fetched first (s->fetch says what).
static int schTrust(PeerCheck *s, Sch *c, PCCERT_CONTEXT leaf)
{
    std::vector<std::string> built;
    if (!schTrustOnly(s, c, leaf, built))
    {
        return 0;
    }
    if (c->rev && !revocationCheck(*c->rev, built, s->trust))
    {
        return 0;
    }
    s->built = built;
    if (c->server)
    {
        // its client's online check: after the handshake (see "Checks
        // after the handshake")
        if (c->online.mode > 0)
        {
            s->post |= POST_ONLINE;
        }
        return 1;
    }
    std::vector<std::string> responses;
    if (c->ocsp.mode > 0 || c->online.mode > 0)
    {
        DWORD size = 0;
        if (CertGetCertificateContextProperty(leaf, CERT_OCSP_RESPONSE_PROP_ID, nullptr, &size) && size > 0)
        {
            std::string r(size, '\0');
            if (CertGetCertificateContextProperty(leaf, CERT_OCSP_RESPONSE_PROP_ID, &r[0], &size))
            {
                r.resize(size);
                responses.push_back(r);
            }
        }
    }
    if (s->session != nullptr)
    {
        s->session->staples = responses;
    }
    if (c->ocsp.mode > 0 && !schStapled(s, c, leaf, built, responses))
    {
        return 0;
    }
    if (c->datagram)
    {
        // Schannel's DTLS client shows the certificate only at the end: its
        // online check after the handshake (see "Checks after the
        // handshake"; Rony's (e))
        if (c->online.mode > 0)
        {
            s->post |= POST_ONLINE;
        }
        return 1;
    }
    int r = onlineCheck(s, c->online, c->ocsp, c->rev.get(), built, responses);
    return r == ONLINE_OK ? 1 : r == ONLINE_FETCH ? 2 : 0;
}

// Stapling (asked for with SCH_CRED_REVOCATION_CHECK_END_CERT; Schannel
// refuses nothing itself, measured: probes/revocation/ on branch
// revocation-probe): the response is the server certificate's property.
static bool schStapled(PeerCheck *s, Sch *c, PCCERT_CONTEXT leaf, const std::vector<std::string> &built,
                       const std::vector<std::string> &responses)
{
    std::vector<std::string> presented = { std::string((const char *)leaf->pbCertEncoded, leaf->cbCertEncoded) };
    std::vector<std::string> byPresented, issuers;
    bool ok = ocspCheck(c->ocsp, presented, built, responses, byPresented, s->trust, c->rev.get(), &issuers);
    s->stapled = byPresented;
    s->stapledIssuers = issuers;
    if (!ok && c->datagram && s->trust.name == "OCSP_NONE")
    {
        // a must-staple certificate with "request" ("require" fails before
        // the handshake): the server did staple one, Windows' own DTLS client
        // is not given it (Rony, 15/12/2026)
        s->trust.text = std::string(DTLS_STAPLING_OPENSSL) + ": Windows' own DTLS client is given no stapled response, "
                        "and " + nameText(certFacts(presented[0]).subject) + " requires one (must-staple)";
    }
    return ok;
}

// Whether k's certificate would still be taken (as sessionStillGood).
static bool schSessionStillGood(PeerCheck *s, Sch *c, const KeptSession &k)
{
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    PCCERT_CONTEXT leaf = nullptr;
    for (const std::string &der : k.ders)
    {
        PCCERT_CONTEXT one = nullptr;
        if (CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, (const BYTE *)der.data(), (DWORD)der.size(),
                                             CERT_STORE_ADD_ALWAYS, &one))
        {
            if (leaf == nullptr)
            {
                leaf = one;
            }
            else
            {
                CertFreeCertificateContext(one);
            }
        }
    }
    bool good = false;
    if (leaf != nullptr)
    {
        PeerCheck p;
        p.host = s->host;
        std::vector<std::string> built;
        good = schTrustOnly(&p, c, leaf, built)
               && (c->rev == nullptr || revocationCheck(*c->rev, built, p.trust))
               && (c->ocsp.mode == 0 || schStapled(&p, c, leaf, built, k.staples))
               && (c->online.mode == 0
                   || onlineCheck(&p, c->online, c->ocsp, c->rev.get(), built, k.staples) != ONLINE_FAIL);
        CertFreeCertificateContext(leaf);
    }
    CertCloseStore(store, 0);
    return good;
}

// sessionOffer, by Schannel: c, whose credentials have just been made, and
// which has not begun, takes those kept in their place.
static void schSessionOffer(PeerCheck *s, Sch *c, const TlsSettings &t)
{
    s->session = nullptr;
    if (t.session.empty() || t.ids.size() > 1)
    {
        return;                          // (several: the one for a full handshake is chosen as the server asks)
    }
    // (With a certificate of the client's own too: once Schannel has signed
    // with its key, the credentials do without it in the key store, even for
    // a full handshake. Measured, Windows Server 2022 and 2025, TLS 1.2 and
    // 1.3; also when it had not signed yet: test_the_clients_own_certificate.)
    BYTE md[32];
    DWORD size = sizeof(md);
    std::string all = "Schannel " + std::to_string(s->host.size()) + ":" + s->host + t.session;
    if (!CryptHashCertificate2(L"SHA256", 0, nullptr, (const BYTE *)all.data(), (DWORD)all.size(), md,
                               &size))
    {
        return;
    }
    std::shared_ptr<SessionWork> w = std::make_shared<SessionWork>();
    w->key.assign((const char *)md, size);
    s->session = w;
    std::shared_ptr<KeptSession> k;
    while ((k = sessionTake(w->key)) != nullptr)
    {
        if (schSessionStillGood(s, c, *k))
        {
            c->cred = k->cred;
            w->offered = k;
            break;
        }
    }
}

// The handshake has ended.
static void schSessionResumed(PeerCheck *s, Sch *c)
{
    SecPkgContext_SessionInfo info;
    memset(&info, 0, sizeof(info));
    if (s->session != nullptr
        && QueryContextAttributesW(&c->ctx, SECPKG_ATTR_SESSION_INFO, &info) == SEC_E_OK)
    {
        s->session->resumed = (info.dwFlags & SSL_SESSION_RECONNECT) != 0;
    }
}

// sessionGood, by Schannel.
static void schSessionGood(PeerCheck *s, Sch *c)
{
    SessionWork *w = s->session.get();
    if (w == nullptr || c->server || w->good || s->postFailed || !s->peerKept || s->post != 0 || s->peerDers.empty())
    {
        return;
    }
    w->good = true;
    std::shared_ptr<KeptSession> k = std::make_shared<KeptSession>();
    k->cred = c->cred;
    k->key = w->key;
    k->ders = s->peerDers;
    k->staples = w->staples;
    // (a resumed session's end is the first one's)
    k->until = w->resumed && w->offered != nullptr ? w->offered->until : revocationNow() + SESSION_LIFE;
    sessionKeep(k);
}

static bool schTrustOnly(PeerCheck *s, Sch *c, PCCERT_CONTEXT leaf, std::vector<std::string> &built)
{
    bool noFetch = !c->online.intermediates;     // Windows fetches them itself (Rony's (a): a server too)
    if (c->trusted.empty())
    {
        return windowsTrust(leaf, leaf->hCertStore, nullptr, s->host, s->peerIsClient, s->trust, &built, noFetch);
    }
    HCERTSTORE anchors = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    HCERTSTORE extra = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    for (const std::string &der : c->trusted)
    {
        PCCERT_CONTEXT t = nullptr;
        if (CertAddEncodedCertificateToStore(anchors, X509_ASN_ENCODING, (const BYTE *)der.data(), (DWORD)der.size(),
                                             CERT_STORE_ADD_ALWAYS, &t))
        {
            CertAddCertificateContextToStore(extra, t, CERT_STORE_ADD_ALWAYS, nullptr);
            CertFreeCertificateContext(t);
        }
    }
    PCCERT_CONTEXT x = nullptr;
    while ((x = CertEnumCertificatesInStore(leaf->hCertStore, x)) != nullptr)
    {
        CertAddCertificateContextToStore(extra, x, CERT_STORE_ADD_ALWAYS, nullptr);
    }
    CERT_CHAIN_ENGINE_CONFIG config;
    memset(&config, 0, sizeof(config));
    config.cbSize = sizeof(config);
    config.hExclusiveRoot = anchors;
    config.hExclusiveTrustedPeople = anchors;          // a server's own certificate, trusted as it is
    config.dwExclusiveFlags = CERT_CHAIN_EXCLUSIVE_ENABLE_CA_FLAG;   // a CA that is not a root
    HCERTCHAINENGINE engine = nullptr;
    bool ok;
    if (!CertCreateCertificateChainEngine(&config, &engine))
    {
        windowsTrustError(GetLastError(), s->trust);
        ok = false;
    }
    else
    {
        ok = windowsTrust(leaf, extra, engine, s->host, s->peerIsClient, s->trust, &built, noFetch);
        CertFreeCertificateChainEngine(engine);
    }
    CertCloseStore(extra, 0);
    CertCloseStore(anchors, 0);
    return ok;
}

// The TLS alert that tells the server why its certificate was refused.
static DWORD alertFor(const TrustError &t)
{
    if (t.text == CERT_EXPIRED || t.text == CERT_NOT_YET)
    {
        return TLS1_ALERT_CERTIFICATE_EXPIRED;
    }
    if (t.text == CERT_UNTRUSTED)
    {
        return TLS1_ALERT_UNKNOWN_CA;
    }
    if (t.text == CERT_REVOKED || t.name == "CERT_REVOKED")
    {
        return TLS1_ALERT_CERTIFICATE_REVOKED;
    }
    return TLS1_ALERT_BAD_CERTIFICATE;
}

// A server's TLS 1.3 ticket, held since the handshake (schFlight), goes
// before whatever is enciphered next: Schannel has numbered it already.
static void schTicketGoes(Sch *c)
{
    c->out += c->ticket;
    c->ticket.clear();
}

// Puts the session of a server's connection out of use: whoever offers it
// makes a full handshake (measured, Windows Server 2022 and 2025, also when
// the client has it already: probes/resumption/schannel-server.c).
static void schSessionBad(Sch *c)
{
    if (c->server && c->cred->resumes && c->haveCtx)
    {
        SCHANNEL_SESSION_TOKEN t;
        t.dwTokenType = SCHANNEL_SESSION;
        t.dwFlags = SSL_SESSION_DISABLE_RECONNECTS;
        SecBuffer b = { sizeof(t), SECBUFFER_TOKEN, &t };
        SecBufferDesc d = { SECBUFFER_VERSION, 1, &b };
        ApplyControlToken(&c->ctx, &d);
    }
}

// Which credentials a server takes for this client: those that have the
// session it offers, if that is for the name it asks for; else the other
// ones, which do not know it, so that a full handshake is made (RFC 6066, 3).
static void schCredentialsFor(Sch *c)
{
    if (!c->cred->names || c->sessionId.empty())
    {
        return;
    }
    std::string name = sessionName(c->serverName);
    SchNames &n = *c->cred->names;
    std::lock_guard<std::mutex> guard(n.mu);
    for (const SchNames::One &one : n.kept)
    {
        if (one.id == c->sessionId)
        {
            if ((one.name == name) == one.second)
            {
                c->cred = c->cred->second;
            }
            return;
        }
    }
}

// A server's TLS 1.2 handshake has ended: whose session it is.
static void schSessionNamed(Sch *c)
{
    SecPkgContext_SessionInfo info;
    memset(&info, 0, sizeof(info));
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_SESSION_INFO, &info) != SEC_E_OK || info.cbSessionId == 0
        || (info.dwFlags & SSL_SESSION_RECONNECT) != 0)
    {
        return;
    }
    SchNames &n = *c->cred->names;
    std::lock_guard<std::mutex> guard(n.mu);
    long long now = revocationNow();
    while (!n.kept.empty() && (n.kept.size() >= SCH_NAMES || now >= n.kept.front().until))
    {
        n.kept.pop_front();
    }
    n.kept.push_back({ std::string((const char *)info.rgbSessionId, info.cbSessionId), sessionName(c->serverName),
                       c->cred->isSecond, now + SCH_SESSION_LIFE });
}

// What Schannel makes after ApplyControlToken (an alert, close_notify).
static std::string schControl(Sch *c, void *token, unsigned long size)
{
    schTicketGoes(c);
    SecBuffer b = { size, SECBUFFER_TOKEN, token };
    SecBufferDesc d = { SECBUFFER_VERSION, 1, &b };
    if (ApplyControlToken(&c->ctx, &d) != SEC_E_OK)
    {
        return "";
    }
    SecBuffer ob = { 0, SECBUFFER_TOKEN, nullptr };
    SecBufferDesc od = { SECBUFFER_VERSION, 1, &ob };
    ULONG attrs = 0;
    TimeStamp expiry;
    if (c->server)
    {
        AcceptSecurityContext(&c->cred->h, &c->ctx, nullptr, schServerFlags(c), 0, nullptr, &od, &attrs, &expiry);
    }
    else
    {
        InitializeSecurityContextW(&c->cred->h, &c->ctx, nullptr, SCH_CLIENT_FLAGS, 0, 0, nullptr, 0, nullptr,
                                   &od, &attrs, &expiry);
    }
    std::string made;
    if (ob.pvBuffer != nullptr)
    {
        made.assign((const char *)ob.pvBuffer, ob.cbBuffer);
        FreeContextBuffer(ob.pvBuffer);
    }
    return made;
}

static std::string schAlert(Sch *c, DWORD number)
{
    SCHANNEL_ALERT_TOKEN t;
    t.dwTokenType = SCHANNEL_ALERT;
    t.dwAlertType = TLS1_ALERT_FATAL;
    t.dwAlertNumber = number;
    return schControl(c, &t, sizeof(t));
}

// The alert for a handshake that we refuse with our last flight (tok) made
// and not sent: Schannel's keys are already the ones that come after it, so
// the other end could not read Schannel's alert (measured, CI, 19/12/2026:
// "the token supplied to the function is invalid", "the specified data could
// not be decrypted"). It has had no ChangeCipherSpec or Finished from us:
// the alert goes in clear. (Not the flight and then the alert: that would
// end the handshake, and show our certificate to a server we refuse.)
static std::string schRefusal(Sch *c, DWORD number, const std::string &tok)
{
    if (tok.empty() || (c->server && tok[0] != 0x14))
    {
        return schAlert(c, number);
    }
    std::string alert("\x15\x03\x03\x00\x02\x02", 6);
    alert += (char)number;
    return alert;
}

static std::string schCloseNotify(Sch *c)
{
    DWORD t = SCHANNEL_SHUTDOWN;
    return schControl(c, &t, sizeof(t));
}

static int wireFlush(Sock *s, int &err);

// Sends what is waiting in out (non-blocking): 1 all of it, 0 the socket
// takes no more now, -1 an error (in err).
static int schFlush(Sock *s, Sch *c, int &err)
{
    while (!c->out.empty())
    {
        int chunk = c->out.size() > 0x40000000 ? 0x40000000 : (int)c->out.size();
        int e = 0;
        long n = wireSend(s, c->out.data(), (size_t)chunk, e);
        if (n >= 0)
        {
            c->out.erase(0, (size_t)n);
            continue;
        }
        if (wouldBlock(e))
        {
            return 0;
        }
        err = e;
        return -1;
    }
    return s->outer != nullptr ? wireFlush(s, err) : 1;
}

// Reads what has arrived into in (non-blocking): 1 something, 0 nothing yet,
// 2 the end (the peer closed), -1 an error (in err).
static int schFill(Sock *s, Sch *c, int &err)
{
    char buf[32768];
    int e = 0;
    long n = wireRecv(s, buf, sizeof(buf), e);
    if (n > 0)
    {
        c->in.append(buf, (size_t)n);
        c->needMore = false;
        return 1;
    }
    if (n == 0)
    {
        return 2;
    }
    if (wouldBlock(e))
    {
        return 0;
    }
    err = e;
    return -1;
}

// What a step came to: done (status in the outcome), or wait to read or write.
// SCH_FETCH: the client's handshake waits for something to be fetched (see
// "Online checking and missing intermediates").
enum SchWant { SCH_DONE, SCH_READ, SCH_WRITE, SCH_FETCH };

struct SchOutcome
{
    TlsStatus status = TLS_OK;
    int socketError = 0;               // TLS_SOCKET_ERROR
    SECURITY_STATUS sec = SEC_E_OK;    // TLS_SSL_ERROR
    bool handshaking = false;
    bool notTls = false;               // the peer does not speak TLS
};

static SchWant schSocketError(SchOutcome &o, int err)
{
    o.status = TLS_SOCKET_ERROR;
    o.socketError = err;
    return SCH_DONE;
}

static SchWant schFail(SchOutcome &o, SECURITY_STATUS st)
{
    o.status = TLS_SSL_ERROR;
    o.sec = st;
    return SCH_DONE;
}

// One call of InitializeSecurityContext (the client; with nothing, the first
// time) or AcceptSecurityContext (the server) with what is in in: its output
// goes to tok, what it did not use stays in in.
// SECBUFFER_APPLICATION_PROTOCOLS' contents for an ALPN list (alpnWire's
// form); none for none.
static std::vector<unsigned char> schAlpnBuffer(const std::string &alpn)
{
    std::vector<unsigned char> ap;
    if (alpn.empty())
    {
        return ap;
    }
    ap.resize(offsetof(SEC_APPLICATION_PROTOCOLS, ProtocolLists)
              + offsetof(SEC_APPLICATION_PROTOCOL_LIST, ProtocolList) + alpn.size());
    SEC_APPLICATION_PROTOCOLS *aps = (SEC_APPLICATION_PROTOCOLS *)ap.data();
    aps->ProtocolListsSize = (unsigned long)(offsetof(SEC_APPLICATION_PROTOCOL_LIST, ProtocolList) + alpn.size());
    SEC_APPLICATION_PROTOCOL_LIST *list = &aps->ProtocolLists[0];
    list->ProtoNegoExt = SecApplicationProtocolNegotiationExt_ALPN;
    list->ProtocolListSize = (unsigned short)alpn.size();
    memcpy(list->ProtocolList, alpn.data(), alpn.size());
    return ap;
}

static SECURITY_STATUS schInitialize(Sch *c, std::string &tok)
{
    bool first = !c->haveCtx;
    bool input = !first || c->server;
    if (c->server && !c->helloRead)
    {
        // P20: before Schannel, the client's hello: the certificate for the
        // name it asks for (SNI), and the protocol (ALPN) chosen as OpenSSL
        // chooses, so that both systems choose alike. Not a hello: Schannel
        // says why.
        bool offers = false;
        std::vector<std::string> theirs;
        int r = readClientHello(c->in, c->serverName, offers, theirs, &c->helloEms, &c->sessionId);
        if (r == 0)
        {
            c->needMore = true;
            return SEC_E_INCOMPLETE_MESSAGE;
        }
        c->helloRead = true;
        if (r == 1 && c->first)
        {
            size_t k = sniChoose(c->first->ids, c->serverName);
            if (k > 0 && k - 1 < c->first->others.size())
            {
                c->cred = c->first->others[k - 1];
            }
            schCredentialsFor(c);
            if (offers && !c->first->protocols.empty())
            {
                c->alpnChosen = alpnChoose(c->first->protocols, theirs);
                if (c->alpnChosen.empty())
                {
                    // no_application_protocol (120), fatal, in clear, as
                    // RFC 7301 3.2 wants (Schannel has no context to make it)
                    tok.append("\x15\x03\x03\x00\x02\x02\x78", 7);
                    return SEC_E_APPLICATION_PROTOCOL_MISMATCH;
                }
            }
        }
    }
    // ALPN: a client's offer, in its first call; a server's choice, made
    // above, until the handshake is over.
    std::string alpn = c->server ? alpnWire(std::vector<std::string>(1, c->alpnChosen))
                                 : (first ? c->alpnWire : std::string());
    if (c->server && c->alpnChosen.empty())
    {
        alpn.clear();
    }
    // An alert in clear has two bytes of data; encrypted, it has more (TLS
    // 1.2) or is not a record of type 21 (1.3).
    SECURITY_STATUS alert = SEC_E_OK;
    if (c->in.size() >= 7 && (unsigned char)c->in[0] == 21 && c->in[3] == 0 && c->in[4] == 2)
    {
        alert = certificateAlert((const unsigned char *)c->in.data() + 5, 2);
    }
    std::vector<unsigned char> ap = schAlpnBuffer(alpn);
    SecBuffer inb[3] = { { (unsigned long)c->in.size(), SECBUFFER_TOKEN, c->in.empty() ? nullptr : &c->in[0] },
                         { 0, SECBUFFER_EMPTY, nullptr },
                         { (unsigned long)ap.size(), SECBUFFER_APPLICATION_PROTOCOLS, ap.empty() ? nullptr : ap.data() } };
    SecBufferDesc ind = { SECBUFFER_VERSION, ap.empty() ? 2ul : 3ul, inb };
    // a client's first call: only its offer, if it has one
    SecBufferDesc offer = { SECBUFFER_VERSION, 1, &inb[2] };
    SecBuffer outb[2] = { { 0, SECBUFFER_TOKEN, nullptr }, { 0, SECBUFFER_ALERT, nullptr } };
    SecBufferDesc outd = { SECBUFFER_VERSION, 2, outb };
    ULONG attrs = 0;
    TimeStamp expiry;
    SEC_WCHAR *target = c->target.empty() ? nullptr : &c->target[0];
    SECURITY_STATUS st = c->server
        ? AcceptSecurityContext(&c->cred->h, first ? nullptr : &c->ctx, &ind, schServerFlags(c), 0,
                                &c->ctx, &outd, &attrs, &expiry)
        : InitializeSecurityContextW(&c->cred->h, first ? nullptr : &c->ctx, target, schClientFlags(c, SCH_CLIENT_FLAGS),
                                     0, 0, first ? (ap.empty() ? nullptr : &offer) : &ind, 0, &c->ctx, &outd,
                                     &attrs, &expiry);
    if (first && (st == SEC_I_CONTINUE_NEEDED || st == SEC_E_OK))
    {
        c->haveCtx = true;
    }
    if (outb[0].pvBuffer != nullptr)
    {
        tok.append((const char *)outb[0].pvBuffer, outb[0].cbBuffer);
        FreeContextBuffer(outb[0].pvBuffer);
    }
    if (outb[1].pvBuffer != nullptr)
    {
        FreeContextBuffer(outb[1].pvBuffer);
    }
    if (st == SEC_E_INCOMPLETE_MESSAGE)
    {
        c->needMore = true;                  // in kept as it is
    }
    else if (input && st != SEC_I_INCOMPLETE_CREDENTIALS)
    {
        if (inb[1].BufferType == SECBUFFER_EXTRA && inb[1].cbBuffer > 0 && inb[1].cbBuffer <= c->in.size())
        {
            if (inb[1].cbBuffer == c->in.size() && st == SEC_I_CONTINUE_NEEDED)
            {
                c->needMore = true;              // nothing used: read more first, no spinning
            }
            c->in.erase(0, c->in.size() - inb[1].cbBuffer);
        }
        else
        {
            c->in.clear();
        }
    }
    if (alert != SEC_E_OK && st != SEC_E_INCOMPLETE_MESSAGE)
    {
        return alert;
    }
    return st;
}

// After a handshake message once connected (TLS 1.3's tickets, a
// renegotiation): the server's certificate must still be the one checked,
// since Schannel, validating nothing by itself here, would take another.
static bool schSameCertificate(Sch *c, const std::string &checked)
{
    if (c->server || checked.empty())
    {
        return true;
    }
    PCCERT_CONTEXT now = nullptr;
    bool same = QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &now) == SEC_E_OK
                && now != nullptr && now->cbCertEncoded == checked.size()
                && memcmp(now->pbCertEncoded, checked.data(), checked.size()) == 0;
    if (now != nullptr)
    {
        CertFreeCertificateContext(now);
    }
    return same;
}

// tok, if it is a TLS 1.3 server's last flight, which is the ticket; else "".
static std::string schTicketOf(Sch *c, const std::string &tok)
{
    SecPkgContext_ConnectionInfo info;
    memset(&info, 0, sizeof(info));
    return c->server && c->cred->resumes
           && QueryContextAttributesW(&c->ctx, SECPKG_ATTR_CONNECTION_INFO, &info) == SEC_E_OK
           && (info.dwProtocol & SP_PROT_TLS1_3_SERVER) != 0 ? tok : "";
}

static void schFlight(Sock *s, Sch *c, const std::string &tok, SECURITY_STATUS st);
static SchWant schHeld(Sock *s, Sch *c);

// One step of the client's handshake.
static SchWant schHandshake(Sock *s, Sch *c, SchOutcome &o)
{
    o.handshaking = true;
    if (c->held && schHeld(s, c) == SCH_FETCH)
    {
        return SCH_FETCH;
    }
    for (int rounds = 0; ; rounds++)
    {
        int err = 0;
        int f = schFlush(s, c, err);
        if (c->failed != SEC_E_OK)
        {
            // the alert goes first, if the socket takes it
            if (f == 0)
            {
                return SCH_WRITE;
            }
            o.notTls = c->notTls;
            return schFail(o, c->failed);
        }
        if (f < 0)
        {
            return schSocketError(o, err);
        }
        if (f == 0)
        {
            return SCH_WRITE;
        }
        if (c->done)
        {
            o.handshaking = false;
            o.status = TLS_OK;
            return SCH_DONE;
        }
        if ((c->haveCtx || c->server) && (c->in.empty() || c->needMore))
        {
            int r = schFill(s, c, err);
            if (r == 0)
            {
                return SCH_READ;
            }
            if (r < 0)
            {
                return schSocketError(o, err);
            }
            if (r == 2)
            {
                o.status = TLS_EOF;
                return SCH_DONE;
            }
        }
        // What a client in clear sends (a browser on http://, telnet) is not
        // a TLS record (22, a handshake): Schannel's text would not say so.
        bool clear = c->server && !c->haveCtx && !c->in.empty() && (unsigned char)c->in[0] != 22;
        std::string tok;
        SECURITY_STATUS st = schInitialize(c, tok);
        if (st == SEC_E_INCOMPLETE_MESSAGE)
        {
            continue;
        }
        if (st == SEC_I_INCOMPLETE_CREDENTIALS || st == SEC_I_CONTINUE_NEEDED || st == SEC_E_OK)
        {
            schIssuerNames(c);                // the authorities the server named, if it asked
        }
        if (st == SEC_I_INCOMPLETE_CREDENTIALS && !c->clientIds.empty() && !c->identity)
        {
            // the server asks for a certificate of ours, and we have several
            // (P20 (e)): the one for the authorities it named; asked again
            std::string why;
            c->out += tok;
            if (!schClientChoose(c, why))
            {
                c->failed = SEC_E_NO_CREDENTIALS;
            }
            continue;
        }
        if (st == SEC_I_INCOMPLETE_CREDENTIALS && rounds < 16)
        {
            // the server asks for a certificate of ours: there is none
            c->out += tok;
            continue;
        }
        if (st != SEC_I_CONTINUE_NEEDED && st != SEC_E_OK)
        {
            c->out += tok;                    // an alert, if Schannel made one
            c->failed = st;
            c->notTls = clear;
            continue;
        }
        if (!c->checked && !c->server)
        {
            // Before our next flight: is the server's certificate good?
            PCCERT_CONTEXT leaf = nullptr;
            if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &leaf) == SEC_E_OK
                && leaf != nullptr)
            {
                int ok = schTrust(s, c, leaf);
                if (ok == 2)
                {
                    // something to be fetched first: our flight is held
                    // until then (schHeld)
                    CertFreeCertificateContext(leaf);
                    c->held = true;
                    c->heldTok = tok;
                    c->heldSt = st;
                    return SCH_FETCH;
                }
                c->checked = true;
                c->checkedDer.assign((const char *)leaf->pbCertEncoded, leaf->cbCertEncoded);
                CertFreeCertificateContext(leaf);
                if (ok == 0)
                {
                    c->out += schRefusal(c, alertFor(s->trust), tok);
                    c->failed = SEC_E_CERT_UNKNOWN;
                    continue;
                }
            }
            else if (st == SEC_E_OK)
            {
                noPeerCertificate(s->trust, false);
                c->out += schRefusal(c, TLS1_ALERT_BAD_CERTIFICATE, tok);
                c->failed = SEC_E_CERT_UNKNOWN;
                continue;
            }
        }
        if (!c->checked && c->server && c->clientCert > 0 && st == SEC_E_OK)
        {
            // A server that asked its client for a certificate: is it
            // good? (By hand, as the client does: the certificates trusted
            // explicitly, or Windows' roots.) None is an error only for a
            // server that must have one.
            c->checked = true;
            PCCERT_CONTEXT leaf = nullptr;
            if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &leaf) == SEC_E_OK
                && leaf != nullptr)
            {
                bool ok = schTrust(s, c, leaf) == 1;
                CertFreeCertificateContext(leaf);
                if (!ok)
                {
                    schSessionBad(c);
                    c->ticket = schTicketOf(c, tok);     // (before the alert)
                    c->out += schRefusal(c, alertFor(s->trust), tok);
                    c->failed = SEC_E_CERT_UNKNOWN;
                    continue;
                }
            }
            else if (c->clientCert == 2)
            {
                noPeerCertificate(s->trust, true);
                schSessionBad(c);
                c->ticket = schTicketOf(c, tok);
                if (!c->ticket.empty())
                {
                    tok.clear();
                }
                // certificate_required (116) is TLS 1.3's; before it (a
                // flight of ours is left), and if Schannel does not make
                // that one, handshake_failure
                std::string alert = tok.empty() ? schAlert(c, 116) : std::string();
                c->out += alert.empty() ? schRefusal(c, 40, tok) : alert;
                c->failed = SEC_E_NO_CREDENTIALS;
                continue;
            }
        }
        schFlight(s, c, tok, st);
    }
}

// Our next flight goes (out), and a handshake that Schannel says is over
// ends.
static void schFlight(Sock *s, Sch *c, const std::string &tok, SECURITY_STATUS st)
{
    if (st == SEC_E_OK)
    {
        c->ticket = schTicketOf(c, tok);
    }
    if (st != SEC_E_OK || c->ticket.empty())
    {
        c->out += tok;
    }
    if (st == SEC_E_OK)
    {
        if (c->server && c->cred->resumes)
        {
            s->session = std::make_shared<SessionWork>();       // for resumed
            SecPkgContext_ConnectionInfo info;
            memset(&info, 0, sizeof(info));
            if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_CONNECTION_INFO, &info) != SEC_E_OK
                || (info.dwProtocol & SP_PROT_TLS1_3_SERVER) == 0)
            {
                if (c->helloEms)
                {
                    schSessionNamed(c);
                }
                else
                {
                    schSessionBad(c);         // TLS 1.2: only with the extended master secret (RFC 7627)
                }
            }
        }
        QueryContextAttributesW(&c->ctx, SECPKG_ATTR_STREAM_SIZES, &c->sizes);
        c->identity.reset();              // the client's key is not needed any more
        schPeerCertificates(c, s->peerDers);
        s->issuerNames = c->issuers;
        s->peerKept = true;
        schSessionResumed(s, c);
        c->done = true;                   // what is left in in is the server's data
    }
}

// A client whose flight is held (see schHandshake): the server's
// certificate checked again, with what has been fetched since. SCH_FETCH if
// more is to be fetched; else the flight goes, or the alert.
static SchWant schHeld(Sock *s, Sch *c)
{
    PCCERT_CONTEXT leaf = nullptr;
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &leaf) != SEC_E_OK || leaf == nullptr)
    {
        c->held = false;
        s->trust = TrustError();
        noPeerCertificate(s->trust, false);
        c->out += schRefusal(c, TLS1_ALERT_BAD_CERTIFICATE, c->heldTok);
        c->failed = SEC_E_CERT_UNKNOWN;
        return SCH_DONE;
    }
    int ok = schTrust(s, c, leaf);
    if (ok == 2)
    {
        CertFreeCertificateContext(leaf);
        return SCH_FETCH;
    }
    c->held = false;
    c->checked = true;
    c->checkedDer.assign((const char *)leaf->pbCertEncoded, leaf->cbCertEncoded);
    CertFreeCertificateContext(leaf);
    if (ok == 0)
    {
        c->out += schRefusal(c, alertFor(s->trust), c->heldTok);
        c->failed = SEC_E_CERT_UNKNOWN;
        return SCH_DONE;
    }
    schFlight(s, c, c->heldTok, c->heldSt);
    c->heldTok.clear();
    return SCH_DONE;
}

// One step of a read: up to max bytes into got.
static SchWant schHandshake(Sock *s, Sch *c, SchOutcome &o);

// An accepted connection's handshake happens on its first read or write.
// The handshake made (made now, if not yet), and the checks after it passed
// (see "Checks after the handshake"): true; else false, with want and o
// saying why (SCH_FETCH: something to be fetched for those checks).
static bool schHandshaken(Sock *s, Sch *c, SchOutcome &o, SchWant &want)
{
    if (!c->done)
    {
        want = schHandshake(s, c, o);
        if (want != SCH_DONE || o.status != TLS_OK)
        {
            return false;
        }
    }
    if (s->post != 0 && !s->postFailed)
    {
        int r = postChecks(s, c->online, c->ocsp, c->rev.get(), []() { return 1; });
        if (r == ONLINE_FETCH)
        {
            want = SCH_FETCH;
            return false;
        }
        if (r == ONLINE_FAIL)
        {
            s->postFailed = true;
            schSessionBad(c);
            postRefuse(s->fd);
        }
    }
    if (s->postFailed)
    {
        o.status = TLS_SSL_ERROR;
        o.handshaking = true;
        o.sec = SEC_E_CERT_UNKNOWN;
        want = SCH_DONE;
        return false;
    }
    return true;
}

static SchWant schRecv(Sock *s, Sch *c, size_t max, std::string &got, SchOutcome &o, bool peek = false)
{
    SchWant want = SCH_DONE;
    if (!schHandshaken(s, c, o, want))
    {
        return want;
    }
    for (;;)
    {
        if (!c->plain.empty())
        {
            size_t n = c->plain.size() < max ? c->plain.size() : max;
            got.assign(c->plain, 0, n);
            if (!peek)
            {
                c->plain.erase(0, n);          // a peek leaves it for the next read
            }
            o.status = TLS_OK;
            return SCH_DONE;
        }
        if (c->peerClosed)
        {
            o.status = TLS_EOF;
            return SCH_DONE;
        }
        int err = 0;
        int f = schFlush(s, c, err);         // an answer after the handshake, say
        if (f < 0)
        {
            return schSocketError(o, err);
        }
        if (f == 0)
        {
            return SCH_WRITE;
        }
        if (!c->in.empty() && !c->needMore)
        {
            if (c->postHandshake)
            {
                // TLS 1.3: a message after the handshake (a session ticket, a
                // key update) goes to the handshake's function (probes/schannel)
                std::string tok;
                SECURITY_STATUS st = schInitialize(c, tok);
                if (!tok.empty())
                {
                    schTicketGoes(c);
                }
                c->out += tok;
                if (st == SEC_E_OK)
                {
                    c->postHandshake = false;
                    if (!schSameCertificate(c, c->checkedDer))
                    {
                        return schFail(o, SEC_E_CERT_UNKNOWN);   // another certificate: refused
                    }
                }
                else if (st != SEC_E_INCOMPLETE_MESSAGE && st != SEC_I_CONTINUE_NEEDED)
                {
                    return schFail(o, st);
                }
                continue;
            }
            SecBuffer b[4] = { { (unsigned long)c->in.size(), SECBUFFER_DATA, &c->in[0] },
                               { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr },
                               { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS st = DecryptMessage(&c->ctx, &d, 0, nullptr);
            if (st == SEC_E_INCOMPLETE_MESSAGE)
            {
                c->needMore = true;
                continue;
            }
            if (st != SEC_E_OK && st != SEC_I_RENEGOTIATE && st != SEC_I_CONTEXT_EXPIRED)
            {
                // The other end refuses our certificate, once the handshake
                // is over for us: a failed handshake, as OpenSSL says too.
                SECURITY_STATUS alert = certificateAlertRead(c->in);
                o.handshaking = alert != SEC_E_OK;
                return schFail(o, alert != SEC_E_OK ? alert : st);
            }
            if (st == SEC_I_CONTEXT_EXPIRED)
            {
                // close_notify: the buffers are left as they came (the
                // record itself as DATA, measured), and nothing follows it
                c->peerClosed = true;
                c->in.clear();
                continue;
            }
            std::string extra;
            for (int i = 0; i < 4; i++)
            {
                if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer > 0)
                {
                    c->plain.append((const char *)b[i].pvBuffer, b[i].cbBuffer);
                }
                else if (b[i].BufferType == SECBUFFER_EXTRA && b[i].cbBuffer > 0)
                {
                    extra.assign((const char *)b[i].pvBuffer, b[i].cbBuffer);
                }
            }
            c->in = extra;
            if (st == SEC_I_RENEGOTIATE)
            {
                c->postHandshake = true;
            }
            continue;
        }
        int r = schFill(s, c, err);
        if (r == 0)
        {
            return SCH_READ;
        }
        if (r < 0)
        {
            return schSocketError(o, err);
        }
        if (r == 2)
        {
            o.status = TLS_EOF;               // closed without close_notify: the end too
            return SCH_DONE;
        }
    }
}

// One step of a write: encrypts up to one record of p (n: how much), once
// what was waiting has gone; with left 0, only sends what is waiting.
static SchWant schSend(Sock *s, Sch *c, const char *p, size_t left, size_t &n, SchOutcome &o)
{
    n = 0;
    SchWant want = SCH_DONE;
    if (!schHandshaken(s, c, o, want))
    {
        return want;
    }
    int err = 0;
    int f = schFlush(s, c, err);
    if (f < 0)
    {
        return schSocketError(o, err);
    }
    if (f == 0)
    {
        return SCH_WRITE;
    }
    o.status = TLS_OK;
    if (left == 0)
    {
        return SCH_DONE;
    }
    if (c->sentClose || c->sizes.cbMaximumMessage == 0)
    {
        return schSocketError(o, WSAESHUTDOWN);
    }
    schTicketGoes(c);
    size_t chunk = left < c->sizes.cbMaximumMessage ? left : c->sizes.cbMaximumMessage;
    std::string rec(c->sizes.cbHeader + chunk + c->sizes.cbTrailer, '\0');
    memcpy(&rec[c->sizes.cbHeader], p, chunk);
    SecBuffer b[4] = { { c->sizes.cbHeader, SECBUFFER_STREAM_HEADER, &rec[0] },
                       { (unsigned long)chunk, SECBUFFER_DATA, &rec[c->sizes.cbHeader] },
                       { c->sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, &rec[c->sizes.cbHeader + chunk] },
                       { 0, SECBUFFER_EMPTY, nullptr } };
    SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
    SECURITY_STATUS st = EncryptMessage(&c->ctx, 0, &d, 0);
    if (st != SEC_E_OK)
    {
        return schFail(o, st);
    }
    c->out.append(rec.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer);
    n = chunk;
    schFlush(s, c, err);                     // what does not go now, goes next
    return SCH_DONE;
}

// Runs step until it is done, waiting outside the lock (until the deadline,
// if there is one; TLS_AGAIN after SLICE_MS of waiting), as tlsRun.
template <class Step>
static SchOutcome schRun(Sock *s, bool hasDeadline, Clock::time_point deadline, Step step)
{
    Clock::time_point sliceEnd = sliceFromNow();
    for (;;)
    {
        SchOutcome out;
        SchWant want;
        sock_t fd;
        short wants;
        {
            std::lock_guard<std::mutex> guard(s->mu);
            if (s->fd == BAD_SOCKET || s->sch == nullptr)
            {
                out.status = TLS_CLOSED;
                return out;
            }
            if (s->schEnd)
            {
                return *s->schEnd;
            }
            fd = s->fd;
            want = step(s, s->sch, out);
            if (want == SCH_DONE && !s->sch->done
                && (out.status == TLS_EOF || out.status == TLS_SOCKET_ERROR || out.status == TLS_SSL_ERROR))
            {
                s->schEnd = std::make_shared<SchOutcome>(out);   // see handshakeEnd
            }
            wants = wireWait(s, want == SCH_READ ? POLLIN : POLLOUT);
        }
        if (want == SCH_FETCH)
        {
            out.status = TLS_FETCH;
            return out;
        }
        if (want == SCH_DONE)
        {
            return out;
        }
        int err = 0;
        int w = waitSlice(fd, wants, hasDeadline, deadline, &err);
        if (w == 0)
        {
            out.status = TLS_TIMEOUT;
            return out;
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            out.status = TLS_AGAIN;
            return out;
        }
        if (w < 0)
        {
            out.status = TLS_SOCKET_ERROR;
            out.socketError = err;
            return out;
        }
    }
}

// A handshake that failed because the peer does not speak TLS: ours, and
// Schannel's own text as the system's.
static RexxArrayObject notTlsResult(RexxMethodContext *context, SECURITY_STATUS st, const char *name)
{
    return errorArray(context, "handshake failed: the peer does not speak TLS", name, (long long)(DWORD)st,
                      secText(st), "TLS");
}

// The result of a read or write that failed on an established connection
// (or in the handshake an accepted connection makes then: its client's
// certificate refused is "ERROR:TLS handshake failed: certificate is not
// trusted", as OpenSSL's).
static RexxArrayObject schIoResult(RexxMethodContext *context, Sock *s, const SchOutcome &o)
{
    if (o.status == TLS_SSL_ERROR && o.notTls)
    {
        return notTlsResult(context, o.sec, "TLS");
    }
    if (o.status == TLS_SSL_ERROR && o.handshaking && s->peerIsClient && s->trust.set)
    {
        TrustError t = s->trust;
        t.text = "handshake failed: " + t.text;
        return trustResult(context, t);
    }
    switch (o.status)
    {
        case TLS_EOF:          return statusResult(context, "EOF");
        case TLS_TIMEOUT:      return statusResult(context, "TIMEOUT");
        case TLS_CLOSED:       return closedResult(context);
        case TLS_SOCKET_ERROR: return errorResult(context, o.socketError);
        default:               return secResult(context, o.sec, o.handshaking ? "handshake failed: " : "", "TLS");
    }
}

// The client's handshake, for SLICE_MS at most: "OK", "AGAIN" and the
// seconds left, "TIMEOUT", or the failure.
static RexxArrayObject schHandshakeStep(RexxMethodContext *context, Sock *s, double timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    SchOutcome o = schRun(s, hasDeadline, deadline,
                          [](Sock *k, Sch *c, SchOutcome &oc)
                          {
                              SchWant w = SCH_DONE;
                              if (schHandshaken(k, c, oc, w))
                              {
                                  oc.status = TLS_OK;
                                  return SCH_DONE;
                              }
                              return w;
                          });
    switch (o.status)
    {
        case TLS_OK:           return statusResult(context, "OK");
        case TLS_AGAIN:        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        case TLS_TIMEOUT:      return statusResult(context, "TIMEOUT");
        case TLS_CLOSED:       return closedResult(context);
        case TLS_SOCKET_ERROR: return errorResult(context, o.socketError);
        case TLS_EOF:          return errorArray(context, "the peer closed the connection during the handshake", "EOF", 0);
        case TLS_FETCH:
        {
            std::vector<FetchJob> jobs;
            {
                std::lock_guard<std::mutex> guard(s->mu);
                jobs = s->fetch;
            }
            return fetchResult(context, jobs, hasDeadline, deadline);
        }
        default:
            if (s->trust.set)
            {
                return trustResult(context, s->trust);
            }
            if (o.notTls)
            {
                return notTlsResult(context, o.sec, secName(o.sec));
            }
            return secResult(context, o.sec, "handshake failed: ");
    }
}

// TCPSocket~startTLS and TLSSocket with Schannel: the client's handshake.
static RexxArrayObject schStartClient(RexxMethodContext *context, Sock *s, const char *host,
                                      const TlsSettings &t, double timeout)
{
    Sch *c = new Sch();
    std::string why;
    SECURITY_STATUS st = schClientCredentials(c, (t.maxVersion == "1.2" ? 0 : SP_PROT_TLS1_3_CLIENT)
                                                     | (t.minVersion == "1.3" ? 0 : SP_PROT_TLS1_2_CLIENT),
                                              false, t, why);
    if (st != SEC_E_OK)
    {
        schFree(c);
        if (!why.empty())
        {
            return errorArray(context, why, "", 0);
        }
        return secResult(context, st, "cannot start TLS: ");
    }
    if (!isAddress(host))
    {
        c->target = wide(sniName(host));        // SNI, for a name
    }
    c->alpnWire = alpnWire(t.protocols);        // ALPN (P20)
    c->trusted = trustedDers(context, t.trusted);
    c->rev = t.rev;
    c->online = t.online;
    {
        // Checked again under the lock: two startTLS at once (which
        // oosockets.cls's guarded methods prevent) cannot both start.
        std::lock_guard<std::mutex> guard(s->mu);
        if (s->sch != nullptr || s->ssl != nullptr)
        {
            schFree(c);
            return errorArray(context, "TLS has already started on this connection", "", 0);
        }
        s->host = host;
        s->trust = TrustError();
        fetchReset(s);
        s->peerIsClient = false;
        schSessionOffer(s, c, t);
        s->sch = c;
        setBlocking(s->fd, false);
    }
    return schHandshakeStep(context, s, timeout);
}

// The certificates the peer presented, each as DER, its own first (none
// if it presented none): what Schannel kept of them.
static void schPeerCertificates(Sch *c, std::vector<std::string> &ders)
{
    PCCERT_CONTEXT leaf = nullptr;
    if (!c->haveCtx || QueryContextAttributesW(&c->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &leaf) != SEC_E_OK
        || leaf == nullptr)
    {
        return;
    }
    ders.push_back(std::string((const char *)leaf->pbCertEncoded, leaf->cbCertEncoded));
    PCCERT_CONTEXT x = nullptr;
    while (leaf->hCertStore != nullptr && (x = CertEnumCertificatesInStore(leaf->hCertStore, x)) != nullptr)
    {
        std::string der((const char *)x->pbCertEncoded, x->cbCertEncoded);
        if (std::find(ders.begin(), ders.end(), der) == ders.end())
        {
            ders.push_back(der);
        }
    }
    CertFreeCertificateContext(leaf);
}

// The names of the authorities the server named when it asked this client
// for a certificate, each as DER, where Schannel gives them (kept from the
// first time it does): it gives TLS 1.2's, with the server's request, and
// not TLS 1.3's (measured, probes/issuers/).
static void schIssuerNames(Sch *c)
{
    if (!c->haveCtx || c->server || !c->issuers.empty())
    {
        return;
    }
    SecPkgContext_IssuerListInfoEx list;
    memset(&list, 0, sizeof(list));
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_ISSUER_LIST_EX, &list) != SEC_E_OK)
    {
        return;
    }
    for (DWORD i = 0; list.aIssuers != nullptr && i < list.cIssuers; i++)
    {
        c->issuers.push_back(std::string((const char *)list.aIssuers[i].pbData, list.aIssuers[i].cbData));
    }
    if (list.aIssuers != nullptr)
    {
        FreeContextBuffer(list.aIssuers);
    }
}

static RexxArrayObject schRecvResult(RexxMethodContext *context, Sock *s, size_t max, double timeout, bool peek)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::string got;
    SchOutcome o = schRun(s, hasDeadline, deadline,
                          [&](Sock *k, Sch *c, SchOutcome &oc) { return schRecv(k, c, max, got, oc, peek); });
    if (o.status == TLS_OK)
    {
        return statusResult(context, "OK", context->NewString(got.data(), got.size()));
    }
    if (o.status == TLS_AGAIN)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    if (o.status == TLS_FETCH)
    {
        return sockFetchResult(context, s, hasDeadline, deadline);   // see "Checks after the handshake"
    }
    return schIoResult(context, s, o);
}

static RexxArrayObject schSendResult(RexxMethodContext *context, Sock *s, const char *p, size_t left, double timeout)
{
    size_t sent = 0;
    Clock::time_point sliceEnd = sliceFromNow();
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    for (;;)
    {
        size_t n = 0;
        SchOutcome o = schRun(s, hasDeadline, deadline,
                              [&](Sock *k, Sch *c, SchOutcome &oc) { return schSend(k, c, p + sent, left, n, oc); });
        if (o.status == TLS_TIMEOUT)
        {
            return statusResult(context, "TIMEOUT", context->StringSize(sent));
        }
        if (o.status == TLS_AGAIN)
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
        if (o.status == TLS_FETCH)
        {
            return sockFetchResult(context, s, hasDeadline, deadline);   // see "Checks after the handshake"
        }
        if (o.status != TLS_OK)
        {
            return schIoResult(context, s, o);
        }
        if (left == 0)
        {
            return statusResult(context, "OK", context->StringSize(sent));   // all of it gone
        }
        sent += n;
        left -= n;
        if (left > 0 && Clock::now() >= sliceEnd)
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
    }
}

// close_notify, sent if the socket takes it now: called under the lock, so
// it never waits (as OpenSSL's SSL_shutdown over our non-blocking BIO). A
// peer that reads nothing, its window full, gets no close_notify (or, as
// with OpenSSL, part of one: the end of the stream to it either way).
static void schSayGoodbye(Sock *s, Sch *c)
{
    if (!c->done || c->sentClose || c->failed != SEC_E_OK)
    {
        return;
    }
    c->sentClose = true;
    c->out += schCloseNotify(c);
    int err = 0;
    schFlush(s, c, err);
}

// nTLSInfo for Schannel: the protocol ("TLSv1.3") and the cipher suite.
static void schInfo(Sch *c, std::string &protocol, std::string &cipher)
{
    if (c->released)
    {
        protocol = c->kProtocol;
        cipher = c->kCipher;
        return;
    }
    if (!c->done)
    {
        return;
    }
    SecPkgContext_ConnectionInfo ci;
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_CONNECTION_INFO, &ci) == SEC_E_OK)
    {
        if (ci.dwProtocol & SP_PROT_DTLS1_2)
        {
            protocol = "DTLSv1.2";
        }
        else if (ci.dwProtocol & SP_PROT_TLS1_3)
        {
            protocol = "TLSv1.3";
        }
        else if (ci.dwProtocol & SP_PROT_TLS1_2)
        {
            protocol = "TLSv1.2";
        }
        else
        {
            protocol = "TLS";
        }
    }
    SecPkgContext_CipherInfo info;
    memset(&info, 0, sizeof(info));
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_CIPHER_INFO, &info) == SEC_E_OK)
    {
        cipher = narrow(info.szCipherSuite);
    }
}

// The application protocol (ALPN) and the name asked for (SNI) of a
// Schannel connection: the protocol once the handshake has finished; the
// name a server's client asked for once its hello came, a client's own.
static void schNegotiated(Sch *c, std::string &alpn, std::string &serverName)
{
    serverName = c->server ? c->serverName : (c->target.empty() ? std::string() : narrow(c->target.c_str()));
    if (c->released)
    {
        alpn = c->kAlpn;
        return;
    }
    if (!c->done)
    {
        return;
    }
    SecPkgContext_ApplicationProtocol ap;
    memset(&ap, 0, sizeof(ap));
    if (QueryContextAttributesW(&c->ctx, SECPKG_ATTR_APPLICATION_PROTOCOL, &ap) == SEC_E_OK
        && ap.ProtoNegoStatus == SecApplicationProtocolNegotiationStatus_Success
        && ap.ProtoNegoExt == SecApplicationProtocolNegotiationExt_ALPN && ap.ProtocolIdSize > 0)
    {
        alpn.assign((const char *)ap.ProtocolId, ap.ProtocolIdSize);
    }
}

// A socket closed (its lock held): Schannel's context of a connection that
// may be resumed goes at once, not when Rexx frees the socket: Schannel uses
// a TLS 1.3 session again only once the context it came with has been
// deleted (measured, Windows Server 2022: probes/resumption/, KEEP).
static void schReleaseOne(Sock *s)
{
    Sch *c = s->sch;
    if (c == nullptr || s->session == nullptr || !c->haveCtx || c->released || s->fd != BAD_SOCKET)
    {
        return;
    }
    std::string protocol, cipher, alpn, name;
    schInfo(c, protocol, cipher);
    schNegotiated(c, alpn, name);
    c->kProtocol = protocol;
    c->kCipher = cipher;
    c->kAlpn = alpn;
    c->released = true;
    DeleteSecurityContext(&c->ctx);
    c->haveCtx = false;
}

static void schRelease(Sock *s)
{
    schReleaseOne(s);
    if (s->outer != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->outer->mu);
        schReleaseOne(s->outer);
    }
}

/* ---- certificate files, read by Windows ------------------------------------ */

// On Windows the certificate files are read by Windows itself (CryptoAPI and
// CNG), so that OpenSSL is needed only where it does the TLS (the DTLS
// server, OOSOCKETS_TLS=openssl). The same files as OpenSSL's reading takes:
// PEM (certificates, and a key: PKCS#8, encrypted or not, PKCS#1 RSA or SEC1
// EC), DER (one certificate), PKCS#12 with its password; the same texts.

static bool isCertificateLabel(const std::string &label)
{
    return label == "CERTIFICATE" || label == "X509 CERTIFICATE";
}

static const char OID_RSA[] = "\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01";     // 1.2.840.113549.1.1.1
static const char OID_EC[] = "\x2A\x86\x48\xCE\x3D\x02\x01";             // 1.2.840.10045.2.1

// A key as PKCS#8 (what Windows imports): PKCS#1 (RSA) and SEC1 (EC) keys
// are wrapped in it. False if the key cannot be read.
static bool pkcs8Of(const PemBlock &k, std::string &out)
{
    if (k.label == "PRIVATE KEY" || k.label == "ENCRYPTED PRIVATE KEY")
    {
        out = k.der;
        return true;
    }
    std::string algorithm;
    if (k.label == "RSA PRIVATE KEY")
    {
        algorithm = derTlv(0x06, std::string(OID_RSA, sizeof(OID_RSA) - 1)) + derTlv(0x05, "");
    }
    else
    {
        // SEC1: SEQUENCE { version, privateKey, [0] curve, [1] publicKey };
        // PKCS#8 names the curve in the algorithm.
        unsigned char tag;
        size_t start, size, next;
        if (!derNext(k.der, 0, tag, start, size, next) || tag != 0x30)
        {
            return false;
        }
        size_t p = start, end = start + size;
        std::string curve;
        while (p < end && derNext(k.der, p, tag, start, size, next) && next <= end)
        {
            if (tag == 0xA0)
            {
                curve = k.der.substr(start, size);
            }
            p = next;
        }
        if (curve.empty())
        {
            return false;
        }
        algorithm = derTlv(0x06, std::string(OID_EC, sizeof(OID_EC) - 1)) + curve;
    }
    out = derTlv(0x30, derTlv(0x02, std::string(1, '\0')) + derTlv(0x30, algorithm) + derTlv(0x04, k.der));
    return true;
}

// A PKCS#12 file, imported by Windows, its keys never persisted (in memory
// only); exportable: CNG keys that can be exported (encrypted), for
// Schannel, which needs the key persisted under a name of ours (see
// WinIdentity). Persisting at the import would keep a key without a
// certificate for good, and the import names the keys after the file's
// friendly names (probes/schannel, "keys"). nullptr and why if it cannot be.
static HCERTSTORE importPkcs12(const std::string &data, const char *password, bool exportable, std::string &why)
{
    std::string how = oldEncryption(data, true);
    if (!how.empty())
    {
        why = oldPkcs12Text(how);
        return nullptr;
    }
    CRYPT_DATA_BLOB blob = { (DWORD)data.size(), (BYTE *)data.data() };
    DWORD flags = PKCS12_NO_PERSIST_KEY | (exportable ? PKCS12_ALWAYS_CNG_KSP | CRYPT_EXPORTABLE : 0);
    std::wstring pw = wide(password);
    HCERTSTORE store = PFXImportCertStore(&blob, pw.c_str(), flags);
    DWORD err = store == nullptr ? GetLastError() : 0;
    if (store == nullptr && pw.empty())
    {
        // No password: an empty one, or none at all (as OpenSSL tries both).
        store = PFXImportCertStore(&blob, nullptr, flags);
    }
    if (store == nullptr)
    {
        bool wrong = err == ERROR_INVALID_PASSWORD ||
                     (!PFXVerifyPassword(&blob, pw.c_str(), 0) &&
                      (!pw.empty() || !PFXVerifyPassword(&blob, nullptr, 0)));
        why = wrong
              ? "wrong password for the PKCS#12 file"
              : "cannot read the PKCS#12 file: " + secText((SECURITY_STATUS)HRESULT_FROM_WIN32(err));
    }
    return store;
}

static bool hasKey(PCCERT_CONTEXT c)
{
    DWORD n = 0;
    return CertGetCertificateContextProperty(c, CERT_KEY_PROV_INFO_PROP_ID, nullptr, &n) ||
           CertGetCertificateContextProperty(c, CERT_NCRYPT_KEY_HANDLE_PROP_ID, nullptr, &n) ||
           CertGetCertificateContextProperty(c, CERT_KEY_CONTEXT_PROP_ID, nullptr, &n);
}

// The certificates in a file, as DER (a PKCS#12 file's own certificate,
// the one with the key, first). False and why if there are none.
static bool winLoadCertificates(const std::string &data, const char *password, std::vector<std::string> &ders,
                                std::string &why)
{
    // PEM
    if (data.find("-----BEGIN") != std::string::npos)
    {
        for (const PemBlock &b : pemBlocks(data))
        {
            if (isCertificateLabel(b.label))
            {
                PCCERT_CONTEXT c = CertCreateCertificateContext(X509_ASN_ENCODING, (const BYTE *)b.der.data(),
                                                                (DWORD)b.der.size());
                if (c != nullptr)
                {
                    ders.push_back(b.der);
                    CertFreeCertificateContext(c);
                }
            }
        }
        if (ders.empty())
        {
            why = "no certificate in the file";
            return false;
        }
        return true;
    }
    // DER: one certificate
    PCCERT_CONTEXT c = CertCreateCertificateContext(X509_ASN_ENCODING, (const BYTE *)data.data(), (DWORD)data.size());
    if (c != nullptr)
    {
        ders.push_back(data);
        CertFreeCertificateContext(c);
        return true;
    }
    // PKCS#12
    CRYPT_DATA_BLOB blob = { (DWORD)data.size(), (BYTE *)data.data() };
    if (!PFXIsPFXBlob(&blob))
    {
        why = "not a certificate file (PEM, DER or PKCS#12)";
        return false;
    }
    HCERTSTORE store = importPkcs12(data, password, false, why);
    if (store == nullptr)
    {
        return false;
    }
    std::vector<std::string> others;
    PCCERT_CONTEXT x = nullptr;
    while ((x = CertEnumCertificatesInStore(store, x)) != nullptr)
    {
        std::string der((const char *)x->pbCertEncoded, x->cbCertEncoded);
        (hasKey(x) ? ders : others).push_back(der);
    }
    CertCloseStore(store, 0);
    ders.insert(ders.end(), others.begin(), others.end());
    if (ders.empty())
    {
        why = "no certificate in the PKCS#12 file";
        return false;
    }
    return true;
}

// A public key as Windows exports it, without its first field (the
// "magic", which tells ECDSA from ECDH for the same EC key).
static std::string publicBlob(NCRYPT_KEY_HANDLE key)
{
    DWORD n = 0;
    if (NCryptExportKey(key, 0, BCRYPT_PUBLIC_KEY_BLOB, nullptr, nullptr, 0, &n, 0) != ERROR_SUCCESS || n < 4)
    {
        return "";
    }
    std::string b(n, '\0');
    if (NCryptExportKey(key, 0, BCRYPT_PUBLIC_KEY_BLOB, nullptr, (PBYTE)&b[0], n, &n, 0) != ERROR_SUCCESS || n < 4)
    {
        return "";
    }
    return b.substr(4, n - 4);
}

static std::string publicBlob(PCCERT_CONTEXT cert)
{
    BCRYPT_KEY_HANDLE pub = nullptr;
    if (!CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, &cert->pCertInfo->SubjectPublicKeyInfo, 0, nullptr, &pub))
    {
        return "";
    }
    std::string b;
    ULONG n = 0;
    if (BCryptExportKey(pub, nullptr, BCRYPT_PUBLIC_KEY_BLOB, nullptr, 0, &n, 0) == 0 && n >= 4)
    {
        b.assign(n, '\0');
        if (BCryptExportKey(pub, nullptr, BCRYPT_PUBLIC_KEY_BLOB, (PUCHAR)&b[0], n, &n, 0) == 0 && n >= 4)
        {
            b = b.substr(4, n - 4);
        }
        else
        {
            b.clear();
        }
    }
    BCryptDestroyKey(pub);
    return b;
}

// A server's certificate and its key, as Windows holds them: the
// certificate (in a store with the rest of the chain) with its key. For
// Schannel the key must be persisted (it refuses an ephemeral one:
// probes/schannel); we persist it ourselves, under a name of ours
// (keyName), and delete it again when the WinIdentity goes, as the
// credentials made from it keep working without it.
struct WinIdentity
{
    HCERTSTORE store = nullptr;
    PCCERT_CONTEXT cert = nullptr;
    NCRYPT_KEY_HANDLE key = 0;         // the key, imported by us (persisted: for Schannel)
    bool persisted = false;
    ~WinIdentity()
    {
        if (key != 0)
        {
            if (!persisted || NCryptDeleteKey(key, 0) != ERROR_SUCCESS)
            {
                NCryptFreeObject(key);
            }
        }
        if (cert != nullptr)
        {
            CertFreeCertificateContext(cert);
        }
        if (store != nullptr)
        {
            CertCloseStore(store, 0);
        }
    }
};

static const wchar_t KEY_PREFIX[] = L"oosockets-";
static const char NO_RANDOM[] = "Windows gives no random numbers";

// Random bytes as hex (wide), for a key's name or a password used once; "" if
// the system gives none.
static std::wstring randomHex(int bytes)
{
    unsigned char rnd[32];
    std::wstring s;
    if (!systemRandom(rnd, (size_t)bytes))
    {
        return s;
    }
    for (int i = 0; i < bytes; i++)
    {
        wchar_t two[3];
        swprintf(two, 3, L"%02x", rnd[i]);
        s += two;
    }
    return s;
}

// The name of a key persisted for Schannel, new each time:
// "oosockets-<process id>-<32 hex>". The process id lets a later process
// tell the keys left by one that died before deleting them (sweepKeys). "" if
// the system gives no random numbers.
static std::wstring keyName()
{
    std::wstring random = randomHex(16);
    if (random.empty())
    {
        return random;
    }
    wchar_t pid[16];
    swprintf(pid, 16, L"%lu", (unsigned long)GetCurrentProcessId());
    return std::wstring(KEY_PREFIX) + pid + L"-" + random;
}

// Whether the process id of a key's name is a process that has ended:
// only then is the key nobody's. A process we cannot ask about is alive.
static bool processGone(unsigned long pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if (h == nullptr)
    {
        return GetLastError() == ERROR_INVALID_PARAMETER;      // no such process
    }
    DWORD code = 0;
    bool gone = GetExitCodeProcess(h, &code) && code != STILL_ACTIVE;
    CloseHandle(h);
    return gone;
}

// Once per process, before the first key is persisted: the keys of ours
// that a process killed between importing a key and deleting it left in
// the user's key store, deleted. Keys of processes still running are
// theirs (their credentials are being made now), and are left alone.
static void sweepKeys()
{
    static std::once_flag once;
    std::call_once(once, []()
    {
        NCRYPT_PROV_HANDLE prov = 0;
        if (NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS)
        {
            return;
        }
        std::vector<std::wstring> stale;
        NCryptKeyName *k = nullptr;
        PVOID state = nullptr;
        size_t plen = wcslen(KEY_PREFIX);
        while (NCryptEnumKeys(prov, nullptr, &k, &state, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS)
        {
            const wchar_t *n = k->pszName;
            if (n != nullptr && wcsncmp(n, KEY_PREFIX, plen) == 0)
            {
                const wchar_t *p = n + plen;
                unsigned long long pid = 0;
                int digits = 0;
                while (*p >= L'0' && *p <= L'9' && digits < 10)
                {
                    pid = pid * 10 + (unsigned long long)(*p - L'0');
                    p++;
                    digits++;
                }
                if (digits > 0 && pid <= 0xFFFFFFFFull && *p == L'-' && wcslen(p + 1) == 32 &&
                    pid != GetCurrentProcessId() && processGone((unsigned long)pid))
                {
                    stale.push_back(n);
                }
            }
            NCryptFreeBuffer(k);
            k = nullptr;
        }
        if (state != nullptr)
        {
            NCryptFreeBuffer(state);
        }
        for (const std::wstring &name : stale)
        {
            NCRYPT_KEY_HANDLE key = 0;
            if (NCryptOpenKey(prov, &key, name.c_str(), 0, NCRYPT_SILENT_FLAG) == ERROR_SUCCESS &&
                NCryptDeleteKey(key, 0) != ERROR_SUCCESS)
            {
                NCryptFreeObject(key);
            }
        }
        NCryptFreeObject(prov);
    });
}

// The key in pkcs8 (encrypted with secret, if not nullptr) imported into
// the user's key store, persisted under a new name of ours if persist (for
// Schannel: then sweepKeys first), and made id's certificate's key, once
// it is known to be that certificate's. False and why if it cannot be.
static bool attachKey(WinIdentity &id, const std::string &pkcs8, const wchar_t *secret, bool persist,
                      std::string &why)
{
    if (persist)
    {
        sweepKeys();
    }
    NCRYPT_PROV_HANDLE prov = 0;
    SECURITY_STATUS st = NCryptOpenStorageProvider(&prov, MS_KEY_STORAGE_PROVIDER, 0);
    if (st != ERROR_SUCCESS)
    {
        why = "cannot read the private key: " + secText(st);
        return false;
    }
    std::wstring name;
    if (persist)
    {
        name = keyName();
        if (name.empty())
        {
            NCryptFreeObject(prov);
            why = NO_RANDOM;
            return false;
        }
    }
    std::wstring pw = secret != nullptr ? secret : L"";
    NCryptBuffer buffers[2];
    ULONG nb = 0;
    if (persist)
    {
        buffers[nb].BufferType = NCRYPTBUFFER_PKCS_KEY_NAME;
        buffers[nb].cbBuffer = (ULONG)((name.size() + 1) * sizeof(wchar_t));
        buffers[nb].pvBuffer = &name[0];
        nb++;
    }
    if (secret != nullptr)
    {
        buffers[nb].BufferType = NCRYPTBUFFER_PKCS_SECRET;
        buffers[nb].cbBuffer = (ULONG)((pw.size() + 1) * sizeof(wchar_t));
        buffers[nb].pvBuffer = &pw[0];
        nb++;
    }
    NCryptBufferDesc desc = { NCRYPTBUFFER_VERSION, nb, buffers };
    st = NCryptImportKey(prov, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, nb > 0 ? &desc : nullptr, &id.key,
                         (PBYTE)pkcs8.data(), (DWORD)pkcs8.size(), persist ? NCRYPT_DO_NOT_FINALIZE_FLAG : 0);
    if (st == ERROR_SUCCESS && persist)
    {
        st = NCryptFinalizeKey(id.key, 0);
    }
    NCryptFreeObject(prov);
    if (st != ERROR_SUCCESS)
    {
        if (id.key != 0)
        {
            NCryptFreeObject(id.key);      // not finalized: nothing was persisted
            id.key = 0;
        }
        why = "cannot read the private key: " + secText(st);
        return false;
    }
    std::string mine = publicBlob(id.key);
    if (mine.empty() || mine != publicBlob(id.cert))
    {
        why = "the private key is not the certificate's";
        return false;
    }
    if (persist)
    {
        CRYPT_KEY_PROV_INFO info;
        memset(&info, 0, sizeof(info));
        info.pwszContainerName = &name[0];
        info.pwszProvName = (LPWSTR)MS_KEY_STORAGE_PROVIDER;
        if (!CertSetCertificateContextProperty(id.cert, CERT_KEY_PROV_INFO_PROP_ID, 0, &info))
        {
            why = "Windows cannot use the private key: " +
                  secText((SECURITY_STATUS)HRESULT_FROM_WIN32(GetLastError()));
            return false;
        }
    }
    return true;
}

// The private key of a certificate imported from a PKCS#12 file (in memory,
// exportable), exported as PKCS#8 encrypted with secret: Windows exports
// such a key only encrypted (probes/schannel, "keys"). False and why if it
// cannot be.
static bool exportKey(PCCERT_CONTEXT c, const std::wstring &secret, std::string &out, std::string &why)
{
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE k = 0;
    DWORD spec = 0;
    BOOL mustFree = FALSE;
    if (!CryptAcquireCertificatePrivateKey(c, CRYPT_ACQUIRE_SILENT_FLAG | CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG |
                                           CRYPT_ACQUIRE_CACHE_FLAG, nullptr, &k, &spec, &mustFree))
    {
        why = "cannot read the private key: " + secText((SECURITY_STATUS)HRESULT_FROM_WIN32(GetLastError()));
        return false;
    }
    // PKCS#12's own password-based encryption, as Windows' PKCS#8 export takes it
    unsigned char params[sizeof(CRYPT_PKCS12_PBE_PARAMS) + 16];
    CRYPT_PKCS12_PBE_PARAMS *pbe = (CRYPT_PKCS12_PBE_PARAMS *)params;
    pbe->iIterations = 2048;
    pbe->cbSalt = 16;
    BCryptGenRandom(nullptr, params + sizeof(CRYPT_PKCS12_PBE_PARAMS), 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    char oid[] = szOID_PKCS_12_pbeWithSHA1And3KeyTripleDES;
    std::wstring pw = secret;
    NCryptBuffer b[3];
    b[0].BufferType = NCRYPTBUFFER_PKCS_SECRET;
    b[0].cbBuffer = (ULONG)((pw.size() + 1) * sizeof(wchar_t));
    b[0].pvBuffer = &pw[0];
    b[1].BufferType = NCRYPTBUFFER_PKCS_ALG_OID;
    b[1].cbBuffer = (ULONG)sizeof(oid);
    b[1].pvBuffer = oid;
    b[2].BufferType = NCRYPTBUFFER_PKCS_ALG_PARAM;
    b[2].cbBuffer = (ULONG)sizeof(params);
    b[2].pvBuffer = params;
    NCryptBufferDesc desc = { NCRYPTBUFFER_VERSION, 3, b };
    NCRYPT_KEY_HANDLE key = (NCRYPT_KEY_HANDLE)k;
    DWORD n = 0;
    SECURITY_STATUS st = NCryptExportKey(key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, &desc, nullptr, 0, &n, 0);
    if (st == ERROR_SUCCESS)
    {
        out.assign(n, '\0');
        st = NCryptExportKey(key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, &desc, (PBYTE)&out[0], n, &n, 0);
        out.resize(st == ERROR_SUCCESS ? n : 0);
    }
    if (mustFree)
    {
        NCryptFreeObject(key);
    }
    if (st != ERROR_SUCCESS)
    {
        why = "cannot read the private key: " + secText(st);
        return false;
    }
    return true;
}

// The certificate and key in a file (PKCS#12 with its password, or PEM
// with both), read by Windows; persist: for Schannel. False and why if
// they cannot be used.
static bool winIdentity(const std::string &data, const char *password, bool persist, WinIdentity &id, std::string &why)
{
    id.persisted = persist;
    if (data.find("-----BEGIN") == std::string::npos)
    {
        CRYPT_DATA_BLOB blob = { (DWORD)data.size(), (BYTE *)data.data() };
        PCCERT_CONTEXT c = CertCreateCertificateContext(X509_ASN_ENCODING, (const BYTE *)data.data(), (DWORD)data.size());
        if (c != nullptr)
        {
            CertFreeCertificateContext(c);
            why = "no private key in the file";
            return false;
        }
        if (!PFXIsPFXBlob(&blob))
        {
            why = "not a certificate file (PEM, DER or PKCS#12)";
            return false;
        }
        HCERTSTORE p12 = importPkcs12(data, password, persist, why);
        if (p12 == nullptr)
        {
            return false;
        }
        bool any = false;
        PCCERT_CONTEXT leaf = nullptr;
        PCCERT_CONTEXT x = nullptr;
        while ((x = CertEnumCertificatesInStore(p12, x)) != nullptr)
        {
            any = true;
            if (hasKey(x))
            {
                leaf = CertDuplicateCertificateContext(x);
                CertFreeCertificateContext(x);
                break;
            }
        }
        if (leaf == nullptr)
        {
            CertCloseStore(p12, 0);
            why = any ? "no private key in the file" : "no certificate in the PKCS#12 file";
            return false;
        }
        if (!persist)
        {
            id.store = p12;                     // the key in memory: enough to check it
            id.cert = leaf;
            return true;
        }
        // For Schannel: the key, exported (encrypted with a password used
        // once), persisted under our name; the certificates copied to a store
        // of ours, as for PEM. The file's own keys go with its store.
        std::wstring secret = randomHex(16);
        std::string pkcs8;
        bool ok = !secret.empty();
        if (!ok)
        {
            why = NO_RANDOM;
        }
        ok = ok && exportKey(leaf, secret, pkcs8, why);
        if (ok)
        {
            id.store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
            CertAddEncodedCertificateToStore(id.store, X509_ASN_ENCODING, leaf->pbCertEncoded, leaf->cbCertEncoded,
                                             CERT_STORE_ADD_ALWAYS, &id.cert);
            x = nullptr;                        // (freed above: a new enumeration, from the start)
            while ((x = CertEnumCertificatesInStore(p12, x)) != nullptr)
            {
                if (!CertCompareCertificate(X509_ASN_ENCODING, x->pCertInfo, leaf->pCertInfo))
                {
                    CertAddEncodedCertificateToStore(id.store, X509_ASN_ENCODING, x->pbCertEncoded, x->cbCertEncoded,
                                                     CERT_STORE_ADD_ALWAYS, nullptr);
                }
            }
            if (id.cert == nullptr)
            {
                why = "Windows cannot use the certificate";
                ok = false;
            }
        }
        CertFreeCertificateContext(leaf);
        CertCloseStore(p12, 0);
        return ok && attachKey(id, pkcs8, secret.c_str(), true, why);
    }
    // PEM: the first certificate is the server's, the others its chain;
    // the first key is its key.
    std::vector<PemBlock> blocks = pemBlocks(data);
    id.store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    const PemBlock *keyBlock = nullptr;
    for (const PemBlock &b : blocks)
    {
        if (isCertificateLabel(b.label))
        {
            PCCERT_CONTEXT c = nullptr;
            if (CertAddEncodedCertificateToStore(id.store, X509_ASN_ENCODING, (const BYTE *)b.der.data(),
                                                 (DWORD)b.der.size(), CERT_STORE_ADD_ALWAYS,
                                                 id.cert == nullptr ? &c : nullptr) && c != nullptr)
            {
                id.cert = c;
            }
        }
        else if (keyBlock == nullptr && isKeyLabel(b.label))
        {
            keyBlock = &b;
        }
    }
    if (id.cert == nullptr)
    {
        why = "no certificate in the file";
        return false;
    }
    if (keyBlock == nullptr)
    {
        why = "no private key in the file";
        return false;
    }
    std::string pkcs8;
    why = oldPemKey(blocks);
    if (!why.empty())
    {
        return false;
    }
    if (!pkcs8Of(*keyBlock, pkcs8))
    {
        why = "cannot read the private key";
        return false;
    }
    std::wstring pw = wide(password);
    return attachKey(id, pkcs8, keyBlock->label == "ENCRYPTED PRIVATE KEY" ? pw.c_str() : nullptr, persist, why);
}

// Schannel builds the chain it sends (a server's, and a client's own) from
// Windows' intermediate stores only, never from the file's (measured:
// probes/revocation-windows/ on branch revocation-windows-probe; Rony's B,
// 13/12/2026): the file's certificates other than its own and not
// self-signed are added to CurrentUser\CA, where Windows keeps the
// intermediates it fetches. It needs no administrator and confers no
// trust; they stay there after close. If it cannot be done, the
// connection goes on (sending the certificate alone) and TLSOptions~problems
// says why.
static void schIntermediates(const WinIdentity &id, const std::string &file)
{
    std::string problem;
    HCERTSTORE ca = nullptr;
    PCCERT_CONTEXT x = nullptr;
    while ((x = CertEnumCertificatesInStore(id.store, x)) != nullptr)
    {
        if (id.cert != nullptr && CertCompareCertificate(X509_ASN_ENCODING, x->pCertInfo, id.cert->pCertInfo))
        {
            continue;
        }
        if (CertCompareCertificateName(X509_ASN_ENCODING, &x->pCertInfo->Subject, &x->pCertInfo->Issuer))
        {
            continue;                                   // a root: Schannel does not send it
        }
        if (ca == nullptr)
        {
            ca = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
                               CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_OPEN_EXISTING_FLAG, L"CA");
            if (ca == nullptr)
            {
                problem = "cannot open Windows' store CurrentUser\\CA: " + systemText((int)GetLastError());
                CertFreeCertificateContext(x);
                break;
            }
        }
        if (!CertAddCertificateContextToStore(ca, x, CERT_STORE_ADD_USE_EXISTING, nullptr))
        {
            char name[256] = "";
            CertNameToStrA(X509_ASN_ENCODING, &x->pCertInfo->Subject, CERT_X500_NAME_STR, name, sizeof(name));
            problem = std::string("cannot add ") + name + " to Windows' store CurrentUser\\CA: " +
                      systemText((int)GetLastError());
            CertFreeCertificateContext(x);
            break;
        }
    }
    if (ca != nullptr)
    {
        CertCloseStore(ca, 0);
    }
    std::lock_guard<std::mutex> guard(storeProblemsMu);
    if (problem.empty())
    {
        storeProblems.erase(file);
    }
    else
    {
        storeProblems[file] = "cannot use " + file + "'s intermediate certificates with Windows' own TLS: " +
                              problem + " (it sends its own certificate alone)";
    }
}

// A server's credentials, from the certificate and key in its file (PKCS#12
// with its password, or PEM with both), read by Windows. One that asks its
// clients for a certificate validates it by hand (schHandshake), with the
// certificates trusted explicitly or Windows' roots.
static bool schServerCredFor(RexxMethodContext *context, const TlsSettings &t, const TlsIdentity &one,
                             std::shared_ptr<SchCred> &out, std::string &why)
{
    std::string data;
    if (!identityData(one, data, why))
    {
        return false;
    }
    WinIdentity id;
    if (!winIdentity(data, one.password.c_str(), true, id, why))
    {
        return false;
    }
    schIntermediates(id, one.file);
    DWORD enabled = (t.maxVersion == "1.2" ? 0 : SP_PROT_TLS1_3_SERVER) | (t.minVersion == "1.3" ? 0 : SP_PROT_TLS1_2_SERVER);
    // Its sessions are these credentials' (see "A server's sessions").
    DWORD flags = SCH_USE_STRONG_CRYPTO | (t.session.empty() ? SCH_CRED_DISABLE_RECONNECTS : 0);
    if (t.clientCert > 0)
    {
        flags |= SCH_CRED_MANUAL_CRED_VALIDATION;
    }
    // The names of the certificates it trusts are not given to Schannel for
    // its request (the credentials' hRootStore). Windows sends a list of
    // authorities only where the machine's SendTrustedIssuerList is 1, and
    // there, measured on Windows Server 2022 (probes/issuers/), that store's
    // names are followed by those of all the machine's roots, and a store
    // without a real authority's certificate (a client's own, trusted as it
    // is) fails every TLS 1.3 handshake. So Schannel names what Windows
    // does on its own: nothing, or the machine's roots.
    SECURITY_STATUS st = schCredentials(SECPKG_CRED_INBOUND, flags, enabled, id.cert, out);
    if (st == SEC_E_OK && !t.session.empty())
    {
        st = schCredentials(SECPKG_CRED_INBOUND, flags, enabled, id.cert, out->second);
    }
    if (st != SEC_E_OK)
    {
        why = "Schannel cannot use it: " + secText(st);
        return false;
    }
    out->clientCert = t.clientCert;
    out->resumes = !t.session.empty();
    if (t.clientCert > 0)
    {
        out->trusted = trustedDers(context, t.trusted);
        out->rev = t.rev;
        out->online = t.online;
    }
    if (out->second)
    {
        out->names = std::make_shared<SchNames>();
        out->second->clientCert = out->clientCert;
        out->second->resumes = out->second->isSecond = true;
        out->second->trusted = out->trusted;
        out->second->rev = out->rev;
        out->second->online = out->online;
        out->second->names = out->names;
    }
    return true;                       // the key is deleted with id
}

// A server's credentials: its first certificate's, with the protocols it
// speaks (ALPN) and, with several (TLSOptions~certificate, P20), the
// others', chosen by the name a client asks for (SNI, schInitialize).
// False and why ("cannot use file: ...") if one cannot be used.
static bool schServerCredentials(RexxMethodContext *context, const TlsSettings &t,
                                 std::shared_ptr<SchCred> &out, std::string &why)
{
    for (const TlsIdentity &one : t.ids)
    {
        if (one.fetch || (!one.staple.empty() && !one.staple[0].empty()))
        {
            // Schannel's server never staples, however its certificate is
            // given (measured: probes/revocation/, parts 2 and 3)
            why = "OCSP stapling needs OpenSSL";
            return false;
        }
    }
    for (size_t i = 0; i < t.ids.size(); i++)
    {
        std::shared_ptr<SchCred> cred;
        if (!schServerCredFor(context, t, t.ids[i], cred, why))
        {
            why = "cannot use " + t.ids[i].file + ": " + why;
            out.reset();
            return false;
        }
        if (i == 0)
        {
            out = cred;
            out->protocols = t.protocols;
            out->ids = t.ids;
        }
        else
        {
            out->others.push_back(cred);
        }
    }
    if (!out)
    {
        why = "cannot use : no certificate";
        return false;
    }
    return true;
}

static SECURITY_STATUS schClientCredentials(Sch *c, DWORD enabled, bool legacyOnly, const TlsSettings &t,
                                            std::string &why)
{
    DWORD flags = SCH_USE_STRONG_CRYPTO | SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    c->ocsp = t.ocsp;
    if (c->ocsp.mode > 0)
    {
        flags |= SCH_CRED_REVOCATION_CHECK_END_CERT;    // asks for stapling (status_request), refuses nothing
    }
    if (t.ids.size() > 1)
    {
        // several (P20 (e)): chosen when the server asks (schClientChoose)
        for (const TlsIdentity &one : t.ids)
        {
            std::string der;
            if (!winCheckIdentity(one, der, why))
            {
                why = "cannot use " + one.file + ": " + why;
                return SEC_E_NO_CREDENTIALS;
            }
        }
        c->clientIds = t.ids;
        c->credEnabled = enabled;
        c->credLegacy = legacyOnly;
        return schCredentials(SECPKG_CRED_OUTBOUND, flags, enabled, nullptr, c->cred, legacyOnly);
    }
    if (t.file.empty())
    {
        return schCredentials(SECPKG_CRED_OUTBOUND, flags, enabled, nullptr, c->cred, legacyOnly);
    }
    // The client's own certificate: its key under our name, as a server's,
    // until the handshake is over (Schannel signs with it there).
    std::string data;
    std::shared_ptr<WinIdentity> id = std::make_shared<WinIdentity>();
    if (!identityData(t.ids[0], data, why) || !winIdentity(data, t.password.c_str(), true, *id, why))
    {
        why = "cannot use " + t.file + ": " + why;
        return SEC_E_NO_CREDENTIALS;
    }
    schIntermediates(*id, t.file);
    SECURITY_STATUS st = schCredentials(SECPKG_CRED_OUTBOUND, flags, enabled, id->cert, c->cred, legacyOnly);
    if (st != SEC_E_OK)
    {
        why = "cannot use " + t.file + ": Schannel cannot use it: " + secText(st);
        return st;
    }
    c->identity = id;
    return st;
}

// The server asks a client with several certificates for one (P20 (e)):
// the one for the authorities it named (c->issuers: TLS 1.2's; Schannel
// shows none of TLS 1.3's), in new credentials. False and why if it cannot
// be used.
static bool schClientChoose(Sch *c, std::string &why)
{
    std::vector<std::vector<std::string>> names;
    for (const TlsIdentity &one : c->clientIds)
    {
        std::vector<std::string> n;
        std::string data;
        WinIdentity id;
        if (identityData(one, data, why) && winIdentity(data, one.password.c_str(), false, id, why))
        {
            PCCERT_CONTEXT x = nullptr;
            while ((x = CertEnumCertificatesInStore(id.store, x)) != nullptr)
            {
                n.push_back(std::string((const char *)x->pCertInfo->Issuer.pbData, x->pCertInfo->Issuer.cbData));
                n.push_back(std::string((const char *)x->pCertInfo->Subject.pbData, x->pCertInfo->Subject.cbData));
            }
        }
        names.push_back(n);
    }
    const TlsIdentity &one = c->clientIds[clientChoose(names, c->issuers)];
    std::string data;
    std::shared_ptr<WinIdentity> id = std::make_shared<WinIdentity>();
    if (!identityData(one, data, why) || !winIdentity(data, one.password.c_str(), true, *id, why))
    {
        why = "cannot use " + one.file + ": " + why;
        return false;
    }
    schIntermediates(*id, one.file);
    DWORD flags = SCH_USE_STRONG_CRYPTO | SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    if (c->ocsp.mode > 0)
    {
        flags |= SCH_CRED_REVOCATION_CHECK_END_CERT;
    }
    std::shared_ptr<SchCred> cred;
    SECURITY_STATUS st = schCredentials(SECPKG_CRED_OUTBOUND, flags, c->credEnabled, id->cert, cred, c->credLegacy);
    if (st != SEC_E_OK)
    {
        why = "cannot use " + one.file + ": Schannel cannot use it: " + secText(st);
        return false;
    }
    c->cred = cred;
    c->identity = id;
    return true;
}

// TLSOptions~certificate's check, by Windows: the file has a certificate and
// its key (nothing persisted).
static bool winCheckIdentity(const TlsIdentity &one, std::string &der, std::string &why)
{
    std::string data;
    WinIdentity id;
    if (!identityData(one, data, why) || !winIdentity(data, one.password.c_str(), false, id, why))
    {
        return false;
    }
    der.assign((const char *)id.cert->pbCertEncoded, id.cert->cbCertEncoded);
    return true;
}

// A Sch for the server's side of a connection.
static Sch *schServer(const std::shared_ptr<SchCred> &cred)
{
    Sch *c = new Sch();
    c->server = true;
    c->cred = cred;
    c->first = cred;
    c->clientCert = cred->clientCert;
    c->trusted = cred->trusted;
    c->rev = cred->rev;
    c->online = cred->online;
    return c;
}

#endif

// Whether TLS has started on the Sock (OpenSSL's or Schannel's).
static bool isTls(Sock *s)
{
    std::lock_guard<std::mutex> guard(s->mu);
#ifdef _WIN32
    if (s->sch != nullptr)
    {
        return true;
    }
#endif
    return s->ssl != nullptr;
}

// Puts the Sock in TLS: a new SSL over our BIO. False (and ctx freed) if
// TLS has started on it meanwhile: two startTLS at once, which oosockets.cls's
// guarded methods prevent, cannot both attach (checked under the lock).
static bool attachSsl(Sock *s, SSL_CTX *ctx, bool server)
{
    std::lock_guard<std::mutex> guard(s->mu);
#ifdef _WIN32
    if (s->sch != nullptr)
    {
        SSL_CTX_free(ctx);
        return false;
    }
#endif
    if (s->ssl != nullptr)
    {
        SSL_CTX_free(ctx);
        return false;
    }
    s->ctx = ctx;
    s->ssl = SSL_new(ctx);
    BIO *bio = BIO_new(sockBioMethod());
    BIO_set_data(bio, s);
    SSL_set_bio(s->ssl, bio, bio);
    s->bio = bio;
    SSL_set_app_data(s->ssl, static_cast<PeerCheck *>(s));
    s->peerIsClient = server;
    setBlocking(s->fd, false);
    return true;
}

// Whose certificates a context takes: trusted, an array of DER certificates
// (only these, and for a server's the host name: OpenSSL decides); empty,
// the system decides.
static void setTrust(RexxMethodContext *context, SSL_CTX *ctx, const TlsSettings &t)
{
    RexxArrayObject trusted = t.trusted;
    VerifyWay *way = new VerifyWay();
    way->rev = t.rev;
    way->ocsp = t.ocsp;
    way->online = t.online;
    SSL_CTX_set_ex_data(ctx, verifyWayIndex(), way);     // freed with ctx
    size_t count = context->ArrayItems(trusted);
    if (count > 0)
    {
        // Only these, and the host name: OpenSSL decides. A certificate
        // that is not a root (a server's own) may be one of them.
        X509_STORE *store = SSL_CTX_get_cert_store(ctx);
        for (size_t i = 1; i <= count; i++)
        {
            RexxObjectPtr item = context->ArrayAt(trusted, i);
            if (item == NULLOBJECT)
            {
                continue;
            }
            RexxStringObject der = context->ObjectToString(item);
            const unsigned char *p = (const unsigned char *)context->StringData(der);
            X509 *x = d2i_X509(nullptr, &p, (long)context->StringLength(der));
            if (x != nullptr)
            {
                X509_STORE_add_cert(store, x);
                X509_free(x);
            }
        }
        X509_STORE_set_flags(store, X509_V_FLAG_PARTIAL_CHAIN);
    }
    else
    {
#if defined(__APPLE__) || defined(_WIN32)
        way->bySystem = true;
#else
        SSL_CTX_set_default_verify_paths(ctx);
#endif
    }
    SSL_CTX_set_cert_verify_callback(ctx, peerVerify, way);
}

static bool useIdentity(SSL_CTX *ctx, const TlsIdentity &id, std::string &why);

static bool clientIdentities(SSL_CTX *ctx, const TlsSettings &t, std::string &why);

// OpenSSL 3.6 on: TLS 1.3's responses for the chain ("multi-stapling").
static bool opensslStaplesChain()
{
    return OpenSSL_version_num() >= 0x30600000UL;
}

// A client's status callback (it asked for stapling): what the server
// stapled, checked (ocspCheck) once the chain has been accepted. 0 fails
// the handshake (bad_certificate_status_response), with s->trust saying why.
static int ocspClientStatus(SSL *ssl, void *arg)
{
    VerifyWay *way = (VerifyWay *)arg;
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    if (way == nullptr || s == nullptr)
    {
        return 1;
    }
    if (s->session != nullptr && SSL_session_reused(ssl))
    {
        return 1;                        // TLS 1.3 calls this with none: the kept one was checked (sessionOffer)
    }
    std::vector<std::string> responses;
    OPENSSL_STACK *many = nullptr;
    long n = -1;
    if (opensslStaplesChain())
    {
        n = SSL_ctrl(ssl, OOSOCKETS_SSL_CTRL_GET_TLSEXT_STATUS_REQ_OCSP_RESP_EX, 0, &many);
    }
    if (n >= 0 && many != nullptr)
    {
        for (int i = 0; i < OPENSSL_sk_num(many); i++)
        {
            struct ocsp_response_st *r = (struct ocsp_response_st *)OPENSSL_sk_value(many, i);
            unsigned char *der = nullptr;
            int len = r != nullptr ? i2d_OCSP_RESPONSE(r, &der) : 0;
            if (len > 0)
            {
                responses.push_back(std::string((const char *)der, (size_t)len));
                OPENSSL_free(der);
            }
        }
    }
    else
    {
        unsigned char *p = nullptr;
        long len = SSL_get_tlsext_status_ocsp_resp(ssl, &p);
        if (len > 0 && p != nullptr)
        {
            responses.push_back(std::string((const char *)p, (size_t)len));
        }
    }
    if (s->session != nullptr)
    {
        s->session->staples = responses;
    }
    std::vector<std::string> presented;
    sslPeerCertificates(ssl, presented);
    std::vector<std::string> byPresented;
    TrustError why;
    std::vector<std::string> issuers;
    bool ok = ocspCheck(way->ocsp, presented, s->built, responses, byPresented, why, way->rev.get(), &issuers);
    s->stapled = byPresented;
    s->stapledIssuers = issuers;
    if (!ok)
    {
        s->trust = why;
        return 0;
    }
    return 1;
}

// A server's status callback (a client asked for stapling): the responses
// its certificate was given (TlsIdentity::staple, in CtxExtra), the
// chain's too with OpenSSL 3.6 on (TLS 1.3 sends them); none, nothing.
static int ocspServerStaple(SSL *ssl, void *arg);

// A client's context: the server's certificate is checked (setTrust), and
// the client's own (TLSOptions~certificate), if it has one, is there for a
// server that asks for it; nullptr and why if that one cannot be used.
static SSL_CTX *clientContext(RexxMethodContext *context, const SSL_METHOD *method, int minProto,
                              const TlsSettings &t, std::string &why)
{
    SSL_CTX *ctx = SSL_CTX_new(method);
    SSL_CTX_set_min_proto_version(ctx, minProto);
    setMaxVersion(ctx, minProto, t);
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF
    SSL_CTX_set_options(ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif
    SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    setTrust(context, ctx, t);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    if (t.ocsp.mode > 0)
    {
        SSL_CTX_set_tlsext_status_type(ctx, TLSEXT_STATUSTYPE_ocsp);
        SSL_CTX_set_tlsext_status_cb(ctx, ocspClientStatus);
        SSL_CTX_set_tlsext_status_arg(ctx, SSL_CTX_get_ex_data(ctx, verifyWayIndex()));
    }
    std::string alpn = alpnWire(t.protocols);
    if (!alpn.empty())
    {
        SSL_CTX_set_alpn_protos(ctx, (const unsigned char *)alpn.data(), (unsigned int)alpn.size());
    }
    if (!t.session.empty())
    {
        SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_CLIENT | SSL_SESS_CACHE_NO_INTERNAL);
        SSL_CTX_sess_set_new_cb(ctx, sessionNew);
    }
    if (t.ids.size() > 1)
    {
        // several (P20 (e)): the one for the authorities the server names,
        // chosen when it asks (clientCertSelect)
        if (!clientIdentities(ctx, t, why))
        {
            SSL_CTX_free(ctx);
            return nullptr;
        }
        return ctx;
    }
    if (!t.file.empty() && !useIdentity(ctx, t.ids[0], why))
    {
        why = "cannot use " + t.file + ": " + why;
        SSL_CTX_free(ctx);
        return nullptr;
    }
    return ctx;
}

// OOSOCKETS_TEST_VERIFY_TIME (seconds since 1970, read here only, for the
// tests of short-lived certificates, whose validity is a few days): the
// time a client's OpenSSL verifies the server's chain at. Test builds only
// (see testMs).
static void testVerifyTime(SSL *ssl)
{
#ifndef OOSOCKETS_TEST_SWITCHES
    (void)ssl;
#else
    char v[32] = "";
#ifdef _WIN32
    DWORD n = GetEnvironmentVariableA("OOSOCKETS_TEST_VERIFY_TIME", v, sizeof(v));
    if (n == 0 || n >= sizeof(v))
    {
        return;
    }
#else
    const char *e = getenv("OOSOCKETS_TEST_VERIFY_TIME");
    if (e == nullptr || strlen(e) >= sizeof(v))
    {
        return;
    }
    strcpy(v, e);
#endif
    if (v[0] != '\0')
    {
        X509_VERIFY_PARAM_set_time(SSL_get0_param(ssl), (time_t)atoll(v));
    }
#endif
}

// Which names OpenSSL 4 takes to look for in a certificate: any that is not
// empty, as OpenSSL 3 does (see setPeerName).
static int anyHostName(const char *, size_t len)
{
    return len > 0 ? 1 : 0;
}

// What a handshake answers when setPeerName is false.
static const char *const NO_PEER_NAME = "cannot check the certificate's name: OpenSSL does not take the host name";

// The name the server's certificate must have (and SNI, for a name); the
// tests' verification time (testVerifyTime). False if OpenSSL did not take
// it: then it would look for no name, and any certificate that is trusted
// would do, so the handshake must not begin.
static bool setPeerName(SSL *ssl, const std::string &h)
{
    testVerifyTime(ssl);
    if (isAddress(h))
    {
        return X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), h.substr(0, h.find('%')).c_str()) == 1;
    }
    else
    {
        std::string n = sniName(h);
        SSL_set_tlsext_host_name(ssl, n.c_str());   // SNI
        // OpenSSL 4 refuses some names (of one character, a Unix domain
        // socket's path, "*.example"), and has then none to look for. Here
        // every name is looked for, as with OpenSSL 3 and Schannel.
        if (ossl.set1_host_input_validation != nullptr)
        {
            ossl.set1_host_input_validation(SSL_get0_param(ssl), anyHostName);
        }
        // For OpenSSL an empty name is no name to check, and ".example.org"
        // any name that ends so: here neither is any server's name, and
        // no certificate is for ".".
        return SSL_set1_host(ssl, n.empty() || n[0] == '.' ? "." : n.c_str()) == 1;
    }
}

// nStartTLS(host, settings, timeout): the client's handshake. settings:
// TLSOptions~settings (see TlsSettings). "OK"; "TIMEOUT"; or "ERROR", text,
// name, number.
RexxMethod4(RexxArrayObject, socket_starttls, CSELF, cself, CSTRING, host, RexxArrayObject, settings,
            double, timeout)
{
    TlsSettings t = tlsSettings(context, settings);
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (isTls(s))
    {
        return errorArray(context, "TLS has already started on this connection", "", 0);
    }
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
#ifdef _WIN32
    if (useSchannel())
    {
        return schStartClient(context, s, host, t, timeout);
    }
#endif
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    std::string why;
    SSL_CTX *ctx = clientContext(context, TLS_client_method(), minVersionOf(t.minVersion.c_str()), t, why);
    if (ctx == nullptr)
    {
        return errorArray(context, why, "", 0);
    }
    if (!attachSsl(s, ctx, false))
    {
        return errorArray(context, "TLS has already started on this connection", "", 0);
    }
    {
        std::lock_guard<std::mutex> guard(s->mu);
        s->host = host;
        s->trust = TrustError();
        fetchReset(s);
        if (!setPeerName(s->ssl, s->host))
        {
            return errorArray(context, NO_PEER_NAME, "", 0);
        }
        sessionOffer(s->ssl, s->ctx, s, t.session);
    }
    SSL_set_connect_state(s->ssl);
    return handshakeStep(context, s, timeout);
}

// nRevocationFetched(results, timeUp): what oosockets.cls fetched for a
// handshake's "REVOCATION" answer (see fetchedAll); then nTLSMore goes on.
RexxMethod3(RexxObjectPtr, socket_revocation_fetched, CSELF, cself, RexxArrayObject, results, logical_t, timeUp)
{
    Sock *s = (Sock *)cself;
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        fetchedAll(context, s, results, timeUp);
    }
    return NULLOBJECT;
}

// nSessionGood: the connection has passed all its checks (oosockets.cls's
// too: pins), so that its sessions may be used again. nResumed: 1 if it
// resumed one.
RexxMethod1(RexxObjectPtr, socket_session_good, CSELF, cself)
{
    (void)context;
    Sock *s = (Sock *)cself;
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
#ifdef _WIN32
        if (s->sch != nullptr)
        {
            schSessionGood(s, s->sch);
        }
        else
#endif
        sessionGood(s->ssl, s);
    }
    return NULLOBJECT;
}

RexxMethod1(logical_t, socket_resumed, CSELF, cself)
{
    (void)context;
    Sock *s = (Sock *)cself;
    if (s == nullptr)
    {
        return 0;
    }
    std::lock_guard<std::mutex> guard(s->mu);
    return s->session != nullptr && s->session->resumed ? 1 : 0;
}

// nTLSMore(timeout): goes on with a handshake that returned "AGAIN".
RexxMethod2(RexxArrayObject, socket_tls_more, CSELF, cself, double, timeout)
{
    Sock *s = (Sock *)cself;
#ifdef _WIN32
    if (s != nullptr && s->fd != BAD_SOCKET && s->sch != nullptr)
    {
        return schHandshakeStep(context, s, timeout);
    }
#endif
    if (s == nullptr || s->fd == BAD_SOCKET || s->ssl == nullptr)
    {
        return closedResult(context);
    }
    return handshakeStep(context, s, timeout);
}

// Gives a context this end's certificate and key, in file (PKCS#12 with
// its password, or PEM with both); false and why if they cannot be used.
static bool useIdentity(SSL_CTX *ctx, const TlsIdentity &id, std::string &why)
{
    std::string data;
    std::vector<X509 *> certs;
    EVP_PKEY *key = nullptr;
    if (!identityData(id, data, why) || !loadCertificates(data, id.password.c_str(), certs, &key, why))
    {
        for (X509 *x : certs)
        {
            X509_free(x);
        }
        return false;
    }
    if (key == nullptr)
    {
        for (X509 *x : certs)
        {
            X509_free(x);
        }
        why = "no private key in the file";
        return false;
    }
    ERR_clear_error();
    bool ok = SSL_CTX_use_certificate(ctx, certs[0]) == 1 && SSL_CTX_use_PrivateKey(ctx, key) == 1
              && SSL_CTX_check_private_key(ctx) == 1;
    unsigned long e = ERR_peek_last_error();
    for (size_t i = 1; ok && i < certs.size(); i++)
    {
        // the certificate's own chain (not the context's extra
        // certificates): OpenSSL 3.6 staples responses for it (TLS 1.3)
        SSL_CTX_add0_chain_cert(ctx, certs[i]);       // takes it
        certs[i] = nullptr;
    }
    ERR_clear_error();
    for (X509 *x : certs)
    {
        X509_free(x);
    }
    EVP_PKEY_free(key);
    if (!ok)
    {
        why = ERR_GET_REASON(e) == X509_R_KEY_VALUES_MISMATCH
              ? "the private key is not the certificate's"
              : sslReason(e);
        return false;
    }
    return true;
}

// What a server's context keeps for its callbacks, in its ex_data (freed
// with it): the protocols it speaks (ALPN, as alpnWire makes them); and,
// on the context of its first certificate, every certificate's names and
// the contexts of the others (SNI), each of which it holds a reference to.
struct ClientIdentity
{
    X509 *leaf = nullptr;
    EVP_PKEY *key = nullptr;
    std::vector<X509 *> chain;
    std::vector<std::string> names;    // every certificate's issuer and subject (DER)
};

struct CtxExtra
{
    std::string alpn;
    std::vector<TlsIdentity> ids;      // [0] this context's
    std::vector<SSL_CTX *> others;     // ids[1], ids[2], ...
    std::vector<ClientIdentity> clients;   // a client's several certificates (P20 (e))
    std::vector<std::string> staple;       // the OCSP responses its certificate staples (TlsIdentity)
    std::shared_ptr<SessionStore> sessions;    // a server's with resumption: all its contexts have the same
    ~CtxExtra()
    {
        for (SSL_CTX *c : others)
        {
            SSL_CTX_free(c);
        }
        for (ClientIdentity &c : clients)
        {
            X509_free(c.leaf);
            EVP_PKEY_free(c.key);
            for (X509 *x : c.chain)
            {
                X509_free(x);
            }
        }
    }
};

static void ctxExtraFree(void *, void *ptr, CRYPTO_EX_DATA *, int, long, void *)
{
    delete (CtxExtra *)ptr;
}

// The ex_data index of CtxExtra (OpenSSL is loaded).
static int ctxExtraIndex()
{
    static std::mutex mu;
    static int index = -1;
    std::lock_guard<std::mutex> guard(mu);
    if (index < 0)
    {
        index = CRYPTO_get_ex_new_index(CRYPTO_EX_INDEX_SSL_CTX, 0, nullptr, nullptr, nullptr, ctxExtraFree);
    }
    return index;
}

/*----------------------------------------------------------------------------*/
/* A server's sessions (R9; Rony, 26/12/2026): TLSOptions~resumption          */
/*                                                                            */
/* The sessions are kept here, by each server socket (SessionStore), and not  */
/* given to the client in a ticket: OpenSSL makes a TLS 1.2 ticket within the */
/* handshake, before the checks after it (POST_*) have been made, so that a   */
/* client those refuse would have one (probes/resumption/server-late.c). A    */
/* client has its session's id at once, but the store has the session only    */
/* once every check has passed (serverSessionGood). It also keeps the         */
/* client's chain, which a ticket does not have.                              */
/*                                                                            */
/* OpenSSL verifies nothing on a resumed session. So the client's certificate */
/* is checked again, as on a full handshake, before a session is taken        */
/* (serverSessionGet); if it is no longer good the session is forgotten, and  */
/* a full handshake decides. What must be asked online is asked after the     */
/* handshake, as POST_ONLINE.                                                 */
/*                                                                            */
/* Only for the same name asked for (RFC 6066, 3). TLS 1.2: only with the     */
/* extended master secret (RFC 7627). TLS 1.3: a ticket (the session's id)    */
/* goes with the first data the server sends: a client that never reads would */
/* else close with a reset. One resumed gets a new one, and the old one goes. */
/* A store goes on in a context made again (TLSServerSocket's renew) only if  */
/* the TLSOptions still say the same. startTLSServer has no server socket,    */
/* and gives none. No early data.                                             */
/*                                                                            */
/* Schannel keeps a server's sessions itself, for its credentials, which are  */
/* each server socket's (SchCred::resumes; measured, 27/12/2026), for as long */
/* as they say (dwSessionLifespan; without it, ten hours). It shows           */
/* the client's certificate on a resumed one, and schHandshake checks it as   */
/* on any other; it cannot be asked before. So one that is no longer good is  */
/* refused, and its session put out of use (schSessionBad): the next time, a  */
/* full handshake decides. So is one made without the extended master secret  */
/* (the client's hello says it), and that of a client that is refused. TLS    */
/* 1.3's ticket is held until the server sends (schTicketGoes). It resumes    */
/* for another name too, if the certificate for it is the same. With TLS 1.3  */
/* that is as it should be: the name is each connection's own, not the        */
/* session's (RFC 8446, 4.2.11). With TLS 1.2 it must not be (RFC 6066, 3):   */
/* the client's hello has the session's id in clear, so we know its name      */
/* (SchNames), and a client that asks for another one is given to a second    */
/* set of credentials of the same certificate, which do not know the session, */
/* and make a full handshake (schCredentialsFor; Rony, 28/12/2026: measured). */
/* New credentials (renew) know none: that is how clearSessions forgets them. */
/*----------------------------------------------------------------------------*/

static std::shared_ptr<SessionStore> storeOf(SSL_CTX *ctx)
{
    CtxExtra *x = ctx != nullptr ? (CtxExtra *)SSL_CTX_get_ex_data(ctx, ctxExtraIndex()) : nullptr;
    return x != nullptr ? x->sessions : nullptr;
}

// The store for a server's new context: before's, if its settings were the
// same. nullptr: resumption is off.
static std::shared_ptr<SessionStore> storeFor(const TlsSettings &t, const std::shared_ptr<SessionStore> &before)
{
    unsigned char md[64];
    unsigned int n = 0;
    if (t.session.empty() || EVP_Digest(t.session.data(), t.session.size(), md, &n, EVP_sha256(), nullptr) != 1)
    {
        return nullptr;
    }
    std::string settings((const char *)md, n);
    if (before != nullptr && before->settings == settings)
    {
        return before;
    }
    std::shared_ptr<SessionStore> store = std::make_shared<SessionStore>();
    store->settings = settings;
    std::lock_guard<std::mutex> guard(sessionsMu);
    std::vector<std::weak_ptr<SessionStore>> &all = sessionStores();
    all.erase(std::remove_if(all.begin(), all.end(),
                             [](const std::weak_ptr<SessionStore> &one) { return one.expired(); }), all.end());
    all.push_back(store);
    return store;
}

// The name in the ClientHello (server_name, RFC 6066, 3), kept for
// serverSessionGet: with TLS 1.2 OpenSSL has not read it by then; and for
// serverName: on a resumed TLS 1.2 session OpenSSL has the session's, or, if
// the server has one certificate only, none (Rony, 28/12/2026: measured).
static int serverHello(SSL *ssl, int *, void *)
{
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    const unsigned char *p = nullptr;
    size_t n = 0;
    if (s != nullptr)
    {
        s->helloName.clear();
        // the list's length (2), a name's type (1: 0, a host's) and length (2)
        if (SSL_client_hello_get0_ext(ssl, TLSEXT_TYPE_server_name, &p, &n) == 1 && n >= 5 && p[2] == 0)
        {
            size_t len = ((size_t)p[3] << 8) | p[4];
            if (len <= n - 5)
            {
                s->helloName.assign((const char *)p + 5, len);
            }
        }
    }
    return SSL_CLIENT_HELLO_SUCCESS;
}

// Keeps ses (ours: freed here if it is not to be kept) for the client of
// ssl, whose connection is good.
static void serverSessionStore(SSL *ssl, PeerCheck *s, SSL_SESSION *ses)
{
    std::shared_ptr<KeptSession> k = std::make_shared<KeptSession>();
    k->ses = ses;
    int version = SSL_SESSION_get_protocol_version(ses);
    k->once = version == 0x0304 || version == 0xFEFC;
    unsigned int n = 0;
    const unsigned char *id = SSL_SESSION_get_id(ses, &n);
    std::shared_ptr<SessionStore> store = storeOf(SSL_get_SSL_CTX(ssl));
    if (store == nullptr || n == 0 || (!k->once && SSL_ctrl(ssl, SSL_CTRL_GET_EXTMS_SUPPORT, 0, nullptr) != 1))
    {
        return;
    }
    k->key.assign((const char *)id, n);
    k->name = sessionName(s->helloName);
    k->ders = s->peerDers;
    long long life = SSL_SESSION_get_timeout(ses);
    k->until = revocationNow() + (life < SESSION_LIFE ? life : SESSION_LIFE);
    store->keep(k);
}

// OpenSSL's callback: a session has been made (TLS 1.2, within the
// handshake; TLS 1.3, with its ticket). A copy is kept, as sessionNew's.
static int serverSessionNew(SSL *ssl, SSL_SESSION *ses)
{
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    if (s == nullptr || s->postFailed)
    {
        return 0;
    }
    if (s->session == nullptr)
    {
        s->session = std::make_shared<SessionWork>();
    }
    SSL_SESSION *copy = SSL_SESSION_dup(ses);
    if (copy == nullptr)
    {
        ERR_clear_error();
    }
    else if (s->session->good)
    {
        serverSessionStore(ssl, s, copy);
    }
    else
    {
        s->session->fresh.push_back(copy);
    }
    return 0;
}

// Whether k's client would still be taken, as on a full handshake: as
// sessionStillGood. One whose issuer must be fetched first is not.
static bool serverSessionStillGood(SSL *ssl, SSL_CTX *ctx, const KeptSession &k, SessionWork &w)
{
    VerifyWay *way = (VerifyWay *)SSL_CTX_get_ex_data(ctx, verifyWayIndex());
    PeerCheck p;
    p.peerIsClient = true;
    p.postSent = k.ders;
    if (way != nullptr && !k.ders.empty()      // it asks for none; or the client had none, and was taken
        && (sslReverify(ssl, ctx, &p) != 1
            || (way->rev != nullptr && !revocationCheck(*way->rev, p.built, p.trust))
            || (way->online.mode > 0
                && onlineCheck(&p, way->online, way->ocsp, way->rev.get(), p.built, p.stapled, ONLINE_ALL) == ONLINE_FAIL)))
    {
        return false;
    }
    w.verified = true;
    w.built = p.built;
    return true;
}

// OpenSSL's callback: a client offers the session id. nullptr: a full
// handshake.
static SSL_SESSION *serverSessionGet(SSL *ssl, const unsigned char *id, int len, int *copy)
{
    *copy = 0;                           // what is returned is OpenSSL's
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    SSL_CTX *ctx = SSL_get_SSL_CTX(ssl);
    std::shared_ptr<SessionStore> store = storeOf(ctx);
    if (s == nullptr || store == nullptr || len <= 0)
    {
        return nullptr;
    }
    std::shared_ptr<KeptSession> k = store->find(std::string((const char *)id, (size_t)len));
    if (k == nullptr || k->name != sessionName(s->helloName))
    {
        return nullptr;
    }
    std::shared_ptr<SessionWork> w = std::make_shared<SessionWork>();
    bool good = serverSessionStillGood(ssl, ctx, *k, *w);
    SSL_SESSION *ses = good ? SSL_SESSION_dup(k->ses) : nullptr;
    ERR_clear_error();
    if (!good)
    {
        store->forget(k);
    }
    if (ses != nullptr)
    {
        w->offered = k;
        s->session = w;
    }
    return ses;
}

// A server's connection has passed every check: its session may be used.
static void serverSessionGood(SSL *ssl, PeerCheck *s)
{
    std::shared_ptr<SessionStore> store = s->peerIsClient ? storeOf(SSL_get_SSL_CTX(ssl)) : nullptr;
    if (store == nullptr)
    {
        return;
    }
    if (s->session == nullptr)
    {
        s->session = std::make_shared<SessionWork>();
    }
    SessionWork *w = s->session.get();
    if (w->good)
    {
        return;
    }
    w->good = true;
    for (SSL_SESSION *one : w->fresh)
    {
        serverSessionStore(ssl, s, one);
    }
    w->fresh.clear();
    if (w->resumed && w->offered != nullptr && w->offered->once)
    {
        store->forget(w->offered);
    }
    s->ticketDue = strcmp(SSL_get_version(ssl), "TLSv1.3") == 0 || strcmp(SSL_get_version(ssl), "DTLSv1.3") == 0;
}

// Its checks after the handshake have refused a client: the session it
// came back with, if it did, is not good either.
static void serverSessionBad(SSL *ssl, PeerCheck *s)
{
    std::shared_ptr<SessionStore> store = s->peerIsClient ? storeOf(SSL_get_SSL_CTX(ssl)) : nullptr;
    if (store != nullptr && s->session != nullptr && s->session->offered != nullptr)
    {
        store->forget(s->session->offered);
    }
}

// Before a server writes: TLS 1.3's ticket, once, with the first data.
static void serverTicket(SSL *ssl, PeerCheck *s)
{
    if (s->ticketDue)
    {
        s->ticketDue = false;
        (void)SSL_new_session_ticket(ssl);
        ERR_clear_error();
    }
}

// ALPN, a server's: the first of its protocols the client offers; none in
// common fails the handshake with no_application_protocol (RFC 7301 3.2).
// Called only when the client offered some.
static int alpnSelect(SSL *ssl, const unsigned char **out, unsigned char *outlen, const unsigned char *in,
                      unsigned int inlen, void *arg)
{
    CtxExtra *x = (CtxExtra *)arg;
    std::vector<std::string> ours, theirs;
    alpnNames((const unsigned char *)x->alpn.data(), x->alpn.size(), ours);
    if (!alpnNames(in, inlen, theirs))
    {
        return SSL_TLSEXT_ERR_ALERT_FATAL;
    }
    std::string chosen = alpnChoose(ours, theirs);
    for (unsigned int i = 0; !chosen.empty() && i < inlen; i += 1 + in[i])
    {
        if (in[i] == chosen.size() && memcmp(in + i + 1, chosen.data(), chosen.size()) == 0)
        {
            *out = in + i + 1;                 // in the client's list, as OpenSSL wants
            *outlen = in[i];
            return SSL_TLSEXT_ERR_OK;
        }
    }
    // DTLS 1.3's first ClientHello: refused when it comes back with the
    // cookie, so that accept returns the client, as DTLS 1.2's.
    PeerCheck *check = (PeerCheck *)SSL_get_app_data(ssl);
    if (check != nullptr && check->cookieDue)
    {
        return SSL_TLSEXT_ERR_NOACK;
    }
    return SSL_TLSEXT_ERR_ALERT_FATAL;
}

// SNI, a server's: the context of the certificate for the name the client
// asked for; the first certificate's (this one) when none is for it, or
// the client asked for none.
static int sniSelect(SSL *ssl, int *, void *arg)
{
    CtxExtra *x = (CtxExtra *)arg;
    const char *name = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
    size_t k = sniChoose(x->ids, name != nullptr ? name : "");
    if (k > 0 && k - 1 < x->others.size())
    {
        SSL_set_SSL_CTX(ssl, x->others[k - 1]);
    }
    return SSL_TLSEXT_ERR_OK;
}

static int cookieMake(SSL *ssl, unsigned char *cookie, unsigned int *len);
static int cookieCheck(SSL *ssl, const unsigned char *cookie, unsigned int len);

// A server's TLS context for one of its certificates (id); and, if it asks
// its clients for a certificate (t.clientCert), whose it takes (setTrust);
// and the protocols it speaks (ALPN). nullptr and why if it cannot be.
static SSL_CTX *serverContextFor(RexxMethodContext *context, const TlsSettings &t, const TlsIdentity &id,
                                 const SSL_METHOD *method, int minProto,
                                 const std::shared_ptr<SessionStore> &sessions, std::string &why)
{
    SSL_CTX *ctx = SSL_CTX_new(method);
    SSL_CTX_set_min_proto_version(ctx, minProto);
    setMaxVersion(ctx, minProto, t);
    if ((minProto & 0xFF00) == 0xFE00)           // DTLS
    {
        // In every certificate's context: DTLS 1.3's cookie is made and
        // checked after sniSelect has chosen one.
        SSL_CTX_set_options(ctx, SSL_OP_COOKIE_EXCHANGE | SSL_OP_NO_RENEGOTIATION);
        SSL_CTX_set_cookie_generate_cb(ctx, cookieMake);
        SSL_CTX_set_cookie_verify_cb(ctx, cookieCheck);
    }
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF
    SSL_CTX_set_options(ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif
    SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    // No tickets, which OpenSSL has on by default (TLS 1.3: a client that
    // never reads them would close with a reset; TLS 1.2: a client would
    // have one before the checks after the handshake). The sessions of a
    // server with resumption are kept by us (see "A server's sessions").
    SSL_CTX_set_num_tickets(ctx, 0);
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET);
    if (sessions != nullptr)
    {
        SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_SERVER | SSL_SESS_CACHE_NO_INTERNAL);
        SSL_CTX_sess_set_new_cb(ctx, serverSessionNew);
        SSL_CTX_sess_set_get_cb(ctx, serverSessionGet);
        SSL_CTX_set_client_hello_cb(ctx, serverHello, nullptr);
    }
    else
    {
        SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
    }
    // (OpenSSL wants one of a server that checks its clients' certificates,
    // for a client that offers a TLS 1.2 session all the same.)
    SSL_CTX_set_session_id_context(ctx, (const unsigned char *)"oosockets", 9);
    if (!useIdentity(ctx, id, why))
    {
        why = "cannot use " + id.file + ": " + why;
        SSL_CTX_free(ctx);
        return nullptr;
    }
    if (t.clientCert > 0)
    {
        setTrust(context, ctx, t);
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | (t.clientCert == 2 ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0), nullptr);
        // The names of the certificates it trusts go with its request for
        // the client's certificate (certificate_authorities), so that a
        // client knows which of its certificates will do (Rony, 7/12/2026).
        size_t count = context->ArrayItems(t.trusted);
        for (size_t i = 1; i <= count; i++)
        {
            RexxObjectPtr item = context->ArrayAt(t.trusted, i);
            if (item == NULLOBJECT)
            {
                continue;
            }
            RexxStringObject der = context->ObjectToString(item);
            const unsigned char *p = (const unsigned char *)context->StringData(der);
            X509 *x = d2i_X509(nullptr, &p, (long)context->StringLength(der));
            if (x != nullptr)
            {
                SSL_CTX_add_client_CA(ctx, x);
                X509_free(x);
            }
        }
    }
    CtxExtra *x = new CtxExtra();
    x->sessions = sessions;
    x->alpn = alpnWire(t.protocols);
    SSL_CTX_set_ex_data(ctx, ctxExtraIndex(), x);
    if (!x->alpn.empty())
    {
        SSL_CTX_set_alpn_select_cb(ctx, alpnSelect, x);
    }
    if (!id.staple.empty() && !id.staple[0].empty())
    {
        x->staple = id.staple;
        SSL_CTX_set_tlsext_status_cb(ctx, ocspServerStaple);
        SSL_CTX_set_tlsext_status_arg(ctx, x);
    }
    return ctx;
}

static int ocspServerStaple(SSL *ssl, void *arg)
{
    CtxExtra *x = (CtxExtra *)arg;
    if (x == nullptr || x->staple.empty() || x->staple[0].empty())
    {
        return SSL_TLSEXT_ERR_NOACK;
    }
    if (x->staple.size() > 1 && opensslStaplesChain())
    {
        OPENSSL_STACK *many = OPENSSL_sk_new_null();
        if (many == nullptr)
        {
            return SSL_TLSEXT_ERR_NOACK;
        }
        for (const std::string &d : x->staple)
        {
            const unsigned char *p = (const unsigned char *)d.data();
            struct ocsp_response_st *r = d.empty() ? nullptr : d2i_OCSP_RESPONSE(nullptr, &p, (long)d.size());
            OPENSSL_sk_push(many, r);                   // a NULL where there is none
        }
        SSL_ctrl(ssl, OOSOCKETS_SSL_CTRL_SET_TLSEXT_STATUS_REQ_OCSP_RESP_EX, 0, many);   // SSL's now
        return SSL_TLSEXT_ERR_OK;
    }
    const std::string &d = x->staple[0];
    unsigned char *copy = (unsigned char *)OPENSSL_malloc(d.size());
    if (copy == nullptr)
    {
        return SSL_TLSEXT_ERR_NOACK;
    }
    memcpy(copy, d.data(), d.size());
    SSL_set_tlsext_status_ocsp_resp(ssl, copy, (long)d.size());   // SSL's now
    return SSL_TLSEXT_ERR_OK;
}

// A server's TLS context: its first certificate's, which, with several
// (TLSOptions~certificate, P20), changes to the context of the one for the
// name a client asks for (SNI). nullptr and why ("cannot use file: ...")
// if one cannot be used. before: the sessions of the context it takes the
// place of, if any (storeFor).
static SSL_CTX *serverContext(RexxMethodContext *context, const TlsSettings &t, const SSL_METHOD *method,
                              int minProto, std::string &why, const std::shared_ptr<SessionStore> &before = nullptr)
{
    if (t.ids.empty())
    {
        why = "cannot use : no certificate";
        return nullptr;
    }
    std::shared_ptr<SessionStore> sessions = storeFor(t, before);
    SSL_CTX *ctx = serverContextFor(context, t, t.ids[0], method, minProto, sessions, why);
    if (ctx == nullptr || t.ids.size() == 1)
    {
        return ctx;
    }
    CtxExtra *x = (CtxExtra *)SSL_CTX_get_ex_data(ctx, ctxExtraIndex());
    x->ids = t.ids;
    for (size_t i = 1; i < t.ids.size(); i++)
    {
        SSL_CTX *other = serverContextFor(context, t, t.ids[i], method, minProto, sessions, why);
        if (other == nullptr)
        {
            SSL_CTX_free(ctx);                 // and the others, with x
            return nullptr;
        }
        x->others.push_back(other);
    }
    SSL_CTX_set_tlsext_servername_callback(ctx, sniSelect);
    SSL_CTX_set_tlsext_servername_arg(ctx, x);
    return ctx;
}

// A certificate's issuer and subject, DER, for clientChoose.
static void sslCertNames(X509 *x, std::vector<std::string> &names)
{
    const struct X509_name_st *both[2] = { X509_get_issuer_name(x), X509_get_subject_name(x) };
    for (const struct X509_name_st *n : both)
    {
        unsigned char *der = nullptr;
        int len = n != nullptr ? i2d_X509_NAME(n, &der) : 0;
        if (len > 0)
        {
            names.push_back(std::string((const char *)der, (size_t)len));
            OPENSSL_free(der);
        }
    }
}

// A client asked for a certificate, with several (P20 (e)): the one for the
// authorities the server named, its key and its chain, on this connection.
static int clientCertSelect(SSL *ssl, void *arg)
{
    CtxExtra *x = (CtxExtra *)arg;
    if (x->clients.empty())
    {
        return 1;
    }
    std::vector<std::string> named;
    sslIssuerNames(ssl, named);
    std::vector<std::vector<std::string>> names;
    for (const ClientIdentity &c : x->clients)
    {
        names.push_back(c.names);
    }
    const ClientIdentity &c = x->clients[clientChoose(names, named)];
    if (SSL_use_certificate(ssl, c.leaf) != 1 || SSL_use_PrivateKey(ssl, c.key) != 1)
    {
        return 0;
    }
    for (X509 *ch : c.chain)
    {
        SSL_add1_chain_cert(ssl, ch);
    }
    return 1;
}

// A client's several certificates, read (each one checked as useIdentity
// checks it), kept in the context's CtxExtra for clientCertSelect. False
// and why ("cannot use file: ...") if one cannot be used.
static bool clientIdentities(SSL_CTX *ctx, const TlsSettings &t, std::string &why)
{
    CtxExtra *x = new CtxExtra();
    SSL_CTX_set_ex_data(ctx, ctxExtraIndex(), x);       // freed with ctx
    for (const TlsIdentity &id : t.ids)
    {
        SSL_CTX *check = SSL_CTX_new(TLS_client_method());
        bool ok = useIdentity(check, id, why);
        SSL_CTX_free(check);
        std::string data;
        std::vector<X509 *> certs;
        EVP_PKEY *key = nullptr;
        if (!ok || !identityData(id, data, why) || !loadCertificates(data, id.password.c_str(), certs, &key, why)
            || certs.empty() || key == nullptr)
        {
            for (X509 *c : certs)
            {
                X509_free(c);
            }
            EVP_PKEY_free(key);
            why = "cannot use " + id.file + ": " + (why.empty() ? std::string("no certificate") : why);
            return false;
        }
        ClientIdentity c;
        c.leaf = certs[0];
        c.key = key;
        for (size_t i = 0; i < certs.size(); i++)
        {
            sslCertNames(certs[i], c.names);
            if (i > 0)
            {
                c.chain.push_back(certs[i]);
            }
        }
        x->clients.push_back(c);
    }
    SSL_CTX_set_cert_cb(ctx, clientCertSelect, x);
    return true;
}

// TLSOptions~nCheckIdentity(file, password, data): "OK" and the certificate
// (DER) if data, the file's bytes as TLSOptions read them, has a certificate
// and its key; else "ERROR", why. On Windows with Schannel, read by Windows.
RexxMethod3(RexxArrayObject, tls_check_identity, CSTRING, file, CSTRING, password, RexxStringObject, bytes)
{
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
    TlsIdentity one;
    one.file = file;
    one.password = password;
    one.data.assign(context->StringData(bytes), context->StringLength(bytes));
    if (one.data.empty())
    {
        return errorArray(context, "the file is empty", "", 0);
    }
#ifdef _WIN32
    if (useSchannel())
    {
        std::string why, der;
        if (!winCheckIdentity(one, der, why))
        {
            return errorArray(context, why, "", 0);
        }
        return statusResult(context, "OK", context->NewString(der.data(), der.size()));
    }
#endif
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    std::string why;
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    bool ok = useIdentity(ctx, one, why);
    SSL_CTX_free(ctx);
    if (!ok)
    {
        return errorArray(context, why, "", 0);
    }
    // the certificate itself, for its names (SNI)
    std::string der;
    std::vector<X509 *> certs;
    EVP_PKEY *key = nullptr;
    if (loadCertificates(one.data, password, certs, &key, why) && !certs.empty())
    {
        unsigned char *p = nullptr;
        int len = i2d_X509(certs[0], &p);
        if (len > 0)
        {
            der.assign((const char *)p, (size_t)len);
            OPENSSL_free(p);
        }
    }
    for (X509 *x : certs)
    {
        X509_free(x);
    }
    EVP_PKEY_free(key);
    return statusResult(context, "OK", context->NewString(der.data(), der.size()));
}

// TLSOptions~nOcspFor(data, password, place, trusted [, fetched]): about the
// place-th certificate of the chain in data (a certificate's file, as
// nCheckIdentity takes it; 1 its own), issued by the next one, found in the
// file or among trusted (DER strings), or in fetched (what its caIssuers
// addresses answered: a certificate, DER, or a certs-only "PKCS #7"; one
// found there must have signed it: Rony's (d), 15/12/2026), for an OCSP
// response a server staples (the check of one given, Rony's (d),
// 13/12/2026). An Array: a status, why, the certificate (DER), its issuer's
// (DER, "" if none has it), its OCSP responders (http:// only, an Array),
// the request (DER, as online checking makes it: ocspRequest; "" without
// the issuer), its caIssuers addresses (http:// only, an Array). Status
// "OK"; "NOSOURCE" when it names no http:// responder; "NOISSUER" without
// the issuer; else "ERROR" (with why only). OpenSSL reads the file, on
// every system: a server that staples is OpenSSL's.
RexxMethod5(RexxArrayObject, tls_ocsp_for, RexxStringObject, bytes, CSTRING, password, size_t, place,
            RexxArrayObject, trusted, OPTIONAL_RexxArrayObject, fetched)
{
    if (!opensslHere())
    {
        return errorArray(context, "OCSP stapling needs OpenSSL", "OPENSSL", 0);
    }
    std::string data(context->StringData(bytes), context->StringLength(bytes));
    std::vector<X509 *> certs;
    EVP_PKEY *key = nullptr;
    std::string why;
    std::vector<std::string> ders;
    bool loaded = loadCertificates(data, password, certs, &key, why);
    for (X509 *x : certs)
    {
        unsigned char *p = nullptr;
        int len = i2d_X509(x, &p);
        if (len > 0)
        {
            ders.push_back(std::string((const char *)p, (size_t)len));
            OPENSSL_free(p);
        }
        X509_free(x);
    }
    EVP_PKEY_free(key);
    if (!loaded || ders.empty())
    {
        return errorArray(context, loaded ? std::string("the file has no certificate") : why, "", 0);
    }
    std::vector<CertFacts> pool;
    for (const std::string &d : ders)
    {
        pool.push_back(certFacts(d));
    }
    for (const std::string &d : stringsOf(context, trusted))
    {
        pool.push_back(certFacts(d));
    }
    size_t firstFetched = pool.size();         // from here on: fetched, to be checked
    if (fetched != NULLOBJECT)
    {
        for (const std::string &data : stringsOf(context, fetched))
        {
            for (const std::string &d : fetchedCertificates(data))
            {
                pool.push_back(certFacts(d));
            }
        }
    }
    // the chain from the file's first certificate, each followed by its issuer
    std::vector<size_t> chain{0};
    while (chain.size() < place + 1)
    {
        const CertFacts &last = pool[chain.back()];
        if (!last.ok || last.issuerKey == last.subjectKey)
        {
            break;                                     // self-signed: the chain ends
        }
        size_t next = pool.size();
        for (size_t i = 0; i < pool.size() && next == pool.size(); i++)
        {
            if (pool[i].ok && pool[i].subjectKey == last.issuerKey
                && std::find(chain.begin(), chain.end(), i) == chain.end()
                && (i < firstFetched || signedBy(last.der, false, pool[i].der)))
            {
                next = i;
            }
        }
        if (next == pool.size())
        {
            break;
        }
        chain.push_back(next);
    }
    if (place < 1 || place > chain.size())
    {
        return errorArray(context, "its chain has no certificate " + std::to_string(place), "", 0);
    }
    const CertFacts &c = pool[chain[place - 1]];
    if (!c.ok)
    {
        return errorArray(context, "a certificate of its chain cannot be read", "", 0);
    }
    std::vector<std::string> urls;
    for (const std::string &u : c.ocspUris)
    {
        if (httpUri(u))
        {
            urls.push_back(u);
        }
    }
    std::string issuer, req;
    if (place < chain.size())
    {
        issuer = pool[chain[place]].der;
        req = ocspRequest(c, pool[chain[place]]);
    }
    std::string status = "OK", text;
    if (urls.empty())
    {
        status = "NOSOURCE";
        text = c.ocspUris.empty() ? "it names no OCSP responder" : "it names no http:// OCSP responder";
    }
    else if (issuer.empty())
    {
        status = "NOISSUER";
        text = "the certificate of its issuer, " + nameText(c.tbsIssuer) + ", is neither in the file nor trusted";
    }
    else if (req.empty())
    {
        return errorArray(context, "cannot make the OCSP request", "", 0);
    }
    RexxArrayObject list = context->NewArray(urls.size());
    for (const std::string &u : urls)
    {
        context->ArrayAppendString(list, u.c_str(), u.size());
    }
    RexxArrayObject cas = context->NewArray(c.caIssuerUris.size());
    for (const std::string &u : c.caIssuerUris)
    {
        if (httpUri(u))
        {
            context->ArrayAppendString(cas, u.c_str(), u.size());
        }
    }
    RexxArrayObject r = context->NewArray(7);
    context->ArrayAppendString(r, status.c_str(), status.size());
    context->ArrayAppendString(r, text.c_str(), text.size());
    context->ArrayAppend(r, context->NewString(c.der.data(), c.der.size()));
    context->ArrayAppend(r, context->NewString(issuer.data(), issuer.size()));
    context->ArrayAppend(r, list);
    context->ArrayAppend(r, context->NewString(req.data(), req.size()));
    context->ArrayAppend(r, cas);
    return r;
}

// TLSOptions~nStapleCheck(response, cert, issuer, lists, maxAge): a response
// a server fetched for itself (certificate's "fetch"), checked as a client
// checks one stapled (ocspCheckOne): successful, for cert, signed by issuer
// or by a current responder issuer made for OCSP, whose own certificate is
// checked against lists (TLSOptions~settings' shape: [1] trusted, [8] the
// lists, [9] their files' certificates), current (five minutes' leeway;
// maxAge without nextUpdate). Before it is stapled, so that a forged one,
// which anyone on the plain HTTP path can send, replaces nothing (Rony's
// S1, 15/12/2026). An Array: "OK" and what it says ("good", "revoked",
// "unknown": a revoked one is stapled as it is), or "ERROR" and why.
RexxMethod5(RexxArrayObject, tls_staple_check, RexxStringObject, response, RexxStringObject, cert,
            RexxStringObject, issuer, RexxArrayObject, lists, int64_t, maxAge)
{
    std::string der(context->StringData(response), context->StringLength(response));
    CertFacts c = certFacts(std::string(context->StringData(cert), context->StringLength(cert)));
    CertFacts i = certFacts(std::string(context->StringData(issuer), context->StringLength(issuer)));
    if (!c.ok || !i.ok)
    {
        return errorArray(context, "its certificate or its issuer's cannot be read", "", 0);
    }
    OcspResp r;
    std::string why;
    if (!ocspRead(der, r, why))
    {
        return errorArray(context, why, "", 0);
    }
    OcspWay w;
    w.mode = 1;
    w.maxAge = maxAge;
    std::shared_ptr<RevocationSet> rs = revocationSettings(context, lists);
    int status = 2;
    TrustError e;
    bool ok = ocspCheckOne(w, r, c, i, 1, revocationNow(), status, e, nullptr, rs.get());
    if (!ok && e.name != "CERT_REVOKED")
    {
        // the client's text without its prefix ("OCSP response is not valid: ")
        std::string text = e.text;
        std::string prefix = std::string(OCSP_INVALID) + ": ";
        if (text.compare(0, prefix.size(), prefix) == 0)
        {
            text.erase(0, prefix.size());
        }
        return errorArray(context, text, e.name, 0);
    }
    const char *says = ok ? (status == 0 ? "good" : "unknown") : "revoked";
    return statusResult(context, "OK", context->String(says));
}

// nStartTLSServer(settings, timeout): the server's handshake on a
// connected socket (STARTTLS, server side), now. settings: TLSOptions~settings.
RexxMethod3(RexxArrayObject, socket_starttls_server, CSELF, cself, RexxArrayObject, settings, double, timeout)
{
    TlsSettings t = tlsSettings(context, settings);
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (isTls(s))
    {
        return errorArray(context, "TLS has already started on this connection", "", 0);
    }
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
    std::string why;
#ifdef _WIN32
    if (useSchannel())
    {
        std::shared_ptr<SchCred> cred;
        if (!schServerCredentials(context, t, cred, why))
        {
            return errorArray(context, why, "", 0);
        }
        {
            std::lock_guard<std::mutex> guard(s->mu);
            if (s->sch != nullptr || s->ssl != nullptr)
            {
                return errorArray(context, "TLS has already started on this connection", "", 0);
            }
            s->trust = TrustError();
            s->peerIsClient = true;
            s->sch = schServer(cred);
            setBlocking(s->fd, false);
        }
        return schHandshakeStep(context, s, timeout);
    }
#endif
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    SSL_CTX *ctx = serverContext(context, t, TLS_server_method(), minVersionOf(t.minVersion.c_str()), why);
    if (ctx == nullptr)
    {
        return errorArray(context, why, "", 0);
    }
    if (!attachSsl(s, ctx, true))
    {
        return errorArray(context, "TLS has already started on this connection", "", 0);
    }
    s->trust = TrustError();
    SSL_set_accept_state(s->ssl);
    return handshakeStep(context, s, timeout);
}

// TLSServerSocket's nTLS(settings): the context every accepted connection
// will share. settings: TLSOptions~settings. "OK"; or "ERROR", why.
RexxMethod2(RexxArrayObject, server_tls, CSELF, cself, RexxArrayObject, settings)
{
    TlsSettings t = tlsSettings(context, settings);
    Sock *s = (Sock *)cself;
    if (s == nullptr || (s->fd == BAD_SOCKET && !s->through))
    {
        return closedResult(context);
    }
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
    std::string why;
#ifdef _WIN32
    if (useSchannel())
    {
        std::shared_ptr<SchCred> cred;
        if (!schServerCredentials(context, t, cred, why))
        {
            return errorArray(context, why, "", 0);
        }
        std::lock_guard<std::mutex> guard(s->mu);
        s->schCred = cred;
        if (s->ctx != nullptr)
        {
            SSL_CTX_free(s->ctx);          // (an earlier call with OOSOCKETS_TLS=openssl)
            s->ctx = nullptr;
        }
        return statusResult(context, "OK");
    }
#endif
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    std::shared_ptr<SessionStore> before;
    {
        std::lock_guard<std::mutex> guard(s->mu);
        before = storeOf(s->ctx);
    }
    SSL_CTX *ctx = serverContext(context, t, TLS_server_method(), minVersionOf(t.minVersion.c_str()), why, before);
    if (ctx == nullptr)
    {
        return errorArray(context, why, "", 0);
    }
    std::lock_guard<std::mutex> guard(s->mu);
    if (s->ctx != nullptr)
    {
        SSL_CTX_free(s->ctx);
    }
    s->ctx = ctx;
#ifdef _WIN32
    s->schCred.reset();                // (an earlier call with Schannel)
#endif
    return statusResult(context, "OK");
}

// The certificates the peer presented, each as DER, its own first (none if
// it presented none): OpenSSL's. (A server's SSL_get_peer_cert_chain leaves
// the client's own out, a client's has the server's: neither twice.)
static void sslPeerCertificates(SSL *ssl, std::vector<std::string> &ders)
{
    auto add = [&](X509 *x)
    {
        unsigned char *der = nullptr;
        int len = i2d_X509(x, &der);
        if (len > 0)
        {
            std::string d((const char *)der, (size_t)len);
            OPENSSL_free(der);
            if (std::find(ders.begin(), ders.end(), d) == ders.end())
            {
                ders.push_back(d);
            }
        }
    };
    X509 *leaf = SSL_get1_peer_certificate(ssl);
    if (leaf == nullptr)
    {
        return;
    }
    add(leaf);
    X509_free(leaf);
    STACK_OF(X509) *chain = SSL_get_peer_cert_chain(ssl);
    for (int i = 0; chain != nullptr && i < sk_X509_num(chain); i++)
    {
        add(sk_X509_value(chain, i));
    }
}

// The names of the authorities a server named when it asked this client
// for a certificate (certificate_authorities; TLS 1.2: its
// CertificateRequest), each as DER, in its order: OpenSSL's. (For a client;
// a server's SSL_get_client_CA_list is the list it sends.)
static void sslIssuerNames(SSL *ssl, std::vector<std::string> &names)
{
    struct stack_st_X509_NAME *list = SSL_get_client_CA_list(ssl);
    int count = list != nullptr ? OPENSSL_sk_num((const OPENSSL_STACK *)list) : 0;
    for (int i = 0; i < count; i++)
    {
        const struct X509_name_st *name = (const struct X509_name_st *)OPENSSL_sk_value((const OPENSSL_STACK *)list, i);
        unsigned char *der = nullptr;
        int len = name != nullptr ? i2d_X509_NAME(name, &der) : 0;
        if (len > 0)
        {
            names.push_back(std::string((const char *)der, (size_t)len));
            OPENSSL_free(der);
        }
    }
}

// status ("OK", "PENDING", "NONE") and the certificates, as a result.
static RexxArrayObject peerCertificatesResult(RexxMethodContext *context, const char *status,
                                              const std::vector<std::string> &ders)
{
    RexxArrayObject list = context->NewArray(ders.size());
    for (const std::string &d : ders)
    {
        context->ArrayAppendString(list, d.data(), d.size());
    }
    return statusResult(context, status, list);
}

// nPeerCertificates: "OK" and the certificates the peer presented in the
// handshake, each as DER, its own first (an empty array: it presented
// none); "PENDING" while the handshake has not been made (a socket a
// TLSServerSocket accepted, not yet read or written); "NONE" without TLS.
RexxMethod1(RexxArrayObject, socket_peer_certificates, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    std::vector<std::string> ders;
    const char *status = "NONE";
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        // made, and its checks after the handshake passed (see "Checks
        // after the handshake"): until then, as if not made
        if (s->peerKept && s->post == 0 && !s->postFailed)
        {
            status = "OK";
            ders = s->peerDers;
        }
        else if (s->ssl != nullptr)
        {
            status = "PENDING";
        }
#ifdef _WIN32
        else if (s->sch != nullptr)
        {
            status = "PENDING";
        }
#endif
    }
    return peerCertificatesResult(context, status, ders);
}

// nAcceptedIssuers: "OK" and the names of the authorities the server named
// when it asked this client for a certificate, each as DER (an empty array:
// it named none, did not ask, the handshake has not ended, or this is a
// server's socket).
RexxMethod1(RexxArrayObject, socket_accepted_issuers, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    std::vector<std::string> names;
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        names = s->issuerNames;
    }
    return peerCertificatesResult(context, "OK", names);
}

// "OK", the responses stapled (DER), and the issuer each was checked with
// (DER, "" none): nStapled's result.
static RexxArrayObject stapledResult(RexxMethodContext *context, const std::vector<std::string> &ders,
                                     const std::vector<std::string> &issuers)
{
    RexxArrayObject r = peerCertificatesResult(context, "OK", ders);
    RexxArrayObject list = context->NewArray(issuers.size());
    for (const std::string &d : issuers)
    {
        context->ArrayAppendString(list, d.data(), d.size());
    }
    context->ArrayPut(r, list, 3);
    return r;
}

// nStapled: the OCSP responses the server stapled, for each certificate it
// presented (as nPeerCertificates' order; "" where none), as DER: none
// unless the client asked (TLSOptions~ocspStapling); third, the issuer
// (DER) each was checked with. Kept from the handshake on, as the peer's
// certificates.
RexxMethod1(RexxArrayObject, socket_stapled, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    std::vector<std::string> ders, issuers;
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        ders = s->stapled;
        issuers = s->stapledIssuers;
    }
    return stapledResult(context, ders, issuers);
}

// OCSPResponse's nDigest(oid, data): data's digest with the hash whose OID
// (hexadecimal) is given, as a CertID's (SHA-1, -256, -384, -512); "" for
// another, or without the means. See digestOf.
RexxMethod2(RexxStringObject, tls_digest, CSTRING, oid, RexxStringObject, data)
{
    std::string out;
    digestOf(oid, std::string(context->StringData(data), context->StringLength(data)), out);
    return context->NewString(out.data(), out.size());
}

// TLSOptions' nStoreProblem(file): why Windows' own TLS cannot send the
// intermediate certificates of file (see schIntermediates); "" if it can,
// or elsewhere.
RexxMethod1(RexxStringObject, tls_store_problem, CSTRING, file)
{
    std::lock_guard<std::mutex> guard(storeProblemsMu);
    auto it = storeProblems.find(file);
    std::string text = it == storeProblems.end() ? std::string() : it->second;
    return context->NewString(text.data(), text.size());
}

// Certificate's nSha256(data): "OK" and data's SHA-256 (32 bytes), for a
// certificate's fingerprint. Windows' own; elsewhere OpenSSL's.
// Certificate~isShortLived: see shortLived (Rony's (h), 13/12/2026).
RexxMethod1(logical_t, tls_short_lived, RexxStringObject, der)
{
    CertFacts c = certFacts(std::string(context->StringData(der), context->StringLength(der)));
    return c.ok && shortLived(c);
}

// nDigest(name, data): Digest's hash (RFC 7616) of data, "MD5", "SHA-256" or
// "SHA-512-256" (or "MD4", NTLM's), in lowercase hexadecimal; .nil for
// another name.
RexxMethod2(RexxObjectPtr, proxy_digest, CSTRING, name, RexxStringObject, data)
{
    std::string out;
    if (!httpdigest::httpDigest(name, std::string(context->StringData(data), context->StringLength(data)), out))
    {
        return context->Nil();
    }
    return context->NewString(out.data(), out.size());
}

// nRandomHex(n): n random bytes (at most 64), from the system's randomness,
// in lowercase hexadecimal (a Digest answer's cnonce); .nil if the system
// gives none.
RexxMethod1(RexxObjectPtr, proxy_random_hex, int, n)
{
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[64];
    if (n < 1 || n > 64 || !systemRandom(bytes, (size_t)n))
    {
        return context->Nil();
    }
    std::string out;
    for (int i = 0; i < n; i++)
    {
        out.push_back(hex[bytes[i] >> 4]);
        out.push_back(hex[bytes[i] & 15]);
    }
    return context->NewString(out.data(), out.size());
}

// A certificate's channel binding "tls-server-end-point" (RFC 5929, 4.1):
// its hash, with the hash of its own signature, SHA-256 for MD5 and SHA-1;
// "" for a signature that has none (Ed25519), as the RFC leaves it.
static std::string endPointBinding(const std::string &der)
{
    const unsigned char *p = (const unsigned char *)der.data(), *end = p + der.size();
    DerPart cert;
    std::vector<DerPart> top, alg;
    if (!derNext(p, end, cert) || cert.tag != 0x30 || !derInside(cert, top) || top.size() < 3 || !derInside(top[1], alg)
        || alg.empty() || alg[0].tag != 0x06)
    {
        return "";
    }
    const std::string sha256 = "608648016503040201", sha384 = "608648016503040202", sha512 = "608648016503040203";
    std::string oid = hexOf(alg[0].value()), hash;
    if (oid == "2A864886F70D01010A")                 // RSASSA-PSS: its parameters say; SHA-1 if they do not
    {
        hash = sha256;
        std::vector<DerPart> params, one, id;
        if (alg.size() > 1 && derInside(alg[1], params) && !params.empty() && params[0].tag == 0xA0
            && derInside(params[0], one) && !one.empty() && derInside(one[0], id) && !id.empty())
        {
            std::string h = hexOf(id[0].value());
            hash = h == "2B0E03021A" ? sha256 : h;
        }
    }
    else
    {
        static const char *const known[][2] = {
            {"2A864886F70D010104", "256"}, {"2A864886F70D010105", "256"}, {"2A864886F70D01010B", "256"},
            {"2A864886F70D01010C", "384"}, {"2A864886F70D01010D", "512"},
            {"2A8648CE3D0401", "256"}, {"2A8648CE3D040302", "256"}, {"2A8648CE3D040303", "384"}, {"2A8648CE3D040304", "512"},
            {"2A8648CE380403", "256"}, {"608648016503040302", "256"}};
        for (const auto &k : known)
        {
            if (oid == k[0])
            {
                hash = strcmp(k[1], "256") == 0 ? sha256 : strcmp(k[1], "384") == 0 ? sha384 : sha512;
            }
        }
    }
    std::string digest;
    if (hash.empty() || !digestOf(hash, der, digest))
    {
        return "";
    }
    return "tls-server-end-point:" + digest;
}

// Negotiate and NTLM (proxyauth.h). A step may ask Kerberos' server over the
// network and cannot be interrupted, so each is made in a thread of its own, as
// a lookup; one that was given up ends by itself, and what it had with it.
struct ProxyLogon
{
    explicit ProxyLogon(const proxyauth::Settings &s) : logon(s) { }
    proxyauth::Logon logon;            // the thread's while a step is under way
    proxyauth::Answer answer;          // written before done is set
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
};

typedef std::shared_ptr<ProxyLogon> ProxyLogonPtr;

static void proxyLogonThread(ProxyLogonPtr p, std::string token)
{
#ifdef OOSOCKETS_TEST_SWITCHES
    // OOSOCKETS_TEST_LOGON_MS: a Kerberos server that takes its time
    int late = testMs("OOSOCKETS_TEST_LOGON_MS");
    if (late > 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(late));
    }
#endif
    proxyauth::Answer a = p->logon.step(token);
    {
        std::lock_guard<std::mutex> guard(p->mu);
        p->answer = a;
        p->done = true;
    }
    p->cv.notify_all();
    p.reset();                         // before the count: it may be the last
    lookupThreads--;
}

// nLogonStart(kind, host, user, domain, password, certificate, service): what
// the steps need, a Pointer for them and for nLogonEnd. kind: "NEGOTIATE",
// "NTLM", "SOCKS" (Kerberos for SOCKS5) or "SOCKSUDP" (for its datagrams too); host, the proxy's; service, its
// name for Kerberos; user .nil: the one who is logged on;
// certificate, an https:// proxy's (DER), or "". .nil without random numbers.
RexxMethod7(RexxObjectPtr, proxy_logon_start, CSTRING, kind, CSTRING, host, RexxObjectPtr, user, RexxStringObject, domain,
            RexxStringObject, password, RexxStringObject, certificate, CSTRING, service)
{
    proxyauth::Settings s;
    s.ntlm = strcmp(kind, "NTLM") == 0;
    s.datagrams = strcmp(kind, "SOCKSUDP") == 0;
    s.messages = s.datagrams || strcmp(kind, "SOCKS") == 0;
    s.service = service;
    s.host = host;
    s.loggedOn = user == context->Nil();
    if (!s.loggedOn)
    {
        RexxStringObject u = context->ObjectToString(user);
        s.user.assign(context->StringData(u), context->StringLength(u));
        s.domain.assign(context->StringData(domain), context->StringLength(domain));
        s.password.assign(context->StringData(password), context->StringLength(password));
    }
    if (context->StringLength(certificate) > 0)
    {
        s.binding = endPointBinding(std::string(context->StringData(certificate), context->StringLength(certificate)));
    }
    char random[8];
    if (!systemRandom(random, sizeof(random)))
    {
        return context->Nil();
    }
    s.random.assign(random, sizeof(random));
    return context->NewPointer(new ProxyLogonPtr(std::make_shared<ProxyLogon>(s)));
}

// nLogonStep(logon [, token]): with a token (the proxy's, "" at first), begins
// a step; without it, goes on waiting. "AGAIN", SLICE_MS later; or "DONE" or
// "MORE" (the proxy has to answer) and the token to send; or "NO", why,
// whether the user or the password was refused, and whether Kerberos knows no
// such service.
RexxMethod2(RexxArrayObject, proxy_logon_step, POINTER, logon, OPTIONAL_RexxStringObject, token)
{
    ProxyLogonPtr p = *(ProxyLogonPtr *)logon;
    if (argumentExists(2))
    {
        std::string in(context->StringData(token), context->StringLength(token));
        if (lookupThreads >= MAX_LOOKUPS)
        {
            RexxArrayObject r = statusResult(context, "NO", context->String("too many lookups under way"));
            context->ArrayAppend(r, context->False());
            context->ArrayAppend(r, context->False());
            return r;
        }
        p->done = false;
        keepLibraryLoaded();
        lookupThreads++;
        bool started = true;
        try
        {
            std::thread(proxyLogonThread, p, in).detach();
        }
        catch (...)
        {
            started = false;
        }
        if (!started)
        {
            proxyLogonThread(p, in);                 // no thread to be had: in this one
        }
    }
    std::unique_lock<std::mutex> lock(p->mu);
    if (!p->cv.wait_for(lock, std::chrono::milliseconds(SLICE_MS), [&p] { return p->done; }))
    {
        return statusResult(context, "AGAIN");
    }
    const proxyauth::Answer &a = p->answer;
    bool no = a.status == proxyauth::Answer::NO;
    const std::string &value = no ? a.text : a.token;
    RexxArrayObject r = statusResult(context, no ? "NO" : a.status == proxyauth::Answer::MORE ? "MORE" : "DONE",
                                     context->NewString(value.data(), value.size()));
    context->ArrayAppend(r, context->Logical(a.denied));
    context->ArrayAppend(r, context->Logical(a.unknown));
    return r;
}

// nLogonWrap(logon, message, encipher), nLogonUnwrap(logon, message): one of
// SOCKS5's messages by Kerberos, made and read (RFC 1961); .nil, it cannot be.
// No step is under way.
RexxMethod3(RexxObjectPtr, proxy_logon_wrap, POINTER, logon, RexxStringObject, message, logical_t, encipher)
{
    std::string out;
    if (!(*(ProxyLogonPtr *)logon)->logon.wrap(context->StringData(message), context->StringLength(message), encipher != 0, out))
    {
        return context->Nil();
    }
    return context->NewString(out.data(), out.size());
}

RexxMethod2(RexxObjectPtr, proxy_logon_unwrap, POINTER, logon, RexxStringObject, message)
{
    std::string out;
    bool enciphered = false;
    if (!(*(ProxyLogonPtr *)logon)->logon.unwrap(std::string(context->StringData(message), context->StringLength(message)), out, enciphered))
    {
        return context->Nil();
    }
    return context->NewString(out.data(), out.size());
}

// nLogonEnd(logon): no more steps; one under way ends by itself.
RexxMethod1(RexxObjectPtr, proxy_logon_end, POINTER, logon)
{
    delete (ProxyLogonPtr *)logon;
    return NULLOBJECT;
}

RexxMethod1(RexxArrayObject, tls_sha256, RexxStringObject, data)
{
    const char *p = context->StringData(data);
    size_t n = context->StringLength(data);
#ifdef _WIN32
    BYTE md[32];
    DWORD size = sizeof(md);
    if (!CryptHashCertificate2(L"SHA256", 0, nullptr, (const BYTE *)p, (DWORD)n, md, &size))
    {
        return errorArray(context, "cannot compute a SHA-256 fingerprint", "", (long long)GetLastError());
    }
    return statusResult(context, "OK", context->NewString((const char *)md, size));
#else
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    if (EVP_Digest(p, n, md, &size, EVP_sha256(), nullptr) != 1)
    {
        return errorArray(context, "cannot compute a SHA-256 fingerprint", "", 0);
    }
    return statusResult(context, "OK", context->NewString((const char *)md, size));
#endif
}

// The application protocol (ALPN) and the name asked for (SNI) of an
// OpenSSL connection whose handshake has finished.
static void sslNegotiated(SSL *ssl, std::string &alpn, std::string &serverName)
{
    const unsigned char *p = nullptr;
    unsigned int len = 0;
    SSL_get0_alpn_selected(ssl, &p, &len);
    if (p != nullptr && len > 0)
    {
        alpn.assign((const char *)p, len);
    }
    PeerCheck *s = (PeerCheck *)SSL_get_app_data(ssl);
    if (s != nullptr && !s->helloName.empty())
    {
        serverName = s->helloName;               // (see serverHello)
        return;
    }
    const char *name = SSL_get_servername(ssl, TLSEXT_NAMETYPE_host_name);
    if (name != nullptr)
    {
        serverName = name;
    }
}

// nTLSInfo: "OK", protocol ("TLSv1.3"), cipher, 1 if TLS is on (else 0),
// the application protocol (ALPN), the name asked for (SNI). All but the
// fourth are "" until the handshake has finished.
RexxMethod1(RexxArrayObject, socket_tlsinfo, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    std::string protocol, cipher, alpn, serverName;
    bool on = false;
    if (s != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
#ifdef _WIN32
        if (s->sch != nullptr)
        {
            on = true;
            schInfo(s->sch, protocol, cipher);
            schNegotiated(s->sch, alpn, serverName);
        }
#endif
        on = on || s->ssl != nullptr;
        if (s->ssl != nullptr && SSL_is_init_finished(s->ssl))
        {
            protocol = SSL_get_version(s->ssl);
            const char *c = SSL_get_cipher_name(s->ssl);
            cipher = c != nullptr ? c : "";
            sslNegotiated(s->ssl, alpn, serverName);
        }
        else if (s->ssl != nullptr && s->peerIsClient)
        {
            // a server whose handshake failed, or has not finished: the
            // name the client asked for, if its hello came
            const char *name = SSL_get_servername(s->ssl, TLSEXT_NAMETYPE_host_name);
            serverName = name != nullptr ? name : "";
        }
    }
    RexxArrayObject r = context->NewArray(6);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppendString(r, protocol.c_str(), protocol.size());
    context->ArrayAppendString(r, cipher.c_str(), cipher.size());
    context->ArrayAppend(r, context->WholeNumber(on ? 1 : 0));
    context->ArrayAppendString(r, alpn.c_str(), alpn.size());
    context->ArrayAppendString(r, serverName.c_str(), serverName.size());
    return r;
}


static RexxArrayObject tlsRecv(RexxMethodContext *context, Sock *s, size_t max, double timeout, bool peek)
{
#ifdef _WIN32
    if (s->sch != nullptr)
    {
        return schRecvResult(context, s, max, timeout, peek);
    }
#endif
    std::vector<char> buf(max);
    size_t got = 0;
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    TlsOutcome o = tlsRun(s, hasDeadline, deadline,
                          [&](SSL *ssl) { return peek ? SSL_peek_ex(ssl, buf.data(), max, &got)
                                                      : SSL_read_ex(ssl, buf.data(), max, &got); });
    if (o.status == TLS_OK)
    {
        return statusResult(context, "OK", context->NewString(buf.data(), got));
    }
    if (o.status == TLS_AGAIN)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    if (o.status == TLS_FETCH)
    {
        return sockFetchResult(context, s, hasDeadline, deadline);
    }
    return tlsIoResult(context, o);
}

// The first data after a handshake goes at once. Nagle's algorithm would keep
// it until the peer has acknowledged the handshake's last flight, and a peer
// with nothing to say acknowledges late: 40 ms (Linux; Windows may wait 200).
// So it is with TLS 1.2 when a session is resumed, and with TLS 1.3 when the
// server gives no tickets, as ours (Rony, 27/12/2026: measured). Then the
// socket is again as the program has it (noDelay), as with TCP.
struct FirstAtOnce
{
    Sock *s;
    bool mine = false;
    explicit FirstAtOnce(Sock *k) : s(k)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        int flag = 0;
        socklen_type len = sizeof(flag);
        if (s->tlsSaid || s->fd == BAD_SOCKET)
        {
            return;
        }
        s->tlsSaid = true;
        if (getsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, (char *)&flag, &len) == 0 && flag == 0)
        {
            s->noDelaySaid = false;
            mine = set(1);
        }
    }
    ~FirstAtOnce()
    {
        if (mine)
        {
            std::lock_guard<std::mutex> guard(s->mu);
            if (!s->noDelaySaid)             // (another activity, meanwhile)
            {
                set(0);
            }
        }
    }
    bool set(int flag)
    {
        return s->fd != BAD_SOCKET
               && setsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&flag, sizeof(flag)) == 0;
    }
};

static RexxArrayObject tlsSend(RexxMethodContext *context, Sock *s, const char *p, size_t left, double timeout)
{
    FirstAtOnce first(s);
#ifdef _WIN32
    if (s->sch != nullptr)
    {
        return schSendResult(context, s, p, left, timeout);
    }
#endif
    size_t sent = 0;
    Clock::time_point sliceEnd = sliceFromNow();
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    while (left > 0)
    {
        size_t n = 0;
        TlsOutcome o = tlsRun(s, hasDeadline, deadline,
                              [&](SSL *ssl)
                              {
                                  serverTicket(ssl, s);
                                  return SSL_write_ex(ssl, p + sent, left, &n);
                              });
        if (o.status == TLS_TIMEOUT)
        {
            return statusResult(context, "TIMEOUT", context->StringSize(sent));
        }
        if (o.status == TLS_AGAIN)
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
        if (o.status == TLS_FETCH)
        {
            return sockFetchResult(context, s, hasDeadline, deadline);   // before anything is sent
        }
        if (o.status == TLS_EOF)
        {
            o.status = TLS_SOCKET_ERROR;
#ifdef _WIN32
            o.socketError = WSAECONNRESET;
#else
            o.socketError = EPIPE;
#endif
        }
        if (o.status != TLS_OK)
        {
            return tlsIoResult(context, o);
        }
        sent += n;
        left -= n;
        if (left > 0 && Clock::now() >= sliceEnd)
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
    }
    return statusResult(context, "OK", context->StringSize(sent));
}


/*----------------------------------------------------------------------------*/
/* Through a TLS proxy                                                        */
/*                                                                            */
/* An https:// proxy is asked for the connection over TLS (TCPSocket~viaProxy */
/* starts it on the Sock as startTLS does). Once it has given it, that TLS    */
/* goes to a Sock of its own, outer, with the same fd, and the first is as    */
/* one that has just connected: in clear, all it reads and writes goes        */
/* through outer; with TLS (TLSSocket, startTLS), the records of its own TLS  */
/* do, in the four places where they meet the socket (bioRead and bioWrite;   */
/* schFill and schFlush, for Schannel). Whoever waits, waits on the fd, for   */
/* what outer needs (wireWants), never with a lock. The inner lock is taken   */
/* first, always.                                                             */
/*----------------------------------------------------------------------------*/

static int wouldBlockError()
{
#ifdef _WIN32
    return WSAEWOULDBLOCK;
#else
    return EAGAIN;
#endif
}

// The connection to the proxy failed in its TLS: to what goes through it, a
// connection that was cut.
static int wireCut()
{
#ifdef _WIN32
    return WSAECONNABORTED;
#else
    return ECONNABORTED;
#endif
}

// One step of outer's SSL_read or SSL_write: as wireSend says.
template <class Call>
static long outerStep(Sock *s, Sock *o, int &err, Call call)
{
    size_t n = 0;
    ERR_clear_error();
    o->ioError = 0;
    int rc = call(o->ssl, n);
    if (rc > 0)
    {
        return (long)n;
    }
    int e = SSL_get_error(o->ssl, rc);
    ERR_clear_error();
    if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE)
    {
        s->wireWants = e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT;
        err = wouldBlockError();
        return -1;
    }
    if (e == SSL_ERROR_ZERO_RETURN || (e == SSL_ERROR_SYSCALL && o->ioError == 0))
    {
        return 0;
    }
    err = o->ioError != 0 ? o->ioError : wireCut();
    return -1;
}

#ifdef _WIN32
// What a step of outer's Schannel came to, when it moved no bytes.
static long outerSchannel(Sock *s, SchWant want, const SchOutcome &out, int &err)
{
    if (want == SCH_READ || want == SCH_WRITE)
    {
        s->wireWants = want == SCH_READ ? POLLIN : POLLOUT;
        err = wouldBlockError();
        return -1;
    }
    if (want == SCH_DONE && out.status == TLS_EOF)
    {
        return 0;
    }
    err = out.status == TLS_SOCKET_ERROR ? out.socketError : wireCut();
    return -1;
}
#endif

/* Through a SOCKS5 proxy with Kerberos (RFC 1961) outer has no TLS: what goes */
/* to the proxy and comes from it is in messages, 01 03, two bytes with the    */
/* length, and what Kerberos made of the data: signed, or enciphered too. All */
/* under outer's lock, which is also the one that wrap and unwrap need.       */
struct Kerberized
{
    ProxyLogonPtr logon;                     // no step is under way any more
    bool encipher = true;                    // else only signed
    size_t longest = 0;                      // the data that fits in a message
    std::string out;                         // made, and not taken by the socket yet
    size_t gone = 0;                         // what the socket took of it
    size_t waiting = 0;                      // wireSend's: the data in out, not told to the caller yet
    std::string in;                          // the message that is arriving, with its 4 first bytes
    size_t have = 0;
    std::string plain;                       // read, and not given yet
    size_t given = 0;
    bool broken = false;                     // a message that was not good: nothing more is read or written
};

// Sends what is in out: 1 all, 0 the socket takes no more now, -1 an error.
static int messageFlush(Sock *o, int &err)
{
    Kerberized *k = o->messages;
    while (k->gone < k->out.size())
    {
        long n = (long)send(o->fd, k->out.data() + k->gone, (int)(k->out.size() - k->gone), SEND_FLAGS);
        if (n >= 0)
        {
            k->gone += (size_t)n;
            continue;
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (wouldBlock(e))
        {
            return 0;
        }
        err = e;
        return -1;
    }
    k->out.clear();
    k->gone = 0;
    return 1;
}

// Makes a message of the first bytes of data, with out empty: how many; 0, it
// cannot be made.
static size_t messageMake(Sock *o, const char *data, size_t len)
{
    Kerberized *k = o->messages;
    size_t n = len < k->longest ? len : k->longest;
    std::string made;
    if (k->broken || n == 0 || !k->logon->logon.wrap(data, n, k->encipher, made) || made.size() > 65535)
    {
        k->broken = true;
        return 0;
    }
    k->out.assign("\1\3", 2);
    k->out.push_back((char)(made.size() >> 8));
    k->out.push_back((char)(made.size() & 255));
    k->out += made;
    return n;
}

// Reads until there is something to give: 1, 0 the end, -1 an error, or that
// nothing more has arrived.
static int messageFill(Sock *o, int &err)
{
    Kerberized *k = o->messages;
    int unused = 0;
    messageFlush(o, unused);                 // of a write whose time was over
    while (k->given == k->plain.size())
    {
        if (k->broken)
        {
            err = wireCut();
            return -1;
        }
        size_t need = 4;
        if (k->have >= 4)
        {
            need += (size_t)(unsigned char)k->in[2] << 8 | (unsigned char)k->in[3];
        }
        if (k->have == need && need > 4)
        {
            bool enciphered = false;
            k->plain.clear();
            k->given = 0;
            // what was agreed on to be enciphered and is only signed is refused
            if (!k->logon->logon.unwrap(k->in.substr(4), k->plain, enciphered) || (k->encipher && !enciphered))
            {
                k->plain.clear();
                k->broken = true;
            }
            k->have = 0;
            continue;
        }
        if (k->have == 4 && need == 4)
        {
            k->broken = true;                // a message of no bytes is none of Kerberos'
            continue;
        }
        k->in.resize(need);
        long n = (long)recv(o->fd, &k->in[k->have], (int)(need - k->have), 0);
        if (n > 0)
        {
            k->have += (size_t)n;
            if ((k->have >= 1 && k->in[0] != 1) || (k->have >= 2 && k->in[1] != 3))
            {
                k->broken = true;
            }
            continue;
        }
        if (n == 0)
        {
            if (k->have == 0)
            {
                return 0;
            }
            k->broken = true;                // the end, in the middle of a message
            continue;
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        err = e;
        return -1;
    }
    return 1;
}

static size_t messageTake(Kerberized *k, char *data, size_t len, bool peek)
{
    size_t n = k->plain.size() - k->given;
    n = n < len ? n : len;
    memcpy(data, k->plain.data() + k->given, n);
    if (!peek)
    {
        k->given += n;
        if (k->given == k->plain.size())
        {
            k->plain.clear();
            k->given = 0;
        }
    }
    return n;
}

// A read and a write in clear by the program, through such messages: as
// tlsRecv and tlsSend.
static RexxArrayObject messageRecv(RexxMethodContext *context, Sock *o, size_t max, double timeout, bool peek)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0), sliceEnd = sliceFromNow();
    std::vector<char> buf(max);
    for (;;)
    {
        sock_t fd;
        int err = 0, f;
        size_t n = 0;
        {
            std::lock_guard<std::mutex> guard(o->mu);
            fd = o->fd;
            if (fd == BAD_SOCKET)
            {
                return closedResult(context);
            }
            f = messageFill(o, err);
            if (f == 1)
            {
                n = messageTake(o->messages, buf.data(), max, peek);
            }
        }
        if (f == 1)
        {
            return statusResult(context, "OK", context->NewString(buf.data(), n));
        }
        if (f == 0)
        {
            return statusResult(context, "EOF");
        }
        if (!wouldBlock(err))
        {
            return errorResult(context, err);
        }
        int w = waitSlice(fd, POLLIN, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

// What is in a message made counts as sent, though the socket may not have
// taken all of it: it cannot be taken back, and goes first the next time.
static RexxArrayObject messageSend(RexxMethodContext *context, Sock *o, const char *p, size_t left, double timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0), sliceEnd = sliceFromNow();
    size_t sent = 0;
    for (;;)
    {
        sock_t fd;
        int err = 0, f;
        {
            std::lock_guard<std::mutex> guard(o->mu);
            fd = o->fd;
            if (fd == BAD_SOCKET)
            {
                return closedResult(context);
            }
            f = messageFlush(o, err);
            if (f == 1 && left > 0)
            {
                size_t n = messageMake(o, p + sent, left);
                if (n == 0)
                {
                    return errorResult(context, wireCut());
                }
                sent += n;
                left -= n;
                f = messageFlush(o, err);
            }
        }
        if (f < 0)
        {
            return errorResult(context, err);
        }
        if (f == 1)
        {
            if (left == 0)
            {
                return statusResult(context, "OK", context->StringSize(sent));
            }
            if (Clock::now() >= sliceEnd)
            {
                return againSent(context, sent, secondsLeft(hasDeadline, deadline));
            }
            continue;
        }
        int w = waitSlice(fd, POLLOUT, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT", context->StringSize(sent));
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

// The same for a TLS of the socket's own, as wireSend and wireRecv say. It
// tries again with the same data, so data counts only when the socket has it.
static long messageWireSend(Sock *s, Sock *o, const char *data, size_t len, int &err)
{
    Kerberized *k = o->messages;
    int f = 1;
    if (k->waiting == 0)
    {
        f = messageFlush(o, err);
        if (f == 1)
        {
            k->waiting = messageMake(o, data, len);
            if (k->waiting == 0)
            {
                err = wireCut();
                return -1;
            }
        }
    }
    if (f == 1)
    {
        f = messageFlush(o, err);
    }
    if (f == 1)
    {
        long n = (long)k->waiting;
        k->waiting = 0;
        return n;
    }
    if (f == 0)
    {
        s->wireWants = POLLOUT;
        err = wouldBlockError();
    }
    return -1;
}

static long messageWireRecv(Sock *s, Sock *o, char *data, size_t len, int &err)
{
    int f = messageFill(o, err);
    if (f == 1)
    {
        return (long)messageTake(o->messages, data, len, false);
    }
    if (f < 0 && wouldBlock(err))
    {
        s->wireWants = POLLIN;
    }
    return f;
}

static long wireSend(Sock *s, const char *data, size_t len, int &err)
{
    if (s->outer == nullptr)
    {
        long n = (long)send(s->fd, data, (int)len, SEND_FLAGS);
        if (n < 0)
        {
            err = lastError();
        }
        return n;
    }
    Sock *o = s->outer;
    std::lock_guard<std::mutex> guard(o->mu);
    s->wireWants = 0;
    if (o->messages != nullptr)
    {
        return messageWireSend(s, o, data, len, err);
    }
    long n;
#ifdef _WIN32
    if (o->sch != nullptr)
    {
        SchOutcome out;
        size_t sent = 0;
        SchWant want = schSend(o, o->sch, data, len, sent, out);
        if (want == SCH_DONE && out.status == TLS_OK)
        {
            return (long)sent;
        }
        n = outerSchannel(s, want, out, err);
    }
    else
#endif
    {
        n = outerStep(s, o, err, [&](SSL *ssl, size_t &done) { return SSL_write_ex(ssl, data, len, &done); });
    }
    if (n == 0)                              // the proxy has closed
    {
        err = wireCut();
        return -1;
    }
    return n;
}

static long wireRecv(Sock *s, char *data, size_t len, int &err)
{
    if (s->outer == nullptr)
    {
        long n = (long)recv(s->fd, data, (int)len, 0);
        if (n < 0)
        {
            err = lastError();
        }
        return n;
    }
    Sock *o = s->outer;
    std::lock_guard<std::mutex> guard(o->mu);
    s->wireWants = 0;
    if (o->messages != nullptr)
    {
        return messageWireRecv(s, o, data, len, err);
    }
#ifdef _WIN32
    if (o->sch != nullptr)
    {
        SchOutcome out;
        std::string got;
        SchWant want = schRecv(o, o->sch, len, got, out);
        if (want == SCH_DONE && out.status == TLS_OK)
        {
            memcpy(data, got.data(), got.size());
            return (long)got.size();
        }
        return outerSchannel(s, want, out, err);
    }
#endif
    return outerStep(s, o, err, [&](SSL *ssl, size_t &done) { return SSL_read_ex(ssl, data, len, &done); });
}

#ifdef _WIN32
// Schannel's outer keeps what it has enciphered and the socket did not take:
// sends it. As schFlush.
static int wireFlush(Sock *s, int &err)
{
    Sock *o = s->outer;
    std::lock_guard<std::mutex> guard(o->mu);
    s->wireWants = 0;
    if (o->sch == nullptr)
    {
        return 1;
    }
    int f = schFlush(o, o->sch, err);
    if (f == 0)
    {
        s->wireWants = POLLOUT;
    }
    return f;
}
#endif

// close_notify to the proxy, or what is left of a message, if the socket takes
// it now. Under s's lock.
static void outerGoodbye(Sock *s)
{
    Sock *o = s->outer;
    if (o == nullptr)
    {
        return;
    }
    std::lock_guard<std::mutex> guard(o->mu);
    if (o->messages != nullptr)
    {
        int unused = 0;
        messageFlush(o, unused);
        return;
    }
#ifdef _WIN32
    if (o->sch != nullptr)
    {
        schSayGoodbye(o, o->sch);
    }
#endif
    if (o->ssl != nullptr)
    {
        ERR_clear_error();
        SSL_shutdown(o->ssl);
        ERR_clear_error();
    }
}

// The fd is about to be closed: outer has none from now on. Under s's lock.
static void outerClosed(Sock *s)
{
    if (s->outer != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->outer->mu);
        s->outer->fd = BAD_SOCKET;
    }
}

// nThroughTLS: the proxy has given the connection; the TLS made with it is
// from now on what this socket goes through, and the socket itself has none.
RexxMethod1(RexxArrayObject, socket_through_tls, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET || !isTls(s) || s->outer != nullptr)
    {
        return closedResult(context);
    }
    std::lock_guard<std::mutex> guard(s->mu);
    Sock *o = new Sock(s->fd);
    static_cast<PeerCheck &>(*o) = static_cast<PeerCheck &>(*s);
    static_cast<PeerCheck &>(*s) = PeerCheck();
    std::swap(o->ctx, s->ctx);
    std::swap(o->ssl, s->ssl);
    std::swap(o->bio, s->bio);
#ifdef _WIN32
    std::swap(o->sch, s->sch);
#endif
    if (o->ssl != nullptr)
    {
        BIO_set_data(o->bio, o);
        SSL_set_app_data(o->ssl, static_cast<PeerCheck *>(o));
    }
    s->outer = o;
    return statusResult(context, "OK");
}

// nThroughMessages(logon, encipher): the SOCKS5 proxy and we have agreed on
// Kerberos' messages: from now on all goes in them, what the proxy is still
// to be asked too.
RexxMethod3(RexxArrayObject, socket_through_messages, CSELF, cself, POINTER, logon, logical_t, encipher)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET || isTls(s) || s->outer != nullptr)
    {
        return closedResult(context);
    }
    std::lock_guard<std::mutex> guard(s->mu);
    Sock *o = new Sock(s->fd);
    o->messages = new Kerberized;
    o->messages->logon = *(ProxyLogonPtr *)logon;
    o->messages->encipher = encipher != 0;
    o->messages->longest = o->messages->logon->logon.longest(encipher != 0);
    s->outer = o;
    return statusResult(context, "OK");
}

// What a Sock's TLS, or the TLS to its proxy, has taken from the socket and
// not given yet, so that the system does not say that it can be read.
static bool heldByTls(Sock *s)
{
    std::lock_guard<std::mutex> guard(s->mu);
    if (s->messages != nullptr)
    {
        return s->messages->given < s->messages->plain.size();
    }
#ifdef _WIN32
    if (s->sch != nullptr && (!s->sch->plain.empty() || (!s->sch->in.empty() && !s->sch->needMore)))
    {
        return true;
    }
#endif
    if (s->ssl != nullptr && SSL_pending(s->ssl) > 0)
    {
        return true;
    }
    return s->outer != nullptr && heldByTls(s->outer);
}

// nHeld: 1 if there is some of that (select's), else 0.
RexxMethod1(logical_t, socket_held, CSELF, cself)
{
    (void)context;
    Sock *s = (Sock *)cself;
    return s != nullptr && s->fd != BAD_SOCKET && heldByTls(s) ? 1 : 0;
}


/*----------------------------------------------------------------------------*/
/* TCPSocket                                                                  */
/*----------------------------------------------------------------------------*/

// A host's addresses are tried as RFC 8305 ("Happy Eyeballs") says, so that
// an address that does not answer (a broken IPv6 route, typically) neither
// spends the connectTimeout nor makes the program wait for the system's own
// timeout before the next one is tried: the families alternate, in the
// resolver's order (interleave); an attempt that has neither succeeded nor
// failed after ATTEMPT_DELAY_MS is left under way and the next address is
// tried as well; an attempt that fails makes the next one start at once;
// the first connection made wins, and the others are closed.
static const int ATTEMPT_DELAY_MS = 250;     // RFC 8305, section 5
// A name's IPv6 and IPv4 addresses are looked up at the same time; when the
// IPv4 ones come first, they wait this long for the IPv6 ones before they
// are tried (see connectLookups).
static const int RESOLUTION_DELAY_MS = 50;   // RFC 8305, section 3

// The addresses of each family in the resolver's order, the families
// alternating, the first address's family first (RFC 8305, section 4).
static void interleave(std::vector<struct sockaddr_storage> &addrs, std::vector<socklen_type> &lens)
{
    if (addrs.size() < 3)
    {
        return;
    }
    int first = addrs[0].ss_family;
    std::vector<size_t> same, other, order;
    for (size_t i = 0; i < addrs.size(); i++)
    {
        (addrs[i].ss_family == first ? same : other).push_back(i);
    }
    for (size_t i = 0; i < same.size() || i < other.size(); i++)
    {
        if (i < same.size())
        {
            order.push_back(same[i]);
        }
        if (i < other.size())
        {
            order.push_back(other[i]);
        }
    }
    std::vector<struct sockaddr_storage> a;
    std::vector<socklen_type> l;
    for (size_t i : order)
    {
        a.push_back(addrs[i]);
        l.push_back(lens[i]);
    }
    addrs.swap(a);
    lens.swap(l);
}

// A socket connected to itself: its own address and port are its peer's. TCP
// allows it (a "simultaneous open"), and it happens when nobody listens on
// the port and the system gives the connecting socket that very port as its
// own. NetBSD does, for a connection to ::1 and the port an IPv4 server has
// just been given (measured, Platforms: a TLSSocket to "localhost" made its
// handshake with itself, "unexpected message"); Linux now and then, for
// ports in its range. Such a connection is nobody's: connection refused.
static bool connectedToItself(sock_t fd)
{
    struct sockaddr_storage me, peer;
    socklen_type meLen = sizeof(me), peerLen = sizeof(peer);
    memset(&me, 0, sizeof(me));
    memset(&peer, 0, sizeof(peer));
    if (getsockname(fd, (struct sockaddr *)&me, &meLen) != 0 || getpeername(fd, (struct sockaddr *)&peer, &peerLen) != 0)
    {
        return false;
    }
    if (me.ss_family != peer.ss_family)
    {
        return false;
    }
    if (me.ss_family == AF_INET)
    {
        const struct sockaddr_in *a = (const struct sockaddr_in *)&me, *b = (const struct sockaddr_in *)&peer;
        return a->sin_port == b->sin_port && a->sin_addr.s_addr == b->sin_addr.s_addr;
    }
    if (me.ss_family == AF_INET6)
    {
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)&me, *b = (const struct sockaddr_in6 *)&peer;
        return a->sin6_port == b->sin6_port && memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr)) == 0;
    }
    return false;
}

static int accessError()
{
#ifdef _WIN32
    return WSAEACCES;
#else
    return EACCES;
#endif
}

static int timedOutError()
{
#ifdef _WIN32
    return WSAETIMEDOUT;
#else
    return ETIMEDOUT;
#endif
}

static int refusedError()
{
#ifdef _WIN32
    return WSAECONNREFUSED;
#else
    return ECONNREFUSED;
#endif
}

static int familyError()
{
#ifdef _WIN32
    return WSAEAFNOSUPPORT;
#else
    return EAFNOSUPPORT;
#endif
}

// P7: binds an attempt's socket to the client's local address and port, if
// any was given. 0, or the system's error.
static int bindLocalTo(const struct sockaddr_storage &local, int localFamily, int localPort, sock_t fd, int family,
                       bool stream)
{
    if (localFamily == 0 && localPort == 0)
    {
        return 0;
    }
    struct sockaddr_storage ss;
    socklen_type len;
    if (localFamily != 0)
    {
        ss = local;
    }
    else
    {
        memset(&ss, 0, sizeof(ss));                    // "any" of the family
        ss.ss_family = (unsigned short)family;
    }
    if (family == AF_INET)
    {
        ((struct sockaddr_in *)&ss)->sin_port = htons((unsigned short)localPort);
        len = sizeof(struct sockaddr_in);
    }
    else
    {
        ((struct sockaddr_in6 *)&ss)->sin6_port = htons((unsigned short)localPort);
        len = sizeof(struct sockaddr_in6);
    }
#ifndef _WIN32
    // A port given: one still in TIME_WAIT from an earlier connection may be
    // used again (Rony's P7). Not on Windows, where SO_REUSEADDR would let
    // the socket take a port another socket is bound to.
    if (stream && localPort != 0)            // a UDP socket would share a taken port
    {
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    }
#endif
    (void)stream;
    return bind(fd, (const struct sockaddr *)&ss, len) == 0 ? 0 : lastError();
}

static int bindLocal(Sock *s, sock_t fd, int family)
{
    return bindLocalTo(s->local, s->localFamily, s->localPort, fd, family, true);
}

// How far a failed attempt got: a host answered (3), no answer in time
// (2), no way to the host or its network (1), the rest (0).
static int connectRank(int e)
{
#ifdef _WIN32
    switch (e)
    {
        case WSAECONNREFUSED: case WSAECONNRESET: return 3;
        case WSAETIMEDOUT: return 2;
        case WSAEHOSTUNREACH: case WSAENETUNREACH: return 1;
        default: return 0;
    }
#else
    switch (e)
    {
        case ECONNREFUSED: case ECONNRESET: return 3;
        case ETIMEDOUT: return 2;
        case EHOSTUNREACH: case ENETUNREACH: return 1;
        default: return 0;
    }
#endif
}

// An address failed. When every address fails, the error reported is that
// of the attempt that got furthest, and of the first of those: not the
// last to fail, which depends on the order of the addresses, and that on
// the system's resolver (a host with both families, from a machine with no
// IPv6 route: "connection refused" on every system, not "network
// unreachable" on some).
static void connectFailed(Sock *s, int e)
{
    if (s->connectErr == 0 || connectRank(e) > connectRank(s->connectErr))
    {
        s->connectErr = e;
    }
}

// An attempt of the second round failed: by the host's answer (a refusal,
// a reset), as any other; or at once, by this system's own doing (OpenBSD's
// packet filter, which still has the state of the first attempt from the
// same port; a port taken meanwhile). That says nothing of the host, which
// did not answer the first time: the error is that timeout, and the refusal
// is added to it (Rony, 17/12/2026; connectError). With a connectTimeout,
// whatever the other addresses said before: where the second attempt can be
// made, and is not answered, the connect ends so too.
static void secondRefused(Sock *s, int e, bool hasDeadline)
{
    if (connectRank(e) == 3)
    {
        connectFailed(s, e);
        return;
    }
    s->retryErr = e;
    if (hasDeadline)
    {
        s->connectErr = timedOutError();
    }
    else
    {
        connectFailed(s, timedOutError());
    }
}

// The error of a connect of which every address failed.
static RexxArrayObject connectError(RexxMethodContext *context, Sock *s)
{
    int e = s->connectErr;
    if (s->retryErr == 0 || e != timedOutError())
    {
        return errorResult(context, e);
    }
    return errorArray(context, std::string(errInfo(e).text) + " (a second attempt from port "
                      + std::to_string(s->localPort) + " was refused at once: " + errorText(s->retryErr) + ")",
                      errInfo(e).name, e, systemText(e), "SOCKET");
}

// The attempts under way are given up, but for keep (the one that won).
static void endAttempts(Sock *s, sock_t keep = BAD_SOCKET)
{
    std::lock_guard<std::mutex> guard(s->mu);
    for (sock_t t : s->trying)
    {
        if (t != keep)
        {
            closesock(t);
        }
    }
    s->trying.clear();
}

// The lookups of a host to connect to: a name's, one for each family.
static HostLookup hostLookup(const char *host, const char *port)
{
    HostLookup h;
    Question q = addressQuestion(host, port, SOCK_STREAM, IPPROTO_TCP, AI_ADDRCONFIG, true);
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_NUMERICHOST;
    struct addrinfo *list = nullptr;
    if (q.badName != 0)
    {
        h.q[0] = q;                    // nothing to ask: see lookupStep
        return h;
    }
    if (getaddrinfo(q.host.c_str(), nullptr, &hints, &list) == 0)
    {
        freeaddrinfo(list);
        h.q[0] = q;                    // an address: nothing to split
        return h;
    }
    h.split = true;
    h.q[0] = q;
    h.q[0].family = AF_INET6;
    h.q[0].retryPlain = false;
    h.q[1] = h.q[0];
    h.q[1].family = AF_INET;
    h.q[2] = q;
    h.q[2].flags = q.flags & ~AI_ADDRCONFIG;
    h.q[2].retryPlain = false;
    return h;
}

// What getaddrinfo answers when AI_ADDRCONFIG may have hidden the addresses
// (see lookupRun).
static bool maybeHidden(int rc)
{
    return rc == EAI_NONAME || rc == EAI_AGAIN || rc == EAI_FAIL
#ifdef EAI_ADDRFAMILY
        || rc == EAI_ADDRFAMILY
#endif
        ;
}

// A name's lookup for each family has ended, neither with addresses, as if
// AI_ADDRCONFIG had hidden them: it is asked again without it (part 2).
static bool hiddenBoth(const HostLookup &h)
{
    return h.split && h.state[0] == 3 && h.state[1] == 3 && !h.hadAddr && maybeHidden(h.rc[0]) &&
           maybeHidden(h.rc[1]);
}

// An error that says something of the name, not of the family or the
// lookups' limit.
static bool definite(int rc)
{
    return rc != 0 && rc != LOOKUP_TIMED_OUT
#ifdef EAI_ADDRFAMILY
        && rc != EAI_ADDRFAMILY
#endif
        ;
}

// A host's addresses join those to be tried (s->addrs): before the
// addresses, not tried yet, of the hosts that come after it; in a second
// round (connectStep), at the end. Those of the host that are not tried
// yet (the other family's, looked up before) are taken out and come back
// with these, IPv6's first, the families alternating but in a list of
// hosts (RFC 8305, section 3: a family's addresses that come once the
// attempts have begun join them).
static void takeAddresses(Sock *s, size_t host, const std::vector<Found> &found)
{
    std::vector<struct sockaddr_storage> addrs;
    std::vector<socklen_type> lens;
    for (const Found &f : found)
    {
        addrs.push_back(f.addr);
        lens.push_back(f.len);
    }
    size_t at = s->addrs.size();
    if (s->retryFrom == 0)
    {
        std::vector<struct sockaddr_storage> before;
        std::vector<socklen_type> beforeLens;
        for (size_t j = s->nextAddr; j < s->addrs.size(); )
        {
            if (s->addrHost[j] == host)
            {
                before.push_back(s->addrs[j]);
                beforeLens.push_back(s->addrLens[j]);
                s->addrs.erase(s->addrs.begin() + j);
                s->addrLens.erase(s->addrLens.begin() + j);
                s->addrHost.erase(s->addrHost.begin() + j);
            }
            else
            {
                j++;
            }
        }
        if (!before.empty())
        {
            addrs.insert(addrs.end(), before.begin(), before.end());
            lens.insert(lens.end(), beforeLens.begin(), beforeLens.end());
            std::vector<struct sockaddr_storage> a;
            std::vector<socklen_type> l;
            for (int pass = 0; pass < 2; pass++)
            {
                for (size_t j = 0; j < addrs.size(); j++)
                {
                    if ((addrs[j].ss_family == AF_INET6) == (pass == 0))
                    {
                        a.push_back(addrs[j]);
                        l.push_back(lens[j]);
                    }
                }
            }
            addrs.swap(a);
            lens.swap(l);
        }
        at = s->addrs.size();
        for (size_t j = s->nextAddr; j < s->addrs.size(); j++)
        {
            if (s->addrHost[j] > host)
            {
                at = j;
                break;
            }
        }
    }
    if (!s->hostList)
    {
        interleave(addrs, lens);
    }
    s->addrs.insert(s->addrs.begin() + at, addrs.begin(), addrs.end());
    s->addrLens.insert(s->addrLens.begin() + at, lens.begin(), lens.end());
    s->addrHost.insert(s->addrHost.begin() + at, addrs.size(), host);
    s->hadAddr = true;
}

// The lookups of a connect (P21): the hosts' addresses, and the local
// address's, looked up at the same time, within the connect's deadline or,
// without one, the lookups' own limit. What has been answered is taken: a
// host's addresses join those to be tried (s->addrs), in the order of the
// hosts among those not tried yet, so that the attempts begin as soon as one
// host has addresses, and a host whose name servers do not answer does not
// use up the time of the others (Rony, 7/12/2026). No host's addresses are
// taken before the local address has its own.
// need false: only a look, no wait; NULLOBJECT, or "TIMEOUT", or the local
// address's error.
// need true (nothing to try and nothing under way): waits, a slice at most,
// until any of the lookups under way answers (lookupsEnded) or a resolution
// delay ends, and looks again. NULLOBJECT when there is an address to try,
// or when no lookup is under way any more and some host had addresses (they
// all failed: connectStep says how); else "AGAIN" and the seconds left,
// "TIMEOUT", or a lookup's error.
static RexxArrayObject connectLookups(RexxMethodContext *context, Sock *s, bool hasDeadline,
                                      Clock::time_point deadline, bool need)
{
    bool hasLimit = hasDeadline || s->hasLookupLimit;
    Clock::time_point limit = hasDeadline ? deadline : s->lookupLimit;
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        // Read before looking, so that a lookup that ends between the look
        // and the wait is not missed.
        unsigned long seen = lookupsEndedSoFar();
        // The earliest end of a host's resolution delay: no wait goes past it.
        bool hasWait = false;
        Clock::time_point waitEnd;
        bool pending = false;
        if (s->hasLocalQ && !s->localDone)
        {
            int st = lookupStep(s->localQ, false, hasLimit, limit, s->localA);
            if (st == 0)
            {
                return statusResult(context, "TIMEOUT");
            }
            if (st == 1)
            {
                if (s->localA->rc != 0 || s->localA->found.empty())
                {
                    // "local address <it>: unknown host", not the host's error
                    RexxArrayObject r = gaiErrorResult(context, s->localA->rc != 0 ? s->localA->rc : EAI_NONAME);
                    std::string text = std::string("local address ") + s->localName + ": " +
                        context->ObjectToStringValue(context->ArrayAt(r, 2));
                    context->ArrayPut(r, context->String(text.c_str(), text.size()), 2);
                    return r;
                }
                const Found &la = s->localA->found[0];
                memset(&s->local, 0, sizeof(s->local));
                memcpy(&s->local, &la.addr, la.len);
                s->localFamily = la.family;
                s->localA.reset();
                s->localDone = true;
            }
            else
            {
                pending = true;
            }
        }
        bool localReady = !s->hasLocalQ || s->localDone;
        for (size_t i = 0; i < s->hosts.size(); i++)
        {
            HostLookup &h = s->hosts[i];
            if (h.done)
            {
                continue;
            }
            int parts = h.split ? 3 : 1;
            for (int k = 0; k < parts; k++)
            {
                if (h.state[k] == 0 && (k < 2 || hiddenBoth(h)))
                {
                    h.state[k] = 1;    // part 2: neither family had addresses with AI_ADDRCONFIG
                }
                if (h.state[k] != 1)
                {
                    continue;
                }
                int st = lookupStep(h.q[k], false, hasLimit, limit, h.a[k]);
                if (st == 0 && hasDeadline)
                {
                    return statusResult(context, "TIMEOUT");
                }
                if (st == 0)
                {
                    // The lookups' own limit: this question is given up, the
                    // others, and the attempts under way, go on.
                    h.rc[k] = LOOKUP_TIMED_OUT;
                    h.a[k].reset();
                    h.state[k] = 3;
                }
                else if (st == 1)
                {
                    h.state[k] = 2;
                }
                else
                {
                    pending = true;
                }
            }
            if (!localReady)
            {
                pending = true;        // answered, taken once the local address is
                continue;
            }
            for (int k = 0; k < parts; k++)
            {
                if (h.state[k] != 2)
                {
                    continue;
                }
                if (k == 1 && h.state[0] == 1 && h.a[1]->rc == 0 && !h.a[1]->found.empty())
                {
                    // RFC 8305's resolution delay (section 3): IPv4's
                    // addresses wait a little for IPv6's, which are tried
                    // first; then they are tried, and IPv6's join them
                    // when they come. The delay is counted from IPv4's
                    // answer, not from when it is seen (Rony, 11/12/2026),
                    // and, for an answer kept from an earlier connect,
                    // from when this one asked (Rony, the same day: a
                    // kept answer had used the delay up before).
                    Clock::time_point now = Clock::now();
                    if (!h.waiting)
                    {
                        h.waiting = true;
                        int delay = testMs("OOSOCKETS_TEST_RESOLUTION_DELAY");
                        Clock::time_point answered = h.a[1]->doneAt;
                        if (answered == Clock::time_point() || answered > now)
                        {
                            answered = now;    // answered without a thread
                        }
                        if (answered < h.asked)
                        {
                            answered = h.asked;
                        }
                        h.waitEnd = answered + std::chrono::milliseconds(delay > 0 ? delay : RESOLUTION_DELAY_MS);
                    }
                    if (now < h.waitEnd)
                    {
                        if (!hasWait || h.waitEnd < waitEnd)
                        {
                            hasWait = true;
                            waitEnd = h.waitEnd;
                        }
                        pending = true;
                        continue;
                    }
                }
                const Lookup &a = *h.a[k];
                h.rc[k] = a.rc != 0 ? a.rc : (a.found.empty() ? EAI_NONAME : 0);
                if (h.rc[k] == 0)
                {
                    takeAddresses(s, i, a.found);
                    h.hadAddr = true;
                }
                h.a[k].reset();
                h.state[k] = 3;
            }
            bool ended = h.state[0] == 3 && (!h.split || (h.state[1] == 3 && (h.state[2] == 0 ? !hiddenBoth(h) :
                                                                              h.state[2] == 3)));
            if (!ended)
            {
                pending = true;
                continue;
            }
            h.done = true;
            if (!h.hadAddr)
            {
                // The error: part 2's, if it was asked; else the first
                // family's that is not "no such family" nor the lookups'
                // limit; else IPv4's.
                h.err = h.rc[0];
                if (h.split)
                {
                    h.err = h.rc[1];
                    if (h.state[2] == 3)
                    {
                        h.err = h.rc[2];
                    }
                    else if (!definite(h.rc[1]) && definite(h.rc[0]))
                    {
                        h.err = h.rc[0];
                    }
                }
            }
        }
        s->lookingUp = pending;
        if (!need || s->nextAddr < s->addrs.size())
        {
            return NULLOBJECT;
        }
        if (!pending)
        {
            break;
        }
        Clock::time_point now = Clock::now();
        if (hasDeadline && now >= deadline)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (now >= sliceEnd)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        Clock::time_point until = sliceEnd;
        if (hasWait && waitEnd < until)
        {
            until = waitEnd;
        }
        if (hasLimit && limit < until)
        {
            until = limit;
        }
        waitLookupEnded(seen, until);
    }
    if (s->hadAddr)
    {
        return NULLOBJECT;
    }
    // A list of servers to fall back on (Rony, 4/12/2026, R13): an entry
    // that cannot be looked up is skipped. Its error counts only when no
    // entry has an address: it comes after every connection error
    // (connectRank), and of the lookups the first entry's.
    int rc = EAI_NONAME;
    for (size_t i = 0; i < s->hosts.size(); i++)
    {
        if (s->hosts[i].err != 0)
        {
            rc = s->hosts[i].err;
            break;
        }
    }
    if (rc == LOOKUP_TIMED_OUT)
    {
        return statusResult(context, "TIMEOUT");
    }
    return gaiErrorResult(context, rc);
}

// While attempts are under way and lookups too, the lookups are looked at
// this often.
static const int LOOKUP_LOOK_MS = 20;

// One step of a connect, SLICE_MS at most: "OK" (the Sock has its socket),
// "AGAIN" and the seconds left, "TIMEOUT" (the deadline is for the whole
// connect, the lookups of its names included), or the error of the address
// that got furthest (connectFailed).
static RexxArrayObject connectStep(RexxMethodContext *context, Sock *s, double timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        // The addresses of the hosts whose lookups have ended meanwhile
        if (s->lookingUp)
        {
            RexxArrayObject r = connectLookups(context, s, hasDeadline, deadline, false);
            if (r != NULLOBJECT)       // the deadline, or the local address's lookup failed
            {
                endAttempts(s);
                return r;
            }
        }
        // The next address: at once if nothing is under way, else when the
        // last attempt has had its ATTEMPT_DELAY_MS.
        while (s->nextAddr < s->addrs.size() && (s->trying.empty() || Clock::now() >= s->nextStart))
        {
            // With a local port given (P7), one attempt at a time, since two
            // cannot both have the port: when its time is up, the attempt
            // under way is given up for the next address (the last one has
            // all the time left), and kept for a second round.
            if (s->localPort != 0 && !s->trying.empty())
            {
                endAttempts(s);
                if (s->retryFrom == 0)
                {
                    s->givenUp.push_back(s->tryingAddr);
                }
            }
            size_t i = s->nextAddr++;
            const struct sockaddr *sa = (const struct sockaddr *)&s->addrs[i];
            if (s->localFamily != 0 && sa->sa_family != s->localFamily)
            {
                connectFailed(s, familyError());       // the local address cannot reach it
                continue;
            }
            sock_t fd = socket(sa->sa_family, SOCK_STREAM, IPPROTO_TCP);
            if (fd == BAD_SOCKET)
            {
                connectFailed(s, lastError());
                continue;
            }
            prepareSocket(fd);
            int be = bindLocal(s, fd, sa->sa_family);
            bool second = s->retryFrom != 0;         // an attempt of the second round
            if (be == 0 && second && testMs("OOSOCKETS_TEST_SECOND_REFUSED") > 0)
            {
                be = accessError();                  // as OpenBSD's packet filter does (test builds only)
            }
            if (be != 0)
            {
                if (second)
                {
                    secondRefused(s, be, hasDeadline);
                }
                else
                {
                    connectFailed(s, be);
                }
                closesock(fd);
                continue;
            }
            setBlocking(fd, false);
            if (connect(fd, sa, s->addrLens[i]) == 0)
            {
                if (connectedToItself(fd))
                {
                    connectFailed(s, refusedError());
                    closesock(fd);
                    continue;
                }
                endAttempts(s);
                s->fd = fd;
                return statusResult(context, "OK");
            }
            int e = lastError();
            if (!inProgress(e))
            {
                if (second)
                {
                    secondRefused(s, e, hasDeadline);
                }
                else
                {
                    connectFailed(s, e);
                }
                closesock(fd);
                continue;
            }
            {
                std::lock_guard<std::mutex> guard(s->mu);
                s->trying.push_back(fd);
            }
            s->tryingAddr = i;
            s->nextStart = Clock::now() + std::chrono::milliseconds(ATTEMPT_DELAY_MS);
            if (s->retryFrom != 0)
            {
                // The second round: each address its share of the time
                // left (the last one all of it); without a deadline, until
                // it fails.
                size_t left = s->addrs.size() - i;
                if (hasDeadline)
                {
                    Clock::time_point now = Clock::now();
                    s->nextStart = now + (deadline - now) / (long long)left;
                }
                else
                {
                    s->nextStart = Clock::time_point::max();
                }
            }
        }
        if (s->trying.empty() && !s->givenUp.empty() && (!hasDeadline || Clock::now() < deadline))
        {
            // With a local port, the last address has failed, and some were
            // given up after their quarter of a second, perhaps only slow (a
            // far server, a satellite or mobile link): they are tried again,
            // one at a time, in the same order, with the time left (Rony,
            // 6/12/2026, P7's point 3). Only once.
            s->retryFrom = s->addrs.size();
            for (size_t g : s->givenUp)
            {
                struct sockaddr_storage again = s->addrs[g];
                socklen_type againLen = s->addrLens[g];
                s->addrs.push_back(again);
                s->addrLens.push_back(againLen);
            }
            s->givenUp.clear();
            continue;
        }
        if (s->trying.empty() && (s->lookingUp || !s->hadAddr))
        {
            // Nothing to try until a lookup ends: it is waited for. (No
            // host with an address, and no lookup under way: their error.)
            RexxArrayObject r = connectLookups(context, s, hasDeadline, deadline, true);
            if (r != NULLOBJECT)
            {
                return r;
            }
            continue;
        }
        if (s->trying.empty())
        {
            return connectError(context, s);                 // every address failed
        }

        // Wait for any of the attempts: until the slice ends, the deadline,
        // or the time to try the next address.
        Clock::time_point now = Clock::now();
        Clock::time_point until = sliceEnd;
        if (hasDeadline && deadline < until)
        {
            until = deadline;
        }
        if (s->nextAddr < s->addrs.size() && s->nextStart < until)
        {
            until = s->nextStart;
        }
        if (s->lookingUp && now + std::chrono::milliseconds(LOOKUP_LOOK_MS) < until)
        {
            until = now + std::chrono::milliseconds(LOOKUP_LOOK_MS);   // a lookup may end meanwhile
        }
        long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(until - now).count();
        if (until > now && ms < 1)
        {
            ms = 1;
        }
        if (ms < 0)
        {
            ms = 0;
        }
        std::vector<struct pollfd> p(s->trying.size());
        for (size_t i = 0; i < p.size(); i++)
        {
            p[i].fd = s->trying[i];
            p[i].events = POLLOUT;
            p[i].revents = 0;
        }
        int rc = pollsock(p.data(), (unsigned long)p.size(), (int)ms);
        if (rc < 0)
        {
            int e = lastError();
            if (interrupted(e))
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            endAttempts(s);
            return errorResult(context, e);
        }
        if (rc > 0)
        {
            bool failed = false;
            for (size_t i = 0; i < p.size(); i++)
            {
                if (p[i].revents == 0)
                {
                    continue;
                }
                int soerr = 0;
                socklen_type len = sizeof(soerr);
                if (getsockopt(p[i].fd, SOL_SOCKET, SO_ERROR, (char *)&soerr, &len) != 0)
                {
                    soerr = lastError();
                }
                if (soerr == 0)
                {
                    // No error: connected, if the socket has a peer (a
                    // system may wake the wait early, or report a failure
                    // without its error).
                    struct sockaddr_storage peer;
                    socklen_type peerLen = sizeof(peer);
                    if (getpeername(p[i].fd, (struct sockaddr *)&peer, &peerLen) != 0)
                    {
                        if ((p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) == 0)
                        {
                            continue;                        // still on its way
                        }
                        soerr = lastError();
                    }
                    else if (connectedToItself(p[i].fd))
                    {
                        soerr = refusedError();
                    }
                }
                if (soerr == 0)
                {
                    endAttempts(s, p[i].fd);                 // the first connection made wins
                    s->fd = p[i].fd;
                    return statusResult(context, "OK");
                }
                connectFailed(s, soerr);
                failed = true;
                std::lock_guard<std::mutex> guard(s->mu);
                closesock(p[i].fd);
                s->trying.erase(std::find(s->trying.begin(), s->trying.end(), p[i].fd));
            }
            if (failed)
            {
                s->nextStart = Clock::now();                 // the next address at once
            }
            continue;
        }
        now = Clock::now();
        if (hasDeadline && now >= deadline)
        {
            endAttempts(s);
            return statusResult(context, "TIMEOUT");
        }
        if (now >= sliceEnd)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
    }
}

// nConnect(host, port, timeout, list, localAddress, localPort, lookupLeft):
// timeout < 0 means none (the system's), and then the lookups alone have
// lookupLeft seconds, if not < 0 (Network~lookupTimeout). The Sock is made at once, without a socket;
// see connectStep. list 1 (a collection given as the host: oosockets.cls,
// TCPSocket's init): host is several hosts separated by blanks, whose
// addresses are tried in the order given. localAddress "" and localPort 0:
// the system's choice (P7); a localAddress that is a name: its first
// address, as a TCPServerSocket's. The names are looked up by connectStep,
// within the timeout (P21: connectLookups).
RexxMethod7(RexxArrayObject, socket_connect, CSTRING, host, CSTRING, port, double, timeout, int, list,
            CSTRING, localAddress, int, localPort, double, lookupLeft)
{
    Sock *s = new Sock(BAD_SOCKET);
    s->localPort = localPort;
    if (timeout < 0 && lookupLeft >= 0)
    {
        s->hasLookupLimit = true;
        s->lookupLimit = deadlineFrom(lookupLeft);
    }
    if (*localAddress != '\0')
    {
        s->hasLocalQ = true;
        s->localName = localAddress;
        s->localQ = addressQuestion(localAddress, nullptr, SOCK_STREAM, IPPROTO_TCP, AI_PASSIVE);
    }
    s->hostList = list != 0;
    if (list)
    {
        std::string all = host;
        size_t at = 0;
        while (at < all.size())
        {
            size_t end = all.find(' ', at);
            if (end == std::string::npos)
            {
                end = all.size();
            }
            if (end > at)
            {
                s->hosts.push_back(hostLookup(all.substr(at, end - at).c_str(), port));
            }
            at = end + 1;
        }
    }
    else
    {
        s->hosts.push_back(hostLookup(host, port));
    }
    s->lookingUp = true;
    setCself(context, s);
    return connectStep(context, s, timeout);
}

// nConnectMore(timeout): goes on with a connect that returned "AGAIN".
RexxMethod2(RexxArrayObject, socket_connect_more, CSELF, cself, double, timeout)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr)
    {
        return closedResult(context);
    }
    return connectStep(context, s, timeout);
}

// nAdopt(pointer): a socket that TCPServerSocket~accept made.
RexxMethod1(RexxObjectPtr, socket_adopt, POINTER, p)
{
    setCself(context, (Sock *)p);
    return NULLOBJECT;
}

// nRecv(max, timeout): up to max bytes, waiting at most timeout seconds
// (< 0: as long as it takes; 0: only what is already there); "AGAIN" and
// the seconds left after SLICE_MS. nPeek(max, timeout): the same, but the
// bytes stay where they are, for the next read (MSG_PEEK; over TLS,
// SSL_peek_ex or Schannel's decrypted bytes): P6.
static RexxArrayObject recvOrPeekStep(RexxMethodContext *context, Sock *s, size_t max, double timeout, bool peek)
{
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (max == 0)
    {
        max = 1;
    }
    if (isTls(s))
    {
        return tlsRecv(context, s, max, timeout, peek);
    }
    if (s->outer != nullptr)
    {
        return s->outer->messages != nullptr ? messageRecv(context, s->outer, max, timeout, peek)
                                             : tlsRecv(context, s->outer, max, timeout, peek);
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::vector<char> buf(max);
    Clock::time_point sliceEnd = sliceFromNow();
    for (;;)
    {
        sock_t fd = s->fd;
        if (fd == BAD_SOCKET)
        {
            return closedResult(context);
        }
        long n = (long)recv(fd, buf.data(), (int)max, peek ? MSG_PEEK : 0);
        if (n > 0)
        {
            return statusResult(context, "OK", context->NewString(buf.data(), (size_t)n));
        }
        if (n == 0)
        {
            return statusResult(context, "EOF");
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
            return errorResult(context, e);
        }
        int err = 0;
        int w = waitSlice(fd, POLLIN, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

// The same, but a wait that ended because this program closed the socket in
// another activity says so, over TLS too: the shutdown before the close wakes
// it with the end of the stream on macOS and the BSDs (measured, CI,
// 19/12/2026), and with other errors elsewhere.
static RexxArrayObject recvOrPeek(RexxMethodContext *context, Sock *s, size_t max, double timeout, bool peek)
{
    RexxArrayObject r = recvOrPeekStep(context, s, max, timeout, peek);
    if (s != nullptr && s->closing)
    {
        RexxObjectPtr status = context->ArrayAt(r, 1);
        if (status == NULLOBJECT || strcmp(context->ObjectToStringValue(status), "OK") != 0)
        {
            return closedResult(context);
        }
    }
    return r;
}

// leaveWrite(who), of SocketOutput: its write gate is free again if it is
// who's. leaveRead(who), of ReadGate: who's read is over, if it is counted.
// Native so that each is one clause for a HALT: it comes before or after, and
// who has left already can be told to leave again. Guarded, as the short
// sections that enter; setting the variable wakes the GUARD ON WHEN that waits.
RexxMethod1(RexxObjectPtr, gate_leave_write, RexxObjectPtr, who)
{
    if (context->GetObjectVariable("WRITING") == who)
    {
        context->SetObjectVariable("WRITING", context->False());
    }
    return NULLOBJECT;
}

RexxMethod1(RexxObjectPtr, gate_leave_read, RexxObjectPtr, who)
{
    if (context->GetObjectVariable("READER") == who)
    {
        context->SetObjectVariable("READER", context->False());
        return NULLOBJECT;
    }
    RexxObjectPtr sharers = context->GetObjectVariable("SHARERS");
    if (sharers != NULLOBJECT)
    {
        context->SendMessage1(sharers, "REMOVE", who);           // .nil if it is not there
        context->SetObjectVariable("SHARING", context->SendMessage0(sharers, "ITEMS"));
    }
    return NULLOBJECT;
}

RexxMethod3(RexxArrayObject, socket_recv, CSELF, cself, size_t, max, double, timeout)
{
    return recvOrPeek(context, (Sock *)cself, max, timeout, false);
}

RexxMethod3(RexxArrayObject, socket_peek, CSELF, cself, size_t, max, double, timeout)
{
    return recvOrPeek(context, (Sock *)cself, max, timeout, true);
}

// nSend(data, timeout, from): all of data after its first from bytes, or an
// error / timeout. The result has, after the status, how many bytes went out;
// "AGAIN", those, and the seconds left after SLICE_MS (to be called again
// for the rest: with a from, so that much data is not copied each time).
RexxMethod4(RexxArrayObject, socket_send, CSELF, cself, RexxStringObject, data, double, timeout, size_t, from)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    size_t left = context->StringLength(data);
    from = from < left ? from : left;
    const char *p = context->StringData(data) + from;
    left -= from;
    if (isTls(s))
    {
        return tlsSend(context, s, p, left, timeout);
    }
    if (s->outer != nullptr)
    {
        return s->outer->messages != nullptr ? messageSend(context, s->outer, p, left, timeout)
                                             : tlsSend(context, s->outer, p, left, timeout);
    }
    size_t sent = 0;
    Clock::time_point sliceEnd = sliceFromNow();
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    while (left > 0)
    {
        sock_t fd = s->fd;
        if (fd == BAD_SOCKET)
        {
            return closedResult(context);
        }
        int chunk = left > 0x40000000 ? 0x40000000 : (int)left;
        long n = (long)send(fd, p + sent, chunk, SEND_FLAGS);
        if (n >= 0)
        {
            sent += (size_t)n;
            left -= (size_t)n;
            if (left > 0 && Clock::now() >= sliceEnd)
            {
                return againSent(context, sent, secondsLeft(hasDeadline, deadline));
            }
            continue;
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
            return errorResult(context, e);
        }
        int err = 0;
        int w = waitSlice(fd, POLLOUT, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT", context->StringSize(sent));
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            return againSent(context, sent, secondsLeft(hasDeadline, deadline));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
    return statusResult(context, "OK", context->StringSize(sent));
}

// nNoDelay(value): TCP_NODELAY. value 1 or 0 sets it, -1 only asks.
// Returns "OK", 1 or 0 (the option as it is now).
RexxMethod2(RexxArrayObject, socket_nodelay, CSELF, cself, int, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (value >= 0)
    {
        int flag = value ? 1 : 0;
        std::lock_guard<std::mutex> guard(s->mu);
        s->noDelaySaid = true;               // see FirstAtOnce
        if (setsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, (const char *)&flag, sizeof(flag)) != 0)
        {
            return errorResult(context, lastError());
        }
    }
    int flag = 0;
    socklen_type len = sizeof(flag);
    if (getsockopt(s->fd, IPPROTO_TCP, TCP_NODELAY, (char *)&flag, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(flag ? 1 : 0));
}

// TCP's keep-alive probes start after this many seconds without traffic.
// 0, or the error (ENOPROTOOPT where the system has no way to set it for
// one socket).
static int setKeepIdle(sock_t fd, int seconds)
{
#if defined(_WIN32)
    if (seconds > 4294967)               // milliseconds in 32 bits, below
    {
        return WSAEINVAL;
    }
  #ifdef TCP_KEEPIDLE
    // Windows 10 1709 and later
    DWORD idle = (DWORD)seconds;
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, (const char *)&idle, sizeof(idle)) == 0)
    {
        return 0;
    }
  #endif
    // Before: idle time and interval together (the interval, Windows' usual
    // second); this also turns keep-alive on (socket_keep_option puts it back).
    struct tcp_keepalive ka;
    ka.onoff = 1;
    ka.keepalivetime = (u_long)seconds * 1000;
    ka.keepaliveinterval = 1000;
    DWORD bytes = 0;
    if (WSAIoctl(fd, SIO_KEEPALIVE_VALS, &ka, sizeof(ka), nullptr, 0, &bytes, nullptr, nullptr) == 0)
    {
        return 0;
    }
    return lastError();
#elif defined(__APPLE__) && defined(TCP_KEEPALIVE)
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, &seconds, sizeof(seconds)) == 0)
    {
        return 0;
    }
    return lastError();
#elif defined(TCP_KEEPIDLE)
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &seconds, sizeof(seconds)) == 0)
    {
        return 0;
    }
    return lastError();
#elif defined(TCP_KEEPALIVE_THRESHOLD)
    // Solaris and illumos before they had TCP_KEEPIDLE: milliseconds
    if (seconds > 2147483)
    {
        return EINVAL;
    }
    unsigned int ms = (unsigned int)seconds * 1000;
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE_THRESHOLD, &ms, sizeof(ms)) == 0)
    {
        return 0;
    }
    return lastError();
#else
    (void)fd;
    (void)seconds;
    return ENOPROTOOPT;                  // OpenBSD: for the whole system only
#endif
}

// nKeepAlive(value): SO_KEEPALIVE. value 1 or 0 sets it, -1 only asks.
// Returns "OK", 1 or 0 (the option as it is now).
RexxMethod2(RexxArrayObject, socket_keepalive, CSELF, cself, int, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (value >= 0)
    {
        int flag = value ? 1 : 0;
        if (setsockopt(s->fd, SOL_SOCKET, SO_KEEPALIVE, (const char *)&flag, sizeof(flag)) != 0)
        {
            return errorResult(context, lastError());
        }
    }
    int flag = 0;
    socklen_type len = sizeof(flag);
    if (getsockopt(s->fd, SOL_SOCKET, SO_KEEPALIVE, (char *)&flag, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(flag ? 1 : 0));
}

// nKeepOption(which, value): keep-alive's three numbers. which "D": the
// seconds without traffic before the first probe (setKeepIdle); "I": the
// seconds between two probes that get no answer (TCP_KEEPINTVL); "C": how
// many probes without an answer end the connection (TCP_KEEPCNT). "OK",
// or the error (ENOPROTOOPT where the system has no such option for one
// socket: OpenBSD; Windows before Windows 10 for the last two). None of
// them turns keep-alive on or off.
RexxMethod3(RexxArrayObject, socket_keep_option, CSELF, cself, CSTRING, which, int, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (which[0] == 'D' || which[0] == 'd')
    {
        // Windows' older way of setting it turns keep-alive on: as it was
        int flag = 0;
        socklen_type len = sizeof(flag);
        bool known = getsockopt(s->fd, SOL_SOCKET, SO_KEEPALIVE, (char *)&flag, &len) == 0;
        int err = setKeepIdle(s->fd, value);
        if (known)
        {
            setsockopt(s->fd, SOL_SOCKET, SO_KEEPALIVE, (const char *)&flag, sizeof(flag));
        }
        if (err != 0)
        {
            return errorResult(context, err);
        }
        return statusResult(context, "OK");
    }
    bool interval = which[0] == 'I' || which[0] == 'i';
    int option = -1;
    if (interval)
    {
#ifdef TCP_KEEPINTVL
        option = TCP_KEEPINTVL;
#endif
    }
    else
    {
#ifdef TCP_KEEPCNT
        option = TCP_KEEPCNT;
#endif
    }
    if (option == -1)
    {
#ifdef _WIN32
        return errorResult(context, WSAENOPROTOOPT);
#else
        return errorResult(context, ENOPROTOOPT);
#endif
    }
    if (setsockopt(s->fd, IPPROTO_TCP, option, (const char *)&value, sizeof(value)) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK");
}

// nLingerWait(timeout) (TCPSocket~close with linger set, after nShutdown):
// waits until the peer has closed its end too, which it does after it has
// read everything; what it still sends is read and dropped. "OK" (the end
// of the stream), "TIMEOUT", "AGAIN" and the seconds left, or an error
// (a reset: the peer did not take everything).
//
// Not SO_LINGER: what close does with it depends on the system (measured,
// probes/linger). Linux waits until everything is acknowledged, FreeBSD,
// NetBSD and macOS too if the socket blocks (macOS counts SO_LINGER's time
// in ticks), Solaris 11.4 does not wait, and Windows waits for the peer's
// close and, when the time is over, resets the connection, so that the peer
// loses what it has not read yet. This wait is the same everywhere, HALT
// interrupts it, and nothing is lost when its time is over.
//
// TLS: a peer that closes without reading our close_notify, as many do,
// answers it with a reset. Linux then still gives the end of the stream
// that came before the reset; Windows gives WSAECONNABORTED and drops it
// (measured, CI: test_tls_options). The reset cannot be told from that of a
// peer that died, so on a TLS connection it is taken as the peer's close.
RexxMethod2(RexxArrayObject, socket_linger_wait, CSELF, cself, double, timeout)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    char junk[16384];
    Clock::time_point sliceEnd = sliceFromNow();
    for (;;)
    {
        sock_t fd = s->fd;
        if (fd == BAD_SOCKET)
        {
            return closedResult(context);
        }
        long n = (long)recv(fd, junk, sizeof(junk), 0);
        if (n > 0)
        {
            if (Clock::now() >= sliceEnd)
            {
                return hasDeadline && Clock::now() >= deadline
                           ? statusResult(context, "TIMEOUT")
                           : statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            continue;
        }
        if (n == 0)
        {
            return statusResult(context, "OK");
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
#ifdef _WIN32
            bool reset = e == WSAECONNRESET || e == WSAECONNABORTED;
#else
            bool reset = e == ECONNRESET || e == ECONNABORTED;
#endif
            if (reset && (s->outer != nullptr || isTls(s)))
            {
                return statusResult(context, "OK");
            }
            return errorResult(context, e);
        }
        int err = 0;
        int w = waitSlice(fd, POLLIN, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

/*----------------------------------------------------------------------------*/
/* TCP's urgent data (P5)                                                     */
/*                                                                            */
/* One byte sent with MSG_OOB, which the peer reads apart from the stream     */
/* (readUrgent), or in it at its place (urgentInline: SO_OOBINLINE).          */
/* RFC 9293, 3.8.5: new applications should not use it; it is here for the   */
/* protocols that do (Telnet, FTP's ABOR). Not with TLS: the byte would go    */
/* past it.                                                                   */
/*----------------------------------------------------------------------------*/

static RexxArrayObject notWithTls(RexxMethodContext *context)
{
    return errorArray(context, "urgent data would go past TLS", "EOPNOTSUPP",
#ifdef _WIN32
                      WSAEOPNOTSUPP,
#else
                      EOPNOTSUPP,
#endif
                      "", "TLS");
}

static bool hasTls(Sock *s)
{
    return s->ssl != nullptr || TLS_BY_SCHANNEL(s) || s->outer != nullptr;
}

// nSendUrgent(byte, timeout): "OK"; "AGAIN" and the seconds left; "TIMEOUT";
// or an error.
RexxMethod3(RexxArrayObject, socket_send_urgent, CSELF, cself, RexxStringObject, data, double, timeout)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (hasTls(s))
    {
        return notWithTls(context);
    }
    const char *b = context->StringData(data);
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    for (;;)
    {
        long n = (long)send(s->fd, b, 1, MSG_OOB | SEND_FLAGS);
        if (n == 1)
        {
            return statusResult(context, "OK");
        }
        int e = lastError();
        if (!wouldBlock(e) && !interrupted(e))
        {
            return errorResult(context, e);
        }
        if (interrupted(e))
        {
            continue;
        }
        // the send buffer is full: wait until it takes more, a slice at most
        int ms = msLeft(hasDeadline, deadline);
        if (ms == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (ms < 0 || ms > SLICE_MS)
        {
            ms = SLICE_MS;
        }
        struct pollfd p;
        p.fd = s->fd;
        p.events = POLLOUT;
        p.revents = 0;
        int rc = pollsock(&p, 1, ms);
        if (rc == 0)
        {
            if (hasDeadline && Clock::now() >= deadline)
            {
                return statusResult(context, "TIMEOUT");
            }
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
    }
}

// nReadUrgent: "OK" and the urgent byte; "NONE" when none waits (or it is
// read in the stream, with urgentInline); or an error. Never waits.
RexxMethod1(RexxArrayObject, socket_read_urgent, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (hasTls(s))
    {
        return notWithTls(context);
    }
    char b = 0;
    long n = (long)recv(s->fd, &b, 1, MSG_OOB);
    if (n == 1)
    {
        return statusResult(context, "OK", context->String(&b, 1));
    }
    if (n == 0)
    {
        return statusResult(context, "NONE");
    }
    int e = lastError();
#ifdef _WIN32
    if (e == WSAEINVAL || e == WSAEWOULDBLOCK)
#else
    if (e == EINVAL || e == EAGAIN || e == EWOULDBLOCK)
#endif
    {
        // none waits; or it is announced and not here yet; or it comes in the stream
        return statusResult(context, "NONE");
    }
    return errorResult(context, e);
}

// nAtMark: "OK" and 1 when the system's next byte to read is at the urgent
// mark (SIOCATMARK), else 0; or an error. On Windows, SIOCATMARK says
// whether urgent data waits to be read: 1 when it does.
RexxMethod1(RexxArrayObject, socket_at_mark, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (hasTls(s))
    {
        return notWithTls(context);
    }
#ifdef _WIN32
    u_long v = 0;
    if (ioctlsocket(s->fd, SIOCATMARK, &v) != 0)
    {
        return errorResult(context, lastError());
    }
    bool at = v == 0;                    // Winsock: TRUE, no urgent data waits
#else
    int v = 0;
    if (ioctl(s->fd, SIOCATMARK, &v) != 0)
    {
        return errorResult(context, lastError());
    }
    bool at = v != 0;
#endif
    return statusResult(context, "OK", context->WholeNumber(at ? 1 : 0));
}

// nUrgentInline(value): value 0 or 1 sets SO_OOBINLINE, -1 only reads it.
// "OK" and 0 or 1, or an error.
RexxMethod2(RexxArrayObject, socket_urgent_inline, CSELF, cself, int, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (value >= 0)
    {
        int flag = value ? 1 : 0;
        if (setsockopt(s->fd, SOL_SOCKET, SO_OOBINLINE, (const char *)&flag, sizeof(flag)) != 0)
        {
            return errorResult(context, lastError());
        }
    }
    int flag = 0;
    socklen_type len = sizeof(flag);
    if (getsockopt(s->fd, SOL_SOCKET, SO_OOBINLINE, (char *)&flag, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(flag ? 1 : 0));
}

// nAbort (TCPSocket~abort): the connection is reset; see closeSock.
RexxMethod1(RexxObjectPtr, socket_abort, CSELF, cself)
{
    (void)context;
    closeSock((Sock *)cself, CLOSE_ABORT);
    return NULLOBJECT;
}

// nBufferSize(which, bytes): SO_RCVBUF ("R") or SO_SNDBUF ("S") of a
// TCPSocket, a TCPServerSocket or a UDPSocket. bytes > 0 sets it, -1 only asks.
// Returns "OK" and the size the system says the buffer has now (not always
// what was asked for: Linux doubles it, and every system has its limits).
RexxMethod3(RexxArrayObject, sock_buffer_size, CSELF, cself, CSTRING, which, int, bytes)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    int option = (which[0] == 'S' || which[0] == 's') ? SO_SNDBUF : SO_RCVBUF;
    if (bytes > 0)
    {
        if (setsockopt(s->fd, SOL_SOCKET, option, (const char *)&bytes, sizeof(bytes)) != 0)
        {
            return errorResult(context, lastError());
        }
        // a MulticastSocket's other socket (see "MulticastSocket"), as far as it goes
        sock_t helper = s->helper;
        if (helper != BAD_SOCKET)
        {
            setsockopt(helper, SOL_SOCKET, option, (const char *)&bytes, sizeof(bytes));
        }
        // a TCPServerSocket's other addresses (P15), or a UDPSocket's, as
        // far as they go
        for (sock_t l : s->listeners)
        {
            if (l != BAD_SOCKET)
            {
                setsockopt(l, SOL_SOCKET, option, (const char *)&bytes, sizeof(bytes));
            }
        }
        // a TCPServerSocket's: see server_accept
        (option == SO_SNDBUF ? s->sndSize : s->rcvSize) = bytes;
    }
    int size = 0;
    socklen_type len = sizeof(size);
    if (getsockopt(s->fd, SOL_SOCKET, option, (char *)&size, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(size));
}

/*----------------------------------------------------------------------------*/
/* option: the system's socket options by name                                */
/*----------------------------------------------------------------------------*/

// The options option(name [, value]) reaches (TCPSocket, TCPServerSocket and
// UDPSocket), by the names the systems give them. Each is compiled in where
// the system's headers have it; whether the system then takes it for a given
// socket is the system's business (its error is reported).
enum OptKind
{
    OPT_BOOL,        // 1 or 0
    OPT_INT,         // a whole number
    OPT_BOOL_GET,    // 1 or 0, cannot be set
    OPT_INT_GET,     // a whole number, cannot be set
    OPT_TYPE,        // SO_TYPE: STREAM, DGRAM or RAW, cannot be set
    OPT_ERROR,       // SO_ERROR: 0 or the error's name, cannot be set
    OPT_TOS,         // IP_TOS and IPV6_TCLASS: one, by the socket's family
    OPT_HOPS,        // IP_TTL and IPV6_UNICAST_HOPS: the same
    OPT_KEEPIDLE,    // TCP_KEEPIDLE: its name and unit differ (setKeepIdle)
    OPT_REXX         // answered by oosockets.cls (its attributes), not here
};

struct OptInfo
{
    const char *name;
    int level;
    int option;
    OptKind kind;
};

// An option of the table that this system's headers do not have.
static const int NO_OPTION = -0x7fffffff;

#ifdef IPV6_UNICAST_HOPS
  #define OO_IPV6_UNICAST_HOPS IPV6_UNICAST_HOPS
#else
  #define OO_IPV6_UNICAST_HOPS NO_OPTION
#endif
#ifdef IPV6_TCLASS
  #define OO_IPV6_TCLASS IPV6_TCLASS
#else
  #define OO_IPV6_TCLASS NO_OPTION
#endif
#ifdef IPV6_V6ONLY
  #define OO_IPV6_V6ONLY IPV6_V6ONLY
#else
  #define OO_IPV6_V6ONLY NO_OPTION
#endif
#ifdef IP_TOS
  #define OO_IP_TOS IP_TOS
#else
  #define OO_IP_TOS NO_OPTION
#endif
#ifdef IP_TTL
  #define OO_IP_TTL IP_TTL
#else
  #define OO_IP_TTL NO_OPTION
#endif
#ifdef SO_BROADCAST
  #define OO_SO_BROADCAST SO_BROADCAST
#else
  #define OO_SO_BROADCAST NO_OPTION
#endif
#ifdef SO_DEBUG
  #define OO_SO_DEBUG SO_DEBUG
#else
  #define OO_SO_DEBUG NO_OPTION
#endif
#ifdef SO_DONTROUTE
  #define OO_SO_DONTROUTE SO_DONTROUTE
#else
  #define OO_SO_DONTROUTE NO_OPTION
#endif
#ifdef SO_ERROR
  #define OO_SO_ERROR SO_ERROR
#else
  #define OO_SO_ERROR NO_OPTION
#endif
#ifdef SO_KEEPALIVE
  #define OO_SO_KEEPALIVE SO_KEEPALIVE
#else
  #define OO_SO_KEEPALIVE NO_OPTION
#endif
#ifdef SO_OOBINLINE
  #define OO_SO_OOBINLINE SO_OOBINLINE
#else
  #define OO_SO_OOBINLINE NO_OPTION
#endif
#ifdef SO_RCVBUF
  #define OO_SO_RCVBUF SO_RCVBUF
#else
  #define OO_SO_RCVBUF NO_OPTION
#endif
#ifdef SO_RCVLOWAT
  #define OO_SO_RCVLOWAT SO_RCVLOWAT
#else
  #define OO_SO_RCVLOWAT NO_OPTION
#endif
#ifdef SO_REUSEADDR
  #define OO_SO_REUSEADDR SO_REUSEADDR
#else
  #define OO_SO_REUSEADDR NO_OPTION
#endif
#ifdef SO_REUSEPORT
  #define OO_SO_REUSEPORT SO_REUSEPORT
#else
  #define OO_SO_REUSEPORT NO_OPTION
#endif
#ifdef SO_SNDBUF
  #define OO_SO_SNDBUF SO_SNDBUF
#else
  #define OO_SO_SNDBUF NO_OPTION
#endif
#ifdef SO_SNDLOWAT
  #define OO_SO_SNDLOWAT SO_SNDLOWAT
#else
  #define OO_SO_SNDLOWAT NO_OPTION
#endif
#ifdef SO_TYPE
  #define OO_SO_TYPE SO_TYPE
#else
  #define OO_SO_TYPE NO_OPTION
#endif
#ifdef SO_USELOOPBACK
  #define OO_SO_USELOOPBACK SO_USELOOPBACK
#else
  #define OO_SO_USELOOPBACK NO_OPTION
#endif
#ifdef TCP_KEEPCNT
  #define OO_TCP_KEEPCNT TCP_KEEPCNT
#else
  #define OO_TCP_KEEPCNT NO_OPTION
#endif
#ifdef TCP_KEEPINTVL
  #define OO_TCP_KEEPINTVL TCP_KEEPINTVL
#else
  #define OO_TCP_KEEPINTVL NO_OPTION
#endif
#ifdef TCP_NODELAY
  #define OO_TCP_NODELAY TCP_NODELAY
#else
  #define OO_TCP_NODELAY NO_OPTION
#endif
#if defined(_WIN32) || defined(TCP_KEEPIDLE) || defined(TCP_KEEPALIVE) || defined(TCP_KEEPALIVE_THRESHOLD)
  #define OO_TCP_KEEPIDLE 0
#else
  #define OO_TCP_KEEPIDLE NO_OPTION
#endif

// Every name ooSockets knows, the same on every system (the union of what
// the systems have), in the order of the names: a program that names one
// of them is right everywhere, and where the system has no such option
// (NO_OPTION here, or the system says so) that is the system's refusal,
// ENOPROTOOPT, not the program's mistake.
static const OptInfo optionTable[] =
{
    {"IPV6_TCLASS",     0,            0,                  OPT_TOS},
    {"IPV6_UNICAST_HOPS", 0,          0,                  OPT_HOPS},
    {"IPV6_V6ONLY",     IPPROTO_IPV6, OO_IPV6_V6ONLY,     OPT_BOOL_GET},
    {"IP_TOS",          0,            0,                  OPT_TOS},
    {"IP_TTL",          0,            0,                  OPT_HOPS},
    {"SO_BROADCAST",    SOL_SOCKET,   OO_SO_BROADCAST,    OPT_BOOL},
    {"SO_DEBUG",        SOL_SOCKET,   OO_SO_DEBUG,        OPT_BOOL},
    {"SO_DONTROUTE",    SOL_SOCKET,   OO_SO_DONTROUTE,    OPT_BOOL},
    {"SO_ERROR",        SOL_SOCKET,   OO_SO_ERROR,        OPT_ERROR},
    {"SO_KEEPALIVE",    SOL_SOCKET,   OO_SO_KEEPALIVE,    OPT_BOOL},
    {"SO_LINGER",       0,            0,                  OPT_REXX},
    {"SO_OOBINLINE",    SOL_SOCKET,   OO_SO_OOBINLINE,    OPT_BOOL},
    {"SO_RCVBUF",       SOL_SOCKET,   OO_SO_RCVBUF,       OPT_INT},
    {"SO_RCVLOWAT",     SOL_SOCKET,   OO_SO_RCVLOWAT,     OPT_INT},
    {"SO_RCVTIMEO",     0,            0,                  OPT_REXX},
    {"SO_REUSEADDR",    0,            0,                  OPT_REXX},
    {"SO_REUSEPORT",    0,            0,                  OPT_REXX},
    {"SO_SNDBUF",       SOL_SOCKET,   OO_SO_SNDBUF,       OPT_INT},
    {"SO_SNDLOWAT",     SOL_SOCKET,   OO_SO_SNDLOWAT,     OPT_INT},
    {"SO_SNDTIMEO",     0,            0,                  OPT_REXX},
    {"SO_TYPE",         SOL_SOCKET,   OO_SO_TYPE,         OPT_TYPE},
    {"SO_USELOOPBACK",  SOL_SOCKET,   OO_SO_USELOOPBACK,  OPT_BOOL},
    {"TCP_KEEPCNT",     IPPROTO_TCP,  OO_TCP_KEEPCNT,     OPT_INT},
    {"TCP_KEEPIDLE",    IPPROTO_TCP,  OO_TCP_KEEPIDLE,    OPT_KEEPIDLE},
    {"TCP_KEEPINTVL",   IPPROTO_TCP,  OO_TCP_KEEPINTVL,   OPT_INT},
    {"TCP_NODELAY",     IPPROTO_TCP,  OO_TCP_NODELAY,     OPT_BOOL},
};

static const OptInfo *findOption(const char *name)
{
    for (const OptInfo &o : optionTable)
    {
        if (strcmp(o.name, name) == 0)
        {
            return &o;
        }
    }
    return nullptr;
}

// The seconds before the first keep-alive probe, as the system has them.
static int getKeepIdle(sock_t fd, int *seconds)
{
    int value = 0;
    socklen_type len = sizeof(value);
#if defined(__APPLE__) && defined(TCP_KEEPALIVE)
    if (getsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE, (char *)&value, &len) != 0)
    {
        return lastError();
    }
#elif defined(TCP_KEEPIDLE)
    if (getsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, (char *)&value, &len) != 0)
    {
        return lastError();
    }
#elif defined(TCP_KEEPALIVE_THRESHOLD)
    if (getsockopt(fd, IPPROTO_TCP, TCP_KEEPALIVE_THRESHOLD, (char *)&value, &len) != 0)
    {
        return lastError();
    }
    value /= 1000;
#else
    (void)fd;
    (void)len;
  #ifdef _WIN32
    return WSAENOPROTOOPT;
  #else
    return ENOPROTOOPT;
  #endif
#endif
    *seconds = value;
    return 0;
}

// IP_TOS and IPV6_TCLASS are one option, and so are IP_TTL and
// IPV6_UNICAST_HOPS: which of the two a socket has depends on its family,
// and that on the order of the resolver's addresses, which differs between
// systems. Either name is the one of the socket's family; set, also the
// other where the system takes it (an IPv6 socket that carries IPv4, with
// mapped addresses, marks its packets by IPv4's).
struct OptPair
{
    int level;
    int option;
};

static void optionPairs(OptKind kind, sock_t fd, bool named6, OptPair &first, OptPair &second)
{
    OptPair v4 = {IPPROTO_IP, kind == OPT_TOS ? OO_IP_TOS : OO_IP_TTL};
    OptPair v6 = {IPPROTO_IPV6, kind == OPT_TOS ? OO_IPV6_TCLASS : OO_IPV6_UNICAST_HOPS};
    struct sockaddr_storage me;
    socklen_type meLen = sizeof(me);
    bool is6 = named6;                       // a socket with no address yet: as named
    if (fd != BAD_SOCKET && getsockname(fd, (struct sockaddr *)&me, &meLen) == 0 &&
        (me.ss_family == AF_INET || me.ss_family == AF_INET6))
    {
        is6 = me.ss_family == AF_INET6;
    }
    first = is6 ? v6 : v4;
    second = is6 ? v4 : v6;
}

static int getPair(sock_t fd, const OptPair &p, int *value)
{
    if (p.option == NO_OPTION)
    {
#ifdef _WIN32
        return WSAENOPROTOOPT;
#else
        return ENOPROTOOPT;
#endif
    }
    socklen_type len = sizeof(*value);
    return getsockopt(fd, p.level, p.option, (char *)value, &len) == 0 ? 0 : lastError();
}

static int setPair(sock_t fd, const OptPair &p, int value)
{
    if (p.option == NO_OPTION)
    {
#ifdef _WIN32
        return WSAENOPROTOOPT;
#else
        return ENOPROTOOPT;
#endif
    }
    return setsockopt(fd, p.level, p.option, (const char *)&value, sizeof(value)) == 0 ? 0 : lastError();
}

// nOptions(kind, first) (the classes' options, kind "TCP", "UDP" or
// "MULTICAST"): a
// StringTable of every name of the table, the same on every system, with
// the value the system gives the option of a new socket of that kind:
// asked, at every call, of a scratch socket over IPv4 and one over IPv6,
// and taken from the first that answers, first "IPv4" or "IPv6" (a socket
// made without an address is IPv6's, where there is IPv6: its
// IPV6_UNICAST_HOPS is -1 on macOS and NetBSD, and 60 on Solaris, where
// IPv4's IP_TTL is 64). .nil: no socket of this kind on
// this system (as it is configured) answers (TCP_NODELAY on UDP). The headers alone do not say: Windows'
// define SO_RCVLOWAT, which it does not have, and an older Windows 10 has
// not the keep-alive options its SDK names. The names oosockets.cls
// answers, SO_TYPE and SO_ERROR are .nil here: oosockets.cls sets them.
static void datagramBuffers(sock_t fd);

RexxMethod2(RexxObjectPtr, socket_options, CSTRING, kind, CSTRING, first)
{
    bool multicast = strcmp(kind, "MULTICAST") == 0;
    bool unixDgram = strcmp(kind, "UNIXDGRAM") == 0;       // P16's rest: UnixDatagramSocket
    bool unixDomain = strcmp(kind, "UNIX") == 0 || unixDgram;   // P16: one socket, of AF_UNIX
    int type = (strcmp(kind, "TCP") == 0 || unixDomain) && !unixDgram ? SOCK_STREAM : SOCK_DGRAM;
    bool six = strcmp(first, "IPv6") == 0;
    sock_t scratch[2];
    scratch[0] = socket(unixDomain ? AF_UNIX : six ? AF_INET6 : AF_INET, type, 0);
    scratch[1] = unixDomain ? BAD_SOCKET : socket(six ? AF_INET : AF_INET6, type, 0);
    for (sock_t fd : scratch)
    {
        if (fd != BAD_SOCKET && type == SOCK_DGRAM && !unixDomain)
        {
            datagramBuffers(fd);          // as every UDP socket of ours
        }
    }
    // A socket made without an address takes IPv6 and IPv4 (server_listen,
    // openDatagram), except where a datagram socket on every address is split
    // in two (MCAST_SPLIT: a MulticastSocket, and since P26 a UDPSocket and a
    // DTLSServerSocket).
    if (six && !unixDomain && scratch[0] != BAD_SOCKET)
    {
        int only6 = 0;
#ifdef MCAST_SPLIT
        only6 = type == SOCK_DGRAM ? 1 : 0;
        (void)multicast;
#else
        (void)multicast;
#endif
        setsockopt(scratch[0], IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&only6, sizeof(only6));
    }
    RexxStringTableObject all = context->NewStringTable();
    for (const OptInfo &o : optionTable)
    {
        RexxObjectPtr value = context->Nil();
        if (o.kind != OPT_REXX && o.kind != OPT_TYPE && o.kind != OPT_ERROR && o.option != NO_OPTION)
        {
            for (sock_t fd : scratch)
            {
                if (fd == BAD_SOCKET)
                {
                    continue;
                }
                int now = 0;
                bool read;
                if (o.kind == OPT_KEEPIDLE)
                {
                    read = getKeepIdle(fd, &now) == 0;
                }
                else if (o.kind == OPT_TOS || o.kind == OPT_HOPS)
                {
                    OptPair first, second;
                    optionPairs(o.kind, fd, false, first, second);
                    read = getPair(fd, first, &now) == 0 || getPair(fd, second, &now) == 0;
                }
                else
                {
                    socklen_type len = sizeof(now);
                    read = getsockopt(fd, o.level, o.option, (char *)&now, &len) == 0;
                }
                if (read)
                {
                    if (o.kind == OPT_BOOL || o.kind == OPT_BOOL_GET)
                    {
                        now = now ? 1 : 0;
                    }
                    value = context->WholeNumber(now);
                    break;
                }
            }
        }
        context->StringTablePut(all, value, o.name);
    }
    for (sock_t fd : scratch)
    {
        if (fd != BAD_SOCKET)
        {
            closesock(fd);
        }
    }
    return (RexxObjectPtr)all;
}

// nOption(name, set, value): one option of the table, of the socket of a
// TCPSocket, a TCPServerSocket or a UDPSocket (sock_option), of a DTLSSocket or a
// DTLSServerSocket (dtls_option). set 1: value is set first. Returns
// "OK" and the value the system says the option has now; "UNKNOWN" (no such
// name), "REXX" (oosockets.cls answers it), "READONLY" (it cannot be set),
// "BOOLEAN" (it takes 1 or 0 only), "MISSING" and ENOPROTOOPT's number (a
// name of the table this system has no option for), or the system's error.
static RexxArrayObject optionOf(RexxMethodContext *context, sock_t fd, CSTRING name, int set, int value)
{
    const OptInfo *o = findOption(name);
    if (o == nullptr)
    {
        return statusResult(context, "UNKNOWN");
    }
    if (o->kind == OPT_REXX)
    {
        return statusResult(context, "REXX");
    }
    if (set && (o->kind == OPT_BOOL_GET || o->kind == OPT_INT_GET || o->kind == OPT_TYPE || o->kind == OPT_ERROR))
    {
        return statusResult(context, "READONLY");
    }
    if (set && o->kind == OPT_BOOL && value != 0 && value != 1)
    {
        return statusResult(context, "BOOLEAN");
    }
    if (o->option == NO_OPTION)
    {
#ifdef _WIN32
        return statusResult(context, "MISSING", context->WholeNumber(WSAENOPROTOOPT));
#else
        return statusResult(context, "MISSING", context->WholeNumber(ENOPROTOOPT));
#endif
    }
    if (fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (o->kind == OPT_KEEPIDLE)
    {
        if (set)
        {
            // Windows' older way of setting it turns keep-alive on: as it was
            int flag = 0;
            socklen_type flagLen = sizeof(flag);
            bool known = getsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, (char *)&flag, &flagLen) == 0;
            int err = setKeepIdle(fd, value);
            if (known)
            {
                setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, (const char *)&flag, sizeof(flag));
            }
            if (err != 0)
            {
                return errorResult(context, err);
            }
        }
        int seconds = 0;
        int err = getKeepIdle(fd, &seconds);
        if (err != 0)
        {
            if (set)
            {
                return statusResult(context, "OK", context->WholeNumber(value));   // set, and cannot be read
            }
            return errorResult(context, err);
        }
        return statusResult(context, "OK", context->WholeNumber(seconds));
    }
    if (o->kind == OPT_TOS || o->kind == OPT_HOPS)
    {
        OptPair first, second;
        optionPairs(o->kind, fd, strncmp(o->name, "IPV6_", 5) == 0, first, second);
        if (set)
        {
            int err = setPair(fd, first, value);
            if (setPair(fd, second, value) != 0 && err != 0)
            {
                return errorResult(context, err);        // neither: the error of the socket's own
            }
        }
        int now = 0;
        int err = getPair(fd, first, &now);
        if (err != 0 && getPair(fd, second, &now) != 0)
        {
            return errorResult(context, err);
        }
        return statusResult(context, "OK", context->WholeNumber(now));
    }
    if (set)
    {
        int v = value;
        if (setsockopt(fd, o->level, o->option, (const char *)&v, sizeof(v)) != 0)
        {
            return errorResult(context, lastError());
        }
    }
    int now = 0;
    socklen_type len = sizeof(now);
    if (getsockopt(fd, o->level, o->option, (char *)&now, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    if (o->kind == OPT_TYPE)
    {
        const char *type = now == SOCK_STREAM ? "STREAM" : now == SOCK_DGRAM ? "DGRAM" : now == SOCK_RAW ? "RAW" : "";
        if (type[0] == '\0')
        {
            return statusResult(context, "OK", context->WholeNumber(now));
        }
        return statusResult(context, "OK", context->String(type));
    }
    if (o->kind == OPT_ERROR && now != 0)
    {
        // by its name, the same on every system (ECONNREFUSED is 111, 61 or 10061)
        ErrInfo e = errInfo(now);
        if (e.name != nullptr && e.name[0] != '\0')
        {
            return statusResult(context, "OK", context->String(e.name));
        }
    }
    if (o->kind == OPT_BOOL || o->kind == OPT_BOOL_GET)
    {
        now = now ? 1 : 0;
    }
    return statusResult(context, "OK", context->WholeNumber(now));
}

RexxMethod4(RexxArrayObject, sock_option, CSELF, cself, CSTRING, name, int, set, int, value)
{
    Sock *s = (Sock *)cself;
    if (s != nullptr && set && strcmp(name, "TCP_NODELAY") == 0)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        s->noDelaySaid = true;                   // see FirstAtOnce
    }
    RexxArrayObject r = optionOf(context, s == nullptr ? BAD_SOCKET : s->fd, name, set, value);
    // A TCPServerSocket, or a UDPSocket, on a name's several addresses
    // (P15), or a UDPSocket on every address that is two (MCAST_SPLIT: its
    // helper): what is set on the first is set on the others, as far as they
    // take it (an option of IPv6's on a socket of IPv4); the first's answer is
    // the answer.
    if (set && s != nullptr && s->fd != BAD_SOCKET && (!s->listeners.empty() || s->helper != BAD_SOCKET)
        && strcmp(context->ObjectToStringValue(context->ArrayAt(r, 1)), "OK") == 0)
    {
        for (sock_t l : s->listeners)
        {
            if (l != BAD_SOCKET)
            {
                optionOf(context, l, name, set, value);
            }
        }
        if (s->helper != BAD_SOCKET)
        {
            optionOf(context, s->helper, name, set, value);
        }
    }
    return r;
}

// nShutdown: no more output (the peer reads end of stream).
RexxMethod1(RexxArrayObject, socket_shutdown, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (isTls(s))
    {
        // close_notify first: the peer reads the end of the stream from TLS.
        std::lock_guard<std::mutex> guard(s->mu);
#ifdef _WIN32
        if (s->sch != nullptr)
        {
            schSayGoodbye(s, s->sch);
        }
        else
#endif
        {
            ERR_clear_error();
            SSL_shutdown(s->ssl);
            ERR_clear_error();
        }
    }
    if (s->outer != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->mu);
        outerGoodbye(s);
    }
#ifdef _WIN32
    int rc = shutdown(s->fd, SD_SEND);
    {
        std::lock_guard<std::mutex> guard(s->mu);
        if (s->sch != nullptr)
        {
            s->sch->out.clear();         // nothing more can go: reading must not try
        }
        if (s->outer != nullptr)
        {
            std::lock_guard<std::mutex> outer(s->outer->mu);
            if (s->outer->sch != nullptr)
            {
                s->outer->sch->out.clear();
            }
        }
    }
#else
    int rc = shutdown(s->fd, SHUT_WR);
#endif
    if (rc != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK");
}

// nClose: shared by TCPSocket and TCPServerSocket. Closing twice is harmless.
RexxMethod1(RexxObjectPtr, sock_close, CSELF, cself)
{
    (void)context;
    closeSock((Sock *)cself);
    return NULLOBJECT;
}

// Closes a Sock and frees it.
static void relayFree(UdpRelay *r);
static void freeSock(Sock *s)
{
    closeSock(s);
    relayFree(s->relay);
    if (s->ssl != nullptr)
    {
        SSL_free(s->ssl);
    }
    if (s->ctx != nullptr)
    {
        SSL_CTX_free(s->ctx);
    }
#ifdef _WIN32
    schFree(s->sch);
#endif
    if (s->outer != nullptr)
    {
        freeSock(s->outer);                  // closed already: its fd was this one's
    }
    delete s->messages;
    delete s;
}

// uninit: close, and free the Sock.
RexxMethod1(RexxObjectPtr, sock_free, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s != nullptr)
    {
        freeSock(s);
        context->SetObjectVariable("CSELF", context->NewPointer(nullptr));
    }
    return NULLOBJECT;
}

static RexxArrayObject relayPeer(RexxMethodContext *context, UdpRelay *r);

// nAddress(which): "R" the peer's, "L" ours. Returns an array (address,
// port), or an error result.
RexxMethod2(RexxArrayObject, sock_address, CSELF, cself, CSTRING, which)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (which[0] == 'A' || which[0] == 'a')
    {
        // "A": "OK" and an Array of every address a TCPServerSocket listens
        // on (P15: a name's), its localAddress first.
        RexxArrayObject all = context->NewArray(1 + s->listeners.size());
        std::vector<sock_t> fds(1, s->fd);
        if (!s->everyPair)                   // "::" alone, as where one socket takes both
        {
            fds.insert(fds.end(), s->listeners.begin(), s->listeners.end());
        }
        for (sock_t fd : fds)
        {
            struct sockaddr_storage a;
            memset(&a, 0, sizeof(a));
            socklen_type aLen = sizeof(a);
            if (fd == BAD_SOCKET || getsockname(fd, (struct sockaddr *)&a, &aLen) != 0)
            {
                continue;
            }
            std::string host;
            int port;
            addressText((struct sockaddr *)&a, host, port);
            context->ArrayAppendString(all, host.c_str(), host.size());
        }
        return statusResult(context, "OK", all);
    }
    if (s->relay != nullptr && (which[0] == 'R' || which[0] == 'r'))
    {
        return relayPeer(context, s->relay);
    }
    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof(ss));          // a Unix domain socket's path may be left out
    socklen_type len = sizeof(ss);
    int rc = (which[0] == 'R' || which[0] == 'r')
             ? getpeername(peerSocket(s), (struct sockaddr *)&ss, &len)
             : getsockname(peerSocket(s), (struct sockaddr *)&ss, &len);
    if (rc != 0)
    {
        return errorResult(context, lastError());
    }
    std::string host;
    int port;
    addressText((struct sockaddr *)&ss, host, port);
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppendString(r, host.c_str(), host.size());
    context->ArrayAppend(r, context->WholeNumber(port));
    return r;
}

// Network~toASCII(name): "OK" and the name's ASCII form, or "ERROR" and what
// is wrong with it (R3: idna.h).
RexxMethod1(RexxArrayObject, network_to_ascii, RexxStringObject, name)
{
    std::string out;
    int errors = idnaToAscii(std::string(context->StringData(name), context->StringLength(name)), out);
    std::string what = errors != IDNA_OK ? idnaErrorText(errors) : out;
    RexxArrayObject r = statusResult(context, errors != IDNA_OK ? "ERROR" : "OK");
    context->ArrayAppend(r, context->String(what.c_str(), what.size()));
    return r;
}

// Network~toUnicode(name): the name to show.
RexxMethod1(RexxStringObject, network_to_unicode, RexxStringObject, name)
{
    std::string out = idnaToUnicode(std::string(context->StringData(name), context->StringLength(name)));
    return context->String(out.c_str(), out.size());
}

// What the system's settings say of proxies (sysproxy.h) for a URL. They may
// have a script to fetch, or be another program's to give (GNOME's), so it is
// asked in a thread of its own, as a lookup.
struct ProxyAsked
{
    ProxyAnswer answer;                // written before done is set
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    Clock::time_point doneAt;
};

static std::mutex proxiesMu;
static std::map<std::string, std::shared_ptr<ProxyAsked> > proxiesAsked;

static void proxyThread(std::shared_ptr<ProxyAsked> p, std::string url, int ms, bool discover)
{
    ProxyAnswer answer = systemProxy(url, ms, discover);
    {
        std::lock_guard<std::mutex> guard(p->mu);
        p->answer.swap(answer);
        p->done = true;
        p->doneAt = Clock::now();
    }
    p->cv.notify_all();
    lookupThreads--;
}

// Network~proxyFor: "OK" and an Array of what systemProxy says, or "AGAIN", to
// be called again with the same arguments. ms: what a script may take.
RexxMethod3(RexxArrayObject, network_system_proxy, CSTRING, url, int, ms, logical_t, discover)
{
    ProxyAnswer answer;
#ifdef OOSOCKETS_TEST_SWITCHES
    // OOSOCKETS_TEST_SYSTEM_PROXY: for the tests only, what the system says,
    // its texts between "|"
    {
        char test[1024] = "";
#ifdef _WIN32
        DWORD n = GetEnvironmentVariableA("OOSOCKETS_TEST_SYSTEM_PROXY", test, sizeof(test));
        if (n >= sizeof(test))
        {
            test[0] = '\0';
        }
#else
        const char *v = getenv("OOSOCKETS_TEST_SYSTEM_PROXY");
        if (v != nullptr && strlen(v) < sizeof(test))
        {
            strcpy(test, v);
        }
#endif
        if (test[0] != '\0')
        {
            std::string t = test;
            size_t from = 0, bar;
            while ((bar = t.find('|', from)) != std::string::npos)
            {
                answer.push_back(t.substr(from, bar - from));
                from = bar + 1;
            }
            answer.push_back(t.substr(from));
        }
    }
#endif
    if (answer.empty())
    {
#if defined(_WIN32) || defined(__APPLE__)
        std::string key = std::string(discover ? "1" : "0") + std::to_string(ms) + " " + url;
#else
        // a desktop's settings are the same for every URL: one thread at most,
        // even if it never ends
        std::string key;
#endif
        std::shared_ptr<ProxyAsked> p;
        {
            std::lock_guard<std::mutex> guard(proxiesMu);
            Clock::time_point now = Clock::now();
            for (auto it = proxiesAsked.begin(); it != proxiesAsked.end(); )
            {
                bool stale;
                {
                    std::lock_guard<std::mutex> g2(it->second->mu);
                    stale = it->second->done && now - it->second->doneAt > std::chrono::milliseconds(LOOKUP_KEEP_MS);
                }
                if (stale)
                {
                    it = proxiesAsked.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            auto at = proxiesAsked.find(key);
            if (at != proxiesAsked.end())
            {
                p = at->second;
            }
            else
            {
                if (lookupThreads >= MAX_LOOKUPS)
                {
                    return gaiErrorResult(context, LOOKUP_TOO_MANY);
                }
                p = std::make_shared<ProxyAsked>();
                keepLibraryLoaded();
                lookupThreads++;
                bool started = true;
                try
                {
                    std::thread(proxyThread, p, std::string(url), ms, discover != 0).detach();
                }
                catch (...)
                {
                    started = false;
                }
                if (started)
                {
                    proxiesAsked[key] = p;
                }
                else
                {
                    proxyThread(p, url, ms, discover != 0);    // no thread to be had: in this one
                }
            }
        }
        std::unique_lock<std::mutex> lock(p->mu);
        if (!p->cv.wait_for(lock, std::chrono::milliseconds(SLICE_MS), [&p] { return p->done; }))
        {
            return statusResult(context, "AGAIN");
        }
        answer = p->answer;
#if !defined(_WIN32) && !defined(__APPLE__)
        // read again the next time: it costs little
        lock.unlock();
        std::lock_guard<std::mutex> guard(proxiesMu);
        auto at = proxiesAsked.find(key);
        if (at != proxiesAsked.end() && at->second == p)
        {
            proxiesAsked.erase(at);
        }
#endif
    }
    RexxArrayObject texts = context->NewArray(answer.size());
    for (const std::string &t : answer)
    {
        context->ArrayAppendString(texts, t.c_str(), t.size());
    }
    return statusResult(context, "OK", texts);
}

// Network~resolve(host [, timeout]): the host's addresses as strings, IPv6
// and IPv4, in the order the system gives them, without duplicates.
// timeout < 0: none. "OK" and the addresses; "LOOKUP" and the seconds left
// (to be called again with them: P21, see "Lookups"); "TIMEOUT"; or the
// lookup's error.
RexxMethod2(RexxArrayObject, socket_resolve, CSTRING, host, double, timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::shared_ptr<Lookup> list;
    int step = lookupStep(addressQuestion(host, nullptr, SOCK_STREAM, IPPROTO_TCP, 0), true, hasDeadline, deadline,
                          list);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (list->rc != 0)
    {
        return gaiErrorResult(context, list->rc);
    }
    RexxArrayObject addrs = context->NewArray(4);
    std::vector<std::string> seen;
    for (const Found &ai : list->found)
    {
        std::string text;
        int port;
        addressText((const struct sockaddr *)&ai.addr, text, port);
        bool dup = text.empty();
        for (auto &t : seen)
        {
            if (t == text)
            {
                dup = true;
            }
        }
        if (!dup)
        {
            seen.push_back(text);
            context->ArrayAppendString(addrs, text.c_str(), text.size());
        }
    }
    return statusResult(context, "OK", addrs);
}


// Network~hostName(address [, timeout]) (P10): the name of an address, by a
// reverse lookup (getnameinfo, NI_NAMEREQD). "OK" and the name; "OK" and
// the address itself (as resolve writes it) when it has no name, as Java's
// getCanonicalHostName; "BADADDRESS" when it is not an IP address;
// "LOOKUP" and "TIMEOUT" as resolve; or the lookup's error.
RexxMethod2(RexxArrayObject, socket_hostname, CSTRING, address, double, timeout)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_NUMERICHOST;
    struct addrinfo *list = nullptr;
    if (*address == '\0' || getaddrinfo(address, nullptr, &hints, &list) != 0 || list == nullptr)
    {
        return statusResult(context, "BADADDRESS");
    }
    std::string text;
    int port;
    addressText(list->ai_addr, text, port);
    Question q;
    q.reverse = true;
    memset(&q.sa, 0, sizeof(q.sa));
    memcpy(&q.sa, list->ai_addr, list->ai_addrlen);
    q.saLen = (socklen_type)list->ai_addrlen;
    freeaddrinfo(list);
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::shared_ptr<Lookup> found;
    int step = lookupStep(q, true, hasDeadline, deadline, found);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    int rc = found->rc;
    if (rc == EAI_NONAME
#if defined(EAI_NODATA) && EAI_NODATA != EAI_NONAME
        || rc == EAI_NODATA
#endif
       )
    {
        return statusResult(context, "OK", context->String(text.c_str(), text.size()));
    }
    if (rc != 0)
    {
        return gaiErrorResult(context, rc);
    }
    return statusResult(context, "OK", context->String(found->name.c_str(), found->name.size()));
}

// Network~canonicalName(host [, timeout]) (P10): the host's canonical name,
// as the system's resolver gives it (getaddrinfo, AI_CANONNAME); the host
// itself where the resolver gives none. "LOOKUP" and "TIMEOUT" as resolve.
RexxMethod2(RexxArrayObject, socket_canonname, CSTRING, host, double, timeout)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    // An address is its own canonical name, as resolve writes it (Solaris
    // gave 127.0.0.1's as ::ffff:127.0.0.1: measured, platforms.yml).
    hints.ai_flags = AI_NUMERICHOST;
    struct addrinfo *list = nullptr;
    if (getaddrinfo(host, nullptr, &hints, &list) == 0 && list != nullptr)
    {
        std::string text;
        int port;
        addressText(list->ai_addr, text, port);
        freeaddrinfo(list);
        if (!text.empty())
        {
            return statusResult(context, "OK", context->String(text.c_str(), text.size()));
        }
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::shared_ptr<Lookup> found;
    int step = lookupStep(addressQuestion(host, nullptr, SOCK_STREAM, IPPROTO_TCP, AI_CANONNAME), true, hasDeadline,
                          deadline, found);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (found->rc != 0)
    {
        return gaiErrorResult(context, found->rc);
    }
    std::string name = found->canonical.empty() ? std::string(host) : found->canonical;
    return statusResult(context, "OK", context->String(name.c_str(), name.size()));
}


/*----------------------------------------------------------------------------*/
/* TCPServerSocket                                                            */
/*----------------------------------------------------------------------------*/

static int bindAndListen(sock_t fd, const struct sockaddr *sa, socklen_type len, int backlog)
{
#ifdef _WIN32
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof(one));
#else
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
    if (bind(fd, sa, len) != 0)
    {
        return lastError();
    }
    if (listen(fd, backlog) != 0)
    {
        return lastError();
    }
    return 0;
}

// An error that says this machine has no such address, or no such family
// (no IPv6): a name's address that fails so is left out (P15).
static bool notOnThisMachine(int err)
{
#ifdef _WIN32
    return err == WSAEADDRNOTAVAIL || err == WSAEAFNOSUPPORT || err == WSAEPROTONOSUPPORT
           || err == WSAEPFNOSUPPORT;
#else
    return err == EADDRNOTAVAIL || err == EAFNOSUPPORT || err == EPROTONOSUPPORT
  #ifdef EPFNOSUPPORT
           || err == EPFNOSUPPORT
  #endif
           ;
#endif
}

// A server on a name listens on every address of the name (P15, Rony's F5:
// "localhost" is ::1 and 127.0.0.1, and a server on ::1 only refuses every
// client of IPv4): one socket each, the first in fd, the others in
// listeners; accept and select wait on all of them. The same address given
// twice by the resolver is one. An address that is not on this machine, or
// of a family it does not have, is left out; any other failure (the port in
// use, not allowed) fails the server, so that it never listens on part of
// the name without saying so. With port 0 the first socket's port, chosen by
// the system, is asked for on the others, and if one of them finds it in
// use, everything is tried again (a few times) for another port. Where the
// name has IPv4 and IPv6 addresses, the IPv6 sockets take IPv6 only.
static const int LISTEN_TRIES = 8;

static int bindDatagram(sock_t fd, const struct sockaddr *sa, socklen_type len, bool shared);

// The sockets of a name's addresses, each bound (and, for a server,
// listening), by the rules above: 0 and the sockets in fds, the first
// address's first, still blocking; or an error's code and no socket. backlog
// < 0: datagram sockets (UDPSocket, MulticastSocket, DTLSServerSocket on a
// name: see "UDPSocket on a name"), shared as bindDatagram takes it.
static int bindOnEvery(const std::vector<Found> &found, int portNumber, int backlog, bool shared,
                       std::vector<sock_t> &fds)
{
    std::vector<const Found *> addrs;
    bool v4 = false;
    for (const Found &ai : found)
    {
        bool seen = false;
        for (const Found *a : addrs)
        {
            if (a->family == ai.family && a->len == ai.len && memcmp(&a->addr, &ai.addr, ai.len) == 0)
            {
                seen = true;
                break;
            }
        }
        if (!seen)
        {
            addrs.push_back(&ai);
            v4 = v4 || ai.family == AF_INET;
        }
    }
    int failed = 0;
    for (int attempt = 1; ; attempt++)
    {
        fds.clear();
        int chosen = portNumber;
        int skipped = 0;                 // the last address left out, and why
        failed = 0;
        bool again = false;
        for (const Found *ai : addrs)
        {
            struct sockaddr_storage sa;
            memcpy(&sa, &ai->addr, ai->len);
            if (!fds.empty() && portNumber == 0)
            {
                if (ai->family == AF_INET6)
                {
                    ((struct sockaddr_in6 *)&sa)->sin6_port = htons((unsigned short)chosen);
                }
                else
                {
                    ((struct sockaddr_in *)&sa)->sin_port = htons((unsigned short)chosen);
                }
            }
            sock_t fd = socket(ai->family, ai->socktype, ai->protocol);
            int err = fd == BAD_SOCKET ? lastError() : 0;
            if (fd != BAD_SOCKET)
            {
                prepareSocket(fd);
                // With IPv4 addresses beside it; and a datagram socket on "::",
                // which is every address of IPv6, the same on every system.
                if (ai->family == AF_INET6 &&
                    (v4 || (backlog < 0 && IN6_IS_ADDR_UNSPECIFIED(&((const struct sockaddr_in6 *)&sa)->sin6_addr))))
                {
                    int one = 1;
                    setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&one, sizeof(one));
                }
                err = backlog < 0 ? bindDatagram(fd, (const struct sockaddr *)&sa, ai->len, shared)
                                  : bindAndListen(fd, (const struct sockaddr *)&sa, ai->len, backlog);
                if (err == 0)
                {
                    if (fds.empty() && portNumber == 0)
                    {
                        struct sockaddr_storage mine;
                        socklen_type len = sizeof(mine);
                        if (getsockname(fd, (struct sockaddr *)&mine, &len) == 0)
                        {
                            std::string text;
                            addressText((struct sockaddr *)&mine, text, chosen);
                        }
                    }
                    fds.push_back(fd);
                    continue;
                }
                closesock(fd);
            }
            if (notOnThisMachine(err))
            {
                skipped = err;
                continue;
            }
            failed = err;
            again = portNumber == 0 && !fds.empty() && attempt < LISTEN_TRIES
#ifdef _WIN32
                    && (err == WSAEADDRINUSE || err == WSAEACCES);
#else
                    && err == EADDRINUSE;
#endif
            break;
        }
        if (failed == 0 && !fds.empty())
        {
            return 0;
        }
        for (sock_t fd : fds)
        {
            closesock(fd);
        }
        fds.clear();
        if (!again)
        {
            return failed != 0 ? failed : skipped;
        }
    }
}

static RexxArrayObject listenOnEvery(RexxMethodContext *context, const std::vector<Found> &found, int portNumber,
                                     int backlog, bool everyPair = false)
{
    std::vector<sock_t> fds;
    int err = bindOnEvery(found, portNumber, backlog, false, fds);
    if (err != 0)
    {
        return errorResult(context, err);
    }
    for (sock_t fd : fds)
    {
        setBlocking(fd, false);
    }
    Sock *s = new Sock(fds[0]);
    s->listeners.assign(fds.begin() + 1, fds.end());
    s->everyPair = everyPair && fds.size() > 1;
    setCself(context, s);
    return statusResult(context, "OK");
}

// Whether a socket of IPv6 takes IPv4 too, once asked to (IPV6_V6ONLY 0):
// OpenBSD and DragonFly have none that does.
static bool takesIPv4(sock_t fd)
{
#ifdef OOSOCKETS_MCAST_SPLIT
    (void)fd;
    return false;
#else
    int only6 = 0;
    socklen_type len = sizeof(only6);
    return getsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (char *)&only6, &len) != 0 || only6 == 0;
#endif
}

// nListen(port, address, backlog): address "" means every address, IPv6
// and IPv4 on one socket (IPv4 only where there is no IPv6), or on two, on
// one port, where no socket takes both.
RexxMethod4(RexxArrayObject, server_listen, CSTRING, port, CSTRING, address, int, backlog, double, left)
{
    if (backlog <= 0)
    {
        backlog = SOMAXCONN;
    }
    if (address[0] == '\0')
    {
        int portNumber = atoi(port);
        sock_t fd = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
        if (fd != BAD_SOCKET)
        {
            prepareSocket(fd);
            int zero = 0;
            setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&zero, sizeof(zero));
            struct sockaddr_in6 sa;
            memset(&sa, 0, sizeof(sa));
            sa.sin6_family = AF_INET6;
            sa.sin6_addr = in6addr_any;
            sa.sin6_port = htons((unsigned short)portNumber);
            if (!takesIPv4(fd))
            {
                closesock(fd);
                std::vector<Found> both(2);
                both[0].family = AF_INET6;
                both[0].len = sizeof(sa);
                memcpy(&both[0].addr, &sa, sizeof(sa));
                struct sockaddr_in any4;
                memset(&any4, 0, sizeof(any4));
                any4.sin_family = AF_INET;
                any4.sin_addr.s_addr = htonl(INADDR_ANY);
                any4.sin_port = sa.sin6_port;
                both[1].family = AF_INET;
                both[1].len = sizeof(any4);
                memcpy(&both[1].addr, &any4, sizeof(any4));
                for (Found &f : both)
                {
                    f.socktype = SOCK_STREAM;
                    f.protocol = IPPROTO_TCP;
                }
                return listenOnEvery(context, both, portNumber, backlog, true);
            }
            int err = bindAndListen(fd, (struct sockaddr *)&sa, sizeof(sa), backlog);
            if (err == 0)
            {
                setBlocking(fd, false);
                setCself(context, new Sock(fd));
                return statusResult(context, "OK");
            }
            closesock(fd);
            // In use, or not allowed, is the answer; anything else means no
            // usable IPv6 here: fall back to IPv4.
#ifdef _WIN32
            if (err == WSAEADDRINUSE || err == WSAEACCES)
#else
            if (err == EADDRINUSE || err == EACCES)
#endif
            {
                return errorResult(context, err);
            }
        }
        fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (fd == BAD_SOCKET)
        {
            return errorResult(context, lastError());
        }
        prepareSocket(fd);
        struct sockaddr_in sa4;
        memset(&sa4, 0, sizeof(sa4));
        sa4.sin_family = AF_INET;
        sa4.sin_addr.s_addr = htonl(INADDR_ANY);
        sa4.sin_port = htons((unsigned short)portNumber);
        int err = bindAndListen(fd, (struct sockaddr *)&sa4, sizeof(sa4), backlog);
        if (err != 0)
        {
            closesock(fd);
            return errorResult(context, err);
        }
        setBlocking(fd, false);
        setCself(context, new Sock(fd));
        return statusResult(context, "OK");
    }

    // An address that is a name is looked up a slice at a time: "LOOKUP",
    // and the method is called again (see "Lookups").
    // left: the seconds the lookup may still take (Network~lookupTimeout),
    // < 0 for as long as it takes.
    bool hasDeadline = left >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    std::shared_ptr<Lookup> found;
    int step = lookupStep(addressQuestion(address, port, SOCK_STREAM, IPPROTO_TCP, AI_PASSIVE), true, hasDeadline,
                          deadline, found);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (found->rc != 0)
    {
        return gaiErrorResult(context, found->rc);
    }
    return listenOnEvery(context, found->found, atoi(port), backlog);
}

// A TLSServerSocket's s: the connection c gets its TLS, whose handshake happens
// on the first read or write, in whatever activity serves this client. A
// TCPServerSocket's: nothing.
static void serveTls(Sock *s, Sock *c)
{
    SSL_CTX *ctx;
#ifdef _WIN32
    std::shared_ptr<SchCred> cred;
#endif
    {
        std::lock_guard<std::mutex> guard(s->mu);
        ctx = s->ctx;
        if (ctx != nullptr)
        {
            SSL_CTX_up_ref(ctx);
        }
#ifdef _WIN32
        cred = s->schCred;
#endif
    }
#ifdef _WIN32
    if (cred)
    {
        std::lock_guard<std::mutex> guard(c->mu);
        c->sch = schServer(cred);
        c->peerIsClient = true;
    }
#endif
    if (ctx != nullptr && attachSsl(c, ctx, true))
    {
        SSL_set_accept_state(c->ssl);
    }
}

// nThrough: the CSELF of a server socket behind a proxy, which has no socket of
// its own (its connection to the proxy is a TCPSocket): for its TLS.
RexxMethod0(RexxObjectPtr, server_through)
{
    Sock *s = new Sock(BAD_SOCKET);
    s->through = true;
    setCself(context, s);
    return NULLOBJECT;
}

// nServeTLS(socket): the TLSSocket that is a proxy's connection, now with a
// client, gets this server's TLS (serveTls).
RexxMethod2(RexxArrayObject, server_serve_tls, CSELF, cself, RexxObjectPtr, socket)
{
    Sock *s = (Sock *)cself;
    Sock *c = (Sock *)context->ObjectToCSelf(socket);
    if (s == nullptr || c == nullptr || c->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    setBlocking(c->fd, false);
    serveTls(s, c);
    return statusResult(context, "OK");
}

// nAccept(timeout): "OK" and a .Pointer for TCPSocket's nAdopt, or
// "TIMEOUT", or "AGAIN" and the seconds left, or an error.
RexxMethod2(RexxArrayObject, server_accept, CSELF, cself, double, timeout)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    for (;;)
    {
        sock_t lfd = s->fd;
        if (lfd == BAD_SOCKET)
        {
            return closedResult(context);
        }
        // A server on a name's several addresses (P15): each in turn, from
        // the one after the last that gave a client, so that none is left
        // waiting while another is busy.
        std::vector<sock_t> all(1, lfd);
        for (sock_t l : s->listeners)
        {
            if (l != BAD_SOCKET)
            {
                all.push_back(l);
            }
        }
        sock_t fd = BAD_SOCKET;
        int e = 0;
        size_t first = s->nextListener % all.size();
        for (size_t k = 0; k < all.size(); k++)
        {
            size_t i = (first + k) % all.size();
            fd = accept(all[i], nullptr, nullptr);
            if (fd != BAD_SOCKET)
            {
                s->nextListener = i + 1;
                break;
            }
            e = lastError();
            if (!wouldBlock(e) && !interrupted(e))
            {
                break;
            }
        }
        if (fd != BAD_SOCKET)
        {
            prepareSocket(fd);
            setBlocking(fd, false);
            // The sizes set on the TCPServerSocket: most systems give them to
            // the socket accepted, macOS gives it its own (measured, CI).
            int size = s->rcvSize;
            if (size > 0)
            {
                setsockopt(fd, SOL_SOCKET, SO_RCVBUF, (const char *)&size, sizeof(size));
            }
            size = s->sndSize;
            if (size > 0)
            {
                setsockopt(fd, SOL_SOCKET, SO_SNDBUF, (const char *)&size, sizeof(size));
            }
            Sock *c = new Sock(fd);
            rememberPeer(c);           // a UnixServerSocket's client (macOS)
            serveTls(s, c);
            return statusResult(context, "OK", context->NewPointer(c));
        }
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
            return errorResult(context, e);
        }
        int err = 0;
        int w = all.size() == 1 ? waitSlice(lfd, POLLIN, hasDeadline, deadline, &err)
                                : waitSliceAll(all, POLLIN, hasDeadline, deadline, &err);
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}


/*----------------------------------------------------------------------------*/
/* UDPSocket (UDP)                                                            */
/*                                                                            */
/* One socket, bound at creation. Without an address, IPv6 and IPv4 on one    */
/* socket (IPv4 only where there is no IPv6), as TCPServerSocket. A host to   */
/* send to is resolved on every send; when it has IPv4 and IPv6 addresses,    */
/* IPv4 is used if the socket takes it (as Java does by default), since UDP,  */
/* unlike TCP, cannot try the next address when nobody answers.              */
/*                                                                            */
/* UDPSocket on a name (P15's point 6, Rony's 3.6; a MulticastSocket too): as */
/* a TCPServerSocket on a name, one socket for each address of the name, all  */
/* on one port, by bindOnEvery's rules: "localhost" is ::1 and 127.0.0.1, and */
/* a socket on ::1 alone loses every datagram sent over IPv4 without a word.  */
/* The first address's socket is fd, the others are in listeners. receive,    */
/* peek, available, readable and select look at all of them, receive from the */
/* one after the last that gave a datagram, so that a busy address does not   */
/* starve another. A datagram sent to a peer one came from leaves from the    */
/* socket that one arrived at (cameTo): a client checks where its answer      */
/* comes from; to anyone else, from the first socket of the destination's     */
/* family. connect connects the socket of the peer's family, the only one     */
/* read until disconnect. What is set (options, sizes, groups) is set on      */
/* every socket it applies to. No helper and no split here (see               */
/* "MulticastSocket"): no socket of a name takes both families.               */
/*----------------------------------------------------------------------------*/

// How many peers a UDPSocket on a name remembers the arrival socket of.
static const size_t REPLY_PEERS = 1024;

static std::string peerKey(const struct sockaddr *sa);
static int socketFamily(sock_t fd);

// A UDPSocket's sockets by index (0 fd, k listeners[k - 1]).
static std::vector<sock_t> allSockets(Sock *s)
{
    std::vector<sock_t> all(1, s->fd);
    all.insert(all.end(), s->listeners.begin(), s->listeners.end());
    return all;
}

// The sockets receive, peek and available read, in the order they look at
// them, each with its index (-1: the helper). One socket: fd and, if there
// is one, the helper (see "MulticastSocket"), the helper first after a peek
// that found its datagram there (the datagram peeked is the one received);
// once connected in two (MCAST_SPLIT), only the half the peer is on. On a
// name: every socket, from nextListener; once connected, the peer's alone.
static void readOrder(Sock *s, std::vector<sock_t> &order, std::vector<int> &index)
{
    order.clear();
    index.clear();
    if (!s->listeners.empty())
    {
        if (s->connected)
        {
            order.push_back(peerSocket(s));
            index.push_back((int)s->connIndex);
            return;
        }
        std::vector<sock_t> all = allSockets(s);
        size_t first = s->nextListener % all.size();
        for (size_t k = 0; k < all.size(); k++)
        {
            size_t i = (first + k) % all.size();
            if (all[i] != BAD_SOCKET)
            {
                order.push_back(all[i]);
                index.push_back((int)i);
            }
        }
        return;
    }
    sock_t fd = peerSocket(s);
    sock_t helper = s->helper;
#ifdef MCAST_SPLIT
    if (s->only != 0)
    {
        helper = BAD_SOCKET;
    }
#endif
    if (helper != BAD_SOCKET && s->peekedHelper)
    {
        order.push_back(helper);
        index.push_back(-1);
    }
    order.push_back(fd);
    index.push_back(0);
    if (helper != BAD_SOCKET && !s->peekedHelper)
    {
        order.push_back(helper);
        index.push_back(-1);
    }
}

// Windows reports an ICMP "port unreachable" as WSAECONNRESET on the next
// recvfrom, even on a socket that is not connected, where Linux and macOS
// say nothing: off until connect, which turns it on (so that "connection
// refused" is seen, as on the other two).
static void connReset(sock_t fd, bool on)
{
#ifdef _WIN32
    BOOL value = on ? TRUE : FALSE;
    DWORD bytes = 0;
    WSAIoctl(fd, SIO_UDP_CONNRESET, &value, sizeof(value), nullptr, 0, &bytes, nullptr, nullptr);
#else
    (void)fd;
    (void)on;
#endif
}

// macOS and the BSDs: a socket of IPv6 that takes IPv4 cannot send to an
// IPv4 group (macOS: EHOSTUNREACH, measured, probes/multicast; FreeBSD 14:
// EINVAL, measured, platforms.yml). A MulticastSocket sends those through
// an IPv4 helper socket (viaHelper).
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__) || defined(MCAST_SPLIT)
  #define MCAST_V4_HELPER 1
#endif

// A datagram of up to 65507 bytes (IPv4's maximum) must be able to go
// out and come in: macOS limits a datagram to the send buffer (9216
// bytes by default).
static void datagramBuffers(sock_t fd)
{
    int want = 2 * 65536;
    int opts[2] = {SO_SNDBUF, SO_RCVBUF};
    for (int opt : opts)
    {
        int size = 0;
        socklen_type len = sizeof(size);
        if (getsockopt(fd, SOL_SOCKET, opt, (char *)&size, &len) == 0 && size < want)
        {
            if (setsockopt(fd, SOL_SOCKET, opt, (const char *)&want, sizeof(want)) != 0)
            {
                // more than this system gives a socket: what one datagram needs
                int least = 65536;
                setsockopt(fd, SOL_SOCKET, opt, (const char *)&least, sizeof(least));
            }
        }
    }
}

// shared (MulticastSocket): other sockets may take the same port, so that
// several programs on one machine receive a group's datagrams.
static int bindDatagram(sock_t fd, const struct sockaddr *sa, socklen_type len, bool shared)
{
    int one = 1;
    if (shared)
    {
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
#if defined(SO_REUSEPORT) && !defined(__linux__)
        // macOS: SO_REUSEADDR alone does not let a second socket bind
        // the port on every address (measured: probes/multicast).
        setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, (const char *)&one, sizeof(one));
#endif
    }
    else
    {
#ifdef _WIN32
        setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof(one));
#endif
        // No SO_REUSEADDR: for UDP it would let a second socket take the port.
    }
    if (bind(fd, sa, len) != 0)
    {
        return lastError();
    }
    return 0;
}

// A UDP socket bound to port on every address: IPv6 and IPv4 on one socket,
// IPv4 alone where there is no IPv6; v6only: the socket of IPv6 takes no
// IPv4 (see MCAST_SPLIT). 0 and the socket in out, or an error's code.
static int openDatagram(const char *port, bool shared, bool v6only, sock_t &out)
{
    out = BAD_SOCKET;
    int portNumber = atoi(port);
    sock_t fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (fd != BAD_SOCKET)
    {
        prepareSocket(fd);
        int only6 = v6only ? 1 : 0;
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&only6, sizeof(only6));
        struct sockaddr_in6 sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin6_family = AF_INET6;
        sa.sin6_addr = in6addr_any;
        sa.sin6_port = htons((unsigned short)portNumber);
        int err = bindDatagram(fd, (struct sockaddr *)&sa, sizeof(sa), shared);
        if (err == 0)
        {
            out = fd;
            return 0;
        }
        closesock(fd);
#ifdef _WIN32
        if (err == WSAEADDRINUSE || err == WSAEACCES)
#else
        if (err == EADDRINUSE || err == EACCES)
#endif
        {
            return err;
        }
    }
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == BAD_SOCKET)
    {
        return lastError();
    }
    prepareSocket(fd);
    struct sockaddr_in sa4;
    memset(&sa4, 0, sizeof(sa4));
    sa4.sin_family = AF_INET;
    sa4.sin_addr.s_addr = htonl(INADDR_ANY);
    sa4.sin_port = htons((unsigned short)portNumber);
    int err = bindDatagram(fd, (struct sockaddr *)&sa4, sizeof(sa4), shared);
    if (err != 0)
    {
        closesock(fd);
        return err;
    }
    out = fd;
    return 0;
}

#ifdef MCAST_SPLIT
// Where a socket of IPv6 that takes IPv4 is not told where an IPv4 datagram
// was sent to (NetBSD), or answers it from another address (macOS, FreeBSD,
// DragonFly, Solaris/illumos: MCAST_SPLIT), a DTLSServerSocket on every
// address is two sockets, IPv6's and IPv4's, on one port (P26): fds.
// Without IPv6, one.
static int openDatagramPair(const char *port, std::vector<sock_t> &fds)
{
    for (int attempt = 0;; attempt++)
    {
        sock_t six;
        int err = openDatagram(port, false, true, six);
        if (err != 0)
        {
            return err;
        }
        fds.assign(1, six);
        struct sockaddr_storage me;
        socklen_type meLen = sizeof(me);
        if (getsockname(six, (struct sockaddr *)&me, &meLen) != 0 || me.ss_family != AF_INET6)
        {
            return 0;
        }
        sock_t four = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (four == BAD_SOCKET)
        {
            int e = lastError();
            closesock(six);
            return e;
        }
        prepareSocket(four);
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        a.sin_port = ((struct sockaddr_in6 *)&me)->sin6_port;
        int e = bindDatagram(four, (struct sockaddr *)&a, sizeof(a), false);
        if (e == 0)
        {
            fds.push_back(four);
            return 0;
        }
        closesock(four);
        closesock(six);
        // A port the system chose for IPv6 may be somebody's over IPv4.
        if (e == EADDRINUSE && atoi(port) == 0 && attempt < 16)
        {
            continue;
        }
        return e;
    }
}
#endif

// Linux delivers to a socket bound to every address the datagrams of any
// group another socket on the machine joined (IP_MULTICAST_ALL, on by
// default); macOS and Windows only those of the groups it joined itself
// (measured: probes/multicast). Off, so that the three agree.
static void onlyJoinedGroups(sock_t fd)
{
#ifdef IP_MULTICAST_ALL
    int zero = 0;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_ALL, (const char *)&zero, sizeof(zero));
  #ifdef IPV6_MULTICAST_ALL
    setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_ALL, (const char *)&zero, sizeof(zero));
  #endif
#else
    (void)fd;
#endif
}

#ifdef MCAST_V4_HELPER
static int viaHelper(Sock *s, struct sockaddr_storage &to, socklen_type &toLen, sock_t &out);
static int ensureHelper(Sock *s);
#endif

/*----------------------------------------------------------------------------*/
/* Where a datagram was sent to (P26)                                         */
/*                                                                            */
/* A UDPSocket, a MulticastSocket or a DTLSServerSocket made without an       */
/* address is one socket on every address of the machine, and the system     */
/* sends from it with the source address its routes choose. A peer that sent  */
/* to another of the machine's addresses (127.0.0.2; a second network; a      */
/* VPN) would get the answer from an address it did not send to, and a peer   */
/* that is connected (as most UDP clients are) drops it without a word. So    */
/* such a socket asks the system for every datagram's destination (wantDest:  */
/* IP_PKTINFO or IP_RECVDSTADDR, IPV6_PKTINFO; on Windows, WSARecvMsg), which */
/* is Datagram~localAddress, and an answer to a peer leaves from the address  */
/* the peer's last datagram was sent to (sendFrom: IP_PKTINFO or              */
/* IP_SENDSRCADDR, IPV6_PKTINFO; on Windows, WSASendMsg). Not when that was a */
/* group's or a broadcast's address: then the system chooses, as before (and */
/* when the system refuses the address, sendFrom sends as before too).       */
/*----------------------------------------------------------------------------*/

// The BSDs: IPv4's destination as IP_RECVDSTADDR, its source as
// IP_SENDSRCADDR; the others (Linux, macOS, Solaris, Windows): IP_PKTINFO.
#if defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
  #define DEST_BY_DSTADDR 1
#endif

static int socketFamily(sock_t fd);
static bool boundToEvery(sock_t fd);

// Asks the system for the destination of every datagram fd gets: a socket
// of IPv6 for IPv6's, and for IPv4's if it takes IPv4 (where the system
// tells it so); a socket of IPv4 for IPv4's.
static void wantDestination(sock_t fd)
{
    int one = 1;
    if (socketFamily(fd) == AF_INET6)
    {
#ifdef _WIN32
        setsockopt(fd, IPPROTO_IPV6, IPV6_PKTINFO, (const char *)&one, sizeof(one));
#else
        setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, (const char *)&one, sizeof(one));
#endif
    }
    // On a socket of IPv6, refused by some systems: their IPV6_PKTINFO tells
    // IPv4's destination too, as ::ffff:a.b.c.d.
#if defined(DEST_BY_DSTADDR)
    setsockopt(fd, IPPROTO_IP, IP_RECVDSTADDR, (const char *)&one, sizeof(one));
#elif defined(IP_RECVPKTINFO)
    setsockopt(fd, IPPROTO_IP, IP_RECVPKTINFO, (const char *)&one, sizeof(one));
#else
    setsockopt(fd, IPPROTO_IP, IP_PKTINFO, (const char *)&one, sizeof(one));
#endif
}

// An address is one a datagram can be sent from: not a group's, not a
// broadcast's, not the unspecified one (IPv4 also as ::ffff:a.b.c.d).
static bool unicastSource(const struct sockaddr_storage &a)
{
    const unsigned char *b = nullptr;
    if (a.ss_family == AF_INET6)
    {
        const struct in6_addr &x = ((const struct sockaddr_in6 *)&a)->sin6_addr;
        if (!IN6_IS_ADDR_V4MAPPED(&x))
        {
            return !IN6_IS_ADDR_MULTICAST(&x) && !IN6_IS_ADDR_UNSPECIFIED(&x);
        }
        b = (const unsigned char *)&x + 12;
    }
    else if (a.ss_family == AF_INET)
    {
        b = (const unsigned char *)&((const struct sockaddr_in *)&a)->sin_addr;
    }
    else
    {
        return false;
    }
    bool any = b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0;
    bool all = b[0] == 255 && b[1] == 255 && b[2] == 255 && b[3] == 255;
    return !any && !all && !(b[0] >= 224 && b[0] <= 239);
}

// The destination an IPv4 control message tells (4 bytes), or IPv6's.
static void destFour(Dest &d, const void *a4, unsigned ifindex)
{
    memset(&d.addr, 0, sizeof(d.addr));
    struct sockaddr_in *s4 = (struct sockaddr_in *)&d.addr;
    s4->sin_family = AF_INET;
    memcpy(&s4->sin_addr, a4, 4);
    d.ifindex = ifindex;
    d.known = true;
}

static void destSix(Dest &d, const void *a6, unsigned ifindex)
{
    memset(&d.addr, 0, sizeof(d.addr));
    struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)&d.addr;
    s6->sin6_family = AF_INET6;
    memcpy(&s6->sin6_addr, a6, 16);
    d.ifindex = ifindex;
    d.known = true;
}

#ifdef _WIN32
// WSARecvMsg is reached through a pointer the provider gives (the same for
// every socket of it).
static LPFN_WSARECVMSG recvMsgFunction(sock_t fd)
{
    static std::atomic<LPFN_WSARECVMSG> fn{nullptr};
    LPFN_WSARECVMSG f = fn.load();
    if (f == nullptr)
    {
        GUID guid = WSAID_WSARECVMSG;
        DWORD bytes = 0;
        if (WSAIoctl(fd, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), &f, sizeof(f), &bytes, nullptr,
                     nullptr) != 0)
        {
            return nullptr;
        }
        fn.store(f);
    }
    return f;
}
#endif

// One datagram from fd, as recvfrom, and where it was sent to (dest.known:
// the system said so).
static long receiveWithDest(sock_t fd, char *buf, size_t size, int flags, struct sockaddr_storage &from,
                            socklen_type &fromLen, Dest &dest)
{
    dest = Dest();
    // the control messages' room, aligned for them
    union
    {
        char bytes[512];
        double align;
    } control;
#ifdef _WIN32
    LPFN_WSARECVMSG recvMsg = recvMsgFunction(fd);
    if (recvMsg == nullptr)
    {
        return (long)recvfrom(fd, buf, (int)size, flags, (struct sockaddr *)&from, &fromLen);
    }
    WSABUF wb;
    wb.buf = buf;
    wb.len = (ULONG)size;
    WSAMSG m;
    memset(&m, 0, sizeof(m));
    m.name = (struct sockaddr *)&from;
    m.namelen = fromLen;
    m.lpBuffers = &wb;
    m.dwBufferCount = 1;
    m.Control.buf = control.bytes;
    m.Control.len = sizeof(control.bytes);
    m.dwFlags = (DWORD)flags;
    DWORD n = 0;
    if (recvMsg(fd, &m, &n, nullptr, nullptr) != 0)
    {
        return -1;
    }
    fromLen = m.namelen;
    for (WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m); c != nullptr; c = WSA_CMSG_NXTHDR(&m, c))
    {
        if (c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_PKTINFO)
        {
            IN_PKTINFO info;
            memcpy(&info, WSA_CMSG_DATA(c), sizeof(info));
            destFour(dest, &info.ipi_addr, info.ipi_ifindex);
        }
        else if (c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO)
        {
            IN6_PKTINFO info;
            memcpy(&info, WSA_CMSG_DATA(c), sizeof(info));
            destSix(dest, &info.ipi6_addr, info.ipi6_ifindex);
        }
    }
    return (long)n;
#else
    struct iovec iov;
    iov.iov_base = buf;
    iov.iov_len = size;
    struct msghdr m;
    memset(&m, 0, sizeof(m));
    m.msg_name = &from;
    m.msg_namelen = fromLen;
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control.bytes;
    m.msg_controllen = sizeof(control.bytes);
    long n = (long)recvmsg(fd, &m, flags);
    if (n < 0)
    {
        return n;
    }
    fromLen = m.msg_namelen;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c != nullptr; c = CMSG_NXTHDR(&m, c))
    {
        if (c->cmsg_level == IPPROTO_IP)
        {
  #ifdef DEST_BY_DSTADDR
            if (c->cmsg_type == IP_RECVDSTADDR)
            {
                destFour(dest, CMSG_DATA(c), 0);
            }
  #else
            if (c->cmsg_type == IP_PKTINFO)
            {
                struct in_pktinfo info;
                memcpy(&info, CMSG_DATA(c), sizeof(info));
                destFour(dest, &info.ipi_addr, (unsigned)info.ipi_ifindex);
            }
  #endif
        }
        else if (c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO)
        {
            struct in6_pktinfo info;
            memcpy(&info, CMSG_DATA(c), sizeof(info));
            destSix(dest, &info.ipi6_addr, (unsigned)info.ipi6_ifindex);
        }
    }
    return n;
#endif
}

// One datagram to `to`, as sendto, from the address src (if it is one a
// datagram can be sent from: unicastSource), in the form of to's family
// (IPv4 as ::ffff:a.b.c.d on a socket of IPv6). If the system refuses to
// send from it, as sendto: the answer goes out all the same, as before.
static long sendFrom(sock_t fd, const char *data, size_t size, int flags, const struct sockaddr *to,
                     socklen_type toLen, const Dest *src)
{
    if (src == nullptr || !src->known || !unicastSource(src->addr))
    {
        return (long)sendto(fd, data, (int)size, flags, to, toLen);
    }
    // the source as 4 bytes (IPv4) or 16 (IPv6, or IPv4 mapped)
    unsigned char a[16];
    memset(a, 0, sizeof(a));
    bool four = src->addr.ss_family == AF_INET;
    if (four)
    {
        memcpy(a, &((const struct sockaddr_in *)&src->addr)->sin_addr, 4);
    }
    else
    {
        memcpy(a, &((const struct sockaddr_in6 *)&src->addr)->sin6_addr, 16);
        if (to->sa_family == AF_INET && IN6_IS_ADDR_V4MAPPED((const struct in6_addr *)a))
        {
            memmove(a, a + 12, 4);
            four = true;
        }
    }
    // To IPv4 (as ::ffff:a.b.c.d on a socket of IPv6): the source is IPv4's.
    // Windows takes it so, as IP_PKTINFO (WSASendMsg's documentation); the
    // others as IPV6_PKTINFO, mapped.
    bool toFour = to->sa_family == AF_INET ||
                  (to->sa_family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(&((const struct sockaddr_in6 *)to)->sin6_addr));
    if (four != toFour)
    {
        return (long)sendto(fd, data, (int)size, flags, to, toLen);
    }
#ifndef _WIN32
    if (to->sa_family == AF_INET6 && four)
    {
        memmove(a + 12, a, 4);               // ::ffff:a.b.c.d
        memset(a, 0, 10);
        a[10] = 0xff;
        a[11] = 0xff;
        four = false;
    }
#endif
    // an IPv6 address of a link (fe80::/10) is the interface's alone
    bool linkLocal = !four && a[0] == 0xfe && (a[1] & 0xc0) == 0x80;
    unsigned ifindex = linkLocal ? src->ifindex : 0;
    union
    {
        char bytes[128];
        double align;
    } control;
    memset(&control, 0, sizeof(control));
    long n;
#ifdef _WIN32
    WSABUF wb;
    wb.buf = (char *)data;
    wb.len = (ULONG)size;
    WSAMSG m;
    memset(&m, 0, sizeof(m));
    m.name = (struct sockaddr *)to;
    m.namelen = toLen;
    m.lpBuffers = &wb;
    m.dwBufferCount = 1;
    m.Control.buf = control.bytes;
    WSACMSGHDR *c = (WSACMSGHDR *)control.bytes;
    if (four)
    {
        IN_PKTINFO info;
        memset(&info, 0, sizeof(info));
        memcpy(&info.ipi_addr, a, 4);
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_PKTINFO;
        c->cmsg_len = WSA_CMSG_LEN(sizeof(info));
        memcpy(WSA_CMSG_DATA(c), &info, sizeof(info));
        m.Control.len = (ULONG)WSA_CMSG_SPACE(sizeof(info));
    }
    else
    {
        IN6_PKTINFO info;
        memset(&info, 0, sizeof(info));
        memcpy(&info.ipi6_addr, a, 16);
        info.ipi6_ifindex = ifindex;
        c->cmsg_level = IPPROTO_IPV6;
        c->cmsg_type = IPV6_PKTINFO;
        c->cmsg_len = WSA_CMSG_LEN(sizeof(info));
        memcpy(WSA_CMSG_DATA(c), &info, sizeof(info));
        m.Control.len = (ULONG)WSA_CMSG_SPACE(sizeof(info));
    }
    DWORD sent = 0;
    n = WSASendMsg(fd, &m, (DWORD)flags, &sent, nullptr, nullptr) == 0 ? (long)sent : -1;
#else
    struct iovec iov;
    iov.iov_base = (void *)data;
    iov.iov_len = size;
    struct msghdr m;
    memset(&m, 0, sizeof(m));
    m.msg_name = (void *)to;
    m.msg_namelen = toLen;
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control.bytes;
    struct cmsghdr *c = (struct cmsghdr *)control.bytes;
    if (four)
    {
  #ifdef DEST_BY_DSTADDR
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_SENDSRCADDR;
        c->cmsg_len = CMSG_LEN(4);
        memcpy(CMSG_DATA(c), a, 4);
        m.msg_controllen = CMSG_SPACE(4);
  #else
        struct in_pktinfo info;
        memset(&info, 0, sizeof(info));
        memcpy(&info.ipi_spec_dst, a, 4);    // the source; ipi_ifindex 0: any interface
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_PKTINFO;
        c->cmsg_len = CMSG_LEN(sizeof(info));
        memcpy(CMSG_DATA(c), &info, sizeof(info));
        m.msg_controllen = CMSG_SPACE(sizeof(info));
  #endif
    }
    else
    {
        struct in6_pktinfo info;
        memset(&info, 0, sizeof(info));
        memcpy(&info.ipi6_addr, a, 16);
        info.ipi6_ifindex = ifindex;
        c->cmsg_level = IPPROTO_IPV6;
        c->cmsg_type = IPV6_PKTINFO;
        c->cmsg_len = CMSG_LEN(sizeof(info));
        memcpy(CMSG_DATA(c), &info, sizeof(info));
        m.msg_controllen = CMSG_SPACE(sizeof(info));
    }
    n = (long)sendmsg(fd, &m, flags);
#endif
    if (n >= 0)
    {
        return n;
    }
    int e = lastError();
    if (wouldBlock(e) || interrupted(e))
    {
        return n;
    }
    // Not from this address (a broadcast of a network of the machine's,
    // say): as before, from the system's choice.
    return (long)sendto(fd, data, (int)size, flags, to, toLen);
}

// The key a peer is remembered by (cameTo): its address and port, IPv4 as
// IPv4 also when it came as ::ffff:a.b.c.d (a socket of IPv6 that takes
// IPv4), so that the answer finds it whichever socket it leaves by.
static std::string arrivalKey(const struct sockaddr *sa)
{
    if (sa->sa_family == AF_INET6)
    {
        const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)sa;
        if (IN6_IS_ADDR_V4MAPPED(&s6->sin6_addr))
        {
            return std::string("4", 1) + std::string((const char *)&s6->sin6_addr + 12, 4) +
                   std::string((const char *)&s6->sin6_port, 2);
        }
    }
    return peerKey(sa);
}

#ifdef MCAST_FILTER
// A group as it is kept in Sock::groups: 4 bytes for IPv4 (also when it
// comes as ::ffff:a.b.c.d), 16 for IPv6.
static std::string groupKey(const struct in6_addr &a)
{
    const char *b = (const char *)&a;
    return IN6_IS_ADDR_V4MAPPED(&a) ? std::string(b + 12, 4) : std::string(b, 16);
}

// dropped: the datagram was sent to a group that was not joined on this
// MulticastSocket (another socket on the port joined it).
static bool notJoined(Sock *s, const Dest &dest)
{
    std::string group;
    if (dest.known && dest.addr.ss_family == AF_INET)
    {
        const unsigned char *b = (const unsigned char *)&((const struct sockaddr_in *)&dest.addr)->sin_addr;
        if (b[0] >= 224 && b[0] <= 239)
        {
            group.assign((const char *)b, 4);
        }
    }
    else if (dest.known && dest.addr.ss_family == AF_INET6)
    {
        const struct in6_addr &a = ((const struct sockaddr_in6 *)&dest.addr)->sin6_addr;
        std::string key = groupKey(a);
        bool multicast = key.size() == 4 ? (unsigned char)key[0] >= 224 && (unsigned char)key[0] <= 239
                                         : IN6_IS_ADDR_MULTICAST(&a) != 0;
        if (multicast)
        {
            group = key;
        }
    }
    if (group.empty())
    {
        return false;
    }
    std::lock_guard<std::mutex> guard(s->mu);
    return std::find(s->groups.begin(), s->groups.end(), group) == s->groups.end();
}
#endif

// A group was joined (or left) on the socket: see MCAST_FILTER.
static void noteGroup(Sock *s, const struct sockaddr_storage &g, bool join)
{
#ifdef MCAST_FILTER
    std::string key;
    if (g.ss_family == AF_INET)
    {
        key.assign((const char *)&((const struct sockaddr_in *)&g)->sin_addr, 4);
    }
    else
    {
        key = groupKey(((const struct sockaddr_in6 *)&g)->sin6_addr);
    }
    std::lock_guard<std::mutex> guard(s->mu);
    if (join)
    {
        s->groups.push_back(key);
    }
    else
    {
        auto it = std::find(s->groups.begin(), s->groups.end(), key);
        if (it != s->groups.end())
        {
            s->groups.erase(it);
        }
    }
#else
    (void)s;
    (void)g;
    (void)join;
#endif
}

// nOpen(port, address, shared): address "" means every address; a name,
// every address of the name (see "UDPSocket on a name"); shared
// (MulticastSocket) lets other sockets take the same port.
RexxMethod4(RexxArrayObject, udp_open, CSTRING, port, CSTRING, address, logical_t, shared, double, left)
{
    Sock *s = nullptr;
    if (address[0] != '\0')
    {
        // left: the seconds the address's lookup may still take, < 0 for as
        // long as it takes (Network~lookupTimeout). A name is looked up a
        // slice at a time: "LOOKUP", and the method is called again (see
        // "Lookups").
        bool hasDeadline = left >= 0;
        Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
        std::shared_ptr<Lookup> found;
        int step = lookupStep(addressQuestion(address, port, SOCK_DGRAM, IPPROTO_UDP, AI_PASSIVE), true,
                              hasDeadline, deadline, found);
        if (step != 1)
        {
            return lookupWaits(context, step, hasDeadline, deadline);
        }
        if (found->rc != 0)
        {
            return gaiErrorResult(context, found->rc);
        }
        std::vector<sock_t> fds;
        int err = bindOnEvery(found->found, atoi(port), -1, shared != 0, fds);
        if (err != 0)
        {
            return errorResult(context, err);
        }
        s = new Sock(fds[0]);
        s->shared = shared != 0;
        s->listeners.assign(fds.begin() + 1, fds.end());
    }
#ifdef MCAST_SPLIT
    // A UDPSocket on every address too: a socket of IPv6 that takes IPv4 is
    // not told where an IPv4 datagram was sent to (P26).
    bool split = address[0] == '\0';
#else
    bool split = false;
#endif
    for (int attempt = 0; s == nullptr; attempt++)
    {
        sock_t fd;
        int err = openDatagram(port, shared != 0, split, fd);
        if (err != 0)
        {
            return errorResult(context, err);
        }
        s = new Sock(fd);
        s->shared = shared != 0;
#ifdef MCAST_SPLIT
        if (split && socketFamily(fd) == AF_INET6)
        {
            // The IPv4 half, on the same port. A port the system chose for
            // IPv6 may be somebody's over IPv4: then another one.
            int e = ensureHelper(s);
            if (e != 0)
            {
                closesock(fd);
                delete s;
                s = nullptr;
                if (e == EADDRINUSE && atoi(port) == 0 && attempt < 16)
                {
                    continue;
                }
                return errorResult(context, e);
            }
            s->split = true;
        }
#endif
    }
    // On every address ("0.0.0.0" and "::" too, each of its family: Rony,
    // 19/12/2026): where each datagram was sent to (P26)
    s->wantDest = address[0] == '\0' || boundToEvery(s->fd);
    for (sock_t fd : allSockets(s))
    {
#ifdef MCAST_FILTER
        if (shared)
        {
            s->filter = true;
        }
#endif
        if (s->wantDest || s->filter)
        {
            wantDestination(fd);
        }
        datagramBuffers(fd);
        connReset(fd, false);
        setBlocking(fd, false);
        if (shared)
        {
            onlyJoinedGroups(fd);
        }
    }
    setCself(context, s);
    return statusResult(context, "OK");
}

// The address to send to (or connect to): host and port resolved, in the
// form the socket takes (IPv4 as ::ffff:a.b.c.d on an IPv6 socket that
// takes IPv4). Returns nullptr and fills to/len, or an error result, or
// "LOOKUP" while a name is being looked up.
// On a name (see "UDPSocket on a name"), index is the socket to send on:
// the one the last datagram of one of the host's addresses came to, or else
// the first socket of the family of the host's first address that has one
// (IPv4 before IPv6, as above).
static RexxArrayObject datagramTarget(RexxMethodContext *context, Sock *s, const char *host, const char *port,
                                      struct sockaddr_storage &to, socklen_type &toLen, double left,
                                      size_t &index)
{
    index = 0;
    // left: the seconds the lookup may still take, < 0 for as long as it
    // takes (Network~lookupTimeout): "TIMEOUT" when they run out.
    bool hasDeadline = left >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    struct sockaddr_storage me;
    socklen_type meLen = sizeof(me);
    if (getsockname(s->fd, (struct sockaddr *)&me, &meLen) != 0)
    {
        return errorResult(context, lastError());
    }
    bool takes4 = me.ss_family == AF_INET;
    bool takes6 = me.ss_family == AF_INET6;
    if (takes6)
    {
        int v6only = 0;
        socklen_type len = sizeof(v6only);
        getsockopt(s->fd, IPPROTO_IPV6, IPV6_V6ONLY, (char *)&v6only, &len);
        takes4 = v6only == 0;
    }

    // A name is looked up a slice at a time: "LOOKUP", and the method is
    // called again (see "Lookups").
    std::shared_ptr<Lookup> list;
    int step = lookupStep(addressQuestion(host, port, SOCK_DGRAM, IPPROTO_UDP, 0), true, hasDeadline, deadline, list);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (list->rc != 0)
    {
        return gaiErrorResult(context, list->rc);
    }
    const Found *v4 = nullptr, *v6 = nullptr;
    for (const Found &ai : list->found)
    {
        if (ai.family == AF_INET && v4 == nullptr)
        {
            v4 = &ai;
        }
        if (ai.family == AF_INET6 && v6 == nullptr)
        {
            v6 = &ai;
        }
    }
    memset(&to, 0, sizeof(to));
    if (!s->listeners.empty())
    {
        std::vector<sock_t> all = allSockets(s);
        const Found *pick = nullptr;
        {
            std::lock_guard<std::mutex> guard(s->mu);
            for (const Found &ai : list->found)
            {
                auto it = s->cameTo.find(arrivalKey((const struct sockaddr *)&ai.addr));
                if (it != s->cameTo.end() && it->second.index < all.size() && all[it->second.index] != BAD_SOCKET)
                {
                    pick = &ai;
                    index = it->second.index;
                    break;
                }
            }
        }
        for (const Found *ai : {v4, v6})
        {
            for (size_t i = 0; pick == nullptr && ai != nullptr && i < all.size(); i++)
            {
                if (all[i] != BAD_SOCKET && socketFamily(all[i]) == ai->family)
                {
                    pick = ai;
                    index = i;
                }
            }
        }
        if (pick == nullptr)
        {
#ifdef _WIN32
            return errorResult(context, WSAEAFNOSUPPORT);
#else
            return errorResult(context, EAFNOSUPPORT);
#endif
        }
        memcpy(&to, &pick->addr, pick->len);
        toLen = pick->len;
        return nullptr;
    }
    bool found = true;
#ifdef MCAST_SPLIT
    // In two: IPv4 goes out through the IPv4 half, as IPv4.
    bool asIPv4 = me.ss_family == AF_INET || (s->split && v4 != nullptr);
#else
    bool asIPv4 = me.ss_family == AF_INET;
#endif
    if (v4 != nullptr && asIPv4)
    {
        memcpy(&to, &v4->addr, v4->len);
        toLen = v4->len;
    }
    else if (v4 != nullptr && takes4)
    {
        const struct sockaddr_in *a = (const struct sockaddr_in *)&v4->addr;
        struct sockaddr_in6 *m = (struct sockaddr_in6 *)&to;
        m->sin6_family = AF_INET6;
        m->sin6_port = a->sin_port;
        unsigned char *b = (unsigned char *)&m->sin6_addr;
        b[10] = 0xff;
        b[11] = 0xff;
        memcpy(b + 12, &a->sin_addr, 4);
        toLen = sizeof(struct sockaddr_in6);
    }
    else if (v6 != nullptr && takes6)
    {
        memcpy(&to, &v6->addr, v6->len);
        toLen = v6->len;
    }
    else
    {
        found = false;
    }
    if (!found)
    {
#ifdef _WIN32
        return errorResult(context, WSAEAFNOSUPPORT);
#else
        return errorResult(context, EAFNOSUPPORT);
#endif
    }
    return nullptr;
}

/*----------------------------------------------------------------------------*/
/* Datagrams through a SOCKS5 proxy (UDP ASSOCIATE, RFC 1928)                 */
/*                                                                            */
/* The proxy gives an address and a port of its own, its relay. A datagram is */
/* sent there after a header with where it is to go; those that come back     */
/* have one with where they come from. The UDP socket is connected to the     */
/* relay, so that the system takes the proxy's datagrams only. All of it      */
/* lasts as long as the TCP connection on which it was asked for (control),   */
/* which is kept, and watched: nothing more comes on it but its end. With     */
/* Kerberos (RFC 1961) each datagram, header and all, is one of its messages. */
/*                                                                            */
/* What the socket has is taken from it, read, and dropped or kept (kept): a  */
/* peek, available and select look at what is kept. A datagram of Kerberos'   */
/* could not be read twice.                                                   */
/*----------------------------------------------------------------------------*/

struct UdpRelay
{
    sock_t fd = BAD_SOCKET;              // the UDP socket, until a Sock or a DtlsEndpoint has it
    Sock *control = nullptr;             // the connection to the proxy
    bool here = false;                   // socks5: names are looked up here, not by the proxy
    bool dtls = false;                   // a DTLSSocket's: the handshake says who the peer is
    std::atomic<bool> ended{false};      // the proxy has closed control
    // What follows, under mu
    std::mutex mu;
    int error = 0;                       // an error of the socket, not told yet
    struct Kept { std::string from, data; };
    std::deque<Kept> kept;
    // connect's peer, all as in a header: 1, 4 bytes or 4, 16 bytes or 3, a
    // length and a name; and the port. A name's address is not known until an
    // answer brings it (settled).
    std::string peer;                    // "": not connected
    std::string name;                    // the name, while peer is one or was
    bool sent = false;                   // something has gone to peer
};

static void relayClose(UdpRelay *r)
{
    if (r != nullptr)
    {
        closeSock(r->control);
    }
}

static void relayFree(UdpRelay *r)
{
    if (r != nullptr)
    {
        if (r->fd != BAD_SOCKET)
        {
            closesock(r->fd);
        }
        freeSock(r->control);
        delete r;
    }
}

// The bytes a header's address takes, its kind included, without the port; 0,
// it is none.
static size_t relayAddressSize(const char *p, size_t n)
{
    size_t size = n == 0 ? 0 : p[0] == 1 ? 5 : p[0] == 4 ? 17 : p[0] == 3 && n > 1 && p[1] != 0 ? 2 + (size_t)(unsigned char)p[1] : 0;
    return size + 2 <= n ? size : 0;
}

// A header's address and port, from bytes of 4 or 16; IPv4 written as IPv6 is IPv4.
static std::string relayAddress(const void *bytes, size_t n, int port)
{
    static const unsigned char mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    const char *b = (const char *)bytes;
    if (n == 16 && memcmp(b, mapped, 12) == 0)
    {
        b += 12;
        n = 4;
    }
    std::string a(1, n == 4 ? '\1' : '\4');
    a.append(b, n);
    a.push_back((char)(port >> 8));
    a.push_back((char)(port & 255));
    return a;
}

// ... as text.
static void relayText(const std::string &a, std::string &host, int &port)
{
    host.clear();
    port = 0;
    if (a.size() < 4)
    {
        return;
    }
    port = (unsigned char)a[a.size() - 2] << 8 | (unsigned char)a[a.size() - 1];
    char buf[INET6_ADDRSTRLEN] = "";
    if (a[0] == 3)
    {
        host = a.substr(2, a.size() - 4);
    }
    else if (inet_ntop(a[0] == 1 ? AF_INET : AF_INET6, (void *)(a.data() + 1), buf, sizeof(buf)) != nullptr)
    {
        host = buf;
    }
}

static bool sameName(const std::string &a, const std::string &b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y)
           { return tolower((unsigned char)x) == tolower((unsigned char)y); });
}

// Whether the proxy has closed the connection that the association lives on.
// What it may say there is of no use, and dropped.
static bool relayEnded(UdpRelay *r)
{
    if (r->ended)
    {
        return true;
    }
    std::lock_guard<std::mutex> guard(r->control->mu);
    char junk[1024];
    for (int i = 0; i < 64; i++)
    {
        long n = r->control->fd == BAD_SOCKET ? 0 : (long)recv(r->control->fd, junk, sizeof(junk), 0);
        if (n > 0)
        {
            continue;
        }
        if (n < 0 && interrupted(lastError()))
        {
            continue;
        }
        if (n == 0 || !wouldBlock(lastError()))
        {
            r->ended = true;
        }
        break;
    }
    return r->ended;
}

// A datagram that could not be delivered: Dante says so as a machine does, with
// a "port unreachable", but in its own name (Windows calls it a reset). Over
// IPv4 only: over IPv6 it says nothing (Rony, 27/12/2026: rony/dante-ipv6).
static bool relayRefused(int e)
{
#ifdef _WIN32
    return e == WSAECONNREFUSED || e == WSAECONNRESET;
#else
    return e == ECONNREFUSED;
#endif
}

// Whether that is to be dropped: as without a proxy, only a socket with a peer
// (connect) hears of it (Rony, 26/12/2026).
static bool relayDrops(UdpRelay *r, int e)
{
    if (!relayRefused(e))
    {
        return false;
    }
    std::lock_guard<std::mutex> guard(r->mu);
    return r->peer.empty();
}

// The error of a relay: 0, the proxy has ended the association; else the
// socket's, whose other end is the proxy; a refusal is the peer's.
static RexxArrayObject relayError(RexxMethodContext *context, int e)
{
    if (e == 0)
    {
        return errorArray(context, "the proxy has closed the connection, and its datagrams end with it", "EOF", 0, "", "PROXY");
    }
    if (relayRefused(e))
    {
        return errorResult(context, refusedError());
    }
    return errorArray(context, "the proxy does not take the datagrams: " + errorText(e), errInfo(e).name, e, systemText(e), "PROXY");
}

// A datagram for the proxy: to, as in a header, and data. 1; 0, it would be too
// long; -1, Kerberos cannot make it.
static int relayWrap(UdpRelay *r, const std::string &to, const char *data, size_t size, std::string &out)
{
    out.assign("\0\0\0", 3);
    out += to;
    if (size > 65507 - out.size())
    {
        return 0;
    }
    out.append(data, size);
    Sock *o = r->control->outer;
    if (o == nullptr || o->messages == nullptr)
    {
        return 1;
    }
    std::string made;
    {
        std::lock_guard<std::mutex> guard(o->mu);
        Kerberized *k = o->messages;
        if (out.size() > k->longest)
        {
            return 0;
        }
        if (!k->logon->logon.wrap(out.data(), out.size(), k->encipher, made))
        {
            return -1;
        }
    }
    if (made.size() > 65507 - 4)
    {
        return 0;
    }
    out.assign("\1\3", 2);
    out.push_back((char)(made.size() >> 8));
    out.push_back((char)(made.size() & 255));
    out += made;
    return 1;
}

// One of the proxy's: false, it is none, or a fragment (SOCKS5's own: RFC 1928
// lets us drop them).
static bool relayUnwrap(UdpRelay *r, const char *p, size_t n, std::string &from, std::string &data)
{
    std::string plain;
    Sock *o = r->control->outer;
    if (o != nullptr && o->messages != nullptr)
    {
        if (n <= 4 || p[0] != 1 || p[1] != 3 || ((size_t)(unsigned char)p[2] << 8 | (unsigned char)p[3]) != n - 4)
        {
            return false;
        }
        bool enciphered = false;
        std::lock_guard<std::mutex> guard(o->mu);
        if (!o->messages->logon->logon.unwrap(std::string(p + 4, n - 4), plain, enciphered) || (o->messages->encipher && !enciphered))
        {
            return false;
        }
        p = plain.data();
        n = plain.size();
    }
    if (n < 4 || p[2] != 0)
    {
        return false;
    }
    size_t size = relayAddressSize(p + 3, n - 3);
    if (size == 0)
    {
        return false;
    }
    from.assign(p + 3, size + 2);
    if (from[0] == 4)
    {
        from = relayAddress(from.data() + 1, 16, (unsigned char)from[17] << 8 | (unsigned char)from[18]);
    }
    data.assign(p + 3 + size + 2, n - 3 - size - 2);
    return true;
}

// Whether a datagram from there is the peer's (under mu). A name that the proxy
// looks up has no address yet: any on the peer's port will do, once something
// has been sent there; for UDP, the first one settles it (Rony, 25/12/2026).
static bool relayFrom(UdpRelay *r, const std::string &from)
{
    if (r->peer.empty())
    {
        return true;
    }
    if (r->peer[0] == 3 && !r->sent)
    {
        return false;
    }
    if (from == r->peer)
    {
        return true;
    }
    if (from.compare(from.size() - 2, 2, r->peer, r->peer.size() - 2, 2) != 0)
    {
        return false;
    }
    if (from[0] == 3)
    {
        return !r->name.empty() && sameName(from.substr(2, from.size() - 4), r->name);
    }
    if (r->peer[0] != 3)
    {
        return false;
    }
    if (!r->dtls)
    {
        r->peer = from;
    }
    return true;
}

// The next datagram for the program, in kept (under mu): 1, there is one; 0,
// nothing more has arrived; 2, only others' so far; -1, an error, in error.
static int relayFill(UdpRelay *r, sock_t fd)
{
    if (!r->kept.empty())
    {
        return 1;
    }
    if (r->error != 0)
    {
        return -1;
    }
    std::vector<char> buf(65536);
    for (int i = 0; i < 64; i++)
    {
        long n = (long)recv(fd, buf.data(), (int)buf.size(), 0);
        if (n < 0)
        {
            int e = lastError();
            if (interrupted(e))
            {
                continue;
            }
            if (wouldBlock(e))
            {
                return 0;
            }
            if (relayRefused(e) && r->peer.empty())
            {
                continue;                // see relayDrops
            }
            r->error = e;
            return -1;
        }
        UdpRelay::Kept k;
        if (relayUnwrap(r, buf.data(), (size_t)n, k.from, k.data) && relayFrom(r, k.from))
        {
            r->kept.push_back(k);
            return 1;
        }
    }
    return 2;
}

// select: whether receive would not wait.
static bool relayReady(Sock *s)
{
    UdpRelay *r = s->relay;
    bool ended = relayEnded(r);              // first: what came before the end is given
    std::lock_guard<std::mutex> guard(r->mu);
    int f = relayFill(r, s->fd);
    return f == 1 || f == -1 || (f == 0 && ended);
}

// UDPSocket's receive and peek (udpReceive says what they return).
static RexxArrayObject relayReceive(RexxMethodContext *context, Sock *s, double timeout, bool peek)
{
    UdpRelay *r = s->relay;
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0), sliceEnd = sliceFromNow();
    for (;;)
    {
        bool ended = relayEnded(r);
        UdpRelay::Kept k;
        int f, e = 0;
        {
            std::lock_guard<std::mutex> guard(r->mu);
            f = relayFill(r, s->fd);
            if (f == 1)
            {
                k = r->kept.front();
                if (!peek)
                {
                    r->kept.pop_front();
                }
            }
            else if (f == -1)
            {
                e = r->error;
                if (!peek)
                {
                    r->error = 0;
                }
            }
        }
        if (s->closing)
        {
            return closedResult(context);
        }
        if (f == 1)
        {
            std::string host, local;
            int port = 0, localPort = 0;
            relayText(k.from, host, port);
            struct sockaddr_storage me;
            socklen_type meLen = sizeof(me);
            memset(&me, 0, sizeof(me));
            if (getsockname(s->fd, (struct sockaddr *)&me, &meLen) == 0)
            {
                addressText((struct sockaddr *)&me, local, localPort);
            }
            RexxArrayObject a = statusResult(context, "OK", context->NewString(k.data.data(), k.data.size()));
            context->ArrayAppendString(a, host.c_str(), host.size());
            context->ArrayAppend(a, context->WholeNumber(port));
            context->ArrayAppendString(a, local.c_str(), local.size());
            return a;
        }
        if (f == -1)
        {
            return relayError(context, ended || relayEnded(r) ? 0 : e);
        }
        if (f == 0 && ended)
        {
            return relayError(context, 0);
        }
        int w = 1, err = 0;
        if (f == 0)
        {
            std::vector<sock_t> fds = {s->fd, r->control->fd};
            w = waitSliceAll(fds, POLLIN, hasDeadline, deadline, &err);
        }
        if (s->closing)
        {
            return closedResult(context);
        }
        if (w == 0 || (f == 2 && hasDeadline && msLeft(hasDeadline, deadline) <= 0))
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2 || (w == 1 && Clock::now() >= sliceEnd))
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

// Where to send to, as in a header: an address; a name, for the proxy to look
// up, or looked up here, IPv4 first (many proxies have no IPv6). As
// datagramTarget.
static RexxArrayObject relayTarget(RexxMethodContext *context, UdpRelay *r, const char *host, const char *port,
                                   double left, std::string &to)
{
    int number = atoi(port);
    unsigned char b[16];
    if (inet_pton(AF_INET, host, b) == 1)
    {
        to = relayAddress(b, 4, number);
        return nullptr;
    }
    if (inet_pton(AF_INET6, host, b) == 1)
    {
        to = relayAddress(b, 16, number);
        return nullptr;
    }
    if (!r->here)
    {
        size_t n = strlen(host);         // 1 to 255: oosockets.cls sees to it
        to = std::string("\3") + (char)n + host + (char)(number >> 8) + (char)(number & 255);
        return nullptr;
    }
    bool hasDeadline = left >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    std::shared_ptr<Lookup> list;
    int step = lookupStep(addressQuestion(host, port, SOCK_DGRAM, IPPROTO_UDP, 0), true, hasDeadline, deadline, list);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (list->rc != 0 || list->found.empty())
    {
        return gaiErrorResult(context, list->rc != 0 ? list->rc : EAI_NONAME);
    }
    const Found *pick = &list->found[0];
    for (const Found &f : list->found)
    {
        pick = pick->family != AF_INET && f.family == AF_INET ? &f : pick;
    }
    to = pick->family == AF_INET ? relayAddress(&((const struct sockaddr_in *)&pick->addr)->sin_addr, 4, number)
                                 : relayAddress(&((const struct sockaddr_in6 *)&pick->addr)->sin6_addr, 16, number);
    return nullptr;
}

// connect (to "": disconnect). What was kept of others' goes, and an error (the
// socket's own: forgetError): it was of what was sent before.
static void relayConnect(UdpRelay *r, const std::string &to)
{
    std::lock_guard<std::mutex> guard(r->mu);
    r->error = 0;
    r->peer = to;
    r->name = !to.empty() && to[0] == 3 ? to.substr(2, to.size() - 4) : "";
    r->sent = false;
    std::deque<UdpRelay::Kept> all;
    all.swap(r->kept);
    for (const UdpRelay::Kept &k : all)
    {
        if (relayFrom(r, k.from))
        {
            r->kept.push_back(k);
        }
    }
}

// The datagram that UDPSocket's send sends to the proxy; host "": to the peer.
// Else what send returns.
static RexxArrayObject relayMessage(RexxMethodContext *context, Sock *s, const char *data, size_t size,
                                    const char *host, const char *port, double left, std::string &out)
{
    UdpRelay *r = s->relay;
    std::string to;
    if (host[0] != '\0')
    {
        RexxArrayObject bad = relayTarget(context, r, host, port, left, to);
        if (bad != nullptr)
        {
            return bad;
        }
    }
    if (relayEnded(r))
    {
        return s->closing ? closedResult(context) : relayError(context, 0);
    }
    if (to.empty())
    {
        std::lock_guard<std::mutex> guard(r->mu);
        to = r->peer;
        r->sent = true;
    }
    int made = relayWrap(r, to, data, size, out);
#ifdef _WIN32
    const int tooLong = WSAEMSGSIZE;
#else
    const int tooLong = EMSGSIZE;
#endif
    return made == 1 ? nullptr : errorResult(context, made == 0 ? tooLong : wireCut());
}

// nAddress("R"): the peer, as far as it is known: a name's address, once an
// answer has brought it ("" until then).
// named: its name, then (a Datagram has what the proxy says).
static void relayPeerText(UdpRelay *r, std::string &host, int &port, bool named = false)
{
    std::lock_guard<std::mutex> guard(r->mu);
    relayText(r->peer, host, port);
    if (r->peer.empty() || (r->peer[0] == 3 && !named))
    {
        host.clear();
    }
}

static RexxArrayObject relayPeer(RexxMethodContext *context, UdpRelay *r)
{
    std::string host;
    int port = 0;
    relayPeerText(r, host, port);
    RexxArrayObject a = statusResult(context, "OK", context->String(host.c_str(), host.size()));
    context->ArrayAppend(a, context->WholeNumber(port));
    return a;
}

// nRelay(address, port, here, peer, peerPort): TCPSocket's, that has asked for
// an association: "OK" and a Pointer with it, and with its UDP socket, connected
// to the relay at address and port; or an error. The TCPSocket has no
// connection any more: the association has. peer, a DTLSSocket's host ("":
// none): a name for the proxy to look up, or an address.
RexxMethod6(RexxArrayObject, socket_relay, CSELF, cself, CSTRING, address, CSTRING, port, logical_t, here,
            CSTRING, peer, CSTRING, peerPort)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    std::shared_ptr<Lookup> list;            // an address, as text: no waiting
    if (lookupStep(addressQuestion(address, port, SOCK_DGRAM, IPPROTO_UDP, AI_NUMERICHOST), true, false, Clock::now(), list) != 1
        || list->rc != 0 || list->found.empty())
    {
        return errorArray(context, "the proxy did not say where it takes the datagrams", "EPROTO", 0, "", "PROXY");
    }
    const Found &at = list->found[0];
    sock_t fd = socket(at.family, SOCK_DGRAM, IPPROTO_UDP);
    int e = fd == BAD_SOCKET ? lastError() : 0;
    if (e == 0)
    {
        prepareSocket(fd);
        e = connect(fd, (const struct sockaddr *)&at.addr, at.len) != 0 ? lastError() : connectedToItself(fd) ? refusedError() : 0;
    }
    if (e != 0)
    {
        if (fd != BAD_SOCKET)
        {
            closesock(fd);
        }
        return relayError(context, e);
    }
    datagramBuffers(fd);
    connReset(fd, true);
    setBlocking(fd, false);
    setBlocking(s->fd, false);
    UdpRelay *r = new UdpRelay;
    r->fd = fd;
    r->control = s;
    r->here = here != 0;
    if (peer[0] != '\0')
    {
        std::string to;
        r->here = false;                     // looked up already, if it was to be
        relayTarget(context, r, peer, peerPort, 0, to);
        r->dtls = true;
        relayConnect(r, to);
        r->sent = true;
    }
    context->SetObjectVariable("CSELF", context->NewPointer(nullptr));
    return statusResult(context, "OK", context->NewPointer(r));
}

// nAdoptRelay(relay): what nRelay has returned: a UDPSocket's, from now on.
RexxMethod1(RexxArrayObject, udp_adopt_relay, RexxArrayObject, relay)
{
    if (context->ArrayItems(relay) != 2)
    {
        return relay;                        // the error
    }
    UdpRelay *r = (UdpRelay *)context->PointerValue((RexxPointerObject)context->ArrayAt(relay, 2));
    Sock *s = new Sock(r->fd);
    r->fd = BAD_SOCKET;
    s->relay = r;
    setCself(context, s);
    return statusResult(context, "OK");
}

// nConnect(host, port): from now on, send goes there and only its
// datagrams are received.
static void noteBound(Sock *s, sock_t fd);
static int disconnectSocket(sock_t fd, const struct sockaddr_storage &bound, socklen_type boundLen);

// A UDP socket that the system has connected to itself (it gave the socket
// the very port it connects to: nobody is there, and the socket would
// receive its own datagrams): the connect is undone and refused, as TCP's
// and DTLS's are (Rony, 11/12/2026, udpself.rex). bound: what it was bound
// to before (noteBound).
static bool udpSelfRefused(sock_t fd, const struct sockaddr_storage &bound, socklen_type boundLen)
{
    if (!connectedToItself(fd))
    {
        return false;
    }
    disconnectSocket(fd, bound, boundLen);
    connReset(fd, false);
    return true;
}

// An error that the socket has pending is of the peer it was connected to:
// another connect, or a disconnect, leaves it behind.
static void forgetError(Sock *s)
{
    for (sock_t fd : allSockets(s))
    {
        if (fd != BAD_SOCKET)
        {
            int e = 0;
            socklen_type len = sizeof(e);
            getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&e, &len);
#ifdef _WIN32
            // Windows has it in the queue, among the datagrams: those at the
            // head go; a datagram (WSAEMSGSIZE: one byte does not hold it) stays.
            char c;
            for (int i = 0; i < 64; i++)
            {
                if (recv(fd, &c, 1, MSG_PEEK) != SOCKET_ERROR || WSAGetLastError() != WSAECONNRESET)
                {
                    break;
                }
                recv(fd, &c, 1, 0);
            }
#endif
        }
    }
}

RexxMethod4(RexxArrayObject, udp_connect, CSELF, cself, CSTRING, host, CSTRING, port, double, left)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (s->relay != nullptr)
    {
        std::string peer;
        RexxArrayObject no = relayTarget(context, s->relay, host, port, left, peer);
        if (no != nullptr)
        {
            return no;
        }
        forgetError(s);
        relayConnect(s->relay, peer);
        return statusResult(context, "OK");
    }
    struct sockaddr_storage to;
    socklen_type toLen = 0;
    size_t index = 0;
    RexxArrayObject bad = datagramTarget(context, s, host, port, to, toLen, left, index);
    if (bad != nullptr)
    {
        return bad;
    }
    forgetError(s);
    if (!s->listeners.empty())
    {
        // On a name: the socket of the peer's family is connected and, from
        // now on, the only one read and sent on; an earlier connect of
        // another is undone (not on FreeBSD, where a disconnected socket
        // receives nothing ever again: see udp_disconnect; nobody reads it
        // while this one is connected).
        sock_t fd = allSockets(s)[index];
        if (s->connected && s->connIndex != index)
        {
#ifndef __FreeBSD__
            sock_t old = peerSocket(s);
            disconnectSocket(old, s->bound, s->boundLen);
            connReset(old, false);
#endif
            s->connected = false;
        }
        if (!s->connected)
        {
            noteBound(s, fd);
        }
        if (connect(fd, (struct sockaddr *)&to, toLen) != 0)
        {
            return errorResult(context, lastError());
        }
        if (udpSelfRefused(fd, s->bound, s->boundLen))
        {
            s->connected = false;
            return errorResult(context, refusedError());
        }
        s->connIndex = index;
        s->connected = true;
        connReset(fd, true);
        return statusResult(context, "OK");
    }
#ifdef MCAST_SPLIT
    if (s->split)
    {
        // The half the peer is on is connected and, from now on, the only
        // one read and sent on; an earlier connect of the other is undone.
        bool v4 = to.ss_family == AF_INET;
        if (!s->connected || s->only != (v4 ? 4 : 6))
        {
            if (v4)
            {
                s->helperBoundLen = sizeof(s->helperBound);
                if (getsockname(s->helper, (struct sockaddr *)&s->helperBound, &s->helperBoundLen) != 0)
                {
                    s->helperBoundLen = 0;
                }
            }
            else
            {
                noteBound(s, s->fd);
            }
        }
        struct sockaddr none;
        memset(&none, 0, sizeof(none));
        none.sa_family = AF_UNSPEC;
  #if defined(__NetBSD__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__DragonFly__) || defined(__OpenBSD__)
        none.sa_len = sizeof(none);
  #endif
        connect(v4 ? s->fd : s->helper, &none, sizeof(none));
        if (connect(v4 ? s->helper : s->fd, (struct sockaddr *)&to, toLen) != 0)
        {
            return errorResult(context, lastError());
        }
        if (v4 ? udpSelfRefused(s->helper, s->helperBound, s->helperBoundLen)
               : udpSelfRefused(s->fd, s->bound, s->boundLen))
        {
            s->connected = false;
            return errorResult(context, refusedError());
        }
        s->only = v4 ? 4 : 6;
        s->connected = true;
        return statusResult(context, "OK");
    }
#endif
    if (!s->connected)
    {
        noteBound(s, s->fd);
    }
    if (connect(s->fd, (struct sockaddr *)&to, toLen) != 0)
    {
        return errorResult(context, lastError());
    }
    if (udpSelfRefused(s->fd, s->bound, s->boundLen))
    {
        s->connected = false;
        return errorResult(context, refusedError());
    }
    s->connected = true;
    connReset(s->fd, true);
    return statusResult(context, "OK");
}

// Undoes a connect (P8): the socket of IPv6 or IPv4 is connected to
// "nothing" (disconnectOnly). Linux also lets go of the port of a socket bound
// to port 0 (measured: the next send took another), so it is bound again
// to the same address and port, which a UDPSocket keeps, as Java's. macOS
// keeps the port but puts a socket bound to one address on every address
// again (XNU's udp_disconnect; measured): that cannot be undone without
// making another socket, which would lose its options and groups.
static int disconnectOnly(sock_t fd);
static int disconnectSocket(sock_t fd, const struct sockaddr_storage &bound, socklen_type boundLen)
{
    int e = disconnectOnly(fd);
    if (e != 0)
    {
        return e;
    }
    struct sockaddr_storage after;
    socklen_type afterLen = sizeof(after);
    if (boundLen > 0 && getsockname(fd, (struct sockaddr *)&after, &afterLen) == 0)
    {
        unsigned short now = after.ss_family == AF_INET6 ? ((struct sockaddr_in6 *)&after)->sin6_port
                                                         : ((struct sockaddr_in *)&after)->sin_port;
        if (now == 0 && bind(fd, (const struct sockaddr *)&bound, boundLen) != 0)
        {
            return lastError();
        }
    }
    return 0;
}

// The end a UDP socket was bound to, before its first connect.
static void noteBound(Sock *s, sock_t fd)
{
    s->boundLen = sizeof(s->bound);
    if (getsockname(fd, (struct sockaddr *)&s->bound, &s->boundLen) != 0)
    {
        s->boundLen = 0;
    }
}

static int disconnectOnly(sock_t fd)
{
    int rc;
#if defined(_WIN32) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
    // Windows, macOS and the BSDs: the family's address of zeros (as the
    // JDK's disconnect0). macOS answers EADDRNOTAVAIL for a socket of IPv6
    // and has disconnected it (measured, CI).
    struct sockaddr_storage ss;
    socklen_type len = sizeof(ss);
    if (getsockname(fd, (struct sockaddr *)&ss, &len) != 0)
    {
        return lastError();
    }
    int family = ss.ss_family;
    memset(&ss, 0, sizeof(ss));
    ss.ss_family = (unsigned short)family;
    len = family == AF_INET6 ? sizeof(struct sockaddr_in6) : sizeof(struct sockaddr_in);
  #ifndef _WIN32
    ((struct sockaddr *)&ss)->sa_len = (unsigned char)len;
  #endif
    rc = connect(fd, (struct sockaddr *)&ss, len);
#else
    struct sockaddr none;
    memset(&none, 0, sizeof(none));
    none.sa_family = AF_UNSPEC;
    rc = connect(fd, &none, sizeof(none));
#endif
    if (rc == 0)
    {
        return 0;
    }
    int e = lastError();
    // Whatever the system answered, a socket with no peer any more is
    // disconnected (macOS: EADDRNOTAVAIL; the BSDs: EAFNOSUPPORT).
    struct sockaddr_storage peer;
    socklen_type peerLen = sizeof(peer);
    if (getpeername(fd, (struct sockaddr *)&peer, &peerLen) != 0)
    {
        return 0;
    }
    return e;
}

// nDisconnect: see disconnectSocket.
RexxMethod1(RexxArrayObject, udp_disconnect, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (s->relay != nullptr)
    {
        forgetError(s);
        relayConnect(s->relay, "");
        return statusResult(context, "OK");
    }
    forgetError(s);
#ifdef __FreeBSD__
    // FreeBSD 14 takes a disconnected UDP socket out of its lookup table
    // and does not put it back: it sends, and receives nothing ever again,
    // whichever way it is disconnected; nor can it be bound again, since it
    // keeps its port (measured, platforms.yml, FreeBSD 14.3). The socket
    // stays connected, and this system has no disconnect.
    (void)disconnectSocket;
    return errorArray(context, "disconnect is not supported on this system", "EOPNOTSUPP", EOPNOTSUPP,
                      "", "SOCKET");
#else
#ifdef MCAST_SPLIT
    if (s->split)
    {
        // Both halves read and sent on again (only one was connected).
        int e = disconnectSocket(s->only == 4 ? s->helper : s->fd, s->only == 4 ? s->helperBound : s->bound,
                                 s->only == 4 ? s->helperBoundLen : s->boundLen);
        if (e != 0)
        {
            return errorResult(context, e);
        }
        s->only = 0;
        s->connected = false;
        return statusResult(context, "OK");
    }
#endif
    sock_t was = peerSocket(s);              // on a name: the one that was connected
    int e = disconnectSocket(was, s->bound, s->boundLen);
    if (e != 0)
    {
        return errorResult(context, e);
    }
    s->connected = false;
    s->connIndex = 0;
    connReset(was, false);
    return statusResult(context, "OK");
#endif
}

// The most a datagram can carry to an address: 65,507 bytes over IPv4 (an
// IPv4 address mapped into IPv6 too), 65,535 less the IP and UDP headers,
// and 65,527 over IPv6. Checked here, since not every system refuses more
// (NetBSD 11 takes 65,508 bytes for 127.0.0.1 and reports nothing:
// measured, platforms.yml).
static size_t maxDatagram(const struct sockaddr *to)
{
    if (to->sa_family == AF_UNIX)
    {
        return (size_t)0x7fffffff;     // the system's own limit (P16's rest)
    }
    if (to->sa_family == AF_INET6
        && !IN6_IS_ADDR_V4MAPPED(&((const struct sockaddr_in6 *)to)->sin6_addr))
    {
        return 65527;
    }
    return 65507;
}

// The system's buffer for what a datagram socket sends is full: waits until
// it has room, at most until the deadline or the end of the slice. 1: try
// again; 0: the time is over; 2: the slice is; -1: an error, in *err.
// test: there is never room (OOSOCKETS_TEST_SEND_FULL, test builds only).
static int sendBufferFull(sock_t fd, bool test, bool hasDeadline, Clock::time_point deadline,
                          Clock::time_point sliceEnd, int *err)
{
    Clock::time_point now = Clock::now();
    if (hasDeadline && now >= deadline)
    {
        return 0;
    }
    if (now >= sliceEnd)
    {
        return 2;
    }
    Clock::time_point until = hasDeadline && deadline < sliceEnd ? deadline : sliceEnd;
    if (test)
    {
        std::this_thread::sleep_until(until);
        return 1;
    }
    return waitFor(fd, POLLOUT, true, until, err) < 0 ? -1 : 1;
}

// nSend(data, host, port): one datagram; host "" on a connected socket.
// left: the seconds a lookup may still take; limit: those that send may wait
// while the system's buffer is full (sendTimeout; < 0: as long as it takes):
// "AGAIN" and the seconds left of them (called again, for HALT), "TIMEOUT".
RexxMethod6(RexxArrayObject, udp_send, CSELF, cself, RexxStringObject, data, CSTRING, host, CSTRING, port,
            double, left, double, limit)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    const char *p = context->StringData(data);
    size_t size = context->StringLength(data);
    if (size > 0x7fffffff)
    {
#ifdef _WIN32
        return errorResult(context, WSAEMSGSIZE);
#else
        return errorResult(context, EMSGSIZE);
#endif
    }
    struct sockaddr_storage to;
    socklen_type toLen = 0;
    sock_t out = s->fd;
    std::string message;
    if (s->relay != nullptr)
    {
        RexxArrayObject no = relayMessage(context, s, p, size, host, port, left, message);
        if (no != nullptr)
        {
            return no;
        }
        p = message.data();
        size = message.size();
        host = "";                           // to the proxy, which the socket is connected to
    }
    if (host[0] != '\0')
    {
        size_t index = 0;
        RexxArrayObject bad = datagramTarget(context, s, host, port, to, toLen, left, index);
        if (bad != nullptr)
        {
            return bad;
        }
        if (!s->listeners.empty())
        {
            out = allSockets(s)[index];      // on a name: see datagramTarget
        }
#ifdef MCAST_V4_HELPER
        else
        {
            int e = viaHelper(s, to, toLen, out);
            if (e != 0)
            {
                return errorResult(context, e);
            }
        }
#endif
#ifdef MCAST_SPLIT
        if (s->split && to.ss_family == AF_INET)
        {
            out = s->helper;
        }
#endif
    }
    else
    {
        out = peerSocket(s);
        socklen_type len = sizeof(to);
        memset(&to, 0, sizeof(to));
        if (getpeername(out, (struct sockaddr *)&to, &len) != 0)
        {
            to.ss_family = AF_UNSPEC;        // not connected: the system says so
        }
    }
    if (to.ss_family != AF_UNSPEC && size > maxDatagram((struct sockaddr *)&to))
    {
#ifdef _WIN32
        return errorResult(context, WSAEMSGSIZE);
#else
        return errorResult(context, EMSGSIZE);
#endif
    }
    // On every address (P26): to a peer that sent here, from the address it
    // sent to.
    Dest from;
    if (s->wantDest && host[0] != '\0')
    {
        std::lock_guard<std::mutex> guard(s->mu);
        auto it = s->cameTo.find(arrivalKey((const struct sockaddr *)&to));
        if (it != s->cameTo.end())
        {
            from = it->second.dest;
        }
    }
    bool hasDeadline = limit >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? limit : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        if (testMs("OOSOCKETS_TEST_SEND_FULL") > 0)
        {
            int st = sendBufferFull(out, true, hasDeadline, deadline, sliceEnd, nullptr);
            if (st != 1)
            {
                return st == 0 ? statusResult(context, "TIMEOUT")
                               : statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            continue;
        }
        long n = host[0] != '\0'
                 ? sendFrom(out, p, size, SEND_FLAGS, (struct sockaddr *)&to, toLen, &from)
                 : (long)send(out, p, (int)size, SEND_FLAGS);
        if (n >= 0)
        {
            return statusResult(context, "OK");
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (wouldBlock(e))
        {
            // The send buffer is full: it empties at the network's pace.
            int err = 0;
            int st = sendBufferFull(out, false, hasDeadline, deadline, sliceEnd, &err);
            if (st < 0)
            {
                return s->closing ? closedResult(context) : errorResult(context, err);
            }
            if (st == 0)
            {
                return statusResult(context, "TIMEOUT");
            }
            if (st == 2)
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            continue;
        }
        if (s->relay != nullptr)
        {
            bool ended = relayEnded(s->relay);
            if (!ended && relayDrops(s->relay, e))
            {
                continue;                // of an earlier datagram: this one has not gone yet
            }
            return relayError(context, ended ? 0 : e);
        }
        return errorResult(context, e);
    }
}

// What limits a Unix datagram (P16's (e), probes/unix-dgram-size/README.md):
// the sender's SO_SNDBUF on Linux, DragonFly, macOS, NetBSD and OpenBSD, and
// on the last three the receiver's SO_RCVBUF too (a datagram bigger than it is
// ENOBUFS, as a full queue is: the sender cannot tell them apart). So there
// a UnixDatagramSocket makes its receive buffer as large as the system takes
// (Rony, 12/12/2026), and a send that the system finds too long
// (EMSGSIZE) makes the send buffer large enough, once, but never within
// UNIX_DGRAM_MARGIN of the largest: there a sender takes a datagram as large
// as its buffer, and a receiver at its largest up to 106 bytes less than its
// size, a band that would wait for ever.
#if !defined(_WIN32) && (defined(__APPLE__) || defined(__NetBSD__) || defined(__OpenBSD__))
  #define UNIX_DGRAM_RECEIVER_LIMITS 1
#endif
// Where ENOBUFS is both a full queue and a datagram bigger than the
// receiver's whole buffer: those three, and FreeBSD (a receiver whose
// buffer a program made smaller than 8,192 bytes).
#if defined(UNIX_DGRAM_RECEIVER_LIMITS) || (!defined(_WIN32) && defined(__FreeBSD__))
  #define UNIX_DGRAM_ENOBUFS_EITHER 1
#endif
static const int UNIX_DGRAM_MARGIN = 4096;

#ifdef UNIX_DGRAM_RECEIVER_LIMITS
// The largest value of opt (SO_SNDBUF, SO_RCVBUF) that the system takes on
// fd, found by trying (once per process and option), as it reads back:
// macOS takes up to 512 MiB without an error and keeps 6 or 8 MiB
// (kern.ipc.maxsockbuf). fd keeps it.
static int largestBuffer(sock_t fd, int opt)
{
    static std::atomic<int> found[2];
    std::atomic<int> &known = found[opt == SO_RCVBUF ? 1 : 0];
    int v = known.load();
    if (v > 0 && setsockopt(fd, SOL_SOCKET, opt, (const char *)&v, sizeof(v)) == 0)
    {
        return v;
    }
    long lo = 0, hi = 1L << 30;
    while (lo < hi)
    {
        long mid = (lo + hi + 1) / 2;
        int m = (int)mid;
        if (setsockopt(fd, SOL_SOCKET, opt, (const char *)&m, sizeof(m)) == 0)
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    v = (int)lo;
    if (v > 0)
    {
        setsockopt(fd, SOL_SOCKET, opt, (const char *)&v, sizeof(v));
        int back = 0;
        socklen_type len = sizeof(back);
        if (getsockopt(fd, SOL_SOCKET, opt, (char *)&back, &len) == 0 && back > 0 && back < v)
        {
            v = back;
        }
        known.store(v);
    }
    return v;
}
#endif

// A UnixDatagramSocket's receive buffer, as large as the system takes,
// where the receiver's buffer limits a datagram.
static void unixWidenReceive(sock_t fd)
{
#ifdef UNIX_DGRAM_RECEIVER_LIMITS
    largestBuffer(fd, SO_RCVBUF);
#else
    (void)fd;
#endif
}

// After EMSGSIZE for a datagram of size bytes: makes fd's send buffer large
// enough for it, if the system takes that; true if it did (send again).
static bool unixWidenSend(sock_t fd, size_t size)
{
#if defined(_WIN32) || defined(__FreeBSD__) || defined(__sun)
    // Windows has no Unix datagrams; FreeBSD (8,192) and Solaris (65,536)
    // have a limit no buffer changes.
    (void)fd; (void)size;
    return false;
#else
    int now = 0;
    socklen_type len = sizeof(now);
    if (getsockopt(fd, SOL_SOCKET, SO_SNDBUF, (char *)&now, &len) != 0)
    {
        return false;
    }
    if (size > (size_t)(INT_MAX - 2 * UNIX_DGRAM_MARGIN))
    {
        return false;
    }
    int want = (int)size + UNIX_DGRAM_MARGIN;
  #ifdef UNIX_DGRAM_RECEIVER_LIMITS
    // A probe socket, so that fd's own buffer is not changed by the search.
    sock_t probe = socket(AF_UNIX, SOCK_DGRAM, 0);
    int largest = 0;
    if (probe != BAD_SOCKET)
    {
        largest = largestBuffer(probe, SO_SNDBUF);
        int rcvLargest = largestBuffer(probe, SO_RCVBUF);
        if (rcvLargest > 0 && rcvLargest < largest)
        {
            largest = rcvLargest;
        }
        closesock(probe);
    }
    // The send buffer never above largest - UNIX_DGRAM_MARGIN: there a
    // sender takes a datagram as large as its buffer, and a receiver at its
    // largest takes up to 106 bytes less than its size (measured).
    if (largest <= UNIX_DGRAM_MARGIN || size > (size_t)(largest - UNIX_DGRAM_MARGIN))
    {
        return false;                  // no receiver here could take it
    }
    if (want > largest - UNIX_DGRAM_MARGIN)
    {
        want = largest - UNIX_DGRAM_MARGIN;
    }
  #endif
    if (want <= now)
    {
        return false;                  // as large already: the limit is not the buffer
    }
    return setsockopt(fd, SOL_SOCKET, SO_SNDBUF, (const char *)&want, sizeof(want)) == 0;
#endif
}

// Each datagram's sender (P16's (b), Rony 11/12/2026), where the system
// tells it with the datagram: Linux (SO_PASSCRED, SCM_CREDENTIALS: the
// sender's real user id), FreeBSD (LOCAL_CREDS_PERSISTENT, SCM_CREDS2),
// NetBSD (LOCAL_CREDS, SCM_CREDS), Solaris and illumos (SO_RECVUCRED,
// SCM_UCRED), DragonFly (SO_PASSCRED, SCM_CREDS). The real user id everywhere (Rony, 12/12/2026): the only one
// Linux tells with a datagram; the BSDs and Solaris tell both. A
// connection's peer is its effective user id. macOS, OpenBSD and Windows
// have no way: DGRAM_SENDER undefined.
#if defined(__linux__) && defined(SO_PASSCRED)
  #define DGRAM_SENDER 1
#elif defined(__FreeBSD__) && defined(LOCAL_CREDS_PERSISTENT) && defined(SCM_CREDS2)
  #define DGRAM_SENDER 1
#elif defined(__NetBSD__) && defined(LOCAL_CREDS) && defined(SCM_CREDS)
  #define DGRAM_SENDER 1
#elif defined(__sun) && defined(SO_RECVUCRED) && defined(SCM_UCRED)
  #define DGRAM_SENDER 1
#elif defined(__DragonFly__) && defined(SO_PASSCRED) && defined(SCM_CREDS)
  #define DGRAM_SENDER 1
#endif

// Asks the system to tell each datagram's sender on a UnixDatagramSocket's
// fd: true if it will.
static bool askForSenders(sock_t fd)
{
#ifdef DGRAM_SENDER
    int on = 1;
  #if defined(__linux__) || defined(__DragonFly__)
    return setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &on, sizeof(on)) == 0;
  #elif defined(__FreeBSD__)
    return setsockopt(fd, 0, LOCAL_CREDS_PERSISTENT, &on, sizeof(on)) == 0;
  #elif defined(__NetBSD__)
    return setsockopt(fd, 0, LOCAL_CREDS, &on, sizeof(on)) == 0;
  #else
    return setsockopt(fd, SOL_SOCKET, SO_RECVUCRED, &on, sizeof(on)) == 0;
  #endif
#else
    (void)fd;
    return false;
#endif
}

// One datagram from a UnixDatagramSocket's fd that asked for its senders
// (askForSenders), as recvfrom, and its sender in dest.
static long receiveWithSender(sock_t fd, std::vector<char> &buf, int flags, struct sockaddr_storage &from,
                              socklen_type &fromLen, Dest &dest)
{
#ifdef DGRAM_SENDER
    struct iovec iov;
    iov.iov_base = buf.data();
    iov.iov_len = buf.size();
    union
    {
        struct cmsghdr align;
        char bytes[4096];              // NetBSD's sockcred has every group in it
    } control;
    struct msghdr m;
    memset(&m, 0, sizeof(m));
    m.msg_name = &from;
    m.msg_namelen = fromLen;
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control.bytes;
    m.msg_controllen = sizeof(control.bytes);
    long n = (long)recvmsg(fd, &m, flags);
    if (n < 0)
    {
        return n;
    }
    fromLen = m.msg_namelen;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c != nullptr; c = CMSG_NXTHDR(&m, c))
    {
        if (c->cmsg_level != SOL_SOCKET)
        {
            continue;
        }
  #if defined(__linux__)
        if (c->cmsg_type == SCM_CREDENTIALS && c->cmsg_len >= CMSG_LEN(sizeof(struct ucred)))
        {
            struct ucred u;
            memcpy(&u, CMSG_DATA(c), sizeof(u));
            dest.senderPid = u.pid > 0 ? (long long)u.pid : -1;   // 0: not in our pid namespace
            dest.senderHasUid = true;
            dest.senderUid = (unsigned long long)u.uid;
        }
  #elif defined(__FreeBSD__)
        if (c->cmsg_type == SCM_CREDS2 && c->cmsg_len >= CMSG_LEN(sizeof(struct sockcred2)))
        {
            struct sockcred2 u;
            memcpy(&u, CMSG_DATA(c), sizeof(u));
            dest.senderPid = u.sc_pid > 0 ? (long long)u.sc_pid : -1;
            dest.senderHasUid = true;
            dest.senderUid = (unsigned long long)u.sc_uid;   // the real id
        }
  #elif defined(__NetBSD__)
        if (c->cmsg_type == SCM_CREDS && c->cmsg_len >= CMSG_LEN(sizeof(struct sockcred)))
        {
            struct sockcred u;
            memcpy(&u, CMSG_DATA(c), sizeof(u));
            dest.senderPid = u.sc_pid > 0 ? (long long)u.sc_pid : -1;
            dest.senderHasUid = true;
            dest.senderUid = (unsigned long long)u.sc_uid;   // the real id
        }
  #elif defined(__DragonFly__)
        if (c->cmsg_type == SCM_CREDS && c->cmsg_len >= CMSG_LEN(sizeof(struct cmsgcred)))
        {
            struct cmsgcred u;
            memcpy(&u, CMSG_DATA(c), sizeof(u));
            dest.senderPid = u.cmcred_pid > 0 ? (long long)u.cmcred_pid : -1;
            dest.senderHasUid = true;
            dest.senderUid = (unsigned long long)u.cmcred_uid;   // the real id
        }
  #else
        if (c->cmsg_type == SCM_UCRED)
        {
            const ucred_t *u = (const ucred_t *)CMSG_DATA(c);
            pid_t pid = ucred_getpid(u);
            uid_t uid = ucred_getruid(u);                       // the real id
            dest.senderPid = pid > 0 ? (long long)pid : -1;
            if (uid != (uid_t)-1)
            {
                dest.senderHasUid = true;
                dest.senderUid = (unsigned long long)uid;
            }
        }
  #endif
    }
    return n;
#else
    (void)dest;
    return (long)recvfrom(fd, buf.data(), (int)buf.size(), flags, (struct sockaddr *)&from, &fromLen);
#endif
}

// One datagram from fd, as recvfrom, and where it was sent to when the
// socket asks (wantDest, filter); dropped: see notJoined.
static long receiveOne(Sock *s, sock_t fd, std::vector<char> &buf, struct sockaddr_storage &from,
                       socklen_type &fromLen, bool &dropped, Dest &dest, int flags = 0)
{
    dropped = false;
    dest = Dest();
    if (s->dgramCreds)
    {
        return receiveWithSender(fd, buf, flags, from, fromLen, dest);
    }
    if (!s->wantDest && !s->filter)
    {
        return (long)recvfrom(fd, buf.data(), (int)buf.size(), flags, (struct sockaddr *)&from, &fromLen);
    }
    long n = receiveWithDest(fd, buf.data(), buf.size(), flags, from, fromLen, dest);
#ifdef MCAST_FILTER
    if (n >= 0 && s->filter)
    {
        dropped = notJoined(s, dest);
        if (dropped && (flags & MSG_PEEK) != 0)
        {
            // not for this socket: a peek must not see it again, so it goes
            struct sockaddr_storage other;
            socklen_type otherLen = sizeof(other);
            recvfrom(fd, buf.data(), (int)buf.size(), 0, (struct sockaddr *)&other, &otherLen);
        }
    }
#endif
    return n;
}

// A UnixDatagramSocket's datagram may be bigger than UDP's 64 KiB (Linux:
// as big as the sender's buffer, 208 KiB and more): the buffer is made as
// big as the socket's own buffer, and on Linux as the next datagram, which
// it says (MSG_TRUNC with MSG_PEEK), so that nothing is cut off.
static void unixDatagramRoom(sock_t fd, std::vector<char> &buf)
{
    size_t want = 65536;
#ifdef __linux__
    int rcv = 0;
    socklen_type len = sizeof(rcv);
    if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, (char *)&rcv, &len) == 0 && rcv > 0 && (size_t)rcv > want)
    {
        want = (size_t)rcv;
    }
    char c;
    ssize_t n = recv(fd, &c, 1, MSG_PEEK | MSG_TRUNC | MSG_DONTWAIT);
    if (n > 0 && (size_t)n > want)
    {
        want = (size_t)n;
    }
#elif !defined(_WIN32)
    // What waits (FIONREAD: every datagram queued, or the next one), which
    // the next datagram does not exceed; else the socket's buffer. Not the
    // buffer alone: on macOS and the BSDs it is made as large as the system
    // takes (unixWidenReceive), megabytes for every receive.
    int queued = -1;
  #ifdef FIONREAD
    if (ioctl(fd, FIONREAD, &queued) != 0)
    {
        queued = -1;
    }
  #endif
    if (queued >= 0)
    {
        if ((size_t)queued > want)
        {
            want = (size_t)queued;
        }
    }
    else
    {
        int rcv = 0;
        socklen_type len = sizeof(rcv);
        if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, (char *)&rcv, &len) == 0 && rcv > 0 && (size_t)rcv > want)
        {
            want = (size_t)rcv;
        }
    }
#else
    (void)fd;                          // Windows: no Unix datagrams
#endif
    if (buf.size() < want)
    {
        buf.resize(want);
    }
}

// nReceive(timeout): "OK", data, address, port and the address the
// datagram came to (on every address, as the system says: P26; where it
// does not, the socket's own, "::" or "0.0.0.0"); or "TIMEOUT"; or "AGAIN"
// and the seconds left; or an error.
// timeout < 0: as long as it takes. nPeek(timeout): the same, but the
// datagram stays, and is what the next receive returns (P6).
static RexxArrayObject udpReceive(RexxMethodContext *context, Sock *s, double timeout, bool peek)
{
    if (s == nullptr || s->fd == BAD_SOCKET || s->closing)
    {
        return closedResult(context);
    }
    if (s->relay != nullptr)
    {
        return relayReceive(context, s, timeout, peek);
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::vector<char> buf(65536);
    std::vector<sock_t> order;
    std::vector<int> index;
    int drops = 0;
    for (;;)
    {
        // The sockets to read (readOrder): the first that has a datagram,
        // or an error to report, ends the round.
        readOrder(s, order, index);
        if (s->unixDgram)
        {
            unixDatagramRoom(s->fd, buf);
        }
        struct sockaddr_storage from;
        socklen_type fromLen = sizeof(from);
        bool dropped = false;
        Dest dest;
        int flags = peek ? MSG_PEEK : 0;
        long n = -1;
        size_t at = 0;
        for (size_t k = 0; k < order.size(); k++)
        {
            // The helper (see "MulticastSocket"): what is sent to the port
            // over IPv4 may reach it rather than this socket.
            fromLen = sizeof(from);
            memset(&from, 0, sizeof(from));
            at = k;
            n = receiveOne(s, order[k], buf, from, fromLen, dropped, dest, flags);
            if (n >= 0 || !wouldBlock(lastError()))
            {
                break;
            }
        }
        int e = n < 0 ? lastError() : 0;
        if (n >= 0 && !dropped)
        {
            if (!s->listeners.empty())
            {
                // On a name: after a receive, the next socket first; after
                // a peek, this one again (the datagram peeked is the one
                // received).
                s->nextListener = (size_t)index[at] + (peek ? 0 : 1);
            }
            else
            {
                s->peekedHelper = peek && index[at] < 0;
            }
            if (!s->listeners.empty() || s->wantDest)
            {
                // Where this peer's datagrams come to (on a name: the
                // socket; on every address: the address, P26): its answer
                // leaves from there (see datagramTarget, udp_send).
                std::string key = arrivalKey((const struct sockaddr *)&from);
                Arrival arrival;
                arrival.index = index[at] < 0 ? 0 : (size_t)index[at];
                arrival.dest = dest;
                std::lock_guard<std::mutex> guard(s->mu);
                auto it = s->cameTo.find(key);
                if (it != s->cameTo.end())
                {
                    it->second = arrival;
                }
                else
                {
                    if (s->cameOrder.size() >= REPLY_PEERS)
                    {
                        s->cameTo.erase(s->cameOrder.front());
                        s->cameOrder.pop_front();
                    }
                    s->cameTo[key] = arrival;
                    s->cameOrder.push_back(key);
                }
            }
        }
        // close in another activity wakes the wait (Linux: as an empty
        // datagram); that is not something received.
        if (s->closing)
        {
            return closedResult(context);
        }
        if (n >= 0 && dropped)
        {
            // Not for this socket (MCAST_FILTER): as if it had not come. The
            // deadline still counts, and HALT is looked at now and then.
            if (hasDeadline && msLeft(hasDeadline, deadline) <= 0)
            {
                return statusResult(context, "TIMEOUT");
            }
            if (++drops >= 64)
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            continue;
        }
        if (n >= 0)
        {
            std::string host;
            int port = 0;
            addressText((struct sockaddr *)&from, host, port);
            // Where it was sent to (P26: a socket on every address asks the
            // system), else the address of the socket it came to.
            std::string local;
            int localPort = 0;
            struct sockaddr_storage me;
            socklen_type meLen = sizeof(me);
            memset(&me, 0, sizeof(me));        // AF_UNIX: a system may fill in the family alone
            if (dest.known)
            {
                addressText((struct sockaddr *)&dest.addr, local, localPort);
            }
            else if (getsockname(order[at], (struct sockaddr *)&me, &meLen) == 0)
            {
                addressText((struct sockaddr *)&me, local, localPort);
            }
            RexxArrayObject r = context->NewArray(8);
            context->ArrayAppendString(r, "OK", 2);
            context->ArrayAppend(r, context->NewString(buf.data(), (size_t)n));
            context->ArrayAppendString(r, host.c_str(), host.size());
            context->ArrayAppend(r, context->WholeNumber(port));
            context->ArrayAppendString(r, local.c_str(), local.size());
            if (s->unixDgram)
            {
                // A UnixDatagramSocket's: the sender's process and user id
                // ("": not told), and 0, or why the system tells neither.
                std::string pid = dest.senderPid >= 0 ? std::to_string(dest.senderPid) : "";
                std::string uid = dest.senderHasUid ? std::to_string(dest.senderUid) : "";
                context->ArrayAppendString(r, pid.c_str(), pid.size());
                context->ArrayAppendString(r, uid.c_str(), uid.size());
#ifdef _WIN32
                context->ArrayAppend(r, context->WholeNumber(s->dgramCreds ? 0 : WSAEOPNOTSUPP));
#else
                context->ArrayAppend(r, context->WholeNumber(s->dgramCreds ? 0 : EOPNOTSUPP));
#endif
            }
            return r;
        }
        if (interrupted(e))
        {
            continue;
        }
        if (wouldBlock(e))
        {
            int err = 0;
            int w = waitSliceAll(order, POLLIN, hasDeadline, deadline, &err);
            if (s->closing)
            {
                return closedResult(context);
            }
            if (w == 0)
            {
                return statusResult(context, "TIMEOUT");
            }
            if (w == 2)
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            if (w < 0)
            {
                return errorResult(context, err);
            }
            continue;
        }
#ifdef _WIN32
        if (e == WSAECONNRESET && s->connected)
        {
            e = WSAECONNREFUSED;     // the "port unreachable" that Linux and macOS call so
        }
#endif
        RexxArrayObject r = errorResult(context, e);
#ifdef __linux__
        // Linux takes the error off the socket in a peek too; the other
        // systems leave it for the receive that follows (measured, CI,
        // 19/12/2026). Here oosockets.cls keeps it.
        if (peek)
        {
            context->ArrayPut(r, context->String("TAKEN"), 7);
        }
#endif
        return r;
    }
}

RexxMethod2(RexxArrayObject, udp_receive, CSELF, cself, double, timeout)
{
    return udpReceive(context, (Sock *)cself, timeout, false);
}

RexxMethod2(RexxArrayObject, udp_peek, CSELF, cself, double, timeout)
{
    return udpReceive(context, (Sock *)cself, timeout, true);
}

// nAvailable: "OK" and the size of the next datagram, 0 if none waits (or
// the socket is closed). Looked at, not taken: the system's own count
// (FIONREAD) is of every datagram that waits on Windows, and has the
// addresses in it on macOS.
RexxMethod1(RexxArrayObject, udp_available, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET || s->closing)
    {
        return statusResult(context, "OK", context->WholeNumber(0));
    }
    if (s->relay != nullptr)
    {
        std::lock_guard<std::mutex> guard(s->relay->mu);
        size_t next = relayFill(s->relay, s->fd) == 1 ? s->relay->kept.front().data.size() : 0;
        return statusResult(context, "OK", context->WholeNumber((wholenumber_t)next));
    }
    std::vector<char> buf(65536);
    std::vector<sock_t> fds;
    std::vector<int> index;
    readOrder(s, fds, index);                // as receive looks (P6)
    for (sock_t fd : fds)
    {
        long n = (long)recv(fd, buf.data(), (int)buf.size(), MSG_PEEK);
        if (n > 0)
        {
            return statusResult(context, "OK", context->WholeNumber(n));
        }
    }
    return statusResult(context, "OK", context->WholeNumber(0));
}

// nBroadcast(value): SO_BROADCAST. value 1 or 0 sets it, -1 only asks.
RexxMethod2(RexxArrayObject, udp_broadcast, CSELF, cself, int, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (value >= 0)
    {
        int flag = value ? 1 : 0;
        if (setsockopt(s->fd, SOL_SOCKET, SO_BROADCAST, (const char *)&flag, sizeof(flag)) != 0)
        {
            return errorResult(context, lastError());
        }
        for (sock_t l : s->listeners)        // on a name: its other sockets
        {
            if (l != BAD_SOCKET)
            {
                setsockopt(l, SOL_SOCKET, SO_BROADCAST, (const char *)&flag, sizeof(flag));
            }
        }
        if (s->helper != BAD_SOCKET)          // on every address, where split: IPv4's
        {
            setsockopt(s->helper, SOL_SOCKET, SO_BROADCAST, (const char *)&flag, sizeof(flag));
        }
    }
    int flag = 0;
    socklen_type len = sizeof(flag);
    if (getsockopt(s->fd, SOL_SOCKET, SO_BROADCAST, (char *)&flag, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(flag ? 1 : 0));
}


/*----------------------------------------------------------------------------*/
/* MulticastSocket                                                            */
/*                                                                            */
/* A UDPSocket whose port other sockets may share, that joins groups. What    */
/* each system accepts differs (probes/multicast, measured on the four CI     */
/* systems): a socket of IPv6 that takes IPv4 joins an IPv4 group at the IP   */
/* level on Linux and Windows (MCAST_JOIN_GROUP), and only as ::ffff:a.b.c.d  */
/* at the IPv6 level on macOS (IPV6_JOIN_GROUP); a datagram such a socket     */
/* sends to an IPv4 group takes its TTL from IP_MULTICAST_TTL but its         */
/* loopback from IPV6_MULTICAST_LOOP on Linux. So each join tries the ways in */
/* turn, and each option is set at both levels.                              */
/*----------------------------------------------------------------------------*/

#ifdef _WIN32
  #include <iphlpapi.h>
#else
  #include <net/if.h>
  #include <ifaddrs.h>
#endif

#ifndef IPV6_JOIN_GROUP
  #define IPV6_JOIN_GROUP IPV6_ADD_MEMBERSHIP
  #define IPV6_LEAVE_GROUP IPV6_DROP_MEMBERSHIP
#endif

static int socketFamily(sock_t fd)
{
    struct sockaddr_storage me;
    socklen_type len = sizeof(me);
    if (getsockname(fd, (struct sockaddr *)&me, &len) != 0)
    {
        return AF_UNSPEC;
    }
    return me.ss_family;
}

static void setSaLen(struct sockaddr_storage &ss)
{
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)
    ss.ss_len = ss.ss_family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
#else
    (void)ss;
#endif
}

static bool sameAddress(const struct sockaddr *a, const struct sockaddr *b)
{
    if (a->sa_family != b->sa_family)
    {
        return false;
    }
    if (a->sa_family == AF_INET)
    {
        return memcmp(&((const struct sockaddr_in *)a)->sin_addr, &((const struct sockaddr_in *)b)->sin_addr, 4) == 0;
    }
    if (a->sa_family == AF_INET6)
    {
        return memcmp(&((const struct sockaddr_in6 *)a)->sin6_addr, &((const struct sockaddr_in6 *)b)->sin6_addr, 16) == 0;
    }
    return false;
}

// An interface, by index ("3"), name ("eth0", "en0"; on Windows also its
// friendly name, "Ethernet 3") or one of its addresses ("192.168.1.10").
// "" is 0, the system's choice. false if there is no such interface.
static bool interfaceIndex(const char *what, unsigned &index)
{
    index = 0;
    if (what[0] == '\0')
    {
        return true;
    }
    bool digits = true;
    for (const char *p = what; *p; p++)
    {
        digits = digits && *p >= '0' && *p <= '9';
    }
    if (digits)
    {
        index = (unsigned)strtoul(what, nullptr, 10);
        return index != 0;
    }
    index = if_nametoindex(what);
    if (index != 0)
    {
        return true;
    }
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_flags = AI_NUMERICHOST;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    struct addrinfo *list = nullptr;
    bool isAddr = getaddrinfo(what, nullptr, &hints, &list) == 0;
#ifdef _WIN32
    ULONG size = 16384;
    std::vector<char> buf(size);
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    if (rc == ERROR_BUFFER_OVERFLOW)
    {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    }
    if (rc == NO_ERROR)
    {
        std::wstring name = wide(what);              // UTF-8, as interfaces gives it
        for (IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a != nullptr && index == 0; a = a->Next)
        {
            if (!isAddr && a->FriendlyName != nullptr && _wcsicmp(a->FriendlyName, name.c_str()) == 0)
            {
                index = a->IfIndex != 0 ? a->IfIndex : a->Ipv6IfIndex;
            }
            for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; isAddr && u != nullptr; u = u->Next)
            {
                if (sameAddress(u->Address.lpSockaddr, list->ai_addr))
                {
                    index = list->ai_family == AF_INET ? a->IfIndex : a->Ipv6IfIndex;
                }
            }
        }
    }
#else
    struct ifaddrs *ifs = nullptr;
    if (isAddr && getifaddrs(&ifs) == 0)
    {
        for (struct ifaddrs *a = ifs; a != nullptr && index == 0; a = a->ifa_next)
        {
            if (a->ifa_addr != nullptr && sameAddress(a->ifa_addr, list->ai_addr))
            {
                index = if_nametoindex(a->ifa_name);
            }
        }
        freeifaddrs(ifs);
    }
#endif
    if (list != nullptr)
    {
        freeaddrinfo(list);
    }
    return index != 0;
}

#ifndef _WIN32
// An IPv4 address of the interface with this index, for the systems that
// name an interface so in the IPv4 options (NetBSD, Solaris and its kin:
// no ip_mreqn, and no MCAST_JOIN_GROUP on NetBSD). 0: any.
static bool interfaceIPv4(unsigned index, struct in_addr &out)
{
    out.s_addr = htonl(INADDR_ANY);
    if (index == 0)
    {
        return true;
    }
    bool found = false;
    struct ifaddrs *ifs = nullptr;
    if (getifaddrs(&ifs) == 0)
    {
        for (struct ifaddrs *a = ifs; a != nullptr && !found; a = a->ifa_next)
        {
            if (a->ifa_addr != nullptr && a->ifa_addr->sa_family == AF_INET && if_nametoindex(a->ifa_name) == index)
            {
                out = ((struct sockaddr_in *)a->ifa_addr)->sin_addr;
                found = true;
            }
        }
        freeifaddrs(ifs);
    }
    return found;
}
#endif

/*----------------------------------------------------------------------------*/
/* This machine (P11): its name, its interfaces and their addresses.          */
/*----------------------------------------------------------------------------*/

// One interface, as the system lists it.
struct Iface
{
    std::string name;
    unsigned index = 0;
    bool up = false;
    bool loopback = false;
    bool multicast = false;
    std::vector<std::string> addresses;
};

// The interfaces, in the system's order; false (and e the error) if they
// cannot be listed.
static bool listInterfaces(std::vector<Iface> &out, int &e)
{
#ifdef _WIN32
    ULONG size = 16384;
    std::vector<char> buf(size);
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    if (rc == ERROR_BUFFER_OVERFLOW)
    {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    }
    if (rc != NO_ERROR)
    {
        e = (int)rc;
        return false;
    }
    for (IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a != nullptr; a = a->Next)
    {
        Iface i;
        // The friendly name ("Ethernet"), which joinGroup and
        // networkInterface take on Windows.
        i.name = a->FriendlyName != nullptr ? narrow(a->FriendlyName) : std::string(a->AdapterName);
        i.index = a->IfIndex != 0 ? a->IfIndex : a->Ipv6IfIndex;
        i.up = a->OperStatus == IfOperStatusUp;
        i.loopback = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
        i.multicast = (a->Flags & IP_ADAPTER_NO_MULTICAST) == 0;
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u != nullptr; u = u->Next)
        {
            std::string text;
            int port;
            addressText(u->Address.lpSockaddr, text, port);
            if (!text.empty())
            {
                i.addresses.push_back(text);
            }
        }
        out.push_back(i);
    }
    return true;
#else
    struct ifaddrs *ifs = nullptr;
    if (getifaddrs(&ifs) != 0)
    {
        e = errno;
        return false;
    }
    for (struct ifaddrs *a = ifs; a != nullptr; a = a->ifa_next)
    {
        if (a->ifa_name == nullptr)
        {
            continue;
        }
        Iface *i = nullptr;
        for (auto &k : out)
        {
            if (k.name == a->ifa_name)
            {
                i = &k;
            }
        }
        if (i == nullptr)
        {
            Iface n;
            n.name = a->ifa_name;
            n.index = if_nametoindex(a->ifa_name);
            out.push_back(n);
            i = &out.back();
        }
        i->up = i->up || (a->ifa_flags & IFF_UP) != 0;
        i->loopback = i->loopback || (a->ifa_flags & IFF_LOOPBACK) != 0;
        i->multicast = i->multicast || (a->ifa_flags & IFF_MULTICAST) != 0;
        if (a->ifa_addr != nullptr && (a->ifa_addr->sa_family == AF_INET || a->ifa_addr->sa_family == AF_INET6))
        {
            std::string text;
            int port;
            addressText(a->ifa_addr, text, port);
            if (!text.empty())
            {
                i->addresses.push_back(text);
            }
        }
    }
    freeifaddrs(ifs);
    return true;
#endif
}

static RexxArrayObject listError(RexxMethodContext *context, int e)
{
#ifdef _WIN32
    return errorArray(context, "the network interfaces cannot be listed: " + systemText(e), "", e,
                      systemText(e), "SOCKET");
#else
    return errorResult(context, e);
#endif
}

// nInterfaces: "OK" and an array of interfaces, each an array: name,
// index, up, loopback, multicast (1 or 0), and an array of its addresses.
RexxMethod0(RexxArrayObject, socket_interfaces)
{
    std::vector<Iface> all;
    int e = 0;
    if (!listInterfaces(all, e))
    {
        return listError(context, e);
    }
    RexxArrayObject r = context->NewArray(all.size());
    for (auto &i : all)
    {
        RexxArrayObject one = context->NewArray(6);
        context->ArrayAppendString(one, i.name.c_str(), i.name.size());
        context->ArrayAppend(one, context->UnsignedInt32ToObject(i.index));
        context->ArrayAppend(one, context->Logical(i.up));
        context->ArrayAppend(one, context->Logical(i.loopback));
        context->ArrayAppend(one, context->Logical(i.multicast));
        RexxArrayObject addrs = context->NewArray(i.addresses.size());
        for (auto &a : i.addresses)
        {
            context->ArrayAppendString(addrs, a.c_str(), a.size());
        }
        context->ArrayAppend(one, addrs);
        context->ArrayAppend(r, one);
    }
    return statusResult(context, "OK", r);
}

// nLocalAddresses: "OK" and the addresses of the interfaces that are up,
// those of loopback interfaces last (P11).
RexxMethod0(RexxArrayObject, socket_local_addresses)
{
    std::vector<Iface> all;
    int e = 0;
    if (!listInterfaces(all, e))
    {
        return listError(context, e);
    }
    RexxArrayObject r = context->NewArray(8);
    for (int loop = 0; loop < 2; loop++)
    {
        for (auto &i : all)
        {
            if (i.up && i.loopback == (loop == 1))
            {
                for (auto &a : i.addresses)
                {
                    context->ArrayAppendString(r, a.c_str(), a.size());
                }
            }
        }
    }
    return statusResult(context, "OK", r);
}

// nLocalHostName: "OK" and this machine's name (gethostname).
RexxMethod0(RexxArrayObject, socket_local_host_name)
{
    char name[256] = "";
    if (gethostname(name, sizeof(name) - 1) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->String(name));
}

/*----------------------------------------------------------------------------*/
/* DNS records (P21's second half)                                            */
/*                                                                            */
/* Network~lookup(name, type) asks the name servers itself, in oosockets.cls, */
/* over a UDPSocket (a TCPSocket when the answer does not fit), and reads the */
/* answer there: the same code on every system, with the timeouts and HALT of */
/* those classes, as Java's and Python's DNS clients do. What Rexx cannot     */
/* get is here: a random question id, and Windows' name servers (on the other */
/* systems oosockets.cls reads /etc/resolv.conf).                             */
/*----------------------------------------------------------------------------*/

// nDnsSetup: "OK", an id (0 to 65535, from the system's randomness), and an
// Array of the name servers' addresses: Windows', those of the interfaces
// that are up, each once; elsewhere empty.
RexxMethod0(RexxArrayObject, network_dns_setup)
{
    unsigned short id16 = 0;
    if (!systemRandom(&id16, sizeof(id16)))
    {
        return errorArray(context, "the system gives no random numbers", "EIO", 0, "", "SOCKET");
    }
    unsigned id = id16;
    RexxArrayObject servers = context->NewArray(0);
#ifdef _WIN32
    ULONG size = 16384;
    std::vector<char> buf(size);
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_UNICAST;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    if (rc == ERROR_BUFFER_OVERFLOW)
    {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES *)buf.data(), &size);
    }
    if (rc != NO_ERROR)
    {
        return errorResult(context, (int)rc);
    }
    std::vector<std::string> seen;
    for (IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)buf.data(); a != nullptr; a = a->Next)
    {
        if (a->OperStatus != IfOperStatusUp)
        {
            continue;
        }
        for (IP_ADAPTER_DNS_SERVER_ADDRESS *d = a->FirstDnsServerAddress; d != nullptr; d = d->Next)
        {
            const struct sockaddr *sa = d->Address.lpSockaddr;
            if (sa == nullptr)
            {
                continue;
            }
            // fec0:0:0:ffff::1 to ::3: what Windows lists where an interface
            // has no IPv6 name server (the old site-local "well-known" ones)
            if (sa->sa_family == AF_INET6)
            {
                const unsigned char *b = ((const struct sockaddr_in6 *)sa)->sin6_addr.s6_addr;
                if (b[0] == 0xfe && (b[1] & 0xc0) == 0xc0)
                {
                    continue;
                }
            }
            std::string text;
            int port;
            addressText(sa, text, port);
            if (text.empty() || std::find(seen.begin(), seen.end(), text) != seen.end())
            {
                continue;
            }
            seen.push_back(text);
            context->ArrayAppendString(servers, text.c_str(), text.size());
        }
    }
#endif
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppend(r, context->WholeNumber((wholenumber_t)id));
    context->ArrayAppend(r, servers);
    return r;
}

// The IPv4 outgoing interface, by index (0: the system's choice).
static int setIf4(sock_t fd, unsigned index)
{
#if defined(_WIN32)
    DWORD v = htonl(index);              // "0.0.0.index": an index, not an address
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&v, sizeof(v)) == 0 ? 0 : lastError();
#elif defined(__APPLE__)
    unsigned v = index;
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IFINDEX, (const char *)&v, sizeof(v)) == 0 ? 0 : lastError();
#elif defined(__linux__) || defined(__FreeBSD__)
    struct ip_mreqn m;
    memset(&m, 0, sizeof(m));
    m.imr_ifindex = (int)index;
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&m, sizeof(m)) == 0 ? 0 : lastError();
#else
    struct in_addr a;
    if (!interfaceIPv4(index, a))
    {
        return EADDRNOTAVAIL;                // the interface has no IPv4 address
    }
    return setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&a, sizeof(a)) == 0 ? 0 : lastError();
#endif
}

#ifdef MCAST_V4_HELPER
// macOS: a socket of IPv6 that takes IPv4 cannot send to an IPv4 group
// (EHOSTUNREACH, whatever its options: measured, probes/multicast). A
// MulticastSocket sends those through a helper, an IPv4 socket on the same
// port (so the datagrams come from that port), made at its first such send,
// with the socket's options; receive reads it too, since what is sent to
// the port over IPv4 may reach it instead. 0, with out the socket to send
// on (and to as IPv4 when it is the helper), or an error.
static int viaHelper(Sock *s, struct sockaddr_storage &to, socklen_type &toLen, sock_t &out)
{
    out = s->fd;
    if (!s->shared || to.ss_family != AF_INET6)
    {
        return 0;
    }
    const unsigned char *b = (const unsigned char *)&((struct sockaddr_in6 *)&to)->sin6_addr;
    static const unsigned char mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    if (memcmp(b, mapped, 12) != 0 || b[12] < 224 || b[12] > 239)
    {
        return 0;
    }
    int made = ensureHelper(s);
    if (made != 0)
    {
        return made;
    }
    struct sockaddr_in v4;
    memset(&v4, 0, sizeof(v4));
    v4.sin_family = AF_INET;
    v4.sin_port = ((struct sockaddr_in6 *)&to)->sin6_port;
    memcpy(&v4.sin_addr, b + 12, 4);
    memset(&to, 0, sizeof(to));
    memcpy(&to, &v4, sizeof(v4));
    toLen = sizeof(v4);
    out = s->helper;
    return 0;
}

// The helper of a MulticastSocket of IPv6: made the first time it is needed.
static int ensureHelper(Sock *s)
{
    if (s->helper == BAD_SOCKET)
    {
        struct sockaddr_storage me;
        socklen_type meLen = sizeof(me);
        if (getsockname(s->fd, (struct sockaddr *)&me, &meLen) != 0)
        {
            return lastError();
        }
        sock_t h = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (h == BAD_SOCKET)
        {
            return lastError();
        }
        prepareSocket(h);
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        a.sin_port = ((struct sockaddr_in6 *)&me)->sin6_port;
        int e = bindDatagram(h, (struct sockaddr *)&a, sizeof(a), s->shared);
        if (e != 0)
        {
            closesock(h);
            return e;
        }
        datagramBuffers(h);
        setBlocking(h, false);
        setsockopt(h, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&s->mcTtl, sizeof(s->mcTtl));
        setsockopt(h, IPPROTO_IP, IP_MULTICAST_LOOP, (const char *)&s->mcLoop, sizeof(s->mcLoop));
        setIf4(h, s->mcIf);
        int broadcast = 0;                    // set before the helper was needed
        socklen_type broadcastLen = sizeof(broadcast);
        if (getsockopt(s->fd, SOL_SOCKET, SO_BROADCAST, (char *)&broadcast, &broadcastLen) == 0 && broadcast != 0)
        {
            setsockopt(h, SOL_SOCKET, SO_BROADCAST, (const char *)&broadcast, sizeof(broadcast));
        }
        wantDestination(h);           // made before wantDest and filter are set
        s->helper = h;
    }
    return 0;
}
#endif

// Joins (or leaves) group g on fd, a socket of family, on the interface of
// index (0: the system's choice), the ways the systems take it, in turn.
// true: done. false: first is what the first way tried answered (0 if none
// was: NetBSD has no MCAST_JOIN_GROUP), and last says that no other way is
// left to try (an IPv6 group: IPV6_JOIN_GROUP's answer is the answer).
static bool groupFirstWays(sock_t fd, int family, const struct sockaddr_storage &g, unsigned index, bool join,
                           int &first, bool &last)
{
    last = false;
    first = 0;
    // 1. RFC 3678's MCAST_JOIN_GROUP, at the group's own level (NetBSD has
    // none).
#ifdef MCAST_JOIN_GROUP
    {
        struct group_req r;
        memset(&r, 0, sizeof(r));
        r.gr_interface = index;
        memcpy(&r.gr_group, &g, sizeof(g));
        int level = g.ss_family == AF_INET ? IPPROTO_IP : IPPROTO_IPV6;
        if (setsockopt(fd, level, join ? MCAST_JOIN_GROUP : MCAST_LEAVE_GROUP, (const char *)&r, sizeof(r)) == 0)
        {
            return true;
        }
        first = lastError();
    }
#endif
    if (g.ss_family == AF_INET6)
    {
        // 2. IPV6_JOIN_GROUP.
        last = true;
        struct ipv6_mreq m;
        memset(&m, 0, sizeof(m));
        m.ipv6mr_multiaddr = ((const struct sockaddr_in6 *)&g)->sin6_addr;
        m.ipv6mr_interface = index;
        if (setsockopt(fd, IPPROTO_IPV6, join ? IPV6_JOIN_GROUP : IPV6_LEAVE_GROUP, (const char *)&m, sizeof(m)) == 0)
        {
            return true;
        }
        int e = lastError();
#ifndef _WIN32
        // Leaving without an interface: FreeBSD finds the interface of a
        // group by the group's scope zone, which a link-local group (ff12::)
        // joined on the system's choice has not, and answers EADDRNOTAVAIL
        // (in6p_leave_group; seen in ooRexx's Jenkins, FreeBSD 14.3). So
        // each interface is tried; leaving where the socket is no member
        // changes nothing.
        if (!join && index == 0 && e == EADDRNOTAVAIL)
        {
            struct if_nameindex *all = if_nameindex();
            for (struct if_nameindex *i = all; all != nullptr && i->if_index != 0; i++)
            {
                m.ipv6mr_interface = i->if_index;
                if (setsockopt(fd, IPPROTO_IPV6, IPV6_LEAVE_GROUP, (const char *)&m, sizeof(m)) == 0)
                {
                    if_freenameindex(all);
                    return true;
                }
            }
            if (all != nullptr)
            {
                if_freenameindex(all);
            }
        }
#endif
        first = e;
        return false;
    }
    if (family == AF_INET6)
    {
        // 2. An IPv4 group on a socket of IPv6 that takes IPv4 (macOS): as
        // ::ffff:a.b.c.d, at the IPv6 level.
        struct ipv6_mreq m;
        memset(&m, 0, sizeof(m));
        unsigned char *b = (unsigned char *)&m.ipv6mr_multiaddr;
        b[10] = 0xff;
        b[11] = 0xff;
        memcpy(b + 12, &((const struct sockaddr_in *)&g)->sin_addr, 4);
        m.ipv6mr_interface = index;
        if (setsockopt(fd, IPPROTO_IPV6, join ? IPV6_JOIN_GROUP : IPV6_LEAVE_GROUP, (const char *)&m, sizeof(m)) == 0)
        {
            return true;
        }
    }
    return false;
}

// 3. IP_ADD_MEMBERSHIP, for an IPv4 group: on the system's choice of
// interface, or, where an interface is named by an IPv4 address of its own,
// on that one. first: what the ways before answered (0 if none was tried).
static int groupLastWay(sock_t fd, const struct sockaddr_storage &g, unsigned index, bool join, int first)
{
    struct ip_mreq m;
    memset(&m, 0, sizeof(m));
    m.imr_multiaddr = ((const struct sockaddr_in *)&g)->sin_addr;
#ifdef _WIN32
    bool named = index == 0;
    m.imr_interface.s_addr = htonl(INADDR_ANY);
#else
    bool named = interfaceIPv4(index, m.imr_interface);
#endif
    if (named)
    {
        if (setsockopt(fd, IPPROTO_IP, join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP, (const char *)&m, sizeof(m)) == 0)
        {
            return 0;
        }
        if (first == 0)
        {
            first = lastError();
        }
    }
#ifdef _WIN32
    return first != 0 ? first : WSAEADDRNOTAVAIL;
#else
    return first != 0 ? first : EADDRNOTAVAIL;
#endif
}

// All the ways, on one socket (a socket on a name's): 0, or the error.
static int groupOn(sock_t fd, const struct sockaddr_storage &g, unsigned index, bool join)
{
    int first = 0;
    bool last = false;
    if (groupFirstWays(fd, g.ss_family, g, index, join, first, last))
    {
        return 0;
    }
    return last ? first : groupLastWay(fd, g, index, join, first);
}

// nGroup(group, interface, join): joins (join 1) or leaves (0) group, on
// interface ("" the system's choice). "OK" or an error.
RexxMethod5(RexxArrayObject, mcast_group, CSELF, cself, CSTRING, group, CSTRING, iface, logical_t, join,
            double, left)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    // A group given by name is looked up a slice at a time: "LOOKUP", and
    // the method is called again (see "Lookups").
    bool hasDeadline = left >= 0;         // the lookup's (Network~lookupTimeout)
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    std::shared_ptr<Lookup> list;
    int step = lookupStep(addressQuestion(group, nullptr, SOCK_DGRAM, IPPROTO_UDP, 0), true, hasDeadline, deadline,
                          list);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (list->rc != 0)
    {
        return gaiErrorResult(context, list->rc);
    }
    int family = socketFamily(s->fd);
    bool takes4 = family == AF_INET;
    bool takes6 = family == AF_INET6;
    if (family == AF_INET6)
    {
        int v6only = 0;
        socklen_type len = sizeof(v6only);
        getsockopt(s->fd, IPPROTO_IPV6, IPV6_V6ONLY, (char *)&v6only, &len);
        takes4 = v6only == 0;
    }
#ifdef MCAST_SPLIT
    if (s->split)
    {
        takes4 = true;                       // through its IPv4 half
    }
#endif
    // On a name (see "UDPSocket on a name"): the families its sockets are of.
    std::vector<sock_t> all = allSockets(s);
    bool onName = all.size() > 1;
    if (onName)
    {
        takes4 = takes6 = false;
        for (sock_t fd : all)
        {
            int f = fd != BAD_SOCKET ? socketFamily(fd) : 0;
            takes4 = takes4 || f == AF_INET;
            takes6 = takes6 || f == AF_INET6;
        }
    }
    // The group's address of the family the socket takes (IPv4 first, for
    // a name with both).
    const Found *pick = nullptr;
    for (const Found &ai : list->found)
    {
        if (pick == nullptr && ai.family == AF_INET && takes4)
        {
            pick = &ai;
        }
    }
    for (const Found &ai : list->found)
    {
        if (pick == nullptr && ai.family == AF_INET6 && takes6)
        {
            pick = &ai;
        }
    }
    struct sockaddr_storage g;
    memset(&g, 0, sizeof(g));
    if (pick != nullptr)
    {
        memcpy(&g, &pick->addr, pick->len);
    }
    bool any = !list->found.empty();
    if (pick == nullptr)
    {
#ifdef _WIN32
        return errorResult(context, any ? WSAEAFNOSUPPORT : WSAEINVAL);
#else
        return errorResult(context, any ? EAFNOSUPPORT : EINVAL);
#endif
    }
    bool multicast = g.ss_family == AF_INET
                     ? IN_MULTICAST(ntohl(((struct sockaddr_in *)&g)->sin_addr.s_addr))
                     : IN6_IS_ADDR_MULTICAST(&((struct sockaddr_in6 *)&g)->sin6_addr);
    if (!multicast)
    {
        return errorArray(context, "not a multicast address", "EINVAL", 0, "", "SOCKET");
    }
    unsigned index = 0;
    if (!interfaceIndex(iface, index))
    {
        return errorArray(context, std::string("no such network interface: ") + iface, "ENXIO", 0, "", "SOCKET");
    }
    setSaLen(g);
    auto joined = [&]() { noteGroup(s, g, join != 0); return statusResult(context, "OK"); };

    if (onName)
    {
        // Every socket of the group's family joins, or none does (those
        // that had joined leave again); every one leaves, and the first
        // that cannot is the answer.
        std::vector<sock_t> done;
        int failed = 0;
        for (sock_t fd : all)
        {
            if (fd == BAD_SOCKET || socketFamily(fd) != g.ss_family)
            {
                continue;
            }
            int e = groupOn(fd, g, index, join != 0);
            if (e == 0)
            {
                done.push_back(fd);
                continue;
            }
            failed = failed != 0 ? failed : e;
            if (join)
            {
                break;
            }
        }
        if (failed != 0)
        {
            for (sock_t fd : done)
            {
                if (join)
                {
                    groupOn(fd, g, index, false);
                }
            }
            return errorResult(context, failed);
        }
        return joined();
    }

#ifdef MCAST_SPLIT
    // In two: an IPv4 group is the IPv4 half's.
    if (s->split && g.ss_family == AF_INET)
    {
        struct ip_mreq hm;
        memset(&hm, 0, sizeof(hm));
        hm.imr_multiaddr = ((struct sockaddr_in *)&g)->sin_addr;
        if (!interfaceIPv4(index, hm.imr_interface))
        {
            return errorArray(context, std::string("the network interface has no IPv4 address: ") + iface,
                              "EADDRNOTAVAIL", 0, "", "SOCKET");
        }
        if (setsockopt(s->helper, IPPROTO_IP, join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP, (const char *)&hm, sizeof(hm)) != 0)
        {
            return errorResult(context, lastError());
        }
        return joined();
    }
#endif

    bool last = false;
    int first = 0;
    if (groupFirstWays(s->fd, family, g, index, join != 0, first, last))
    {
        return joined();
    }
    if (last)
    {
        return errorResult(context, first);
    }
#ifdef MCAST_V4_HELPER
    // 2b. FreeBSD: a socket of IPv6 takes no IPv4 group in any of these
    // ways (EINVAL: measured, platforms.yml). The IPv4 helper, which
    // receive reads too, becomes the member.
    if (family == AF_INET6 && s->shared && ensureHelper(s) == 0)
    {
        struct ip_mreq hm;
        memset(&hm, 0, sizeof(hm));
        hm.imr_multiaddr = ((struct sockaddr_in *)&g)->sin_addr;
        if (interfaceIPv4(index, hm.imr_interface) &&
            setsockopt(s->helper, IPPROTO_IP, join ? IP_ADD_MEMBERSHIP : IP_DROP_MEMBERSHIP, (const char *)&hm, sizeof(hm)) == 0)
        {
            return joined();
        }
    }
#endif
    int e = groupLastWay(s->fd, g, index, join != 0, first);
    return e == 0 ? joined() : errorResult(context, e);
}

// nOption(name, value): "TTL" (0..255), "LOOP" (0 or 1), "IF" (an
// interface: see interfaceIndex), set at the levels the socket has (both,
// for IPv6 that takes IPv4). "OK" when the socket's own family's level
// took it; or an error.
RexxMethod3(RexxArrayObject, mcast_option, CSELF, cself, CSTRING, name, CSTRING, value)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    bool isIf = strcmp(name, "IF") == 0;
    bool ttl = strcmp(name, "TTL") == 0;
    unsigned index = 0;
    int v = 0;
    if (isIf)
    {
        if (!interfaceIndex(value, index))
        {
            return errorArray(context, std::string("no such network interface: ") + value, "ENXIO", 0, "", "SOCKET");
        }
        s->mcIf = index;
    }
    else
    {
        v = atoi(value);
        (ttl ? s->mcTtl : s->mcLoop) = v;
    }
    // On one socket: what its own family's level answered. Windows takes a
    // DWORD for TTL and LOOP, Linux and macOS an int (or a byte): an int
    // works on the three (measured). Solaris takes only a byte from a socket
    // of IPv4 (EINVAL for an int: measured, platforms.yml, 8/12/2026).
    auto setOn = [&](sock_t fd) -> int
    {
        int family = socketFamily(fd);
        int e4, e6 = 0;
        if (isIf)
        {
            e4 = setIf4(fd, index);
            if (family == AF_INET6)
            {
                e6 = setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_IF, (const char *)&index, sizeof(index)) == 0
                     ? 0 : lastError();
            }
        }
        else
        {
            e4 = setsockopt(fd, IPPROTO_IP, ttl ? IP_MULTICAST_TTL : IP_MULTICAST_LOOP, (const char *)&v, sizeof(v)) == 0
                 ? 0 : lastError();
            if (e4 != 0)
            {
                unsigned char byte = (unsigned char)v;
                if (setsockopt(fd, IPPROTO_IP, ttl ? IP_MULTICAST_TTL : IP_MULTICAST_LOOP, (const char *)&byte,
                               sizeof(byte)) == 0)
                {
                    e4 = 0;
                }
            }
            if (family == AF_INET6)
            {
                e6 = setsockopt(fd, IPPROTO_IPV6, ttl ? IPV6_MULTICAST_HOPS : IPV6_MULTICAST_LOOP,
                                (const char *)&v, sizeof(v)) == 0 ? 0 : lastError();
            }
        }
        return family == AF_INET6 ? e6 : e4;
    };
    int e = setOn(s->fd);
    if (s->helper != BAD_SOCKET)
    {
        setOn(s->helper);
    }
    for (sock_t l : s->listeners)            // on a name: its other sockets; the first error is the answer
    {
        if (l != BAD_SOCKET)
        {
            int more = setOn(l);
            e = e != 0 ? e : more;
        }
    }
    if (isIf && index == 0)
    {
        return statusResult(context, "OK");  // back to the system's choice: as it can
    }
    return e == 0 ? statusResult(context, "OK") : errorResult(context, e);
}

/*----------------------------------------------------------------------------*/
/* Native handles (P13)                                                       */
/*                                                                            */
/* handle: the system's socket of an object, as a whole number (a file        */
/* descriptor; on Windows a SOCKET), for a program that hands it to another   */
/* library; handles: all of them, for an object that is several sockets (on   */
/* a name, or a MulticastSocket in two). adopt: an object made of a socket    */
/* the program got from elsewhere (inetd, systemd's LISTEN_FDS, another       */
/* library), checked for its kind; detach: the socket, given up by its        */
/* object without being closed.                                               */
/*----------------------------------------------------------------------------*/

static std::string handleText(sock_t fd)
{
    return std::to_string((unsigned long long)fd);
}

// A handle as a program gives it: a whole number that a socket can be.
static bool parseHandle(const char *text, sock_t &fd)
{
    if (text == nullptr || *text == '\0')
    {
        return false;
    }
    for (const char *c = text; *c != '\0'; c++)
    {
        if (*c < '0' || *c > '9')
        {
            return false;
        }
    }
    errno = 0;
    unsigned long long v = strtoull(text, nullptr, 10);
    if (errno != 0)
    {
        return false;
    }
    fd = (sock_t)v;
#ifdef _WIN32
    return fd != BAD_SOCKET && (unsigned long long)fd == v;
#else
    return v <= (unsigned long long)INT_MAX;
#endif
}

// What a socket is: its family, type, whether it listens, whether it is
// connected. 0, or the system's error (not a socket, no such handle).
struct HandleKind
{
    int family = 0;
    int type = 0;
    bool listening = false;
    bool connected = false;
    std::string peer;                  // a Unix domain socket's path: the peer's, or its own (listening)
};

static int handleKind(sock_t fd, HandleKind &k)
{
    int type = 0;
    socklen_type len = sizeof(type);
    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, (char *)&type, &len) != 0)
    {
        return lastError();
    }
    k.type = type;
    struct sockaddr_storage me;
    memset(&me, 0, sizeof(me));
    socklen_type meLen = sizeof(me);
    if (getsockname(fd, (struct sockaddr *)&me, &meLen) != 0)
    {
        return lastError();
    }
    k.family = me.ss_family;
    int on = 0;
    len = sizeof(on);
    if (type == SOCK_STREAM && getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, (char *)&on, &len) == 0)
    {
        k.listening = on != 0;
    }
#ifdef __APPLE__
    // macOS answers SO_ACCEPTCONN with 0 for a socket that listens
    // (measured, CI, 10/12/2026); the kernel's own view of the socket says.
    if (type == SOCK_STREAM && !k.listening)
    {
        struct socket_fdinfo info;
        if (proc_pidfdinfo(getpid(), (int)fd, PROC_PIDFDSOCKETINFO, &info, sizeof(info)) == (int)sizeof(info))
        {
            k.listening = (info.psi.soi_options & SO_ACCEPTCONN) != 0;
        }
    }
#endif
    struct sockaddr_storage peer;
    memset(&peer, 0, sizeof(peer));
    socklen_type peerLen = sizeof(peer);
    k.connected = !k.listening && getpeername(fd, (struct sockaddr *)&peer, &peerLen) == 0;
#ifdef __DragonFly__
    // DragonFly 6.4 has no SO_ACCEPTCONN to read (ENOPROTOOPT: measured,
    // probes/bsd/listening.c). A connect that cannot be says it: EOPNOTSUPP
    // for a socket that listens, before anything else is looked at; another
    // error, and the socket left as it was, for one that does not (TCP's
    // refuses a group's address, AF_UNIX "/", which is no socket).
    if (type == SOCK_STREAM && !k.listening && !k.connected)
    {
        struct sockaddr_storage no;
        memset(&no, 0, sizeof(no));
        socklen_type noLen;
        if (k.family == AF_UNIX)
        {
            struct sockaddr_un *u = (struct sockaddr_un *)&no;
            u->sun_family = AF_UNIX;
            u->sun_path[0] = '/';
            noLen = (socklen_type)(offsetof(struct sockaddr_un, sun_path) + 2);
            u->sun_len = (unsigned char)noLen;
        }
        else
        {
            struct sockaddr_in *a = (struct sockaddr_in *)&no;
            noLen = sizeof(*a);
            a->sin_len = (unsigned char)noLen;
            a->sin_family = AF_INET;
            a->sin_port = htons(1);
            a->sin_addr.s_addr = htonl(0xE0000001u);       // 224.0.0.1
        }
        k.listening = connect(fd, (struct sockaddr *)&no, noLen) != 0 && lastError() == EOPNOTSUPP;
    }
#endif
    if (k.family == AF_UNIX)
    {
        int port = 0;
        addressText(k.listening ? (const struct sockaddr *)&me : (const struct sockaddr *)&peer, k.peer, port);
    }
    return 0;
}

// What a socket is, in words: "an IPv4 stream socket that listens".
static std::string handleWords(const HandleKind &k)
{
    std::string family = k.family == AF_INET ? "IPv4" : k.family == AF_INET6 ? "IPv6" :
                         k.family == AF_UNIX ? "Unix domain" : "family " + std::to_string(k.family);
    std::string type = k.type == SOCK_STREAM ? "stream" : k.type == SOCK_DGRAM ? "datagram" :
                       k.type == SOCK_RAW ? "raw" : "type " + std::to_string(k.type);
    std::string what = (family == "IPv4" ? "an " : "a ") + family + " " + type + " socket";
    if (k.type == SOCK_STREAM)
    {
        what += k.listening ? " that listens" : k.connected ? " that is connected" : " neither connected nor listening";
    }
    return what;
}

// nAdoptHandle(handle, kind): "OK", a pointer for the class's init, and a
// Unix domain socket's path ("" for others); "WRONG" and what the socket is;
// or an error (not a socket). kind: "TCP" (a connected TCP socket), "UNIX"
// (a connected Unix domain stream socket), "TCPSERVER", "UNIXSERVER" (one
// that listens), "UDP", "UNIXDGRAM" (a Unix domain datagram socket).
RexxMethod2(RexxArrayObject, sock_adopt_handle, CSTRING, handle, CSTRING, kind)
{
    sock_t fd;
    if (!parseHandle(handle, fd))
    {
        return statusResult(context, "WRONG", context->String("not a handle"));
    }
    HandleKind k;
    int err = handleKind(fd, k);
    if (err != 0)
    {
        // not "socket is closed", errInfo's text for these
        RexxArrayObject r = errorResult(context, err);
#ifdef _WIN32
        bool none = err == WSAENOTSOCK;
#else
        bool none = err == EBADF || err == ENOTSOCK;
#endif
        if (none)
        {
            const char *text = "not a socket";
            context->ArrayPut(r, context->String(text), 2);
        }
        return r;
    }
    std::string want = kind;
    bool inet = k.family == AF_INET || k.family == AF_INET6;
    bool ok = want == "TCP" ? inet && k.type == SOCK_STREAM && k.connected :
              want == "UNIX" ? k.family == AF_UNIX && k.type == SOCK_STREAM && k.connected :
              want == "TCPSERVER" ? inet && k.type == SOCK_STREAM && k.listening :
              want == "UNIXSERVER" ? k.family == AF_UNIX && k.type == SOCK_STREAM && k.listening :
              want == "UDP" ? inet && k.type == SOCK_DGRAM :
              want == "UNIXDGRAM" ? k.family == AF_UNIX && k.type == SOCK_DGRAM : false;
    if (!ok)
    {
        std::string what = handleWords(k);
        return statusResult(context, "WRONG", context->String(what.c_str(), what.size()));
    }
    prepareSocket(fd);
    setBlocking(fd, false);
    Sock *s = new Sock(fd);
    if (want == "UDP")
    {
        datagramBuffers(fd);           // as every UDP socket of ours: only made larger
        connReset(fd, k.connected);
        s->connected = k.connected;
    }
    if (want == "UNIXDGRAM")
    {
        s->unixDgram = true;
        s->connected = k.connected;
        s->dgramCreds = askForSenders(s->fd);
        unixWidenReceive(s->fd);
    }
    if (want == "UNIX")
    {
        rememberPeer(s);
    }
    RexxArrayObject r = statusResult(context, "OK", context->NewPointer(s));
    context->ArrayAppendString(r, k.peer.c_str(), k.peer.size());
    return r;
}

// nHandles: the handles of a TCPSocket, a TCPServerSocket, a UDPSocket (and
// their subclasses), the first one the object's own (fd); none once it is
// closed.
RexxMethod1(RexxArrayObject, sock_handles, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    RexxArrayObject r = context->NewArray(1);
    if (s == nullptr)
    {
        return r;
    }
    std::lock_guard<std::mutex> guard(s->mu);
    if (s->fd == BAD_SOCKET)
    {
        return r;
    }
    std::vector<sock_t> all(1, s->fd);
    for (sock_t l : s->listeners)
    {
        if (l != BAD_SOCKET)
        {
            all.push_back(l);
        }
    }
    if (s->helper != BAD_SOCKET)
    {
        all.push_back(s->helper);
    }
    for (sock_t fd : all)
    {
        std::string t = handleText(fd);
        context->ArrayAppendString(r, t.c_str(), t.size());
    }
    return r;
}

// "the socket is <n> sockets of the system": detach gives one, or none.
static RexxArrayObject severalSockets(RexxMethodContext *context, size_t n)
{
    return errorArray(context, "it is " + std::to_string(n) + " sockets of the system: see handles", "EINVAL",
#ifdef _WIN32
                      WSAEINVAL,
#else
                      EINVAL,
#endif
                      "", "SOCKET");
}

// nDetach: "OK" and the handle, which the object gives up without closing
// it (TLS's state is dropped, nothing is sent); or an error.
RexxMethod1(RexxArrayObject, sock_detach, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr)
    {
        return closedResult(context);
    }
    std::lock_guard<std::mutex> guard(s->mu);
    if (s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    size_t n = 1 + (s->helper != BAD_SOCKET ? 1 : 0);
    for (sock_t l : s->listeners)
    {
        n += l != BAD_SOCKET ? 1 : 0;
    }
    if (n > 1)
    {
        return severalSockets(context, n);
    }
    sock_t fd = s->fd;
    s->fd = BAD_SOCKET;
    s->closing = true;
    s->rawCapture.reset();
    s->unixPath.clear();               // a UnixServerSocket's file stays
    std::string t = handleText(fd);
    return statusResult(context, "OK", context->String(t.c_str(), t.size()));
}

/*----------------------------------------------------------------------------*/
/* RawSocket (P12; Rony, 1 and 18/12/2026)                                    */
/*                                                                            */
/* A socket of one IP protocol, of one family. What the systems do with it    */
/* differs (measured: branches p12-raw-probe and p12-capture-probe), and is   */
/* made the same here:                                                        */
/*                                                                            */
/* - IPv4: every system gives the header before the data, with ip_len and    */
/*   ip_off altered on some (macOS, NetBSD, DragonFly: the machine's order,   */
/*   the length without the header; Solaris, illumos: the length without it). */
/*   receive gives the data and, apart, the header as it was on the wire.     */
/*   IPv6: no system gives the header.                                        */
/* - headerIncluded, IPv4: IP_HDRINCL, the two fields in the order the system */
/*   wants. IPv6: IPV6_HDRINCL on Linux and Windows; elsewhere the fields of  */
/*   the program's header by RFC 3542's ancillary data, and what cannot be    */
/*   said that way is an error that names it.                                 */
/* - A packet that the system would change without a word (more fragments on   */
/*   Solaris, the traffic class on DragonFly, the flow label on macOS and the */
/*   BSDs), or drop (a source not the machine's, on a desktop Windows), is an */
/*   error too.                                                               */
/* - ICMP's checksum, if it is 0, is filled in (ICMPv6's: the system does).   */
/* - macOS, the BSDs, Solaris and illumos give a raw socket none of the TCP   */
/*   and UDP packets that arrive, and Windows only those that no socket of    */
/*   the machine takes (measured: branch raw-windows-probe, Windows 11 and    */
/*   Server 2022, 2025): there they are captured (capture.h), from the moment */
/*   the socket is made; receive, peek, available and select read those.      */
/* - connect is ours: the peer is remembered, and what comes from others is   */
/*   dropped. Linux takes a raw socket that is disconnected out of its table  */
/*   for good (it receives nothing any more), and tells no raw socket's peer. */
/*----------------------------------------------------------------------------*/

#if defined(__APPLE__) || defined(__NetBSD__) || defined(__DragonFly__)
  #define RAW_MACHINE_ORDER 1            // ip_len and ip_off in the machine's order
#endif
// (OOSOCKETS_RAW_CAPTURE: to run the capture on Linux, for a check.)
#if !defined(__linux__) || defined(OOSOCKETS_RAW_CAPTURE)
  #define RAW_NO_TCP_UDP 1
#endif
// No IPV6_HDRINCL: RFC 3542. (OOSOCKETS_RAW_FIELDS: to compile it elsewhere,
// for a check.)
#if (!defined(_WIN32) && !defined(__linux__)) || defined(OOSOCKETS_RAW_FIELDS)
  #define RAW_HEADER6_BY_FIELDS 1
#endif
#if defined(__linux__) && !defined(IPV6_HDRINCL)
  #define IPV6_HDRINCL 36                // linux/in6.h's, since Linux 4.15
#endif

static const int RAW_ICMP = 1;
static const int RAW_TCP = 6;
static const int RAW_UDP = 17;
static const int RAW_ICMPV6 = 58;

// The errors' numbers, by the system's name.
#ifdef _WIN32
  #define RAW_EOPNOTSUPP WSAEOPNOTSUPP
  #define RAW_EMSGSIZE WSAEMSGSIZE
  #define RAW_EAFNOSUPPORT WSAEAFNOSUPPORT
  #define RAW_EADDRNOTAVAIL WSAEADDRNOTAVAIL
#else
  #define RAW_EOPNOTSUPP EOPNOTSUPP
  #define RAW_EMSGSIZE EMSGSIZE
  #define RAW_EAFNOSUPPORT EAFNOSUPPORT
  #define RAW_EADDRNOTAVAIL EADDRNOTAVAIL
#endif

#if defined(_WIN32) || defined(__sun) || defined(RAW_HEADER6_BY_FIELDS)
static RexxArrayObject rawUnsupported(RexxMethodContext *context, const std::string &text)
{
    return errorArray(context, text, "EOPNOTSUPP", RAW_EOPNOTSUPP, "", "SOCKET");
}
#endif

#ifdef _WIN32
// A client edition of Windows (10, 11), whose raw sockets are limited.
static bool rawDesktop()
{
    static const bool desktop = []()
    {
        OSVERSIONINFOEXW v;
        memset(&v, 0, sizeof(v));
        v.dwOSVersionInfoSize = sizeof(v);
        v.wProductType = VER_NT_WORKSTATION;
        return VerifyVersionInfoW(&v, VER_PRODUCT_TYPE, VerSetConditionMask(0, VER_PRODUCT_TYPE, VER_EQUAL)) != 0;
    }();
    return desktop;
}
#endif

// The Internet checksum (RFC 1071), in the machine's order: sum, what has
// been added before (a pseudo-header).
static unsigned long rawAdd(const unsigned char *p, size_t n, unsigned long sum)
{
    for (size_t i = 0; i + 1 < n; i += 2)
    {
        sum += (unsigned long)(p[i] << 8 | p[i + 1]);
        if (sum > 0xffff)
        {
            sum = (sum & 0xffff) + 1;
        }
    }
    if (n % 2 == 1)
    {
        sum += (unsigned long)(p[n - 1] << 8);
    }
    while (sum > 0xffff)
    {
        sum = (sum & 0xffff) + (sum >> 16);
    }
    return sum;
}

static void rawPut16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)(value >> 8);
    p[1] = (unsigned char)value;
}

#ifdef RAW_NO_TCP_UDP
  #include "capture.h"
#endif

// The packets that arrive, captured, where a raw socket of the protocol gets
// none. What fails is told by receive: a program may only want to send.
static void rawStartCapture(Sock *s)
{
#ifdef RAW_NO_TCP_UDP
    if (s->rawProtocol != RAW_TCP && s->rawProtocol != RAW_UDP)
    {
        return;
    }
    struct sockaddr_storage a;           // bound to one address: an adopted one may be
    memset(&a, 0, sizeof(a));
    socklen_type len = sizeof(a);
    bool one = getsockname(s->fd, (struct sockaddr *)&a, &len) == 0 && a.ss_family == s->rawFamily;
    if (one && s->rawFamily == AF_INET6)
    {
        one = !IN6_IS_ADDR_UNSPECIFIED(&((struct sockaddr_in6 *)&a)->sin6_addr);
    }
    else if (one)
    {
        one = ((struct sockaddr_in *)&a)->sin_addr.s_addr != htonl(INADDR_ANY);
    }
    s->rawCapture = std::make_shared<RawCapture>(s->rawProtocol, s->rawFamily, one ? (struct sockaddr *)&a : nullptr);
#else
    (void)s;
#endif
}

#ifdef RAW_NO_TCP_UDP
static bool rawFromPeer(Sock *s, const struct sockaddr_storage &from);

// The socket's capture, nullptr if it has none (or is closed).
static std::shared_ptr<RawCapture> rawCaptureOf(Sock *s)
{
    std::lock_guard<std::mutex> guard(s->mu);
    return s->rawCapture;
}

// The next captured packet for the socket, if it has come: 1; 0, none; -1,
// nothing can be captured.
static int rawCaptured(Sock *s, RawCapture &c, bool take, CapturedPacket &packet, int &err, std::string &text)
{
    if (!c.pump(err, text))
    {
        return -1;
    }
    return c.next([s](const struct sockaddr_storage &from) { return rawFromPeer(s, from); }, take, packet) ? 1 : 0;
}

static RexxArrayObject rawNoCapture(RexxMethodContext *context, Sock *s, int err, const std::string &text)
{
    return errorArray(context, std::string("cannot capture the ") + (s->rawProtocol == RAW_TCP ? "TCP" : "UDP") +
                      " packets that arrive: " + errInfo(err).text, errInfo(err).name, err, text, "SOCKET");
}
#endif

// What a raw socket asks of the system when it is made (or adopted).
static void rawPrepare(Sock *s)
{
    prepareSocket(s->fd);
    datagramBuffers(s->fd);
    if (s->rawFamily == AF_INET6)
    {
        int one = 1;
        wantDestination(s->fd);
#ifdef _WIN32
        setsockopt(s->fd, IPPROTO_IPV6, IPV6_HOPLIMIT, (const char *)&one, sizeof(one));
#else
        setsockopt(s->fd, IPPROTO_IPV6, IPV6_RECVHOPLIMIT, (const char *)&one, sizeof(one));
#endif
    }
    setBlocking(s->fd, false);
}

// nRawOpen(protocol, family): family 4 or 6. "OK" and a pointer for init.
RexxMethod2(RexxArrayObject, raw_open, int, protocol, int, family)
{
    int af = family == 6 ? AF_INET6 : AF_INET;
    sock_t fd = socket(af, SOCK_RAW, protocol);
    if (fd == BAD_SOCKET)
    {
        int e = lastError();
#ifdef _WIN32
        bool denied = e == WSAEACCES;
#else
        bool denied = e == EACCES || e == EPERM;
#endif
        if (denied)
        {
            return errorArray(context, "permission denied (raw sockets need administrator rights)", errInfo(e).name, e,
                              systemText(e), "SOCKET");
        }
        return errorResult(context, e);
    }
#ifdef _WIN32
    // Windows receives on a raw socket only once it is bound (or has sent).
    // TCP's cannot be on a desktop Windows, and receives nothing there.
    struct sockaddr_storage any;
    memset(&any, 0, sizeof(any));
    any.ss_family = (ADDRESS_FAMILY)af;
    if (bind(fd, (struct sockaddr *)&any, af == AF_INET6 ? (int)sizeof(struct sockaddr_in6) : (int)sizeof(struct sockaddr_in)) != 0
        && !(protocol == RAW_TCP && rawDesktop()))
    {
        int e = lastError();
        closesock(fd);
        return errorResult(context, e);
    }
#endif
    Sock *s = new Sock(fd);
    s->rawProtocol = protocol;
    s->rawFamily = af;
    rawPrepare(s);
    rawStartCapture(s);
    return statusResult(context, "OK", context->NewPointer(s));
}

// nRawAdoptHandle(handle, protocol): as nAdoptHandle; the family is the
// socket's own, and so is the protocol where the system tells it.
RexxMethod2(RexxArrayObject, raw_adopt_handle, CSTRING, handle, int, protocol)
{
    sock_t fd;
    if (!parseHandle(handle, fd))
    {
        return statusResult(context, "WRONG", context->String("not a handle"));
    }
    HandleKind k;
    int err = handleKind(fd, k);
    if (err != 0)
    {
        RexxArrayObject r = errorResult(context, err);
#ifdef _WIN32
        if (err == WSAENOTSOCK)
#else
        if (err == EBADF || err == ENOTSOCK)
#endif
        {
            context->ArrayPut(r, context->String("not a socket"), 2);
        }
        return r;
    }
    if ((k.family != AF_INET && k.family != AF_INET6) || k.type != SOCK_RAW)
    {
        std::string what = handleWords(k);
        return statusResult(context, "WRONG", context->String(what.c_str(), what.size()));
    }
#ifdef SO_PROTOCOL
    int its = 0;                             // FreeBSD and OpenBSD say 0
    socklen_type len = sizeof(its);
    if (getsockopt(fd, SOL_SOCKET, SO_PROTOCOL, (char *)&its, &len) == 0 && its != 0 && its != protocol)
    {
        std::string what = "a raw socket of protocol " + std::to_string(its);
        return statusResult(context, "WRONG", context->String(what.c_str(), what.size()));
    }
#endif
    Sock *s = new Sock(fd);
    s->rawProtocol = protocol;
    s->rawFamily = k.family;
    s->rawPeerLen = sizeof(s->rawPeer);
    memset(&s->rawPeer, 0, sizeof(s->rawPeer));
    s->connected = k.connected && getpeername(fd, (struct sockaddr *)&s->rawPeer, &s->rawPeerLen) == 0;
    s->rawBySystem = s->connected;
    int on = 0;
    socklen_type onLen = sizeof(on);
    if (k.family == AF_INET)
    {
        s->rawHeader = getsockopt(fd, IPPROTO_IP, IP_HDRINCL, (char *)&on, &onLen) == 0 && on != 0;
    }
#ifndef RAW_HEADER6_BY_FIELDS
    else
    {
        s->rawHeader = getsockopt(fd, IPPROTO_IPV6, IPV6_HDRINCL, (char *)&on, &onLen) == 0 && on != 0;
    }
#endif
    rawPrepare(s);
    rawStartCapture(s);
    return statusResult(context, "OK", context->NewPointer(s));
}

// nRawInfo: "OK", the protocol, the family (4 or 6), headerIncluded and the
// peer's address ("": not connected).
RexxMethod1(RexxArrayObject, raw_info, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr)
    {
        return closedResult(context);
    }
    std::string peer;
    int port = 0;
    {
        std::lock_guard<std::mutex> guard(s->mu);
        if (s->connected && s->fd != BAD_SOCKET)
        {
            addressText((struct sockaddr *)&s->rawPeer, peer, port);
        }
    }
    RexxArrayObject r = context->NewArray(5);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppend(r, context->WholeNumber(s->rawProtocol));
    context->ArrayAppend(r, context->WholeNumber(s->rawFamily == AF_INET6 ? 6 : 4));
    context->ArrayAppend(r, context->WholeNumber(s->rawHeader ? 1 : 0));
    context->ArrayAppendString(r, peer.c_str(), peer.size());
    return r;
}

// nRawHeader(on): headerIncluded.
RexxMethod2(RexxArrayObject, raw_header, CSELF, cself, logical_t, on)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    int value = on ? 1 : 0;
    int rc = 0;
    if (s->rawFamily == AF_INET)
    {
        rc = setsockopt(s->fd, IPPROTO_IP, IP_HDRINCL, (const char *)&value, sizeof(value));
    }
#ifndef RAW_HEADER6_BY_FIELDS
    else
    {
        rc = setsockopt(s->fd, IPPROTO_IPV6, IPV6_HDRINCL, (const char *)&value, sizeof(value));
    }
#endif
    if (rc != 0)
    {
        return errorResult(context, lastError());
    }
    s->rawHeader = on != 0;
    return statusResult(context, "OK");
}

// The host's first address of the socket's family; nullptr, or an error
// result, or "LOOKUP".
static RexxArrayObject rawTarget(RexxMethodContext *context, Sock *s, const char *host, double left,
                                 struct sockaddr_storage &to, socklen_type &toLen)
{
    bool hasDeadline = left >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    std::shared_ptr<Lookup> list;
    int step = lookupStep(addressQuestion(host, "0", SOCK_DGRAM, IPPROTO_UDP, 0), true, hasDeadline, deadline, list);
    if (step != 1)
    {
        return lookupWaits(context, step, hasDeadline, deadline);
    }
    if (list->rc != 0)
    {
        return gaiErrorResult(context, list->rc);
    }
    for (const Found &f : list->found)
    {
        if (f.family == s->rawFamily)
        {
            memset(&to, 0, sizeof(to));
            memcpy(&to, &f.addr, f.len);
            toLen = f.len;
            return nullptr;
        }
    }
    return errorArray(context, std::string("no ") + (s->rawFamily == AF_INET6 ? "IPv6" : "IPv4") + " address",
                      "EAFNOSUPPORT", RAW_EAFNOSUPPORT, "", "SOCKET");
}

// nRawConnect(host): from now on send goes there, and only its packets are
// received.
RexxMethod3(RexxArrayObject, raw_connect, CSELF, cself, CSTRING, host, double, left)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    struct sockaddr_storage to;
    socklen_type toLen = 0;
    RexxArrayObject bad = rawTarget(context, s, host, left, to, toLen);
    if (bad != nullptr)
    {
        return bad;
    }
    if (s->rawBySystem && connect(s->fd, (struct sockaddr *)&to, toLen) != 0)
    {
        return errorResult(context, lastError());
    }
    std::lock_guard<std::mutex> guard(s->mu);
    s->rawPeer = to;
    s->rawPeerLen = toLen;
    s->connected = true;
    return statusResult(context, "OK");
}

RexxMethod1(RexxArrayObject, raw_disconnect, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (s->rawBySystem)
    {
        int e = disconnectOnly(s->fd);
        if (e != 0)
        {
            return errorResult(context, e);
        }
    }
    std::lock_guard<std::mutex> guard(s->mu);
    s->rawBySystem = false;
    s->connected = false;
    return statusResult(context, "OK");
}

// Whether a packet is for the socket: any, or, once it is connected, one
// from its peer.
static bool rawFromPeer(Sock *s, const struct sockaddr_storage &from)
{
    std::lock_guard<std::mutex> guard(s->mu);
    if (!s->connected)
    {
        return true;
    }
    return s->rawFamily == AF_INET6
           ? memcmp(&((const struct sockaddr_in6 *)&from)->sin6_addr, &((const struct sockaddr_in6 *)&s->rawPeer)->sin6_addr, 16) == 0
           : memcmp(&((const struct sockaddr_in *)&from)->sin_addr, &((const struct sockaddr_in *)&s->rawPeer)->sin_addr, 4) == 0;
}

// Whether a packet for the socket (or an error) waits; those of others than
// its peer, before it, go. At most 64 at a time.
static bool rawKeepsNext(Sock *s)
{
#ifdef RAW_NO_TCP_UDP
    std::shared_ptr<RawCapture> capture = rawCaptureOf(s);
    if (capture)
    {
        CapturedPacket packet;
        int err = 0;
        std::string text;
        return rawCaptured(s, *capture, false, packet, err, text) != 0;
    }
#endif
    for (int i = 0; i < 64; i++)
    {
        struct sockaddr_storage from;
        socklen_type len = sizeof(from);
        memset(&from, 0, sizeof(from));
        char c;
        if (recvfrom(s->fd, &c, 1, MSG_PEEK, (struct sockaddr *)&from, &len) < 0)
        {
            int e = lastError();
            if (interrupted(e))
            {
                continue;
            }
            if (wouldBlock(e))
            {
                return false;
            }
            if (e != RAW_EMSGSIZE)           // Windows: more than one byte
            {
                return true;
            }
        }
        if (rawFromPeer(s, from))
        {
            return true;
        }
        recv(s->fd, &c, 1, 0);
    }
    return false;
}

// A packet to send, made ready: its bytes (without the IPv6 header where it
// goes by fields) and, then, the ancillary data.
struct RawPacket
{
    std::string bytes;
#ifdef RAW_HEADER6_BY_FIELDS
    std::vector<char> control;           // whole control messages (CMSG_SPACE)
    size_t controlLen = 0;

    void field(int type, const void *value, size_t size)
    {
        size_t at = controlLen;
        controlLen += CMSG_SPACE(size);
        control.resize(controlLen, 0);
        struct cmsghdr h;
        memset(&h, 0, sizeof(h));
        h.cmsg_level = IPPROTO_IPV6;
        h.cmsg_type = type;
        h.cmsg_len = CMSG_LEN(size);
        memcpy(&control[at], &h, sizeof(h));
        memcpy(&control[at] + (CMSG_LEN(0)), value, size);
    }
#endif
};

static RexxArrayObject rawWrong(RexxMethodContext *context, const std::string &text)
{
    return statusResult(context, "WRONG", context->String(text.c_str(), text.size()));
}

#ifdef _WIN32
// The source of the program's header: filled in if it is zeros (Windows
// leaves it so; the others fill IPv4's in); on a desktop Windows, one that
// is not the machine's is an error (a packet from it is dropped, and the
// send says nothing: rony/p12-desktop-windows). 0, or an error's code.
static int rawSource(unsigned char *source, const struct sockaddr_storage &to, socklen_type toLen)
{
    bool six = to.ss_family == AF_INET6;
    size_t n = six ? 16 : 4;
    static const unsigned char zeros[16] = {0};
    bool none = memcmp(source, zeros, n) == 0;
    if (six ? (none || !rawDesktop()) : (!none && !rawDesktop()))
    {
        return 0;                        // "::" is a source of its own (RFC 4861)
    }
    sock_t probe = socket(to.ss_family, SOCK_DGRAM, IPPROTO_UDP);
    if (probe == INVALID_SOCKET)
    {
        return lastError();
    }
    int err = 0;
    struct sockaddr_storage a;
    memset(&a, 0, sizeof(a));
    if (none)
    {
        a = to;
        ((struct sockaddr_in *)&a)->sin_port = htons(7);
        int len = sizeof(a);
        if (connect(probe, (struct sockaddr *)&a, toLen) != 0 || getsockname(probe, (struct sockaddr *)&a, &len) != 0)
        {
            err = lastError();
        }
        else
        {
            memcpy(source, &((struct sockaddr_in *)&a)->sin_addr, 4);
        }
    }
    else
    {
        a.ss_family = to.ss_family;
        if (six)
        {
            memcpy(&((struct sockaddr_in6 *)&a)->sin6_addr, source, 16);
            ((struct sockaddr_in6 *)&a)->sin6_scope_id = ((const struct sockaddr_in6 *)&to)->sin6_scope_id;
        }
        else
        {
            memcpy(&((struct sockaddr_in *)&a)->sin_addr, source, 4);
        }
        if (bind(probe, (struct sockaddr *)&a, toLen) != 0)
        {
            err = lastError();
        }
    }
    closesock(probe);
    return err;
}
#endif

// The destination of the program's header is the host's: filled in if it is
// zeros. false: another one.
static bool rawDestination(unsigned char *destination, const struct sockaddr_storage &to)
{
    static const unsigned char zeros[16] = {0};
    size_t n = to.ss_family == AF_INET6 ? 16 : 4;
    const void *its = n == 16 ? (const void *)&((const struct sockaddr_in6 *)&to)->sin6_addr
                              : (const void *)&((const struct sockaddr_in *)&to)->sin_addr;
    if (memcmp(destination, zeros, n) == 0)
    {
        memcpy(destination, its, n);
    }
    return memcmp(destination, its, n) == 0;
}

// The program's IPv4 header, as the system wants it. nullptr, or a result.
static RexxArrayObject rawHeader4(RexxMethodContext *context, RawPacket &packet, const struct sockaddr_storage &to,
                                  socklen_type toLen)
{
    (void)toLen;
    unsigned char *p = (unsigned char *)&packet.bytes[0];
    size_t size = packet.bytes.size();
    if (size < 20 || (p[0] >> 4) != 4 || (p[0] & 15) < 5 || (size_t)(p[0] & 15) * 4 > size)
    {
        return rawWrong(context, "must begin with an IPv4 header (headerIncluded is .true)");
    }
    if (!rawDestination(p + 16, to))
    {
        return rawWrong(context, "must have the host's address, or 0.0.0.0, as its header's destination");
    }
#ifdef _WIN32
    int err = rawSource(p + 12, to, toLen);
    if (err == WSAEADDRNOTAVAIL)
    {
        return errorArray(context, "this edition of Windows sends only from the machine's own addresses", "EADDRNOTAVAIL",
                          err, systemText(err), "SOCKET");
    }
    if (err != 0)
    {
        return errorResult(context, err);
    }
#endif
#ifdef __sun
    if ((p[6] & 0x20) != 0)
    {
        return rawUnsupported(context, "this system does not send the header's \"more fragments\" flag");
    }
#endif
    rawPut16(p + 2, (unsigned)size);         // as Linux, whatever the program wrote
#ifdef RAW_MACHINE_ORDER
    unsigned short length = (unsigned short)size;
    unsigned short offset = (unsigned short)(p[6] << 8 | p[7]);
    memcpy(p + 2, &length, 2);
    memcpy(p + 6, &offset, 2);
#endif
    return nullptr;
}

// The program's IPv6 header. Where there is no IPV6_HDRINCL, taken to
// pieces: RFC 3542.
static RexxArrayObject rawHeader6(RexxMethodContext *context, Sock *s, RawPacket &packet, struct sockaddr_storage &to,
                                  socklen_type toLen)
{
    (void)toLen;
    (void)s;
    unsigned char *p = (unsigned char *)&packet.bytes[0];
    size_t size = packet.bytes.size();
    if (size < 40 || (p[0] >> 4) != 6)
    {
        return rawWrong(context, "must begin with an IPv6 header (headerIncluded is .true)");
    }
    if (!rawDestination(p + 24, to))
    {
        return rawWrong(context, "must have the host's address, or ::, as its header's destination");
    }
    rawPut16(p + 4, (unsigned)(size - 40));
#if defined(_WIN32)
    int err = rawSource(p + 8, to, toLen);
    if (err == WSAEADDRNOTAVAIL)
    {
        return errorArray(context, "this edition of Windows sends only from the machine's own addresses", "EADDRNOTAVAIL",
                          err, systemText(err), "SOCKET");
    }
    if (err != 0)
    {
        return errorResult(context, err);
    }
#endif
#ifdef RAW_HEADER6_BY_FIELDS
    const std::string cannot = "this system cannot send the IPv6 header's ";
    int trafficClass = (p[0] & 15) << 4 | p[1] >> 4;
    unsigned long flow = (unsigned long)(p[1] & 15) << 16 | (unsigned long)p[2] << 8 | p[3];
    int hops = p[7];
  #ifdef __DragonFly__
    if (trafficClass != 0)
    {
        return rawUnsupported(context, cannot + "traffic class");
    }
  #else
    packet.field(IPV6_TCLASS, &trafficClass, sizeof(trafficClass));
  #endif
    if (flow != 0)
    {
  #ifdef __sun
        ((struct sockaddr_in6 *)&to)->sin6_flowinfo = htonl((uint32_t)flow);
  #else
        return rawUnsupported(context, cannot + "flow label");
  #endif
    }
    packet.field(IPV6_HOPLIMIT, &hops, sizeof(hops));
    struct in6_pktinfo info;
    memset(&info, 0, sizeof(info));
    memcpy(&info.ipi6_addr, p + 8, 16);
    if (IN6_IS_ADDR_UNSPECIFIED(&info.ipi6_addr))
    {
        return rawUnsupported(context, cannot + "source ::");   // it would choose one
    }
    if (IN6_IS_ADDR_LINKLOCAL(&info.ipi6_addr))
    {
        info.ipi6_ifindex = ((const struct sockaddr_in6 *)&to)->sin6_scope_id;
    }
    packet.field(IPV6_PKTINFO, &info, sizeof(info));
    // The extension headers that have their own message, in the order the
    // system writes them: hop-by-hop, destination options before a routing
    // header, routing, destination options.
    size_t at = 40;
    int next = p[6];
    int stage = 0;
    while (next != s->rawProtocol)
    {
        if (next != 0 && next != 43 && next != 60)
        {
            return rawUnsupported(context, next == 44 ? cannot + "fragment header"
                                                      : cannot + "next header " + std::to_string(next) +
                                                        ", other than the socket's protocol");
        }
        size_t length = at + 2 <= size ? ((size_t)p[at + 1] + 1) * 8 : 0;
        if (length == 0 || at + length > size)
        {
            return rawWrong(context, "must have its IPv6 extension headers whole");
        }
        int after = p[at];
        int type;
        int place;
        if (next == 0)
        {
            type = IPV6_HOPOPTS;
            place = 1;
        }
        else if (next == 43)
        {
            type = IPV6_RTHDR;
            place = 3;
        }
        else if (after == 43)
        {
            type = IPV6_RTHDRDSTOPTS;
            place = 2;
        }
        else
        {
            type = IPV6_DSTOPTS;
            place = 4;
        }
        if (place <= stage)
        {
            return rawUnsupported(context, cannot + "extension headers in this order");
        }
        stage = place;
        packet.field(type, p + at, length);
        at += length;
        next = after;
    }
    if (s->rawProtocol == RAW_ICMPV6 && size >= at + 4)
    {
        // The system writes ICMPv6's checksum itself: the program's must be
        // that one, or what goes out is not what it wrote.
        unsigned char pseudo[8];
        size_t length = size - at;
        rawPut16(pseudo, (unsigned)(length >> 16));
        rawPut16(pseudo + 2, (unsigned)length);
        rawPut16(pseudo + 4, 0);
        rawPut16(pseudo + 6, RAW_ICMPV6);
        unsigned long sum = rawAdd(p + 8, 32, 0);
        sum = rawAdd(pseudo, sizeof(pseudo), sum);
        if (rawAdd(p + at, length, sum) != 0xffff)
        {
            return rawUnsupported(context, "this system does not send a wrong ICMPv6 checksum");
        }
    }
    packet.bytes.erase(0, at);
#endif
    return nullptr;
}

// One packet out to `to` (not given to a system whose socket is connected).
static long rawSendOne(Sock *s, const RawPacket &packet, const struct sockaddr_storage &to, socklen_type toLen)
{
#ifdef RAW_HEADER6_BY_FIELDS
    if (packet.controlLen > 0)
    {
        struct iovec iov;
        iov.iov_base = (void *)packet.bytes.data();
        iov.iov_len = packet.bytes.size();
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        if (!s->rawBySystem)
        {
            m.msg_name = (void *)&to;
            m.msg_namelen = toLen;
        }
        m.msg_iov = &iov;
        m.msg_iovlen = 1;
        m.msg_control = (void *)packet.control.data();
        m.msg_controllen = (socklen_type)packet.controlLen;
        return (long)sendmsg(s->fd, &m, SEND_FLAGS);
    }
#endif
    return s->rawBySystem
           ? (long)send(s->fd, packet.bytes.data(), (int)packet.bytes.size(), SEND_FLAGS)
           : (long)sendto(s->fd, packet.bytes.data(), (int)packet.bytes.size(), SEND_FLAGS,
                          (const struct sockaddr *)&to, toLen);
}

// nRawSend(data, host, left, limit): as nSend; host "" on a connected
// socket. Also "WRONG" and what data must be (the program's header).
RexxMethod5(RexxArrayObject, raw_send, CSELF, cself, RexxStringObject, data, CSTRING, host, double, left, double, limit)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    struct sockaddr_storage to;
    socklen_type toLen = sizeof(to);
    memset(&to, 0, sizeof(to));
    if (host[0] != '\0')
    {
        RexxArrayObject bad = rawTarget(context, s, host, left, to, toLen);
        if (bad != nullptr)
        {
            return bad;
        }
    }
    else
    {
        std::lock_guard<std::mutex> guard(s->mu);
        to = s->rawPeer;
        toLen = s->rawPeerLen;
    }
#ifdef _WIN32
    if (s->rawProtocol == RAW_TCP && rawDesktop())
    {
        return rawUnsupported(context, "this edition of Windows sends no TCP packets from a raw socket");
    }
#endif
    // What an IP packet holds: 65,535 bytes, over IPv4 with its header, over
    // IPv6 without it.
    bool own = s->rawHeader;
    bool six = s->rawFamily == AF_INET6;
    size_t size = context->StringLength(data);
    if (size > (size_t)65535 + (six && own ? 40 : 0) - (!six && !own ? 20 : 0))
    {
        return errorResult(context, RAW_EMSGSIZE);
    }
    RawPacket packet;
    packet.bytes.assign(context->StringData(data), size);
    if (own)
    {
        RexxArrayObject bad = size == 0 ? rawWrong(context, six ? "must begin with an IPv6 header (headerIncluded is .true)"
                                                               : "must begin with an IPv4 header (headerIncluded is .true)")
                              : six ? rawHeader6(context, s, packet, to, toLen)
                                    : rawHeader4(context, packet, to, toLen);
        if (bad != nullptr)
        {
            return bad;
        }
    }
    else if (s->rawProtocol == RAW_ICMP && size >= 4 && packet.bytes[2] == 0 && packet.bytes[3] == 0)
    {
        unsigned char *p = (unsigned char *)&packet.bytes[0];
        rawPut16(p + 2, (unsigned)(~rawAdd(p, size, 0) & 0xffff));
    }
    bool hasDeadline = limit >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? limit : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        if (rawSendOne(s, packet, to, toLen) >= 0)
        {
            return statusResult(context, "OK");
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
            return errorResult(context, e);
        }
        int err = 0;
        int st = sendBufferFull(s->fd, false, hasDeadline, deadline, sliceEnd, &err);
        if (st < 0)
        {
            return s->closing ? closedResult(context) : errorResult(context, err);
        }
        if (st == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (st == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
    }
}

// One packet from a raw socket of IPv6, as recvfrom, with where it was sent
// to and its hop limit (-1: not told).
static long rawReceive6(sock_t fd, char *buf, size_t size, int flags, struct sockaddr_storage &from,
                        socklen_type &fromLen, Dest &dest, int &hops)
{
    union
    {
        char bytes[512];
        double align;
    } control;
#ifdef _WIN32
    LPFN_WSARECVMSG recvMsg = recvMsgFunction(fd);
    if (recvMsg == nullptr)
    {
        return (long)recvfrom(fd, buf, (int)size, flags, (struct sockaddr *)&from, &fromLen);
    }
    WSABUF wb;
    wb.buf = buf;
    wb.len = (ULONG)size;
    WSAMSG m;
    memset(&m, 0, sizeof(m));
    m.name = (struct sockaddr *)&from;
    m.namelen = fromLen;
    m.lpBuffers = &wb;
    m.dwBufferCount = 1;
    m.Control.buf = control.bytes;
    m.Control.len = sizeof(control.bytes);
    m.dwFlags = (DWORD)flags;
    DWORD got = 0;
    if (recvMsg(fd, &m, &got, nullptr, nullptr) != 0)
    {
        return -1;
    }
    long n = (long)got;
    fromLen = m.namelen;
    for (WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m); c != nullptr; c = WSA_CMSG_NXTHDR(&m, c))
    {
        const void *value = WSA_CMSG_DATA(c);
        typedef IN6_PKTINFO PacketInfo;
#else
    struct iovec iov;
    iov.iov_base = buf;
    iov.iov_len = size;
    struct msghdr m;
    memset(&m, 0, sizeof(m));
    m.msg_name = &from;
    m.msg_namelen = fromLen;
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control.bytes;
    m.msg_controllen = sizeof(control.bytes);
    long n = (long)recvmsg(fd, &m, flags);
    if (n < 0)
    {
        return n;
    }
    fromLen = m.msg_namelen;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c != nullptr; c = CMSG_NXTHDR(&m, c))
    {
        const void *value = CMSG_DATA(c);
        typedef struct in6_pktinfo PacketInfo;
#endif
        if (c->cmsg_level != IPPROTO_IPV6)
        {
            continue;
        }
        if (c->cmsg_type == IPV6_PKTINFO)
        {
            PacketInfo info;
            memcpy(&info, value, sizeof(info));
            destSix(dest, &info.ipi6_addr, (unsigned)info.ipi6_ifindex);
        }
        else if (c->cmsg_type == IPV6_HOPLIMIT)
        {
            memcpy(&hops, value, sizeof(hops));
        }
    }
    return n;
}

// What nRawReceive gives: "OK", data, address, port (0), the address it came
// to, the IPv4 header ("" for IPv6) and the hop limit ("" not told). p: the
// packet, over IPv4 with its header; onTheWire: its ip_off is as it came.
static RexxArrayObject rawResult(RexxMethodContext *context, bool six, unsigned char *p, size_t n, bool onTheWire,
                                 const struct sockaddr_storage &from, Dest &dest, int hops)
{
    (void)onTheWire;
    size_t header = 0;
    if (!six && n >= 20 && (p[0] >> 4) == 4 && (p[0] & 15) >= 5 && (size_t)(p[0] & 15) * 4 <= n)
    {
        header = (size_t)(p[0] & 15) * 4;
        rawPut16(p + 2, (unsigned)n);
#ifdef RAW_MACHINE_ORDER
        if (!onTheWire)
        {
            unsigned short offset;
            memcpy(&offset, p + 6, 2);
            rawPut16(p + 6, offset);
        }
#endif
        rawPut16(p + 10, 0);                   // Windows: not filled in on its own packets
        rawPut16(p + 10, (unsigned)(~rawAdd(p, header, 0) & 0xffff));
        hops = p[8];
        destFour(dest, p + 16, 0);
    }
    std::string host, local;
    int port = 0;
    addressText((const struct sockaddr *)&from, host, port);
    if (dest.known)
    {
        addressText((struct sockaddr *)&dest.addr, local, port);
    }
    RexxArrayObject r = context->NewArray(7);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppend(r, context->NewString((const char *)p + header, n - header));
    context->ArrayAppendString(r, host.c_str(), host.size());
    context->ArrayAppend(r, context->WholeNumber(0));
    context->ArrayAppendString(r, local.c_str(), local.size());
    context->ArrayAppend(r, context->NewString((const char *)p, header));
    std::string limit = hops >= 0 ? std::to_string(hops) : "";
    context->ArrayAppendString(r, limit.c_str(), limit.size());
    return r;
}

#ifdef RAW_NO_TCP_UDP
// nRawReceive, of a socket whose packets are captured.
static RexxArrayObject rawReceiveCaptured(RexxMethodContext *context, Sock *s, RawCapture &c, double timeout, bool peek)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds((int)SLICE_MS);
    for (;;)
    {
        CapturedPacket packet;
        int err = 0;
        std::string text;
        int rc = rawCaptured(s, c, !peek, packet, err, text);
        if (s->closing)
        {
            return closedResult(context);
        }
        if (rc < 0)
        {
            return rawNoCapture(context, s, err, text);
        }
        if (rc > 0)
        {
            return rawResult(context, s->rawFamily == AF_INET6, (unsigned char *)&packet.bytes[0], packet.bytes.size(),
                             true, packet.from, packet.dest, packet.hops);
        }
        if (hasDeadline && msLeft(hasDeadline, deadline) <= 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (Clock::now() >= sliceEnd)        // HALT is looked at now and then, whatever else arrives
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        std::vector<sock_t> fds = c.handles();
        if (fds.empty())                     // no interface is up: one may come
        {
            int ms = msLeft(hasDeadline, deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(ms >= 0 && ms < SLICE_MS ? ms : (int)SLICE_MS));
            continue;
        }
        if (waitSliceAll(fds, POLLIN, hasDeadline, deadline, &err) < 0)
        {
            return errorResult(context, err);
        }
    }
}
#endif

// nRawReceive(timeout, peek): as nReceive: see rawResult.
RexxMethod3(RexxArrayObject, raw_receive, CSELF, cself, double, timeout, logical_t, peek)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET || s->closing)
    {
        return closedResult(context);
    }
#ifdef RAW_NO_TCP_UDP
    std::shared_ptr<RawCapture> capture = rawCaptureOf(s);
    if (capture)
    {
        return rawReceiveCaptured(context, s, *capture, timeout, peek != 0);
    }
#endif
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::vector<char> buf(65536);
    std::vector<sock_t> fds(1, s->fd);
    int flags = peek ? MSG_PEEK : 0;
    int drops = 0;
    for (;;)
    {
        struct sockaddr_storage from;
        socklen_type fromLen = sizeof(from);
        memset(&from, 0, sizeof(from));
        Dest dest;
        int hops = -1;
        bool six = s->rawFamily == AF_INET6;
        long n = six ? rawReceive6(fds[0], buf.data(), buf.size(), flags, from, fromLen, dest, hops)
                     : (long)recvfrom(fds[0], buf.data(), (int)buf.size(), flags, (struct sockaddr *)&from, &fromLen);
        int e = n < 0 ? lastError() : 0;
        if (s->closing)
        {
            return closedResult(context);      // close woke the wait
        }
        if (n >= 0 && !rawFromPeer(s, from))
        {
            // As if it had not come; the deadline still counts, and HALT is
            // looked at now and then.
            if (peek)
            {
                recv(fds[0], buf.data(), (int)buf.size(), 0);
            }
            if (hasDeadline && msLeft(hasDeadline, deadline) <= 0)
            {
                return statusResult(context, "TIMEOUT");
            }
            if (++drops >= 64)
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            continue;
        }
        if (n >= 0)
        {
            return rawResult(context, six, (unsigned char *)buf.data(), (size_t)n, false, from, dest, hops);
        }
        if (interrupted(e))
        {
            continue;
        }
        if (!wouldBlock(e))
        {
            RexxArrayObject r = errorResult(context, e);
#ifdef __linux__
            if (peek)
            {
                context->ArrayPut(r, context->String("TAKEN"), 7);    // see udpReceive
            }
#endif
            return r;
        }
        int err = 0;
        int w = waitSliceAll(fds, POLLIN, hasDeadline, deadline, &err);
        if (s->closing)
        {
            return closedResult(context);
        }
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return errorResult(context, err);
        }
    }
}

// nRawAvailable: the bytes of data of the next packet, 0 if none waits.
RexxMethod1(RexxArrayObject, raw_available, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    long n = 0;
    if (s == nullptr || s->fd == BAD_SOCKET || s->closing)
    {
        return statusResult(context, "OK", context->WholeNumber(0));
    }
#ifdef RAW_NO_TCP_UDP
    std::shared_ptr<RawCapture> capture = rawCaptureOf(s);
    if (capture)
    {
        CapturedPacket packet;
        int err = 0;
        std::string text;
        if (rawCaptured(s, *capture, false, packet, err, text) > 0)
        {
            n = (long)packet.bytes.size();
            n -= s->rawFamily == AF_INET ? ((unsigned char)packet.bytes[0] & 15) * 4 : 0;
        }
        return statusResult(context, "OK", context->WholeNumber(n));
    }
#endif
    if (rawKeepsNext(s))
    {
        std::vector<char> buf(65536);
        n = (long)recv(s->fd, buf.data(), (int)buf.size(), MSG_PEEK);
        if (n > 0 && s->rawFamily == AF_INET)
        {
            n -= ((unsigned char)buf[0] & 15) * 4;
        }
    }
    return statusResult(context, "OK", context->WholeNumber(n > 0 ? n : 0));
}

/*----------------------------------------------------------------------------*/
/* DTLS: TLS over UDP                                                         */
/*                                                                            */
/* OpenSSL does DTLS 1.2, and 1.3 where it has it (4.1 on), as it does TLS,   */
/* and trust is decided as for TLS.                                           */
/* One UDP socket (an "endpoint") carries the client's single connection, or  */
/* all of a server's: the server tells its clients apart by their address     */
/* and port, in user space, so that the same code works on the three systems  */
/* (none of them is relied on to hand each connected socket only its own      */
/* datagrams). A server first answers a client with a cookie, so that a       */
/* forged address costs it nothing (DTLS 1.2: DTLSv1_listen; DTLS 1.3: see    */
/* "the cookie of DTLS 1.3").                                                 */
/*                                                                            */
/* Every SSL of an endpoint is used under the endpoint's lock. Whoever waits  */
/* (receive, accept, a handshake) reads the socket for everybody: one waiter  */
/* at a time polls it, outside the lock, and hands each datagram to its       */
/* connection, which OpenSSL then reads at once (handshake records, the       */
/* retransmissions of DTLS's timers, close_notify, data); the others wait on  */
/* a condition variable. No wait is longer than SLICE_MS (HALT: see           */
/* waitSlice).                                                                */
/*----------------------------------------------------------------------------*/

// DTLS 1.3's number (OpenSSL 4.1's DTLS1_3_VERSION; OpenSSL 3's headers have none).
#ifndef DTLS1_3_VERSION
  #define DTLS1_3_VERSION 0xfefc
#endif

struct DtlsEndpoint;

// One DTLS connection: the client's, or one of a server's clients.
struct DtlsConn : PeerCheck
{
    enum State { HANDSHAKING, OPEN, FAILED, PEER_CLOSED, CLOSED };
    DtlsEndpoint *ep = nullptr;
    struct sockaddr_storage peer;
    socklen_type peerLen = 0;
    std::string key;                     // the peer's address and port, as bytes
    SSL *ssl = nullptr;
    std::deque<std::string> wire;        // datagrams arrived, for OpenSSL to read
    std::deque<std::string> app;         // what they carried, for receive
    State state = HANDSHAKING;
    TlsOutcome failure;                  // FAILED: why
    int ioError = 0;                     // the last socket error the BIO met
    bool accepted = false;               // a DTLSSocket has it (server)
    size_t at = 0;                       // server on a name: the socket its client came to (epSocket)
    Dest src;                            // server on every address: where its client sent to (P26)
    bool restarted = false;              // PEER_CLOSED: the peer began anew
    bool fetching = false;               // the client's handshake waits for PeerCheck::fetch
    std::string random;                  // server: its ClientHello's random
    bool mute = false;                   // server: what OpenSSL sends goes to held
    std::deque<std::string> held;        // instead (see "the cookie of DTLS 1.3")
    int relayFailed = -1;                // client through a proxy: relayError's e, if it was that that failed
#ifdef _WIN32
    Sch *sch = nullptr;                  // the client's DTLS by Schannel, instead of ssl
#endif
    DtlsConn() { memset(&peer, 0, sizeof(peer)); }
};

// A ClientHello of which not every datagram has come (DtlsEndpoint::parts).
struct HelloParts
{
    std::string start;                   // the headers of its first record
    size_t length = 0;                   // the message's
    std::map<size_t, std::string> parts; // by their offset
    Clock::time_point since;
};

struct DtlsEndpoint
{
    sock_t fd = BAD_SOCKET;
    // A server on a name (see "UDPSocket on a name"): fd is bound to the
    // name's first address, these to the others, on the same port. Made
    // before the endpoint is in use, never resized, and closed with fd
    // (closeEndpointNow), so that fd alone says whether the endpoint is open.
    std::vector<sock_t> more;
    bool server = false;
    bool wantDest = false;               // a server on every address (P26)
    std::mutex mu;
    std::condition_variable cv;
    bool reading = false;                // a waiter is polling the socket
    bool closing = false;
    bool closeAfterRead = false;         // close was asked while one polled
    SSL_CTX *ctx = nullptr;
    std::map<std::string, DtlsConn *> conns;   // server: by peer
    std::deque<DtlsConn *> ready;              // server: past the cookie, not accepted
    std::map<std::string, HelloParts> parts;   // server: ClientHellos not whole yet, by peer
    std::deque<std::pair<std::string, Clock::time_point>> partsOrder;   // the oldest first
    SSL_CTX *ctxBefore = nullptr;              // server: ctx until it was made again
    Clock::time_point ctxSince;                // (dtls_server_renew), and when that was
    bool dtls13 = false;                       // server: it speaks DTLS 1.3,
    bool only13 = false;                       // and nothing else (a client of 1.2 is told)
    DtlsConn *client = nullptr;                // client: its connection
    UdpRelay *relay = nullptr;                 // client through a SOCKS5 proxy (see "Datagrams through a SOCKS5 proxy")
    unsigned char secret[32];                  // server: for the cookies
    ~DtlsEndpoint();
};

// What a DTLSSocket or a DTLSServerSocket holds (CSELF).
struct DtlsHandle
{
    std::shared_ptr<DtlsEndpoint> ep;
    DtlsConn *conn = nullptr;            // nullptr for a DTLSServerSocket
};

// An endpoint's socket by index: 0 fd, k more[k - 1] (DtlsConn::at).
static sock_t epSocket(DtlsEndpoint *ep, size_t at)
{
    if (ep->fd == BAD_SOCKET)
    {
        return BAD_SOCKET;
    }
    return at == 0 || at > ep->more.size() ? ep->fd : ep->more[at - 1];
}

// All of them, fd first; none once closed.
static std::vector<sock_t> epSockets(DtlsEndpoint *ep)
{
    std::vector<sock_t> all;
    if (ep->fd != BAD_SOCKET)
    {
        all.push_back(ep->fd);
        all.insert(all.end(), ep->more.begin(), ep->more.end());
    }
    return all;
}

// What a waiter polls: its sockets, and the connection to the proxy.
static std::vector<sock_t> epWatched(DtlsEndpoint *ep)
{
    std::vector<sock_t> all = epSockets(ep);
    if (ep->relay != nullptr && !all.empty() && ep->relay->control->fd != BAD_SOCKET)
    {
        all.push_back(ep->relay->control->fd);
    }
    return all;
}

// Closes the endpoint's sockets (under its lock, or when nobody else has it).
static void closeEndpointNow(DtlsEndpoint *ep)
{
    for (sock_t fd : epSockets(ep))
    {
        closesock(fd);
    }
    ep->fd = BAD_SOCKET;
    ep->more.clear();
    relayClose(ep->relay);
}

static void freeConn(DtlsConn *c)
{
    if (c != nullptr)
    {
        if (c->ssl != nullptr)
        {
            SSL_free(c->ssl);
        }
#ifdef _WIN32
        schFree(c->sch);
#endif
        delete c;
    }
}

DtlsEndpoint::~DtlsEndpoint()
{
    // Accepted connections belong to their DTLSSocket (which keeps the
    // endpoint alive): what is left here was never accepted.
    std::vector<DtlsConn *> mine;
    for (auto &kv : conns)
    {
        if (!kv.second->accepted)
        {
            mine.push_back(kv.second);
        }
    }
    for (DtlsConn *c : ready)
    {
        bool listed = false;
        for (DtlsConn *m : mine)
        {
            listed = listed || m == c;
        }
        if (!listed && !c->accepted)
        {
            mine.push_back(c);
        }
    }
    for (DtlsConn *c : mine)
    {
        freeConn(c);
    }
    if (client != nullptr && !client->accepted)
    {
        freeConn(client);
    }
    if (ctx != nullptr)
    {
        SSL_CTX_free(ctx);
    }
    if (ctxBefore != nullptr)
    {
        SSL_CTX_free(ctxBefore);
    }
    closeEndpointNow(this);
    relayFree(relay);
}

// The datagram MTU OpenSSL fragments the handshake for: small enough for
// any path (as QUIC's 1200 bytes), IPv4 or IPv6.
static const long DTLS_MTU = 1200;
// A DTLS record carries at most this many bytes (SSL3_RT_MAX_PLAIN_LENGTH).
static const size_t DTLS_MAX_DATA = 16384;
// In DTLS 1.3, one byte less: OpenSSL 4.1.1 counts the content type that goes
// inside such a record as data, and a peer that gets a full one ends the
// connection with record_overflow (measured: probes/dtls13).
static const size_t DTLS13_MAX_DATA = DTLS_MAX_DATA - 1;
// A server keeps at most this many handshakes in progress.
static const size_t DTLS_MAX_PENDING = 64;
// And the datagrams of at most this many ClientHellos that are not whole yet,
// each for this long at most: the others come right after the first.
static const size_t DTLS_MAX_PARTS = 1024;
static const int DTLS_PARTS_MS = 5000;
// The largest ClientHello taken.
static const size_t DTLS_MAX_HELLO = 16000;
// A cookie made with the context before this one is good for this long.
static const int DTLS_CTX_BEFORE_MS = 60000;

/* ---- the BIO: a connection's datagrams --------------------------------------- */

// A client's datagram, to its server: as send, through a proxy too.
static long clientSend(DtlsEndpoint *ep, const char *data, size_t len)
{
    if (ep->relay == nullptr)
    {
        return (long)send(ep->fd, data, (int)len, 0);
    }
    std::string to, message;
    {
        std::lock_guard<std::mutex> guard(ep->relay->mu);
        to = ep->relay->peer;
    }
    if (relayWrap(ep->relay, to, data, len, message) != 1)
    {
        return (long)len;                // as if lost on the way
    }
    return (long)send(ep->fd, message.data(), (int)message.size(), 0);
}

// Sends a datagram of c: len, or -1 and why in ioError.
static int connWrite(DtlsConn *c, const char *data, int len)
{
    if (c->mute)
    {
        c->held.push_back(std::string(data, (size_t)len));
        return len;
    }
    sock_t fd = epSocket(c->ep, c->at);      // a server's answer leaves from where its client came to
    if (fd == BAD_SOCKET)
    {
        return -1;
    }
    for (;;)
    {
        // on every address, from the address the client sent to (P26)
        long n = c->ep->server
                 ? sendFrom(fd, data, (size_t)len, 0, (struct sockaddr *)&c->peer, c->peerLen, &c->src)
                 : clientSend(c->ep, data, (size_t)len);
        if (n >= 0)
        {
            return len;
        }
        int e = lastError();
        if (interrupted(e))
        {
            continue;
        }
        if (wouldBlock(e))
        {
            return len;        // as if lost on the way: DTLS sends it again
        }
        c->ioError = e;
        return -1;
    }
}

static int dtlsBioWrite(BIO *b, const char *data, int len)
{
    BIO_clear_retry_flags(b);
    return connWrite((DtlsConn *)BIO_get_data(b), data, len);
}

static int dtlsBioRead(BIO *b, char *data, int len)
{
    DtlsConn *c = (DtlsConn *)BIO_get_data(b);
    BIO_clear_retry_flags(b);
    if (c->wire.empty())
    {
        BIO_set_retry_read(b);
        return -1;
    }
    std::string d = c->wire.front();
    c->wire.pop_front();
    int n = (int)d.size() < len ? (int)d.size() : len;
    memcpy(data, d.data(), (size_t)n);
    return n;
}

static long dtlsBioCtrl(BIO *b, int cmd, long num, void *ptr)
{
    DtlsConn *c = (DtlsConn *)BIO_get_data(b);
    switch (cmd)
    {
        case BIO_CTRL_FLUSH:
            return 1;
        case BIO_CTRL_DGRAM_QUERY_MTU:
        case BIO_CTRL_DGRAM_GET_FALLBACK_MTU:
            return DTLS_MTU;
        case BIO_CTRL_DGRAM_SET_MTU:
            return num;
        case BIO_CTRL_DGRAM_GET_MTU_OVERHEAD:
            return 0;                      // DTLS_MTU is what a datagram may carry
        case BIO_CTRL_DGRAM_MTU_EXCEEDED:
            return 0;
        case BIO_CTRL_DGRAM_GET_PEER:
            if (ptr != nullptr && c != nullptr)
            {
                BIO_ADDR *a = (BIO_ADDR *)ptr;
                if (c->peer.ss_family == AF_INET)
                {
                    struct sockaddr_in *s4 = (struct sockaddr_in *)&c->peer;
                    BIO_ADDR_rawmake(a, AF_INET, &s4->sin_addr, 4, s4->sin_port);
                }
                else
                {
                    struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)&c->peer;
                    BIO_ADDR_rawmake(a, AF_INET6, &s6->sin6_addr, 16, s6->sin6_port);
                }
                return 1;
            }
            return 0;
        case BIO_CTRL_DGRAM_SET_PEER:
        case BIO_CTRL_DGRAM_SET_CONNECTED:
            return 1;
        default:
            return 0;
    }
}

static BIO_METHOD *dtlsBioMethod()
{
    static std::once_flag once;
    static BIO_METHOD *method = nullptr;
    std::call_once(once, []()
    {
        method = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "oosockets dtls");
        BIO_meth_set_write(method, dtlsBioWrite);
        BIO_meth_set_read(method, dtlsBioRead);
        BIO_meth_set_ctrl(method, dtlsBioCtrl);
        BIO_meth_set_create(method, bioCreate);
    });
    return method;
}

static DtlsConn *newConn(DtlsEndpoint *ep, const struct sockaddr_storage &peer, socklen_type peerLen,
                         SSL_CTX *ctx = nullptr)
{
    DtlsConn *c = new DtlsConn();
    c->ep = ep;
    memcpy(&c->peer, &peer, sizeof(peer));
    c->peerLen = peerLen;
    c->ssl = SSL_new(ctx != nullptr ? ctx : ep->ctx);
    BIO *bio = BIO_new(dtlsBioMethod());
    BIO_set_data(bio, c);
    SSL_set_bio(c->ssl, bio, bio);
    SSL_set_app_data(c->ssl, static_cast<PeerCheck *>(c));
    c->peerIsClient = ep->server;
    return c;
}

/* ---- cookies (server) -------------------------------------------------------- */

static std::string peerKey(const struct sockaddr *sa)
{
    if (sa->sa_family == AF_INET)
    {
        const struct sockaddr_in *s4 = (const struct sockaddr_in *)sa;
        return std::string("4", 1) + std::string((const char *)&s4->sin_addr, 4) +
               std::string((const char *)&s4->sin_port, 2);
    }
    const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)sa;
    return std::string("6", 1) + std::string((const char *)&s6->sin6_addr, 16) +
           std::string((const char *)&s6->sin6_port, 2);
}

static int cookieMake(SSL *ssl, unsigned char *cookie, unsigned int *len)
{
    DtlsConn *c = static_cast<DtlsConn *>((PeerCheck *)SSL_get_app_data(ssl));
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int macLen = 0;
    if (HMAC(EVP_sha256(), c->ep->secret, sizeof(c->ep->secret), (const unsigned char *)c->key.data(),
             c->key.size(), mac, &macLen) == nullptr)
    {
        return 0;
    }
    if (macLen > 16)
    {
        macLen = 16;
    }
    memcpy(cookie, mac, macLen);
    *len = macLen;
    return 1;
}

static int cookieCheck(SSL *ssl, const unsigned char *cookie, unsigned int len)
{
    unsigned char want[EVP_MAX_MD_SIZE];
    unsigned int wantLen = 0;
    if (!cookieMake(ssl, want, &wantLen) || len != wantLen)
    {
        return 0;
    }
    if (CRYPTO_memcmp(cookie, want, len) != 0)
    {
        return 0;
    }
    ((PeerCheck *)SSL_get_app_data(ssl))->cookieDue = false;
    return 1;
}

/* ---- what arrives ------------------------------------------------------------ */

// The outcome of an SSL call that failed, kept as the connection's failure.
static TlsOutcome dtlsOutcome(DtlsConn *c, int rc)
{
    TlsOutcome o;
    int e = SSL_get_error(c->ssl, rc);
    o.handshaking = !SSL_is_init_finished(c->ssl);
    o.socketError = c->ioError;
    o.sslError = ERR_peek_last_error();
    o.verifyResult = SSL_get_verify_result(c->ssl);
    o.peerIsClient = c->peerIsClient;
    o.trust = c->trust;
    if (e == SSL_ERROR_ZERO_RETURN)
    {
        o.status = TLS_EOF;
    }
    else if (e == SSL_ERROR_SYSCALL)
    {
        o.status = o.socketError != 0 ? TLS_SOCKET_ERROR : TLS_SSL_ERROR;
    }
    else
    {
        o.status = TLS_SSL_ERROR;
    }
    ERR_clear_error();
    return o;
}

// A server's connection leaves the table of peers (a new ClientHello from
// the same address and port then starts a new one).
static void unlistConn(DtlsEndpoint *ep, DtlsConn *c)
{
    auto it = ep->conns.find(c->key);
    if (it != ep->conns.end() && it->second == c)
    {
        ep->conns.erase(it);
    }
}

// A server's connection that nobody will ever see: out of the table and
// of accept's queue, and freed.
static void dropConn(DtlsEndpoint *ep, DtlsConn *c)
{
    unlistConn(ep, c);
    for (auto r = ep->ready.begin(); r != ep->ready.end(); ++r)
    {
        if (*r == c)
        {
            ep->ready.erase(r);
            break;
        }
    }
    freeConn(c);
}

// A connection that cannot go on. It keeps why, for its DTLSSocket's
// first receive or send: a server's client that fails its handshake
// before accept has returned it is still returned (Rony, 29/10/2026: the
// handshake on first use, as TLSServerSocket; the failure reaches the
// program there).
static void failConn(DtlsEndpoint *ep, DtlsConn *c, const TlsOutcome &o)
{
    if (ep->server)
    {
        unlistConn(ep, c);
    }
    c->state = DtlsConn::FAILED;
    c->failure = o;
}

#ifdef _WIN32

/* ---- the client by Schannel (Windows) ---------------------------------------- */
/* Measured in probes/schannel/: DTLS 1.2 with SCHANNEL_CRED (SCH_CREDENTIALS    */
/* refuses it); a flight larger than the MTU comes out a fragment at a time      */
/* (SEC_I_MESSAGE_FRAGMENT); called again with nothing, Schannel sends its last  */
/* flight again (the retransmission timer is ours); after the handshake the MTU  */
/* is raised so that a record takes the 16,384 bytes a datagram may carry.       */

static const int SCH_DTLS_FIRST_RESEND_MS = 1000;
static const int SCH_DTLS_MAX_RESEND_MS = 8000;
static const int SCH_DTLS_MAX_RESENDS = 6;
static const DWORD SCH_DTLS_MTU = 17000;

static unsigned long getN(const unsigned char *p, int n)
{
    unsigned long v = 0;
    for (int i = 0; i < n; i++)
    {
        v = (v << 8) | p[i];
    }
    return v;
}

// The server's Certificate message, gathered from the handshake records in
// clear (epoch 0) of the datagram d, fragment by fragment (DTLS 1.2: RFC
// 6347, 4.2.2); once whole, its certificates go to peerChain.
static void schDtlsGather(Sch *x, const std::string &d)
{
    const unsigned char *p = (const unsigned char *)d.data();
    size_t n = d.size();
    while (n >= 13 && x->peerChain.empty())
    {
        unsigned type = p[0];
        unsigned epoch = (unsigned)getN(p + 3, 2);
        size_t len = getN(p + 11, 2);
        if (13 + len > n)
        {
            return;
        }
        const unsigned char *h = p + 13;
        size_t left = len;
        while (type == 22 && epoch == 0 && left >= 12)
        {
            unsigned msgType = h[0];
            size_t total = getN(h + 1, 3);
            int seq = (int)getN(h + 4, 2);
            size_t off = getN(h + 6, 3);
            size_t flen = getN(h + 9, 3);
            if (12 + flen > left)
            {
                break;
            }
            if (msgType == 11 && total <= 1 << 20 && off + flen <= total)       // Certificate
            {
                if (x->certSeq != seq)
                {
                    x->certSeq = seq;
                    x->certMsg.assign(total, '\0');
                    x->certHave.assign(total, false);
                }
                if (total != x->certMsg.size())
                {
                    break;                      // not a fragment of the same message: dropped
                }
                memcpy(&x->certMsg[off], h + 12, flen);
                for (size_t i = off; i < off + flen; i++)
                {
                    x->certHave[i] = true;
                }
                bool whole = true;
                for (bool b : x->certHave)
                {
                    whole = whole && b;
                }
                if (whole && total >= 3)
                {
                    const unsigned char *c = (const unsigned char *)x->certMsg.data();
                    size_t listLen = getN(c, 3), at = 3;
                    std::vector<std::string> chain;
                    while (at + 3 <= 3 + listLen && at + 3 <= total)
                    {
                        size_t clen = getN(c + at, 3);
                        if (at + 3 + clen > total || at + 3 + clen > 3 + listLen)
                        {
                            break;
                        }
                        chain.push_back(std::string((const char *)c + at + 3, clen));
                        at += 3 + clen;
                    }
                    x->peerChain = chain;
                }
            }
            h += 12 + flen;
            left -= 12 + flen;
        }
        p += 13 + len;
        n -= 13 + len;
    }
}

// The highest sequence number of our records in epoch 0, in what goes out.
static void schDtlsSent(Sch *x, const std::string &d)
{
    const unsigned char *p = (const unsigned char *)d.data();
    size_t n = d.size();
    while (n >= 13)
    {
        size_t len = getN(p + 11, 2);
        if (getN(p + 3, 2) == 0)
        {
            unsigned long long seq = 0;
            for (int i = 5; i < 11; i++)
            {
                seq = (seq << 8) | p[i];
            }
            if (seq > x->sentSeq0)
            {
                x->sentSeq0 = seq;
            }
        }
        if (13 + len > n)
        {
            return;
        }
        p += 13 + len;
        n -= 13 + len;
    }
}

// A fatal alert in clear (epoch 0, before our keys change): what OpenSSL's
// client sends when it refuses the server's certificate.
static std::string schDtlsAlert(Sch *x, DWORD number)
{
    unsigned long long seq = x->sentSeq0 + 1;
    unsigned char r[15] = { 21, 0xfe, 0xfd, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, (unsigned char)number };
    for (int i = 10; i >= 5; i--)
    {
        r[i] = (unsigned char)(seq & 0xff);
        seq >>= 8;
    }
    return std::string((const char *)r, sizeof(r));
}

// The server's certificate, from its flight in clear, checked as for TLS.
static bool schDtlsCheck(DtlsConn *c, Sch *x)
{
    HCERTSTORE store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr);
    PCCERT_CONTEXT leaf = nullptr;
    for (size_t i = 0; i < x->peerChain.size(); i++)
    {
        PCCERT_CONTEXT one = nullptr;
        CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, (const BYTE *)x->peerChain[i].data(),
                                         (DWORD)x->peerChain[i].size(), CERT_STORE_ADD_ALWAYS, &one);
        if (i == 0)
        {
            leaf = one;
        }
        else if (one != nullptr)
        {
            CertFreeCertificateContext(one);
        }
    }
    bool ok;
    if (leaf == nullptr)
    {
        noPeerCertificate(c->trust, false);
        ok = false;
    }
    else
    {
        ok = schTrust(c, x, leaf) == 1;     // (online checking: after the handshake)
        CertFreeCertificateContext(leaf);
    }
    CertCloseStore(store, 0);
    return ok;
}

static void schDtlsFail(DtlsEndpoint *ep, DtlsConn *c, SECURITY_STATUS st);

// Schannel's DTLS client, its handshake made: the checks after it (see
// "Checks after the handshake"), then open; while something is to be
// fetched for them, it waits (fetching), still HANDSHAKING.
static void schDtlsAfter(DtlsEndpoint *ep, DtlsConn *c)
{
    Sch *x = c->sch;
    if (c->post != 0)
    {
        int r = postChecks(c, x->online, x->ocsp, x->rev.get(), []() { return 1; });
        if (r == ONLINE_FETCH)
        {
            c->fetching = true;
            ep->cv.notify_all();
            return;
        }
        if (r == ONLINE_FAIL)
        {
            c->postFailed = true;
            schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);   // (no alert: as close_notify)
            ep->cv.notify_all();
            return;
        }
    }
    c->state = DtlsConn::OPEN;
}

static void schDtlsSend(DtlsEndpoint *ep, const std::string &d)
{
    if (!d.empty() && ep->fd != BAD_SOCKET)
    {
        clientSend(ep, d.data(), d.size());         // connected; a lost one is sent again
    }
}

static void schDtlsFail(DtlsEndpoint *ep, DtlsConn *c, SECURITY_STATUS st)
{
    TlsOutcome o;
    o.status = TLS_SSL_ERROR;
    o.handshaking = c->state == DtlsConn::HANDSHAKING;
    o.schStatus = (long)st;
    failConn(ep, c, o);
}

// One step of the handshake: the datagram d (nullptr: the first step, or
// the last flight again), and whatever Schannel answers, fragment by
// fragment, each a datagram of its own.
static void schDtlsStep(DtlsEndpoint *ep, DtlsConn *c, std::string *d)
{
    Sch *x = c->sch;
    SEC_WCHAR *target = x->target.empty() ? nullptr : &x->target[0];
    SECURITY_STATUS st;
    std::string flight;
    if (d != nullptr)
    {
        schDtlsGather(x, *d);                   // before Schannel works on it in place
        // A server's fatal no_application_protocol (ALPN, P20 (g)), in clear
        // (epoch 0): Schannel's DTLS drops it, and the client would wait
        // for its timeout (measured: windows-2022, 9/12/2026). Read here.
        const unsigned char *r = (const unsigned char *)d->data();
        if (d->size() >= 15 && r[0] == 21 && r[3] == 0 && r[4] == 0 && getN(r + 11, 2) == 2
            && r[13] == 2 && r[14] == 120)
        {
            schDtlsFail(ep, c, SEC_E_APPLICATION_PROTOCOL_MISMATCH);
            return;
        }
        // and one about our certificate
        if (d->size() >= 15 && r[0] == 21 && r[3] == 0 && r[4] == 0 && getN(r + 11, 2) == 2
            && certificateAlert(r + 13, 2) != SEC_E_OK)
        {
            schDtlsFail(ep, c, certificateAlert(r + 13, 2));
            return;
        }
    }
    for (int fragments = 0; ; fragments++)
    {
        bool first = !x->haveCtx;
        SecBuffer inb[2] = { { d != nullptr ? (unsigned long)d->size() : 0, SECBUFFER_TOKEN,
                               d != nullptr && !d->empty() ? &(*d)[0] : nullptr },
                             { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc ind = { SECBUFFER_VERSION, 2, inb };
        // ALPN (P20 (g)): the client's offer, in its first call, as TLS's
        std::vector<unsigned char> ap = schAlpnBuffer(first ? x->alpnWire : std::string());
        SecBuffer offerb = { (unsigned long)ap.size(), SECBUFFER_APPLICATION_PROTOCOLS, ap.empty() ? nullptr : ap.data() };
        SecBufferDesc offer = { SECBUFFER_VERSION, 1, &offerb };
        SecBuffer outb[2] = { { 0, SECBUFFER_TOKEN, nullptr }, { 0, SECBUFFER_ALERT, nullptr } };
        SecBufferDesc outd = { SECBUFFER_VERSION, 2, outb };
        ULONG attrs = 0;
        TimeStamp expiry;
        st = InitializeSecurityContextW(&x->cred->h, first ? nullptr : &x->ctx, target, SCH_DTLS_FLAGS, 0, 0,
                                        first ? (ap.empty() ? nullptr : &offer) : &ind, 0, &x->ctx, &outd,
                                        &attrs, &expiry);
        if (first && (st == SEC_I_CONTINUE_NEEDED || st == SEC_E_OK || st == SEC_I_MESSAGE_FRAGMENT))
        {
            x->haveCtx = true;
        }
        std::string tok;
        if (outb[0].pvBuffer != nullptr)
        {
            tok.assign((const char *)outb[0].pvBuffer, outb[0].cbBuffer);
            FreeContextBuffer(outb[0].pvBuffer);
        }
        if (outb[1].pvBuffer != nullptr)
        {
            FreeContextBuffer(outb[1].pvBuffer);
        }
        if (st != SEC_I_CONTINUE_NEEDED && st != SEC_E_OK && st != SEC_I_MESSAGE_FRAGMENT &&
            st != SEC_E_INCOMPLETE_MESSAGE)
        {
            schDtlsSend(ep, tok);               // an alert, if Schannel made one
            schDtlsFail(ep, c, st);
            return;
        }
        if (!x->checked && !tok.empty() && !x->peerChain.empty())
        {
            // Before our next flight: is the server's certificate good?
            x->checked = true;
            if (!schDtlsCheck(c, x))
            {
                schDtlsSend(ep, schDtlsAlert(x, alertFor(c->trust)));
                schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);
                return;
            }
        }
        if (!x->checked && st == SEC_E_OK)
        {
            // (not read from the flight: Schannel's, now that it is over)
            PCCERT_CONTEXT leaf = nullptr;
            if (QueryContextAttributesW(&x->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &leaf) == SEC_E_OK
                && leaf != nullptr)
            {
                x->checked = true;
                bool ok = schTrust(c, x, leaf) == 1;
                CertFreeCertificateContext(leaf);
                if (!ok)
                {
                    schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);   // (no alert: as close_notify)
                    return;
                }
            }
        }
        schDtlsSent(x, tok);
        schDtlsSend(ep, tok);
        if (st != SEC_I_MESSAGE_FRAGMENT || fragments > 64)
        {
            break;
        }
        d = nullptr;                            // the next fragment
    }
    if (st == SEC_E_OK)
    {
        if (!x->checked)
        {
            noPeerCertificate(c->trust, false);
            schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);
            return;
        }
        if (!x->peerChain.empty())
        {
            // What was checked must be what Schannel used: fragments sent
            // twice with different bytes could make the two differ.
            PCCERT_CONTEXT used = nullptr;
            bool same = QueryContextAttributesW(&x->ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &used) == SEC_E_OK
                        && used != nullptr && used->cbCertEncoded == x->peerChain[0].size()
                        && memcmp(used->pbCertEncoded, x->peerChain[0].data(), used->cbCertEncoded) == 0;
            if (used != nullptr)
            {
                CertFreeCertificateContext(used);
            }
            if (same)
            {
                x->checkedDer = x->peerChain[0];
            }
            if (!same)
            {
                c->trust = TrustError();
                c->trust.set = true;
                c->trust.name = "SEC_E_CERT_UNKNOWN";
                c->trust.text = "the server's certificate is not the one that was checked";
                schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);
                return;
            }
        }
        DWORD mtu = SCH_DTLS_MTU;
        SetContextAttributesW(&x->ctx, SECPKG_ATTR_DTLS_MTU, &mtu, sizeof(mtu));
        x->identity.reset();               // the client's key is not needed any more
        schPeerCertificates(x, c->peerDers);
        schIssuerNames(x);
        c->issuerNames = x->issuers;
        c->peerKept = true;
        schSessionResumed(c, x);
        x->done = true;
        schDtlsAfter(ep, c);
        return;
    }
    // waiting for the server: its answer, or the timer
    x->resendAt = Clock::now() + std::chrono::milliseconds(x->resendMs);
}

// Once connected, the records of the datagram d one by one: DecryptMessage
// takes only the first record of what it is given (the v9 review), and a
// peer may put several in one datagram (RFC 6347, 4.1.1). Records of data
// and alerts are decrypted each on its own; from a handshake record on
// (the server's last flight again), the rest goes as it is. A record cut
// short ends the datagram: the rest is dropped, as DTLS does.
static void schDtlsRecord(DtlsEndpoint *ep, DtlsConn *c, std::string d);

static void schDtlsRecords(DtlsEndpoint *ep, DtlsConn *c, const std::string &d)
{
    const unsigned char *p = (const unsigned char *)d.data();
    size_t at = 0;
    while (at < d.size() && c->state == DtlsConn::OPEN)
    {
        size_t len = at + 13 <= d.size() ? getN(p + at + 11, 2) : 0;
        if (at + 13 > d.size() || at + 13 + len > d.size())
        {
            if (at == 0)
            {
                schDtlsRecord(ep, c, d);       // not a record: as before (dropped)
            }
            return;
        }
        if (p[at] != 23 && p[at] != 21)        // not application data, not an alert
        {
            schDtlsRecord(ep, c, d.substr(at));
            return;
        }
        schDtlsRecord(ep, c, d.substr(at, 13 + len));
        at += 13 + len;
    }
}

// What arrived for the client, by Schannel: the handshake goes on, or the
// data is kept for receive. A datagram that does not decrypt is dropped,
// as DTLS does.
static void schDtlsDrive(DtlsEndpoint *ep, DtlsConn *c)
{
    Sch *x = c->sch;
    if (!x->haveCtx && c->state == DtlsConn::HANDSHAKING)
    {
        x->resendMs = SCH_DTLS_FIRST_RESEND_MS;
        schDtlsStep(ep, c, nullptr);            // the ClientHello
    }
    if (x->done && c->state == DtlsConn::HANDSHAKING)
    {
        schDtlsAfter(ep, c);                    // the checks after the handshake, again
    }
    while (!c->wire.empty() && c->state <= DtlsConn::OPEN && !(x->done && c->state == DtlsConn::HANDSHAKING))
    {
        std::string d = c->wire.front();
        c->wire.pop_front();
        if (c->state == DtlsConn::HANDSHAKING)
        {
            x->resends = 0;
            x->resendMs = SCH_DTLS_FIRST_RESEND_MS;
            schDtlsStep(ep, c, &d);
            continue;
        }
        schDtlsRecords(ep, c, d);
    }
}

// One record once connected (or, from a handshake record on, the rest of
// the datagram).
static void schDtlsRecord(DtlsEndpoint *ep, DtlsConn *c, std::string d)
{
    Sch *x = c->sch;
    {
        bool handshake = !d.empty() && d[0] == 22;
        SecBuffer b[4] = { { (unsigned long)d.size(), SECBUFFER_DATA, d.empty() ? nullptr : &d[0] },
                           { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr },
                           { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc desc = { SECBUFFER_VERSION, 4, b };
        std::string copy = d;
        SECURITY_STATUS st = DecryptMessage(&x->ctx, &desc, 0, nullptr);
        if (st == SEC_E_OK)
        {
            for (int i = 0; i < 4; i++)
            {
                if (b[i].BufferType == SECBUFFER_DATA)
                {
                    c->app.push_back(std::string((const char *)b[i].pvBuffer, b[i].cbBuffer));
                    break;
                }
            }
        }
        else if (st == SEC_I_CONTEXT_EXPIRED)
        {
            c->state = DtlsConn::PEER_CLOSED;   // close_notify
        }
        else if (handshake)
        {
            // The server's last flight again: ours was lost. Schannel
            // answers it with ours again.
            std::string tok;
            SecBuffer inb[2] = { { (unsigned long)copy.size(), SECBUFFER_TOKEN, &copy[0] },
                                 { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc ind = { SECBUFFER_VERSION, 2, inb };
            SecBuffer outb[2] = { { 0, SECBUFFER_TOKEN, nullptr }, { 0, SECBUFFER_ALERT, nullptr } };
            SecBufferDesc outd = { SECBUFFER_VERSION, 2, outb };
            ULONG attrs = 0;
            TimeStamp expiry;
            SECURITY_STATUS r = InitializeSecurityContextW(&x->cred->h, &x->ctx,
                                       x->target.empty() ? nullptr : &x->target[0],
                                       SCH_DTLS_FLAGS, 0, 0, &ind, 0, &x->ctx, &outd, &attrs, &expiry);
            if (outb[0].pvBuffer != nullptr)
            {
                tok.assign((const char *)outb[0].pvBuffer, outb[0].cbBuffer);
                FreeContextBuffer(outb[0].pvBuffer);
            }
            if (outb[1].pvBuffer != nullptr)
            {
                FreeContextBuffer(outb[1].pvBuffer);
            }
            if (r == SEC_E_OK && !schSameCertificate(x, x->checkedDer))
            {
                schDtlsFail(ep, c, SEC_E_CERT_UNKNOWN);  // another certificate: refused
                return;
            }
            schDtlsSend(ep, tok);
        }
    }
}

// The client's retransmission timer: the milliseconds until it fires, or
// -1; when it has, the last flight goes again (and after too many, the
// handshake fails: the peer does not answer).
static int schDtlsTimer(DtlsEndpoint *ep, DtlsConn *c)
{
    Sch *x = c->sch;
    if (c->state != DtlsConn::HANDSHAKING || !x->haveCtx || x->done)
    {
        return -1;
    }
    auto left = std::chrono::duration_cast<std::chrono::milliseconds>(x->resendAt - Clock::now()).count();
    if (left > 0)
    {
        return (int)left + 1;
    }
    if (++x->resends > SCH_DTLS_MAX_RESENDS)
    {
        TlsOutcome o;
        o.status = TLS_TIMEOUT;
        o.handshaking = true;
        failConn(ep, c, o);
        return -1;
    }
    x->resendMs = x->resendMs * 2 > SCH_DTLS_MAX_RESEND_MS ? SCH_DTLS_MAX_RESEND_MS : x->resendMs * 2;
    schDtlsStep(ep, c, nullptr);               // the last flight again
    return c->state == DtlsConn::HANDSHAKING ? x->resendMs : -1;
}

// The client's DTLS by Schannel: credentials, and the connection.
static SECURITY_STATUS schDtlsClient(DtlsConn *c, RexxMethodContext *context, const TlsSettings &t,
                                     std::string &why)
{
    Sch *x = new Sch();
    x->datagram = true;
    c->sch = x;
    if (!isAddress(c->host))
    {
        x->target = wide(sniName(c->host));
    }
    x->alpnWire = alpnWire(t.protocols);        // ALPN (P20 (g))
    x->trusted = trustedDers(context, t.trusted);
    x->rev = t.rev;
    x->online = t.online;
    SECURITY_STATUS st = schClientCredentials(x, SP_PROT_DTLS1_2_CLIENT, true, t, why);
    if (st == SEC_E_OK)
    {
        schSessionOffer(c, x, t);
    }
    return st;
}

#endif

// Lets OpenSSL read what has arrived for c: the handshake goes on, or the
// data is kept for receive.
static void driveConn(DtlsEndpoint *ep, DtlsConn *c)
{
#ifdef _WIN32
    if (c->sch != nullptr)
    {
        schDtlsDrive(ep, c);
        return;
    }
#endif
    if (c->state == DtlsConn::HANDSHAKING)
    {
        ERR_clear_error();
        c->ioError = 0;
        // made, but its checks after the handshake not passed yet (see
        // "Checks after the handshake"): those, again
        int rc = c->peerKept ? 1 : SSL_do_handshake(c->ssl);
        if (rc == 1)
        {
            if (!c->peerKept)
            {
                sslPeerCertificates(c->ssl, c->peerDers);
                if (!c->peerIsClient)
                {
                    sslIssuerNames(c->ssl, c->issuerNames);
                }
                c->peerKept = true;
                sessionResumed(c->ssl, ep->ctx, c);
            }
            int p = c->post != 0 ? sslPostChecks(c->ssl, ep->ctx, c) : ONLINE_OK;
            if (p == ONLINE_FETCH)
            {
                c->fetching = true;
                ep->cv.notify_all();
                return;
            }
            if (p == ONLINE_FAIL)
            {
                TlsOutcome o;
                postFailedOutcome(c, o);
                c->postFailed = true;
                serverSessionBad(c->ssl, c);
                ERR_clear_error();
                (void)SSL_shutdown(c->ssl);            // close_notify: the peer sees its end
                ERR_clear_error();
                failConn(ep, c, o);
                ep->cv.notify_all();
                return;
            }
            serverSessionGood(c->ssl, c);
            c->state = DtlsConn::OPEN;
        }
        else
        {
            int e = SSL_get_error(c->ssl, rc);
            if (e == SSL_ERROR_WANT_RETRY_VERIFY)
            {
                // the client's handshake waits for something to be fetched
                // (see "Online checking and missing intermediates")
                ERR_clear_error();
                c->fetching = true;
                ep->cv.notify_all();
                return;
            }
            if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE)
            {
                failConn(ep, c, dtlsOutcome(c, rc));
                return;
            }
            ERR_clear_error();
        }
    }
    if (c->state != DtlsConn::OPEN)
    {
        return;
    }
    std::vector<char> buf(DTLS_MAX_DATA + 1024);
    for (;;)
    {
        size_t got = 0;
        ERR_clear_error();
        c->ioError = 0;
        int rc = SSL_read_ex(c->ssl, buf.data(), buf.size(), &got);
        if (rc == 1)
        {
            c->app.push_back(std::string(buf.data(), got));
            continue;
        }
        int e = SSL_get_error(c->ssl, rc);
        if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE)
        {
            ERR_clear_error();
            return;
        }
        if (e == SSL_ERROR_ZERO_RETURN)
        {
            ERR_clear_error();
            c->state = DtlsConn::PEER_CLOSED;
            return;
        }
        failConn(ep, c, dtlsOutcome(c, rc));
        return;
    }
}

// A ClientHello of epoch 0: a client beginning a connection.
static bool isClientHello(const char *d, size_t n)
{
    return n > 13 && (unsigned char)d[0] == 22 && d[3] == 0 && d[4] == 0 && d[13] == 1;
}

// The random of a ClientHello (the same in the one without the cookie and in
// the one with it), or "" if this is not its beginning.
static std::string helloRandom(const char *d, size_t n)
{
    static const size_t at = 25 + 2;
    if (!isClientHello(d, n) || n < at + 32 || d[19] != 0 || d[20] != 0 || d[21] != 0)
    {
        return "";
    }
    return std::string(d + at, 32);
}

static bool tooManyPending(DtlsEndpoint *ep)
{
    size_t pending = 0;
    for (auto &kv : ep->conns)
    {
        pending += kv.second->state == DtlsConn::HANDSHAKING ? 1 : 0;
    }
    return pending >= DTLS_MAX_PENDING || ep->ready.size() >= DTLS_MAX_PENDING;
}

// A server's new client: its first datagram goes to DTLSv1_listen, which
// answers with a cookie, or (when the datagram carries the right cookie)
// accepts it. The connection, or nullptr.
static DtlsConn *listenFor(DtlsEndpoint *ep, const char *d, size_t n, const struct sockaddr_storage &from,
                           socklen_type fromLen, const std::string &key, size_t at, const Dest &dest)
{
    if (!isClientHello(d, n))
    {
        return nullptr;
    }
    if (tooManyPending(ep))
    {
        return nullptr;
    }
    DtlsConn *c = newConn(ep, from, fromLen);
    c->key = key;
    c->at = at;
    c->src = dest;                // the cookie, too, from where the client sent to
    c->wire.push_back(std::string(d, n));
    BIO_ADDR *client = BIO_ADDR_new();
    ERR_clear_error();
    int rc = DTLSv1_listen(c->ssl, client);
    BIO_ADDR_free(client);
    ERR_clear_error();
    if (rc != 1)
    {
        freeConn(c);              // a HelloVerifyRequest went out, or it was not one
        return nullptr;
    }
    c->wire.clear();
    c->random = helloRandom(d, n);
    return c;
}

/* ---- the cookie of DTLS 1.3 (server) ------------------------------------------ */
/* DTLSv1_listen cannot do DTLS 1.3 (OpenSSL 4.1's manual). Its cookie goes in a   */
/* HelloRetryRequest, which SSL_do_handshake sends by itself with                 */
/* SSL_OP_COOKIE_EXCHANGE, calling cookieMake and cookieCheck. The server keeps    */
/* nothing of a client until its cookie is back, so that a flood of ClientHellos   */
/* from forged addresses keeps nobody out (Rony, 16/12/2026; a table of the SSLs   */
/* that wait, as SSL_new_listener's, did). So each ClientHello gets an SSL of its  */
/* own. The first: the SSL answers it and is freed. The second, with the cookie:   */
/* a fresh SSL would not take it (it waits for message 0, and this is message 1:   */
/* why SSL_stateless does not work here), so it is first given the same            */
/* ClientHello without its cookie, as message 0, and the HelloRetryRequest it      */
/* answers is not sent. All that matters of the true first one is in the cookie,   */
/* which OpenSSL signs: its hash, the group and the cipher chosen; OpenSSL takes   */
/* the transcript from there. Measured: probes/dtls13.                             */
/* A usual ClientHello, with a post-quantum key share, comes in two datagrams:     */
/* the first is kept (its bytes) until the other one comes, right after it.        */

static size_t be16(const std::string &s, size_t at)
{
    return ((size_t)(unsigned char)s[at] << 8) | (unsigned char)s[at + 1];
}

static size_t be24(const std::string &s, size_t at)
{
    return ((size_t)(unsigned char)s[at] << 16) | be16(s, at + 1);
}

static void putBe(std::string &s, size_t at, size_t bytes, size_t value)
{
    for (size_t i = bytes; i > 0; i--, value >>= 8)
    {
        s[at + i - 1] = (char)(value & 0xFF);
    }
}

// The bytes of a handshake record before its message's: the record's header
// (13) and the message's (12).
static const size_t HELLO_START = 25;

// A ClientHello's datagram d: the whole ClientHello in hello, as one record;
// false if some of it has still to come, or it is not one.
static bool wholeHello(DtlsEndpoint *ep, const std::string &key, const std::string &d, std::string &hello)
{
    Clock::time_point now = Clock::now();
    while (!ep->partsOrder.empty() &&
           now - ep->partsOrder.front().second > std::chrono::milliseconds(DTLS_PARTS_MS))
    {
        auto old = ep->parts.find(ep->partsOrder.front().first);
        if (old != ep->parts.end() && old->second.since == ep->partsOrder.front().second)
        {
            ep->parts.erase(old);
        }
        ep->partsOrder.pop_front();
    }
    // a datagram may hold several records
    for (size_t at = 0; at + HELLO_START <= d.size();)
    {
        std::string start = d.substr(at, HELLO_START);
        size_t record = be16(start, 11), length = be24(start, 14), offset = be24(start, 19), here = be24(start, 22);
        if (!isClientHello(start.data(), start.size()) || at + 13 + record > d.size() || record != 12 + here ||
            length > DTLS_MAX_HELLO || offset + here > length)
        {
            return false;
        }
        std::string body = d.substr(at + HELLO_START, here);
        at += 13 + record;
        if (here == length)
        {
            hello = start + body;
            return true;
        }
        auto it = ep->parts.find(key);
        if (it != ep->parts.end() &&
            (it->second.length != length || it->second.start.compare(17, 2, start, 17, 2) != 0))
        {
            ep->parts.erase(it);               // another ClientHello's
            it = ep->parts.end();
        }
        if (it == ep->parts.end())
        {
            while (!ep->partsOrder.empty() && ep->parts.size() >= DTLS_MAX_PARTS)
            {
                auto old = ep->parts.find(ep->partsOrder.front().first);
                if (old != ep->parts.end() && old->second.since == ep->partsOrder.front().second)
                {
                    ep->parts.erase(old);
                }
                ep->partsOrder.pop_front();
            }
            it = ep->parts.insert(std::make_pair(key, HelloParts())).first;
            it->second.start = start;
            it->second.length = length;
            it->second.since = now;
            ep->partsOrder.push_back(std::make_pair(key, now));
        }
        HelloParts &h = it->second;
        if (h.parts.size() < 64)
        {
            h.parts[offset] = body;
        }
        std::string all;
        for (auto &kv : h.parts)
        {
            if (kv.first > all.size())
            {
                break;                         // what goes here has not come
            }
            if (kv.first + kv.second.size() > all.size())
            {
                all += kv.second.substr(all.size() - kv.first);
            }
        }
        if (all.size() == length)
        {
            hello = h.start;
            putBe(hello, 11, 2, 12 + length);
            putBe(hello, 19, 3, 0);
            putBe(hello, 22, 3, length);
            hello += all;
            ep->parts.erase(it);
            return true;
        }
    }
    return false;
}

// Where the extensions of a whole ClientHello begin (after their length), and
// where they end; false if it is not well formed.
static bool helloExtensions(const std::string &h, size_t &at, size_t &end)
{
    size_t size = h.size();
    at = HELLO_START + 2 + 32;                                  // the version, the random
    if (at + 1 > size || (at += 1 + (unsigned char)h[at]) + 1 > size ||     // the session id
        (at += 1 + (unsigned char)h[at]) + 2 > size ||          // DTLS 1.2's cookie
        (at += 2 + be16(h, at)) + 1 > size ||                   // the cipher suites
        (at += 1 + (unsigned char)h[at]) + 2 > size)            // the compression methods
    {
        return false;
    }
    end = at + 2 + be16(h, at);
    at += 2;
    return end <= size;
}

// What a whole ClientHello says: whether it offers DTLS 1.3, and whether it
// carries DTLS 1.3's cookie. bare: the same one as the client's first message,
// without its cookie (nor a session to resume, whose proof would not be good):
// their types made ones that nobody has.
static bool readHello(const std::string &h, bool &offers13, bool &cookie, std::string &bare)
{
    size_t at = 0, end = 0;
    offers13 = cookie = false;
    if (!helloExtensions(h, at, end))
    {
        return false;
    }
    bare = h;
    putBe(bare, 5, 6, 0);                                       // the record's number
    putBe(bare, 17, 2, 0);                                      // the message's
    size_t unknown = 0xFAFA;                                    // GREASE's (RFC 8701)
    while (at + 4 <= end)
    {
        size_t type = be16(h, at), size = be16(h, at + 2);
        if (at + 4 + size > end)
        {
            return false;
        }
        if (type == 43)                                         // supported_versions
        {
            for (size_t v = at + 5; v + 2 <= at + 4 + size; v += 2)
            {
                offers13 = offers13 || be16(h, v) == DTLS1_3_VERSION;
            }
        }
        else if (type == 44 || type == 41)                      // cookie, pre_shared_key
        {
            cookie = cookie || type == 44;
            putBe(bare, at, 2, unknown);
            unknown = 0xEAEA;
        }
        at += 4 + size;
    }
    return true;
}

static DtlsConn *helloConn(DtlsEndpoint *ep, const std::string &hello, const struct sockaddr_storage &from,
                           socklen_type fromLen, const std::string &key, size_t at, const Dest &dest, SSL_CTX *ctx)
{
    DtlsConn *c = newConn(ep, from, fromLen, ctx);
    c->key = key;
    c->at = at;
    c->src = dest;
    c->cookieDue = true;
    c->random = helloRandom(hello.data(), hello.size());
    SSL_set_accept_state(c->ssl);
    return c;
}

// A whole ClientHello for a server that speaks DTLS 1.3. The connection, if
// it has brought the right cookie, its handshake going on (or failed: accept
// returns it all the same); else nullptr, the client answered.
static DtlsConn *cookieFor(DtlsEndpoint *ep, const std::string &hello, bool cookie, const std::string &bare,
                           const struct sockaddr_storage &from, socklen_type fromLen, const std::string &key,
                           size_t at, const Dest &dest)
{
    if (tooManyPending(ep))
    {
        return nullptr;
    }
    if (!cookie)
    {
        DtlsConn *c = helloConn(ep, hello, from, fromLen, key, at, dest, ep->ctx);
        c->wire.push_back(hello);
        driveConn(ep, c);                    // the cookie goes out; or an alert
        freeConn(c);
        return nullptr;
    }
    if (ep->ctxBefore != nullptr && Clock::now() - ep->ctxSince > std::chrono::milliseconds(DTLS_CTX_BEFORE_MS))
    {
        SSL_CTX_free(ep->ctxBefore);
        ep->ctxBefore = nullptr;
    }
    std::deque<std::string> refusal;
    for (SSL_CTX *ctx : {ep->ctx, ep->ctxBefore})
    {
        if (ctx == nullptr)
        {
            continue;
        }
        DtlsConn *c = helloConn(ep, hello, from, fromLen, key, at, dest, ctx);
        c->mute = true;
        c->wire.push_back(bare);
        driveConn(ep, c);
        c->held.clear();                     // the HelloRetryRequest: the client has it
        if (c->state == DtlsConn::HANDSHAKING)
        {
            std::string second = hello;
            if (be24(second, 8) == 0)
            {
                putBe(second, 8, 3, 1);      // after bare's
            }
            c->wire.push_back(second);
            driveConn(ep, c);
        }
        c->mute = false;
        if (!c->cookieDue)
        {
            for (const std::string &d : c->held)
            {
                connWrite(c, d.data(), (int)d.size());
            }
            c->held.clear();
            return c;
        }
        if (refusal.empty())
        {
            refusal.swap(c->held);
        }
        freeConn(c);
    }
    // Not a cookie of ours, or one too old: the client is told.
    if (!refusal.empty())
    {
        DtlsConn *c = helloConn(ep, hello, from, fromLen, key, at, dest, ep->ctx);
        connWrite(c, refusal.back().data(), (int)refusal.back().size());
        freeConn(c);
    }
    return nullptr;
}

// A ClientHello's datagram, of a peer without a connection, or of one that
// begins anew: before is the connection it has. A new connection, once its
// cookie is back, its handshake going on.
static DtlsConn *beginFor(DtlsEndpoint *ep, const char *d, size_t n, const struct sockaddr_storage &from,
                          socklen_type fromLen, const std::string &key, size_t at, const Dest &dest,
                          const DtlsConn *before)
{
    if (!isClientHello(d, n))
    {
        return nullptr;
    }
    std::string hello(d, n);
    bool offers13 = false, cookie = false;
    std::string bare;
    if (ep->dtls13 && !wholeHello(ep, key, std::string(d, n), hello))
    {
        return nullptr;
    }
    // The one before's ClientHello, late or sent twice by the network: not a
    // new client.
    std::string random = helloRandom(hello.data(), hello.size());
    if (before != nullptr && !random.empty() && random == before->random)
    {
        return nullptr;
    }
    if (ep->dtls13)
    {
        if (!readHello(hello, offers13, cookie, bare))
        {
            return nullptr;
        }
        if (offers13 || ep->only13)
        {
            return cookieFor(ep, hello, cookie, bare, from, fromLen, key, at, dest);
        }
    }
    DtlsConn *fresh = listenFor(ep, hello.data(), hello.size(), from, fromLen, key, at, dest);
    if (fresh != nullptr)
    {
        driveConn(ep, fresh);
    }
    return fresh;
}

// at: the endpoint's socket the datagram came to. A server on a name tells
// its clients apart by that too: the same address and port talking to two
// of the name's addresses are two connections.
static void dispatch(DtlsEndpoint *ep, const char *d, size_t n, const struct sockaddr_storage &from,
                     socklen_type fromLen, size_t at, const Dest &dest)
{
    if (!ep->server)
    {
        if (ep->client != nullptr && ep->client->state <= DtlsConn::OPEN)
        {
            ep->client->wire.push_back(std::string(d, n));
            driveConn(ep, ep->client);
        }
        return;
    }
    std::string key = peerKey((const struct sockaddr *)&from);
    if (at != 0)
    {
        key += std::string(1, (char)at) + "@";
    }
    // On every address, the same: by the address it was sent to (P26).
    if (dest.known)
    {
        Dest d = dest;
        d.ifindex = 0;
        key += "@" + arrivalKey((const struct sockaddr *)&d.addr);
    }
    auto it = ep->conns.find(key);
    if (it != ep->conns.end())
    {
        DtlsConn *c = it->second;
        if (c->state != DtlsConn::HANDSHAKING && isClientHello(d, n))
        {
            // The peer begins anew (it was restarted, say): once it has the
            // cookie, the old connection is over.
            DtlsConn *fresh = beginFor(ep, d, n, from, fromLen, key, at, dest, c);
            if (fresh == nullptr)
            {
                return;
            }
            ep->conns.erase(it);
            if (c->accepted)
            {
                if (c->state <= DtlsConn::OPEN)
                {
                    c->state = DtlsConn::PEER_CLOSED;
                    c->restarted = true;
                }
            }
            else
            {
                dropConn(ep, c);         // superseded before anyone saw it
            }
            if (fresh->state != DtlsConn::FAILED)
            {
                ep->conns[key] = fresh;
            }
            ep->ready.push_back(fresh);
            return;
        }
        if (c->state <= DtlsConn::OPEN)
        {
            c->wire.push_back(std::string(d, n));
            driveConn(ep, c);
        }
        return;
    }
    DtlsConn *fresh = beginFor(ep, d, n, from, fromLen, key, at, dest, nullptr);
    if (fresh != nullptr)
    {
        if (fresh->state != DtlsConn::FAILED)
        {
            ep->conns[key] = fresh;
        }
        ep->ready.push_back(fresh);      // accept returns it now; the handshake goes on
    }
}

// A client's datagram through a proxy: dispatched, if it is one of the server's.
// A server known by a name that the proxy looks up has the address of the
// datagram with which the handshake ended, its certificate checked, or of the
// first data after it: whoever answers first does not take its place (Rony,
// 25/12/2026).
static void relayDispatch(DtlsEndpoint *ep, const char *d, size_t n)
{
    UdpRelay *r = ep->relay;
    DtlsConn *c = ep->client;
    std::string from, data;
    if (c == nullptr || !relayUnwrap(r, d, n, from, data))
    {
        return;
    }
    {
        std::lock_guard<std::mutex> guard(r->mu);
        if (!relayFrom(r, from))
        {
            return;
        }
    }
    DtlsConn::State before = c->state;
    size_t had = c->app.size();
    dispatch(ep, data.data(), data.size(), c->peer, c->peerLen, 0, Dest());
    if ((c->state == DtlsConn::OPEN || c->state == DtlsConn::PEER_CLOSED) && (before != c->state || c->app.size() > had))
    {
        std::lock_guard<std::mutex> guard(r->mu);
        if (r->peer[0] == 3 && from[0] != 3)
        {
            r->peer = from;
        }
    }
}

// The proxy, or what the socket says of it, has ended the client's connection.
static void relayFail(DtlsEndpoint *ep, int e)
{
    DtlsConn *c = ep->client;
    if (c == nullptr || c->state > DtlsConn::OPEN)
    {
        return;
    }
    c->relayFailed = relayEnded(ep->relay) ? 0 : e;
    TlsOutcome o;
    o.status = TLS_SOCKET_ERROR;
    o.socketError = wireCut();
    o.handshaking = c->state == DtlsConn::HANDSHAKING;
    failConn(ep, c, o);
}

// Reads every datagram waiting (under the lock).
static void pump(DtlsEndpoint *ep)
{
    bool ended = ep->relay != nullptr && relayEnded(ep->relay);   // first: what came before is read
    std::vector<char> buf(65536);
    // A server on a name: its other sockets first, then fd (whose loop is
    // the client's too).
    for (size_t at = ep->more.size(); at > 0; at--)
    {
        for (int i = 0; i < 256 && ep->fd != BAD_SOCKET; i++)
        {
            struct sockaddr_storage from;
            socklen_type fromLen = sizeof(from);
            memset(&from, 0, sizeof(from));
            Dest dest;                   // on every address in two (NetBSD): P26
            long n = ep->wantDest
                     ? receiveWithDest(epSocket(ep, at), buf.data(), buf.size(), 0, from, fromLen, dest)
                     : (long)recvfrom(epSocket(ep, at), buf.data(), (int)buf.size(), 0, (struct sockaddr *)&from,
                                      &fromLen);
            if (n < 0)
            {
                if (interrupted(lastError()))
                {
                    continue;
                }
                break;
            }
            dispatch(ep, buf.data(), (size_t)n, from, fromLen, at, dest);
        }
    }
    for (int i = 0; i < 256 && ep->fd != BAD_SOCKET; i++)
    {
        struct sockaddr_storage from;
        socklen_type fromLen = sizeof(from);
        memset(&from, 0, sizeof(from));
        Dest dest;
        long n = ep->wantDest ? receiveWithDest(ep->fd, buf.data(), buf.size(), 0, from, fromLen, dest)
                              : (long)recvfrom(ep->fd, buf.data(), (int)buf.size(), 0, (struct sockaddr *)&from,
                                               &fromLen);
        if (n < 0)
        {
            int e = lastError();
            if (interrupted(e))
            {
                continue;
            }
            if (wouldBlock(e) || ep->server)
            {
                break;
            }
            if (ep->relay != nullptr)
            {
                relayFail(ep, e);
                return;
            }
            // The client's socket is connected: "port unreachable" comes
            // back as this error.
#ifdef _WIN32
            if (e == WSAECONNRESET)
            {
                e = WSAECONNREFUSED;
            }
#endif
            DtlsConn *c = ep->client;
            if (c != nullptr && c->state <= DtlsConn::OPEN)
            {
                TlsOutcome o;
                o.status = TLS_SOCKET_ERROR;
                o.socketError = e;
                o.handshaking = c->state == DtlsConn::HANDSHAKING;
                failConn(ep, c, o);
            }
            return;
        }
        if (ep->relay != nullptr)
        {
            relayDispatch(ep, buf.data(), (size_t)n);
            continue;
        }
        dispatch(ep, buf.data(), (size_t)n, from, fromLen, 0, dest);
    }
    if (ended)
    {
        relayFail(ep, 0);
    }
}

// DTLS's retransmission timers: each that has expired fires (sending its
// flight again). The milliseconds until the next one, or -1.
static int dtlsTimers(DtlsEndpoint *ep)
{
    std::vector<DtlsConn *> all;
    if (ep->server)
    {
        for (auto &kv : ep->conns)
        {
            all.push_back(kv.second);
        }
    }
    else if (ep->client != nullptr)
    {
        all.push_back(ep->client);
    }
    int next = -1;
    for (DtlsConn *c : all)
    {
        if (c->state > DtlsConn::OPEN)
        {
            continue;
        }
#ifdef _WIN32
        if (c->sch != nullptr)
        {
            int ms = schDtlsTimer(ep, c);
            if (ms >= 0 && (next < 0 || ms < next))
            {
                next = ms;
            }
            continue;
        }
#endif
        struct timeval tv;
        if (DTLSv1_get_timeout(c->ssl, &tv) != 1)
        {
            continue;
        }
        if (tv.tv_sec == 0 && tv.tv_usec == 0)
        {
            ERR_clear_error();
            c->ioError = 0;
            if (DTLSv1_handle_timeout(c->ssl) < 0)
            {
                TlsOutcome o;
                o.status = TLS_TIMEOUT;
                o.handshaking = c->state == DtlsConn::HANDSHAKING;
                ERR_clear_error();
                failConn(ep, c, o);
                continue;
            }
            ERR_clear_error();
            if (DTLSv1_get_timeout(c->ssl, &tv) != 1)
            {
                continue;
            }
        }
        long ms = (long)tv.tv_sec * 1000 + tv.tv_usec / 1000 + 1;
        if (next < 0 || ms < next)
        {
            next = (int)ms;
        }
    }
    return next;
}

static void closeEndpointFd(DtlsEndpoint *ep)
{
    if (ep->fd == BAD_SOCKET)
    {
        return;
    }
    if (ep->reading)
    {
        // The waiter polling it closes it when its poll ends (at most
        // SLICE_MS); shutdown may end that poll at once.
        ep->closeAfterRead = true;
        for (sock_t fd : epSockets(ep))
        {
#ifdef _WIN32
            shutdown(fd, SD_BOTH);
#else
            shutdown(fd, SHUT_RDWR);
#endif
        }
        return;
    }
    closeEndpointNow(ep);
}

// Waits, under lk, until done() (checked under the lock), the deadline or
// SLICE_MS. 1 done; 0 the deadline came; 2 the slice ended; -1 closed.
template <class Done>
static int dtlsWait(DtlsEndpoint *ep, std::unique_lock<std::mutex> &lk, bool hasDeadline,
                    Clock::time_point deadline, Done done)
{
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        if (ep->closing || ep->fd == BAD_SOCKET)
        {
            return -1;
        }
        int timer = dtlsTimers(ep);
        if (done())
        {
            return 1;
        }
        Clock::time_point now = Clock::now();
        if (hasDeadline && now >= deadline)
        {
            return 0;
        }
        if (now >= sliceEnd)
        {
            return 2;
        }
        long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(sliceEnd - now).count();
        if (hasDeadline)
        {
            long d = (long)std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            ms = d < ms ? d : ms;
        }
        if (timer >= 0 && timer < ms)
        {
            ms = timer;
        }
        if (ms < 1)
        {
            ms = 1;
        }
        if (!ep->reading)
        {
            ep->reading = true;
            std::vector<struct pollfd> p;
            for (sock_t fd : epWatched(ep))
            {
                struct pollfd one;
                one.fd = fd;
                one.events = POLLIN;
                one.revents = 0;
                p.push_back(one);
            }
            lk.unlock();
            int rc = pollsock(p.data(), (unsigned)p.size(), (int)ms);
            int e = rc < 0 ? lastError() : 0;
            lk.lock();
            ep->reading = false;
            if (ep->closeAfterRead)
            {
                ep->closeAfterRead = false;
                closeEndpointNow(ep);
            }
            if (rc > 0 && !ep->closing && ep->fd != BAD_SOCKET)
            {
                pump(ep);
            }
            ep->cv.notify_all();
            if (rc < 0 && interrupted(e))
            {
                return 2;            // a signal: let a HALT be seen
            }
        }
        else
        {
            ep->cv.wait_for(lk, std::chrono::milliseconds(ms));
        }
    }
}

/* ---- results ----------------------------------------------------------------- */

static int dtlsMinVersion(const char *v)
{
    return strcmp(v, "1.3") == 0 ? DTLS1_3_VERSION : DTLS1_2_VERSION;
}

// Whether the OpenSSL taken has DTLS 1.3 (OpenSSL 4.1 has, 4.0 and 3.x not): asked at
// run time, as the version taken is (Rony, 6/12/2026: allowed wherever the
// library has it; a program can find out with .TLSOptions~openSSLVersion).
static bool dtls13Here()
{
    SSL_CTX *ctx = SSL_CTX_new(DTLS_client_method());
    if (ctx == nullptr)
    {
        return false;
    }
    bool has = SSL_CTX_set_min_proto_version(ctx, DTLS1_3_VERSION) == 1;
    SSL_CTX_free(ctx);
    return has;
}

// "DTLS 1.3 is not supported (OpenSSL 3.0.13)": the OpenSSL taken, by its
// name and version (its version text without the date).
static RexxArrayObject dtlsUnsupported(RexxMethodContext *context)
{
    std::string v = osslVersionText;
    size_t sp = v.find(' ');
    if (sp != std::string::npos)
    {
        sp = v.find(' ', sp + 1);
        if (sp != std::string::npos)
        {
            v.erase(sp);
        }
    }
    return errorArray(context, "DTLS 1.3 is not supported (" + (v.empty() ? std::string("OpenSSL") : v) + ")", "", 0);
}

// After a connection has failed (or been closed by its peer, or by us).
static RexxArrayObject connResult(RexxMethodContext *context, DtlsConn *c)
{
    switch (c->state)
    {
        case DtlsConn::PEER_CLOSED:
            return errorArray(context, c->restarted ? "the peer began a new connection"
                                                    : "the peer closed the connection", "EOF", 0);
        case DtlsConn::CLOSED:
            return closedResult(context);
        default:
            break;
    }
    if (c->relayFailed >= 0)
    {
        return relayError(context, c->relayFailed);
    }
    const TlsOutcome &o = c->failure;
    if (o.status == TLS_SOCKET_ERROR)
    {
        return errorResult(context, o.socketError);
    }
    if (o.status == TLS_TIMEOUT)
    {
        return errorArray(context, o.handshaking ? "handshake failed: the peer no longer answers"
                                                 : "the peer no longer answers", "ETIMEDOUT", 0);
    }
    return tlsIoResult(context, o);
}

static DtlsHandle *handleOf(void *cself)
{
    return (DtlsHandle *)cself;
}

// The client's handshake, for SLICE_MS at most: "OK", "AGAIN" and the
// seconds left, "TIMEOUT", or the failure.
static RexxArrayObject clientStep(RexxMethodContext *context, DtlsHandle *h, double timeout)
{
    DtlsEndpoint *ep = h->ep.get();
    DtlsConn *c = h->conn;
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::unique_lock<std::mutex> lk(ep->mu);
    int w = dtlsWait(ep, lk, hasDeadline, deadline,
                     [&]() { return c->state != DtlsConn::HANDSHAKING || c->fetching; });
    if (w == 1 && c->state == DtlsConn::HANDSHAKING && c->fetching)
    {
        return fetchResult(context, c->fetch, hasDeadline, deadline);
    }
    if (w == 1)
    {
        // (the peer may have closed already, right after the handshake)
        if (c->state == DtlsConn::OPEN || c->state == DtlsConn::PEER_CLOSED)
        {
            return statusResult(context, "OK");
        }
        if (c->failure.status == TLS_TIMEOUT)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (c->relayFailed >= 0)
        {
            return relayError(context, c->relayFailed);
        }
        return handshakeFailure(context, c, c->failure);
    }
    if (w == 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    if (w == 2)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    return closedResult(context);
}

/* ---- the client -------------------------------------------------------------- */

// nConnect(host, port, settings, timeout): a UDP socket connected to host
// and port, and the DTLS handshake. settings: TLSOptions~settings. "OK";
// "LOOKUP" and the seconds left (the host is being looked up: nConnect
// again, with them); "AGAIN" and the seconds left (nMore goes on);
// "TIMEOUT"; "SOCKET", text,
// name, number (no socket to the host: resolving, creating); or "ERROR",
// text, name, number (the handshake, the client's own certificate).
// An adopted UDP socket for DTLS (P13): connected for a client, not for a
// server. NULLOBJECT and fd, or what to answer ("WRONG", or an error).
static RexxArrayObject adoptDatagram(RexxMethodContext *context, const char *handle, bool client, sock_t &fd)
{
    fd = BAD_SOCKET;
    sock_t h;
    if (!parseHandle(handle, h))
    {
        return statusResult(context, "WRONG", context->String("not a handle"));
    }
    HandleKind k;
    int err = handleKind(h, k);
    if (err != 0)
    {
        RexxArrayObject r = errorResult(context, err);
        context->ArrayPut(r, context->String("SOCKET"), 1);
        context->ArrayPut(r, context->String("not a socket"), 2);
        return r;
    }
    if (!(k.family == AF_INET || k.family == AF_INET6) || k.type != SOCK_DGRAM || k.connected != client)
    {
        std::string what = handleWords(k) + (k.type == SOCK_DGRAM ? (k.connected ? " that is connected" :
                                                                    " that is not connected") : "");
        return statusResult(context, "WRONG", context->String(what.c_str(), what.size()));
    }
    prepareSocket(h);
    fd = h;
    return NULLOBJECT;
}

// Whether a socket is bound to every address of its family (in6addr_any,
// INADDR_ANY).
static bool boundToEvery(sock_t fd)
{
    struct sockaddr_storage me;
    memset(&me, 0, sizeof(me));
    socklen_type len = sizeof(me);
    if (getsockname(fd, (struct sockaddr *)&me, &len) != 0)
    {
        return false;
    }
    if (me.ss_family == AF_INET6)
    {
        return IN6_IS_ADDR_UNSPECIFIED(&((struct sockaddr_in6 *)&me)->sin6_addr);
    }
    return me.ss_family == AF_INET && ((struct sockaddr_in *)&me)->sin_addr.s_addr == htonl(INADDR_ANY);
}

// handle (P13): "" or an adopted socket's (UDP, connected): no lookup and
// no socket of its own; host is then only the name the certificate must
// have. "WRONG" and what the socket is, if it is not one.
// localAddress ("": any) and localPort (0: the system's choice): this end's,
// as socket_connect's.
// relay: .nil, or what nRelay has returned (through a proxy): its error, or its
// UDP socket is this one's: no lookup.
RexxMethod9(RexxArrayObject, dtls_connect, CSTRING, host, CSTRING, port, RexxArrayObject, settings,
            double, timeout, double, lookupLeft, CSTRING, handle, CSTRING, localAddress, int, localPort, RexxObjectPtr, relay)
{
    sock_t adopted = BAD_SOCKET;
    struct RelayGuard                    // freed if the connection is not made
    {
        UdpRelay *r = nullptr;
        ~RelayGuard() { relayFree(r); }
    } relayGuard;
    if (relay != context->Nil())
    {
        if (context->ArrayItems((RexxArrayObject)relay) != 2)
        {
            return (RexxArrayObject)relay;
        }
        relayGuard.r = (UdpRelay *)context->PointerValue((RexxPointerObject)context->ArrayAt((RexxArrayObject)relay, 2));
        adopted = relayGuard.r->fd;
        relayGuard.r->fd = BAD_SOCKET;   // adoptedGuard's
    }
    if (handle[0] != '\0')
    {
        RexxArrayObject bad = adoptDatagram(context, handle, true, adopted);
        if (bad != NULLOBJECT)
        {
            return bad;
        }
    }
    struct AdoptedGuard                  // closed if the connection is not made
    {
        sock_t &fd;
        ~AdoptedGuard() { if (fd != BAD_SOCKET) { closesock(fd); } }
    } adoptedGuard{adopted};
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
    TlsSettings t = tlsSettings(context, settings);
    const char *minVersion = t.minVersion.c_str();
#ifdef _WIN32
    bool bySchannel = dtlsClientBySchannel();
    if (bySchannel && strcmp(minVersion, "1.3") == 0)
    {
        return errorArray(context, "DTLS 1.3 is not supported (Schannel)", "", 0);
    }
#else
    const bool bySchannel = false;
#endif
    if (!bySchannel && !opensslHere())
    {
        return opensslMissing(context);
    }
#ifdef _WIN32
    if (bySchannel && !t.file.empty())
    {
        // Schannel's DTLS client does not get through a handshake in which
        // the server asks for a certificate (measured, 6/12/2026, against
        // OpenSSL's server: SEC_E_INVALID_TOKEN with a certificate, no answer
        // without one). OpenSSL's does: as the DTLS server, a client that has
        // a certificate needs OpenSSL.
        std::string why;
        if (!osslLoad(why))
        {
            return errorArray(context, "DTLS with a client's certificate needs OpenSSL: " + why, "OPENSSL", 0);
        }
        return errorArray(context, "DTLS with a client's certificate needs OpenSSL's DTLS client (OOSOCKETS_TLS is schannel)",
                          "OPENSSL", 0);
    }
    if (bySchannel && t.ocsp.mode == 2)
    {
        // Schannel's DTLS client asks for a stapled response but is never
        // given one (measured, 14/12/2026): "require" would always fail, so
        // it fails at once (Rony, 15/12/2026).
        std::string why;
        if (!osslLoad(why))
        {
            return errorArray(context, std::string(DTLS_STAPLING_OPENSSL) + ": " + why, "OPENSSL", 0);
        }
        return errorArray(context, std::string(DTLS_STAPLING_OPENSSL) + "'s DTLS client (OOSOCKETS_TLS is schannel)",
                          "OPENSSL", 0);
    }
#endif
    int minProto = bySchannel ? DTLS1_2_VERSION : dtlsMinVersion(minVersion);
    if (minProto == DTLS1_3_VERSION && !dtls13Here())
    {
        return dtlsUnsupported(context);
    }
    // The host's addresses (P21): a name is looked up a slice at a time,
    // within the timeout; "LOOKUP" and the seconds left, and the method is
    // called again (see "Lookups").
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    // Without a timeout, the lookup alone has lookupLeft seconds, if not < 0
    // (Network~lookupTimeout); "LOOKUP" then says how many are left of those.
    bool hasLookupDeadline = hasDeadline || lookupLeft >= 0;
    Clock::time_point lookupDeadline = hasDeadline ? deadline : deadlineFrom(lookupLeft >= 0 ? lookupLeft : 0);
    Question question = addressQuestion(host, port, SOCK_DGRAM, IPPROTO_UDP, 0);
    std::shared_ptr<Lookup> list;
    int looked = 1;
    if (adopted == BAD_SOCKET)
    {
        looked = lookupStep(question, true, hasLookupDeadline, lookupDeadline, list);
    }
    if (looked == 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    if (looked == 2)
    {
        return lookupAgain(context, hasLookupDeadline, lookupDeadline);
    }
    // This end's address, looked up the same way (a kept answer, so that the
    // host's is not asked again: see "Lookups")
    struct sockaddr_storage local;
    memset(&local, 0, sizeof(local));
    int localFamily = 0;
    if (adopted == BAD_SOCKET && *localAddress != '\0')
    {
        std::shared_ptr<Lookup> mine;
        int st = lookupStep(addressQuestion(localAddress, nullptr, SOCK_DGRAM, IPPROTO_UDP, AI_PASSIVE), true,
                            hasLookupDeadline, lookupDeadline, mine);
        if (st == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (st == 2)
        {
            return lookupAgain(context, hasLookupDeadline, lookupDeadline);
        }
        if (mine->rc != 0 || mine->found.empty())
        {
            RexxArrayObject r = gaiErrorResult(context, mine->rc != 0 ? mine->rc : EAI_NONAME);
            std::string text = std::string("local address ") + localAddress + ": "
                + context->ObjectToStringValue(context->ArrayAt(r, 2));
            context->ArrayPut(r, context->String(text.c_str(), text.size()), 2);
            return r;
        }
        memcpy(&local, &mine->found[0].addr, mine->found[0].len);
        localFamily = mine->found[0].family;
    }
    // The client's own certificate, before anything is sent
    SSL_CTX *clientCtx = nullptr;
    if (!bySchannel)
    {
        std::string why;
        clientCtx = clientContext(context, DTLS_client_method(), minProto, t, why);
        if (clientCtx == nullptr)
        {
            return errorArray(context, why, "", 0);
        }
    }
    struct ClientCtxGuard
    {
        SSL_CTX *&c;
        ~ClientCtxGuard() { if (c != nullptr) { SSL_CTX_free(c); } }
    } clientCtxGuard{clientCtx};
    struct sockaddr_storage peer;
    memset(&peer, 0, sizeof(peer));
    socklen_type peerLen = sizeof(peer);
    sock_t fd = adopted;
    std::string hostName = host;
    if (adopted != BAD_SOCKET)
    {
        if (getpeername(fd, (struct sockaddr *)&peer, &peerLen) != 0)
        {
            int err = lastError();     // the guard closes it
            RexxArrayObject r = errorResult(context, err);
            context->ArrayPut(r, context->String("SOCKET"), 1);
            return r;
        }
        if (hostName.empty())
        {
            // adopted without a host: the certificate must have the peer's address
            int peerPort = 0;
            addressText((const struct sockaddr *)&peer, hostName, peerPort);
        }
    }
    else
    {
    if (list->rc != 0 || list->found.empty())
    {
        RexxArrayObject r = gaiErrorResult(context, list->rc != 0 ? list->rc : EAI_NONAME);
        context->ArrayPut(r, context->String("SOCKET"), 1);
        return r;
    }
    // IPv4 first, for a name with both (as UDPSocket~send: UDP cannot try
    // the next address).
    const Found *pick = nullptr;
    for (const Found &ai : list->found)
    {
        if (pick == nullptr && ai.family == (localFamily != 0 ? localFamily : AF_INET))
        {
            pick = &ai;
        }
    }
    if (pick == nullptr && localFamily != 0)     // no address of the local one's family
    {
        RexxArrayObject r = errorResult(context, familyError());
        context->ArrayPut(r, context->String("SOCKET"), 1);
        return r;
    }
    if (pick == nullptr)
    {
        pick = &list->found[0];
    }
    fd = socket(pick->family, SOCK_DGRAM, IPPROTO_UDP);
    int err = fd == BAD_SOCKET ? lastError() : 0;
    if (fd != BAD_SOCKET)
    {
        prepareSocket(fd);
        err = bindLocalTo(local, localFamily, localPort, fd, pick->family, false);
        if (err != 0)
        {
            closesock(fd);
            fd = BAD_SOCKET;
        }
        else if (connect(fd, (const struct sockaddr *)&pick->addr, pick->len) != 0)
        {
            err = lastError();
            closesock(fd);
            fd = BAD_SOCKET;
        }
        else if (connectedToItself(fd))
        {
            // The system gave the socket the very port it connects to, free
            // since nobody is there: its ClientHello would come back to it
            // ("handshake failed: unexpected message", seen in the CI on
            // Linux, 11/12/2026). Nobody's, as TCP's: connection refused.
            err = refusedError();
            closesock(fd);
            fd = BAD_SOCKET;
        }
    }
    peerLen = pick->len;
    memcpy(&peer, &pick->addr, pick->len);
    if (fd == BAD_SOCKET)
    {
        RexxArrayObject r = errorResult(context, err);
        context->ArrayPut(r, context->String("SOCKET"), 1);
        return r;
    }
    }
    datagramBuffers(fd);
    connReset(fd, true);
    setBlocking(fd, false);

    DtlsHandle *h = new DtlsHandle();
    h->ep = std::make_shared<DtlsEndpoint>();
    DtlsEndpoint *ep = h->ep.get();
    ep->fd = fd;
    adopted = BAD_SOCKET;                // the endpoint's from now on
    ep->relay = relayGuard.r;
    relayGuard.r = nullptr;
#ifdef _WIN32
    if (bySchannel)
    {
        DtlsConn *c = new DtlsConn();
        c->ep = ep;
        memcpy(&c->peer, &peer, sizeof(peer));
        c->peerLen = peerLen;
        c->host = hostName;
        c->accepted = true;              // it belongs to its DTLSSocket
        std::string why;
        SECURITY_STATUS st = schDtlsClient(c, context, t, why);
        if (st != SEC_E_OK)
        {
            freeConn(c);
            delete h;                    // and the endpoint, and its socket
            if (!why.empty())
            {
                return errorArray(context, why, "", 0);
            }
            return secResult(context, st, "cannot start DTLS: ");
        }
        ep->client = c;
        h->conn = c;
        context->SetObjectVariable("CSELF", context->NewPointer(h));
        {
            std::lock_guard<std::mutex> guard(ep->mu);
            driveConn(ep, c);            // the ClientHello goes out
        }
        return clientStep(context, h, timeout);
    }
#endif
    ep->ctx = clientCtx;
    clientCtx = nullptr;                 // the endpoint's from now on
    SSL_CTX_set_options(ep->ctx, SSL_OP_NO_RENEGOTIATION);
    DtlsConn *c = newConn(ep, peer, peerLen);
    c->host = hostName;
    c->accepted = true;                  // it belongs to its DTLSSocket
    fetchReset(c);
    bool named = setPeerName(c->ssl, c->host);
    if (named)
    {
        sessionOffer(c->ssl, ep->ctx, c, t.session);
    }
    SSL_set_connect_state(c->ssl);
    ep->client = c;
    h->conn = c;
    context->SetObjectVariable("CSELF", context->NewPointer(h));
    if (!named)
    {
        return errorArray(context, NO_PEER_NAME, "", 0);     // oosockets.cls closes it
    }
    {
        std::lock_guard<std::mutex> guard(ep->mu);
        driveConn(ep, c);                // the ClientHello goes out
    }
    return clientStep(context, h, timeout);
}

// nSessionGood, nResumed: as a TCPSocket's.
RexxMethod1(RexxObjectPtr, dtls_session_good, CSELF, cself)
{
    (void)context;
    DtlsHandle *h = handleOf(cself);
    if (h != nullptr && h->conn != nullptr)
    {
        std::lock_guard<std::mutex> guard(h->ep->mu);
#ifdef _WIN32
        if (h->conn->sch != nullptr)
        {
            schSessionGood(h->conn, h->conn->sch);
        }
        else
#endif
        sessionGood(h->conn->ssl, h->conn);
    }
    return NULLOBJECT;
}

RexxMethod1(logical_t, dtls_resumed, CSELF, cself)
{
    (void)context;
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return 0;
    }
    std::lock_guard<std::mutex> guard(h->ep->mu);
    return h->conn->session != nullptr && h->conn->session->resumed ? 1 : 0;
}

// nRevocationFetched(results, timeUp): what oosockets.cls fetched for the
// client handshake's "REVOCATION" answer (see fetchedAll); the handshake
// goes on (nMore).
RexxMethod3(RexxObjectPtr, dtls_revocation_fetched, CSELF, cself, RexxArrayObject, results, logical_t, timeUp)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return NULLOBJECT;
    }
    DtlsEndpoint *ep = h->ep.get();
    DtlsConn *c = h->conn;
    std::lock_guard<std::mutex> guard(ep->mu);
    fetchedAll(context, c, results, timeUp);
    if (c->fetching && c->state == DtlsConn::HANDSHAKING)
    {
        c->fetching = false;
        driveConn(ep, c);                    // verified again, with what was fetched
    }
    return NULLOBJECT;
}

// nMore(timeout): goes on with the client's handshake.
RexxMethod2(RexxArrayObject, dtls_more, CSELF, cself, double, timeout)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return closedResult(context);
    }
    return clientStep(context, h, timeout);
}

/* ---- the server -------------------------------------------------------------- */

// nListen(port, address, settings): a DTLS server on a UDP port. settings:
// TLSOptions~settings. "OK"; "SOCKET", text, name, number; or "ERROR", text
// (the certificate).
// handle (P13): "" or an adopted socket's (UDP): no lookup and no socket
// of its own. "WRONG" and what the socket is, if it is not one.
RexxMethod5(RexxArrayObject, dtls_listen, CSTRING, port, CSTRING, address, RexxArrayObject, settings,
            double, left, CSTRING, handle)
{
    sock_t adopted = BAD_SOCKET;
    if (handle[0] != '\0')
    {
        RexxArrayObject bad = adoptDatagram(context, handle, false, adopted);
        if (bad != NULLOBJECT)
        {
            return bad;
        }
    }
    struct AdoptedGuard                  // closed if the server is not made
    {
        sock_t &fd;
        ~AdoptedGuard() { if (fd != BAD_SOCKET) { closesock(fd); } }
    } adoptedGuard{adopted};
    RexxArrayObject tooOld = windowsTooOld(context);
    if (tooOld != NULLOBJECT)
    {
        return tooOld;
    }
    TlsSettings t = tlsSettings(context, settings);
    const char *minVersion = t.minVersion.c_str();
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    int minProto = dtlsMinVersion(minVersion);
    bool has13 = dtls13Here();
    if (minProto == DTLS1_3_VERSION && !has13)
    {
        return dtlsUnsupported(context);
    }
    // An address that is a name is looked up first, a slice at a time:
    // "LOOKUP", and the method is called again (see "Lookups");
    // openDatagram then has its answer.
    bool hasDeadline = left >= 0;         // the lookup's (Network~lookupTimeout)
    Clock::time_point deadline = deadlineFrom(hasDeadline ? left : 0);
    std::shared_ptr<Lookup> looked;
    if (address[0] != '\0')
    {
        int step = lookupStep(addressQuestion(address, port, SOCK_DGRAM, IPPROTO_UDP, AI_PASSIVE), true, hasDeadline,
                              deadline, looked);
        if (step != 1)
        {
            return lookupWaits(context, step, hasDeadline, deadline);
        }
    }
    std::string why;
    SSL_CTX *ctx = serverContext(context, t, DTLS_server_method(), minProto, why);
    if (ctx == nullptr)
    {
        return errorArray(context, why, "", 0);
    }
    if (address[0] != '\0' && looked->rc != 0)
    {
        SSL_CTX_free(ctx);
        RexxArrayObject r = gaiErrorResult(context, looked->rc);
        context->ArrayPut(r, context->String("SOCKET"), 1);
        return r;
    }
    // On a name: a socket for each of its addresses, on one port (see
    // "UDPSocket on a name"); the cookie exchange is made on all of them,
    // and each connection uses the socket its client came to.
    std::vector<sock_t> fds(1, BAD_SOCKET);
    int err = 0;
    if (adopted != BAD_SOCKET)
    {
        fds[0] = adopted;
        adopted = BAD_SOCKET;            // the server's from now on
    }
    else
    {
#ifdef MCAST_SPLIT
    err = address[0] != '\0' ? bindOnEvery(looked->found, atoi(port), -1, false, fds)
                             : openDatagramPair(port, fds);
#else
    err = address[0] != '\0' ? bindOnEvery(looked->found, atoi(port), -1, false, fds)
                             : openDatagram(port, false, false, fds[0]);
#endif
    }
    if (err != 0)
    {
        SSL_CTX_free(ctx);
        RexxArrayObject r = errorResult(context, err);
        context->ArrayPut(r, context->String("SOCKET"), 1);
        return r;
    }
    // on every address (P26), or on every one of its family ("0.0.0.0",
    // "::", an adopted socket bound so)
    bool every = boundToEvery(fds[0]);
    for (sock_t fd : fds)
    {
        datagramBuffers(fd);
        connReset(fd, false);
        setBlocking(fd, false);
        if (every)
        {
            wantDestination(fd);
        }
    }
    DtlsHandle *h = new DtlsHandle();
    h->ep = std::make_shared<DtlsEndpoint>();
    h->ep->wantDest = every;
    h->ep->fd = fds[0];
    h->ep->more.assign(fds.begin() + 1, fds.end());
    h->ep->server = true;
    h->ep->dtls13 = has13 && t.maxVersion != "1.2";
    h->ep->only13 = minProto == DTLS1_3_VERSION;
    h->ep->ctx = ctx;
    RAND_bytes(h->ep->secret, sizeof(h->ep->secret));
    context->SetObjectVariable("CSELF", context->NewPointer(h));
    return statusResult(context, "OK");
}

// nRenew(settings): the server's context made again, for the clients from
// now on (its TLSOptions' files have changed: see TLSOptions). "OK"; or an
// error, and the old one stays.
RexxMethod2(RexxArrayObject, dtls_server_renew, CSELF, cself, RexxArrayObject, settings)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn != nullptr)
    {
        return closedResult(context);
    }
    TlsSettings t = tlsSettings(context, settings);
    if (!opensslHere())
    {
        return opensslMissing(context);
    }
    int minProto = dtlsMinVersion(t.minVersion.c_str());
    bool has13 = dtls13Here();
    if (minProto == DTLS1_3_VERSION && !has13)
    {
        return dtlsUnsupported(context);
    }
    std::string why;
    DtlsEndpoint *ep = h->ep.get();
    std::shared_ptr<SessionStore> before;
    {
        std::lock_guard<std::mutex> guard(ep->mu);
        before = storeOf(ep->ctx);
    }
    SSL_CTX *ctx = serverContext(context, t, DTLS_server_method(), minProto, why, before);
    if (ctx == nullptr)
    {
        return errorArray(context, why, "", 0);
    }
    std::lock_guard<std::mutex> guard(ep->mu);
    SSL_CTX *old = ep->ctxBefore;
    ep->ctxBefore = ep->ctx;           // the connections made hold their own reference; the
    ep->ctxSince = Clock::now();       // cookies on their way were made with it
    ep->ctx = ctx;
    ep->dtls13 = has13 && t.maxVersion != "1.2";
    ep->only13 = minProto == DTLS1_3_VERSION;
    if (old != nullptr)
    {
        SSL_CTX_free(old);
    }
    return statusResult(context, "OK");
}

// nAccept(timeout): "OK" and a pointer for DTLSSocket~new (a client that
// has sent the cookie back: its handshake goes on, and ends, or fails, by
// its first receive or send); "TIMEOUT"; "AGAIN" and the seconds left; or
// an error.
RexxMethod2(RexxArrayObject, dtls_accept, CSELF, cself, double, timeout)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn != nullptr)
    {
        return closedResult(context);
    }
    DtlsEndpoint *ep = h->ep.get();
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::unique_lock<std::mutex> lk(ep->mu);
    int w = dtlsWait(ep, lk, hasDeadline, deadline, [&]() { return !ep->ready.empty(); });
    if (w == 1)
    {
        DtlsConn *c = ep->ready.front();
        ep->ready.pop_front();
        c->accepted = true;
        DtlsHandle *mine = new DtlsHandle();
        mine->ep = h->ep;
        mine->conn = c;
        return statusResult(context, "OK", context->NewPointer(mine));
    }
    if (w == 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    if (w == 2)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    return closedResult(context);
}

// DTLSSocket~new(pointer): an accepted connection.
RexxMethod1(RexxObjectPtr, dtls_adopt, POINTER, p)
{
    context->SetObjectVariable("CSELF", context->NewPointer(p));
    return NULLOBJECT;
}

/* ---- either side's connection ------------------------------------------------ */

// nSend(data, timeout): one datagram (one DTLS record). "OK"; while an
// accepted client's handshake goes on, "AGAIN" and the seconds left (it
// waits for it, timeout < 0: as long as it takes), or "TIMEOUT"; or an
// error.
// While the system's buffer is full, "FULL" and the seconds left of limit
// (sendTimeout; < 0: as long as it takes), or "FULLTIMEOUT".
RexxMethod4(RexxArrayObject, dtls_send, CSELF, cself, RexxStringObject, data, double, timeout, double, limit)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return closedResult(context);
    }
    DtlsEndpoint *ep = h->ep.get();
    DtlsConn *c = h->conn;
    size_t size = context->StringLength(data);
    if (size > DTLS_MAX_DATA)
    {
#ifdef _WIN32
        return errorResult(context, WSAEMSGSIZE);
#else
        return errorResult(context, EMSGSIZE);
#endif
    }
    std::unique_lock<std::mutex> lk(ep->mu);
    if (ep->closing || ep->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (c->state == DtlsConn::HANDSHAKING)
    {
        bool hasDeadline = timeout >= 0;
        Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
        int w = dtlsWait(ep, lk, hasDeadline, deadline, [&]() { return c->state != DtlsConn::HANDSHAKING; });
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return closedResult(context);
        }
    }
    if (ep->relay != nullptr && relayEnded(ep->relay))
    {
        pump(ep);                            // what came before, and then the end
    }
    if (c->state != DtlsConn::OPEN)
    {
        return connResult(context, c);
    }
    bool limited = limit >= 0;
    Clock::time_point fullEnd = deadlineFrom(limited ? limit : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    // Called when the system's buffer is full: nullptr when the datagram can
    // be tried again (DTLS drops a record that could not be sent: it is made
    // anew), else what the method returns. The endpoint is not held meanwhile.
    auto full = [&](bool test) -> RexxArrayObject
    {
        sock_t fd = ep->fd;
        int err = 0;
        lk.unlock();
        int st = sendBufferFull(fd, test, limited, fullEnd, sliceEnd, &err);
        lk.lock();
        if (ep->closing || ep->fd == BAD_SOCKET)
        {
            return closedResult(context);
        }
        if (c->state != DtlsConn::OPEN)
        {
            return connResult(context, c);
        }
        switch (st)
        {
            case 1:  return NULLOBJECT;
            case 0:  return statusResult(context, "FULLTIMEOUT");
            case 2:  return statusResult(context, "FULL", context->DoubleToObject(secondsLeft(limited, fullEnd)));
            default: return errorResult(context, err);
        }
    };
    while (testMs("OOSOCKETS_TEST_SEND_FULL") > 0)
    {
        RexxArrayObject r = full(true);
        if (r != NULLOBJECT)
        {
            return r;
        }
    }
#ifdef _WIN32
    if (c->sch != nullptr)
    {
        Sch *x = c->sch;
        SecPkgContext_StreamSizes sz;           // the same layout as the datagram sizes
        memset(&sz, 0, sizeof(sz));
        QueryContextAttributesW(&x->ctx, SECPKG_ATTR_DATAGRAM_SIZES, &sz);
        if (size > sz.cbMaximumMessage)
        {
            return errorResult(context, WSAEMSGSIZE);
        }
        std::string rec(sz.cbHeader + size + sz.cbTrailer, '\0');
        if (size > 0)
        {
            memcpy(&rec[sz.cbHeader], context->StringData(data), size);
        }
        SecBuffer b[4] = { { sz.cbHeader, SECBUFFER_STREAM_HEADER, &rec[0] },
                           { (unsigned long)size, SECBUFFER_DATA, &rec[sz.cbHeader] },
                           { sz.cbTrailer, SECBUFFER_STREAM_TRAILER, &rec[sz.cbHeader + size] },
                           { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
        SECURITY_STATUS st = EncryptMessage(&x->ctx, 0, &d, 0);
        if (st != SEC_E_OK)
        {
            return secResult(context, st, "", "TLS");
        }
        int n;
        while ((n = send(ep->fd, rec.data(), (int)(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer), 0)) < 0)
        {
            int e = lastError();
            if (wouldBlock(e))
            {
                RexxArrayObject r = full(false);
                if (r != NULLOBJECT)
                {
                    return r;
                }
                continue;
            }
            return errorResult(context, e == WSAECONNRESET ? WSAECONNREFUSED : e);   // the connection goes on
        }
        return statusResult(context, "OK");
    }
#endif
    if (size > DTLS13_MAX_DATA && strcmp(SSL_get_version(c->ssl), "DTLSv1.3") == 0)
    {
#ifdef _WIN32
        return errorResult(context, WSAEMSGSIZE);
#else
        return errorResult(context, EMSGSIZE);
#endif
    }
    for (;;)
    {
        ERR_clear_error();
        c->ioError = 0;
        size_t sent = 0;
        serverTicket(c->ssl, c);
        int rc = SSL_write_ex(c->ssl, context->StringData(data), size, &sent);
        if (rc == 1)
        {
            return statusResult(context, "OK");
        }
        TlsOutcome o = dtlsOutcome(c, rc);
        if (o.socketError != 0 && wouldBlock(o.socketError))
        {
            RexxArrayObject r = full(false);
            if (r != NULLOBJECT)
            {
                return r;
            }
            continue;
        }
        if (o.status == TLS_SOCKET_ERROR)
        {
            return errorResult(context, o.socketError);     // the connection goes on
        }
        return tlsIoResult(context, o);
    }
}

// nHandshake(timeout): waits for the handshake to end, as the first send
// of a client a DTLSServerSocket accepted does (DTLSSocket~peerCertificate
// there): "OK"; "TIMEOUT"; "AGAIN" and the seconds left; or the failure.
RexxMethod2(RexxArrayObject, dtls_handshake, CSELF, cself, double, timeout)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return closedResult(context);
    }
    DtlsEndpoint *ep = h->ep.get();
    DtlsConn *c = h->conn;
    std::unique_lock<std::mutex> lk(ep->mu);
    if (ep->closing || ep->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    if (c->state == DtlsConn::HANDSHAKING)
    {
        bool hasDeadline = timeout >= 0;
        Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
        int w = dtlsWait(ep, lk, hasDeadline, deadline,
                         [&]() { return c->state != DtlsConn::HANDSHAKING || c->fetching; });
        if (w == 1 && c->state == DtlsConn::HANDSHAKING && c->fetching)
        {
            // its checks after the handshake wait for something to be
            // fetched (see "Checks after the handshake")
            return fetchResult(context, c->fetch, hasDeadline, deadline);
        }
        if (w == 0)
        {
            return statusResult(context, "TIMEOUT");
        }
        if (w == 2)
        {
            return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
        }
        if (w < 0)
        {
            return closedResult(context);
        }
    }
    if (c->state != DtlsConn::OPEN && c->state != DtlsConn::PEER_CLOSED)
    {
        return connResult(context, c);       // (the peer that has closed after its
    }                                        // handshake: what it sent is still there)
    return statusResult(context, "OK");
}

// nReceive(timeout): "OK", data, address, port; "TIMEOUT"; "AGAIN" and
// the seconds left; or an error ("EOF" as its name once the peer closed).
// nReceive(timeout), nPeek(timeout): the next datagram, decrypted (peek:
// left where it is, for the next receive or peek; DTLS keeps each datagram
// decrypted in app, so peeking is not taking: P6, Rony's 4.3 of 6/12/2026).
// On a client a DTLSServerSocket accepted, the first one waits for its
// handshake, as the first send does.
static RexxArrayObject dtlsReceive(RexxMethodContext *context, void *cself, double timeout, bool peek)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr || h->conn == nullptr)
    {
        return closedResult(context);
    }
    DtlsEndpoint *ep = h->ep.get();
    DtlsConn *c = h->conn;
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    std::unique_lock<std::mutex> lk(ep->mu);
    if (c->state == DtlsConn::CLOSED)
    {
        return closedResult(context);
    }
    int w = dtlsWait(ep, lk, hasDeadline, deadline,
                     [&]() { return !c->app.empty() || c->state > DtlsConn::OPEN; });
    if (!c->app.empty())
    {
        std::string d = c->app.front();
        if (!peek)
        {
            c->app.pop_front();
        }
        std::string host;
        int port = 0;
        if (ep->relay != nullptr)
        {
            relayPeerText(ep->relay, host, port, true);
        }
        else
        {
            addressText((struct sockaddr *)&c->peer, host, port);
        }
        RexxArrayObject r = context->NewArray(4);
        context->ArrayAppendString(r, "OK", 2);
        context->ArrayAppend(r, context->NewString(d.data(), d.size()));
        context->ArrayAppendString(r, host.c_str(), host.size());
        context->ArrayAppend(r, context->WholeNumber(port));
        return r;
    }
    if (w == 1)
    {
        return connResult(context, c);
    }
    if (w == 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    if (w == 2)
    {
        return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
    }
    return closedResult(context);
}

RexxMethod2(RexxArrayObject, dtls_receive, CSELF, cself, double, timeout)
{
    return dtlsReceive(context, cself, timeout, false);
}

RexxMethod2(RexxArrayObject, dtls_peek, CSELF, cself, double, timeout)
{
    return dtlsReceive(context, cself, timeout, true);
}

// nInfo: "OK", protocol ("DTLSv1.2"), cipher, the application protocol
// (ALPN), the name asked for (SNI), as a TCPSocket's nTLSInfo.
RexxMethod1(RexxArrayObject, dtls_info, CSELF, cself)
{
    DtlsHandle *h = handleOf(cself);
    std::string protocol, cipher, alpn, serverName;
    if (h != nullptr && h->conn != nullptr)
    {
        std::lock_guard<std::mutex> guard(h->ep->mu);
#ifdef _WIN32
        if (h->conn->sch != nullptr)
        {
            schInfo(h->conn->sch, protocol, cipher);
            schNegotiated(h->conn->sch, alpn, serverName);
        }
#endif
        if (h->conn->ssl != nullptr && SSL_is_init_finished(h->conn->ssl))
        {
            protocol = SSL_get_version(h->conn->ssl);
            const char *name = SSL_get_cipher_name(h->conn->ssl);
            cipher = name != nullptr ? name : "";
            sslNegotiated(h->conn->ssl, alpn, serverName);
        }
        else if (h->conn->ssl != nullptr)
        {
            const char *name = SSL_get_servername(h->conn->ssl, TLSEXT_NAMETYPE_host_name);
            serverName = name != nullptr ? name : "";
        }
    }
    RexxArrayObject r = context->NewArray(5);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppendString(r, protocol.c_str(), protocol.size());
    context->ArrayAppendString(r, cipher.c_str(), cipher.size());
    context->ArrayAppendString(r, alpn.c_str(), alpn.size());
    context->ArrayAppendString(r, serverName.c_str(), serverName.size());
    return r;
}

// nPeerCertificates: as a TCPSocket's ("OK" and the certificates, "PENDING"
// while the handshake has not ended, "NONE" for a closed one).
RexxMethod1(RexxArrayObject, dtls_peer_certificates, CSELF, cself)
{
    DtlsHandle *h = handleOf(cself);
    std::vector<std::string> ders;
    const char *status = "NONE";
    if (h != nullptr && h->conn != nullptr)
    {
        std::lock_guard<std::mutex> guard(h->ep->mu);
        DtlsConn *c = h->conn;
        // made, and its checks after the handshake passed (see "Checks
        // after the handshake"): until then, as if not made
        if (c->peerKept && c->state != DtlsConn::HANDSHAKING && !c->postFailed)
        {
            status = "OK";
            ders = h->conn->peerDers;
        }
        else if (h->conn->state == DtlsConn::HANDSHAKING || h->conn->state == DtlsConn::FAILED)
        {
            // Its handshake not over, or failed (perhaps already, driven by
            // another wait on the server's socket): peerCertificate makes it,
            // and says why it failed (rarely seen: CI, 7/12/2026).
            status = "PENDING";
        }
    }
    return peerCertificatesResult(context, status, ders);
}

// nStapled: as a TCPSocket's.
RexxMethod1(RexxArrayObject, dtls_stapled, CSELF, cself)
{
    DtlsHandle *h = handleOf(cself);
    std::vector<std::string> ders, issuers;
    if (h != nullptr && h->conn != nullptr)
    {
        std::lock_guard<std::mutex> guard(h->ep->mu);
        ders = h->conn->stapled;
        issuers = h->conn->stapledIssuers;
    }
    return stapledResult(context, ders, issuers);
}

// nAcceptedIssuers: as a TCPSocket's.
RexxMethod1(RexxArrayObject, dtls_accepted_issuers, CSELF, cself)
{
    DtlsHandle *h = handleOf(cself);
    std::vector<std::string> names;
    if (h != nullptr && h->conn != nullptr)
    {
        std::lock_guard<std::mutex> guard(h->ep->mu);
        names = h->conn->issuerNames;
    }
    return peerCertificatesResult(context, "OK", names);
}

// nAddress(which): "L" ours, "R" the peer's: "OK", address, port.
RexxMethod2(RexxArrayObject, dtls_address, CSELF, cself, CSTRING, which)
{
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr)
    {
        return closedResult(context);
    }
    std::lock_guard<std::mutex> guard(h->ep->mu);
    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof(ss));
    if (which[0] == 'R')
    {
        if (h->conn == nullptr)
        {
            return closedResult(context);
        }
        if (h->ep->relay != nullptr)
        {
            return relayPeer(context, h->ep->relay);
        }
        memcpy(&ss, &h->conn->peer, sizeof(ss));
    }
    else if (which[0] == 'A')
    {
        // "A": "OK" and an Array of every address a DTLSServerSocket
        // receives on (a name's), its localAddress first; an accepted
        // DTLSSocket's one.
        RexxArrayObject all = context->NewArray(0);
        std::vector<sock_t> fds = epSockets(h->ep.get());
        if (h->conn != nullptr && !fds.empty())
        {
            fds.assign(1, epSocket(h->ep.get(), h->conn->at));
        }
        else if (h->ep->wantDest && fds.size() > 1)
        {
            fds.resize(1);                   // on every address in two (NetBSD): "::"
        }
        for (sock_t fd : fds)
        {
            socklen_type len = sizeof(ss);
            if (h->conn != nullptr && h->conn->src.known)
            {
                memcpy(&ss, &h->conn->src.addr, sizeof(ss));     // where its client sent to (P26)
            }
            else if (getsockname(fd, (struct sockaddr *)&ss, &len) == 0)
            {
                std::string host;
                int port = 0;
                addressText((struct sockaddr *)&ss, host, port);
                context->ArrayAppendString(all, host.c_str(), host.size());
            }
        }
        return statusResult(context, "OK", all);
    }
    else
    {
        // ours: an accepted connection's is the address its client came to
        // (on every address, the one it sent to: P26)
        socklen_type len = sizeof(ss);
        sock_t fd = epSocket(h->ep.get(), h->conn != nullptr ? h->conn->at : 0);
        if (fd == BAD_SOCKET || getsockname(fd, (struct sockaddr *)&ss, &len) != 0)
        {
            return closedResult(context);
        }
        if (h->conn != nullptr && h->conn->src.known)
        {
            std::string host;
            int port = 0, ignored = 0;
            addressText((struct sockaddr *)&ss, host, port);
            addressText((struct sockaddr *)&h->conn->src.addr, host, ignored);
            RexxArrayObject r = context->NewArray(3);
            context->ArrayAppendString(r, "OK", 2);
            context->ArrayAppendString(r, host.c_str(), host.size());
            context->ArrayAppend(r, context->WholeNumber(port));
            return r;
        }
    }
    std::string host;
    int port = 0;
    addressText((struct sockaddr *)&ss, host, port);
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "OK", 2);
    context->ArrayAppendString(r, host.c_str(), host.size());
    context->ArrayAppend(r, context->WholeNumber(port));
    return r;
}

// A DTLSSocket or a DTLSServerSocket's own socket, for option and the
// buffer sizes: BAD_SOCKET once closed. An accepted DTLSSocket has none of
// its own: it shares its DTLSServerSocket's (Rony's R10, 3/12/2026).
static bool dtlsAccepted(DtlsHandle *h)
{
    return h != nullptr && h->conn != nullptr && h->ep->server;
}

static sock_t dtlsFd(DtlsHandle *h)
{
    if (h == nullptr || h->ep->closing)
    {
        return BAD_SOCKET;
    }
    return h->ep->fd;
}

// nOption(name, set, value) of a DTLSSocket made with new or of a
// DTLSServerSocket, as sock_option; "ACCEPTED" for an accepted DTLSSocket.
// Under the endpoint's lock, so that close cannot close the socket under
// it (setting and reading an option never waits).
RexxMethod4(RexxArrayObject, dtls_option, CSELF, cself, CSTRING, name, int, set, int, value)
{
    DtlsHandle *h = handleOf(cself);
    if (dtlsAccepted(h))
    {
        return statusResult(context, "ACCEPTED");
    }
    if (h == nullptr)
    {
        return optionOf(context, BAD_SOCKET, name, set, value);
    }
    std::lock_guard<std::mutex> guard(h->ep->mu);
    RexxArrayObject r = optionOf(context, dtlsFd(h), name, set, value);
    // A server on a name: what is set on the first socket is set on the
    // others, as far as they take it (as sock_option).
    if (set && dtlsFd(h) != BAD_SOCKET && strcmp(context->ObjectToStringValue(context->ArrayAt(r, 1)), "OK") == 0)
    {
        for (sock_t fd : h->ep->more)
        {
            optionOf(context, fd, name, set, value);
        }
    }
    return r;
}

// nBufferSize(which, bytes) of a DTLSSocket made with new or of a
// DTLSServerSocket, as sock_buffer_size; "ACCEPTED" for an accepted one.
RexxMethod3(RexxArrayObject, dtls_buffer_size, CSELF, cself, CSTRING, which, int, bytes)
{
    DtlsHandle *h = handleOf(cself);
    if (dtlsAccepted(h))
    {
        return statusResult(context, "ACCEPTED");
    }
    if (h == nullptr)
    {
        return closedResult(context);
    }
    std::lock_guard<std::mutex> guard(h->ep->mu);
    sock_t fd = dtlsFd(h);
    if (fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    int option = (which[0] == 'S' || which[0] == 's') ? SO_SNDBUF : SO_RCVBUF;
    if (bytes > 0 && setsockopt(fd, SOL_SOCKET, option, (const char *)&bytes, sizeof(bytes)) != 0)
    {
        return errorResult(context, lastError());
    }
    for (sock_t other : h->ep->more)         // a server on a name: as far as they go
    {
        if (bytes > 0)
        {
            setsockopt(other, SOL_SOCKET, option, (const char *)&bytes, sizeof(bytes));
        }
    }
    int size = 0;
    socklen_type len = sizeof(size);
    if (getsockopt(fd, SOL_SOCKET, option, (char *)&size, &len) != 0)
    {
        return errorResult(context, lastError());
    }
    return statusResult(context, "OK", context->WholeNumber(size));
}

static void closeHandle(DtlsHandle *h)
{
    DtlsEndpoint *ep = h->ep.get();
    std::lock_guard<std::mutex> guard(ep->mu);
    DtlsConn *c = h->conn;
    if (c == nullptr)
    {
        // the server: every connection it has ends with it
        ep->closing = true;
        closeEndpointFd(ep);
    }
    else
    {
        if (c->state == DtlsConn::OPEN && ep->fd != BAD_SOCKET && !ep->closing)
        {
#ifdef _WIN32
            if (c->sch != nullptr)
            {
                // Schannel's DTLS client cannot make close_notify: after
                // ApplyControlToken, every way of asking for it sends the
                // last flight again (measured, 29/10/2026). Nothing goes.
            }
            else
#endif
            {
                ERR_clear_error();
                SSL_shutdown(c->ssl);    // close_notify
                ERR_clear_error();
            }
        }
        c->state = DtlsConn::CLOSED;
        if (ep->server)
        {
            auto it = ep->conns.find(c->key);
            if (it != ep->conns.end() && it->second == c)
            {
                ep->conns.erase(it);
            }
        }
        else
        {
            ep->closing = true;
            closeEndpointFd(ep);
        }
    }
    ep->cv.notify_all();
}

// nClose: a connection sends close_notify; a server stops. Twice is harmless.
RexxMethod1(RexxObjectPtr, dtls_close, CSELF, cself)
{
    (void)context;
    DtlsHandle *h = handleOf(cself);
    if (h != nullptr)
    {
        closeHandle(h);
    }
    return NULLOBJECT;
}

// nHandles (P13): the endpoint's sockets, fd first; none once closed. An
// accepted DTLSSocket's are its server's.
RexxMethod1(RexxArrayObject, dtls_handles, CSELF, cself)
{
    RexxArrayObject r = context->NewArray(1);
    DtlsHandle *h = handleOf(cself);
    if (h == nullptr)
    {
        return r;
    }
    DtlsEndpoint *ep = h->ep.get();
    std::lock_guard<std::mutex> guard(ep->mu);
    if (ep->closing || (h->conn != nullptr && h->conn->state == DtlsConn::CLOSED))
    {
        return r;
    }
    for (sock_t fd : epSockets(ep))
    {
        std::string t = handleText(fd);
        context->ArrayAppendString(r, t.c_str(), t.size());
    }
    return r;
}

// uninit
RexxMethod1(RexxObjectPtr, dtls_free, CSELF, cself)
{
    DtlsHandle *h = handleOf(cself);
    if (h != nullptr)
    {
        closeHandle(h);
        if (h->conn != nullptr)
        {
            DtlsEndpoint *ep = h->ep.get();
            std::lock_guard<std::mutex> guard(ep->mu);
            if (ep->client == h->conn)
            {
                ep->client = nullptr;
            }
            freeConn(h->conn);
            h->conn = nullptr;
        }
        delete h;               // the endpoint goes with its last handle
        context->SetObjectVariable("CSELF", context->NewPointer(nullptr));
    }
    return NULLOBJECT;
}

/*----------------------------------------------------------------------------*/
/* Waiting on several sockets (Network~select, readable)                      */
/*                                                                            */
/* nPoll(objects, kinds, mode, timeout): which of the objects are ready, at   */
/* the system. kinds has a letter for each object, "S" when its CSELF is a    */
/* Sock and "D" when it is a DtlsHandle; mode is "R" (something to read, a    */
/* connection to accept, a datagram) or "W" (it takes more data). Returns     */
/* "OK", the indexes of the ready ones and the seconds left; "TIMEOUT";       */
/* "AGAIN" and the seconds left (no wait is longer than SLICE_MS: see         */
/* waitSlice); or an error. A TCPSocket's own buffer and what TLS holds are   */
/* oosockets.cls's to look at: a TCPSocket reported here has something at the */
/* system, which need not be a byte for the program yet (a part of a TLS      */
/* record, say).                                                              */
/*                                                                            */
/* A DTLS object is ready by what its endpoint has sorted out (a datagram for */
/* the connection, its end, a client past the cookie), so this reads the      */
/* endpoints' sockets as any waiter of theirs does (see dtlsWait).            */
/*----------------------------------------------------------------------------*/

#ifdef MCAST_FILTER
// A MulticastSocket's socket has a datagram: is it one receive would give
// back? Those it would drop (see notJoined) are taken away here.
static bool keepsNext(Sock *s, sock_t fd)
{
    for (int i = 0; i < 64; i++)
    {
        struct sockaddr_storage from;
        socklen_type fromLen = sizeof(from);
        char byte;
        Dest dest;
        long n = receiveWithDest(fd, &byte, 1, MSG_PEEK, from, fromLen, dest);
        if (n < 0)
        {
            return !wouldBlock(lastError());     // an error: receive reports it
        }
        if (!notJoined(s, dest))
        {
            return true;
        }
        recv(fd, &byte, 1, 0);                   // the whole datagram goes
    }
    return false;
}
#endif

#if defined(__APPLE__) || defined(OOSOCKETS_SELECT_URGENT)
// poll, by select: macOS's poll does not report TCP's urgent data, POLLPRI
// or POLLRDBAND (measured, CI, 10/12/2026), select's exceptfds do
// (OOSOCKETS_SELECT_URGENT: to compile it elsewhere, for a check). POLLPRI
// asked: in exceptfds; POLLIN: readfds; POLLOUT: writefds. A socket past
// FD_SETSIZE is left to poll.
static int pollBySelect(std::vector<struct pollfd> &p, int ms)
{
    fd_set r, w, x;
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&x);
    int top = -1;
    for (struct pollfd &one : p)
    {
        one.revents = 0;
        if (one.fd < 0 || one.fd >= FD_SETSIZE)
        {
            return poll(p.data(), (nfds_t)p.size(), ms);
        }
        if (one.events & POLLIN)
        {
            FD_SET(one.fd, &r);
        }
        if (one.events & POLLOUT)
        {
            FD_SET(one.fd, &w);
        }
        if (one.events & (POLLPRI | POLLRDBAND))
        {
            FD_SET(one.fd, &x);
        }
        top = one.fd > top ? one.fd : top;
    }
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    int rc = select(top + 1, &r, &w, &x, ms < 0 ? nullptr : &tv);
    if (rc <= 0)
    {
        return rc;
    }
    int n = 0;
    for (struct pollfd &one : p)
    {
        if (FD_ISSET(one.fd, &r))
        {
            one.revents |= POLLIN;
        }
        if (FD_ISSET(one.fd, &w))
        {
            one.revents |= POLLOUT;
        }
        if (FD_ISSET(one.fd, &x))
        {
            one.revents |= POLLPRI;
        }
        n += one.revents != 0 ? 1 : 0;
    }
    return n;
}
#endif

RexxMethod4(RexxArrayObject, sockets_poll, RexxArrayObject, objects, CSTRING, kinds, CSTRING, mode, double, timeout)
{
    size_t count = context->ArrayItems(objects);
    if (strlen(kinds) != count)
    {
        return errorArray(context, "invalid argument", "EINVAL", 0, "", "SOCKET");
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    bool writing = mode[0] == 'W';
    // "U" (P5): a TCPSocket has urgent data to read. Windows' WSAPoll takes
    // POLLRDBAND for it, and refuses POLLPRI.
    bool urgent = mode[0] == 'U';
#ifdef _WIN32
    short events = writing ? POLLOUT : urgent ? POLLRDBAND : POLLIN;
#else
    short events = writing ? POLLOUT : urgent ? (short)(POLLPRI | POLLRDBAND) : POLLIN;
#endif

    struct Item
    {
        Sock *s = nullptr;
        DtlsHandle *h = nullptr;
        bool ready = false;
        int p1 = -1, p2 = -1;                    // its sockets in the poll
        std::vector<int> pl;                     // a TCPServerSocket's, or a UDPSocket's, other addresses (P15)
        std::shared_ptr<RawCapture> capture;     // a RawSocket's, read instead of its socket: pl too
    };
    std::vector<Item> items(count);
    std::vector<DtlsEndpoint *> eps;             // the DTLS endpoints, each once
    for (size_t i = 0; i < count; i++)
    {
        RexxObjectPtr o = context->ArrayAt(objects, i + 1);
        void *cself = o != NULLOBJECT ? context->ObjectToCSelf(o) : nullptr;
        Item &it = items[i];
        if (kinds[i] == 'D')
        {
            it.h = (DtlsHandle *)cself;
            if (it.h == nullptr)
            {
                it.ready = true;                 // closed and freed
            }
            else if (std::find(eps.begin(), eps.end(), it.h->ep.get()) == eps.end())
            {
                eps.push_back(it.h->ep.get());
            }
        }
        else
        {
            it.s = (Sock *)cself;
            if (it.s == nullptr || it.s->fd == BAD_SOCKET || it.s->closing)
            {
                it.ready = true;
            }
            else if (it.s->relay != nullptr && !writing && !urgent)
            {
                it.ready = relayReady(it.s);
            }
#ifdef RAW_NO_TCP_UDP
            else if (!writing && !urgent && it.s->rawProtocol >= 0)
            {
                it.capture = rawCaptureOf(it.s);
                it.ready = it.capture && rawKeepsNext(it.s);   // also if it cannot: receive says why
            }
#endif
        }
    }
    // With the endpoint's lock held.
    auto dtlsReady = [&](const Item &it) -> bool
    {
        DtlsEndpoint *ep = it.h->ep.get();
        if (ep->closing || ep->fd == BAD_SOCKET)
        {
            return true;
        }
        if (urgent)
        {
            return false;                        // DTLS has no urgent data
        }
        if (it.h->conn != nullptr)
        {
            return writing || !it.h->conn->app.empty() || it.h->conn->state > DtlsConn::OPEN;
        }
        return !writing && !ep->ready.empty();
    };
    auto result = [&]() -> RexxArrayObject
    {
        RexxArrayObject ready = context->NewArray(0);
        for (size_t i = 0; i < count; i++)
        {
            if (items[i].ready)
            {
                context->ArrayAppend(ready, context->WholeNumber((wholenumber_t)(i + 1)));
            }
        }
        if (context->ArrayItems(ready) > 0)
        {
            RexxArrayObject r = context->NewArray(3);
            context->ArrayAppendString(r, "OK", 2);
            context->ArrayAppend(r, ready);
            context->ArrayAppend(r, context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            return r;
        }
        return NULLOBJECT;
    };

    // What is ready without waiting; DTLS's timers on the way.
    int timer = -1;
    for (DtlsEndpoint *ep : eps)
    {
        std::lock_guard<std::mutex> guard(ep->mu);
        if (!ep->closing && ep->fd != BAD_SOCKET)
        {
            int t = dtlsTimers(ep);
            if (t >= 0 && (timer < 0 || t < timer))
            {
                timer = t;
            }
        }
        for (Item &it : items)
        {
            if (it.h != nullptr && it.h->ep.get() == ep)
            {
                it.ready = dtlsReady(it);
            }
        }
    }
    RexxArrayObject r = result();
    if (r != NULLOBJECT)
    {
        return r;
    }

    // One wait, for a slice at most, on every socket.
    std::vector<struct pollfd> p;
    auto add = [&](sock_t fd, short ev) -> int
    {
        struct pollfd one;
        one.fd = fd;
        one.events = ev;
        one.revents = 0;
        p.push_back(one);
        return (int)p.size() - 1;
    };
    for (Item &it : items)
    {
#ifdef RAW_NO_TCP_UDP
        if (it.capture)
        {
            for (sock_t fd : it.capture->handles())
            {
                it.pl.push_back(add(fd, events));
            }
            continue;
        }
#endif
        if (it.s != nullptr)
        {
            it.p1 = add(peerSocket(it.s), events);
            sock_t helper = it.s->helper;
            if (helper != BAD_SOCKET && it.s->only == 0 && !writing)
            {
                it.p2 = add(helper, events);
            }
            if (it.s->relay != nullptr && events == POLLIN)
            {
                it.p2 = add(it.s->relay->control->fd, events);
            }
            // the other addresses' sockets (a UDPSocket's: unless it is
            // connected, when only the peer's, p1, is read)
            for (sock_t l : it.s->listeners)
            {
                if (l != BAD_SOCKET && !it.s->connected)
                {
                    it.pl.push_back(add(l, events));
                }
            }
        }
    }
    std::vector<int> epPoll(eps.size(), -1);     // each endpoint's first socket in the poll,
    std::vector<int> epCount(eps.size(), 0);     // and how many it has there
    bool busy = false;                           // another waiter reads an endpoint
    for (size_t k = 0; k < eps.size(); k++)
    {
        DtlsEndpoint *ep = eps[k];
        std::lock_guard<std::mutex> guard(ep->mu);
        if (!ep->reading && !ep->closing && ep->fd != BAD_SOCKET)
        {
            ep->reading = true;
            for (sock_t fd : epWatched(ep))      // a server on a name: all of them
            {
                int at = add(fd, POLLIN);
                epPoll[k] = epPoll[k] < 0 ? at : epPoll[k];
                epCount[k]++;
            }
        }
        else
        {
            busy = true;
        }
    }
    int ms = msLeft(hasDeadline, deadline);
    if (ms < 0 || ms > SLICE_MS)
    {
        ms = SLICE_MS;
    }
    if (timer >= 0 && timer < ms)
    {
        ms = timer < 1 ? 1 : timer;
    }
    if (busy && ms > 10)
    {
        ms = 10;
    }
    int rc = 0, e = 0;
    if (p.empty())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    else
    {
#if defined(__APPLE__) || defined(OOSOCKETS_SELECT_URGENT)
        if (urgent)
        {
            rc = pollBySelect(p, ms);  // macOS's poll does not report urgent data
        }
        else
#endif
        rc = pollsock(p.data(), (unsigned)p.size(), ms);
        e = rc < 0 ? lastError() : 0;
    }
    for (size_t k = 0; k < eps.size(); k++)
    {
        if (epPoll[k] < 0)
        {
            continue;
        }
        DtlsEndpoint *ep = eps[k];
        std::lock_guard<std::mutex> guard(ep->mu);
        ep->reading = false;
        if (ep->closeAfterRead)
        {
            ep->closeAfterRead = false;
            closeEndpointNow(ep);
        }
        bool arrived = false;
        for (int i = 0; i < epCount[k]; i++)
        {
            arrived = arrived || p[epPoll[k] + i].revents != 0;
        }
        if (rc > 0 && arrived && !ep->closing && ep->fd != BAD_SOCKET)
        {
            pump(ep);
        }
        ep->cv.notify_all();
    }
    if (rc < 0 && !interrupted(e))
    {
        return errorResult(context, e);
    }
    short any = (short)(events | POLLERR | POLLHUP | POLLNVAL);
    for (Item &it : items)
    {
        if (it.s != nullptr)
        {
            if (it.s->closing)
            {
                it.ready = true;
            }
            else if (rc > 0)
            {
                for (int index : {it.p1, it.p2})
                {
                    if (index < 0 || (p[index].revents & any) == 0)
                    {
                        continue;
                    }
                    if (it.s->relay != nullptr && events == POLLIN && !relayReady(it.s))
                    {
                        continue;                // another's, or none of the proxy's
                    }
                    if (it.s->rawProtocol >= 0 && !writing && (p[index].revents & POLLIN) != 0 && !rawKeepsNext(it.s))
                    {
                        continue;                // a RawSocket's: not from its peer
                    }
#ifdef MCAST_FILTER
                    if (it.s->filter && !writing && (p[index].revents & POLLIN) != 0 && !keepsNext(it.s, p[index].fd))
                    {
                        continue;
                    }
#endif
                    it.ready = true;
                }
                for (int index : it.pl)
                {
                    if ((p[index].revents & any) == 0 || it.ready)
                    {
                        continue;
                    }
                    if (it.capture && !rawKeepsNext(it.s))
                    {
                        continue;
                    }
#ifdef MCAST_FILTER
                    if (it.s->filter && !writing && (p[index].revents & POLLIN) != 0 && !keepsNext(it.s, p[index].fd))
                    {
                        continue;
                    }
#endif
                    it.ready = true;
                }
            }
        }
        else if (it.h != nullptr)
        {
            std::lock_guard<std::mutex> guard(it.h->ep->mu);
            it.ready = dtlsReady(it);
        }
    }
    r = result();
    if (r != NULLOBJECT)
    {
        return r;
    }
    if (hasDeadline && msLeft(hasDeadline, deadline) <= 0)
    {
        return statusResult(context, "TIMEOUT");
    }
    return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
}

/*----------------------------------------------------------------------------*/
/* Unix domain sockets (P16)                                                  */
/*                                                                            */
/* UnixSocket and UnixServerSocket: a stream socket of AF_UNIX on a path,     */
/* on Linux, macOS, the BSDs, Solaris and Windows (10 1803 and later). Only   */
/* what all of them have (as Java's JEP 380): SOCK_STREAM and path names; no  */
/* datagrams (Windows has none), no abstract names (Linux alone), no          */
/* socketpair (Winsock has none). The Sock is made here and adopted by        */
/* TCPSocket's and TCPServerSocket's init (a Pointer), so that everything     */
/* else is theirs: streams, timeouts, HALT, select. A connect is made a       */
/* slice at a time (unixStep): Linux answers EAGAIN while the server's queue  */
/* is full, the others EINPROGRESS or ECONNREFUSED. A UnixServerSocket's file */
/* is removed when it is closed, if it is still the one it made (its device  */
/* and inode; on Windows, its volume and file index): a later server on the  */
/* same path keeps its own.                                                   */
/*----------------------------------------------------------------------------*/

static const char *const UNIX_NOT_HERE = "Unix domain sockets are not supported on this system";

// Linux's abstract names (P16's rest): a name in a namespace of its own,
// not a file, given as the path with a NUL byte first ("00"x"name", as
// Linux and Python write it). Linux alone has them; elsewhere 48.3.
#ifdef __linux__
  #define UNIX_ABSTRACT 1
#endif

#ifndef UNIX_ABSTRACT
static RexxArrayObject unixNoAbstract(RexxMethodContext *context)
{
#ifdef _WIN32
    int e = WSAEOPNOTSUPP;
#else
    int e = EOPNOTSUPP;
#endif
    return errorArray(context, "abstract names are not supported on this system", "EOPNOTSUPP", e, "", "SOCKET");
}
#endif

// A sockaddr_un with the path, or the abstract name (without its NUL):
// false if it does not fit (sun_path: 108 bytes on Linux and Windows, 104
// on macOS and the BSDs; a path with its final zero, an abstract name with
// the NUL before it).
static bool unixAddress(const std::string &name, bool abstract, UnixAddr &a, socklen_type &len)
{
    size_t n = name.size();
    memset(&a, 0, sizeof(a));
    if (n == 0 || n >= sizeof(a.sun_path))
    {
        return false;
    }
    a.sun_family = AF_UNIX;
    if (abstract)
    {
        memcpy(a.sun_path + 1, name.data(), n);  // sun_path[0] stays 0
        len = (socklen_type)(offsetof(UnixAddr, sun_path) + 1 + n);
        return true;
    }
    memcpy(a.sun_path, name.data(), n);
    len = (socklen_type)(offsetof(UnixAddr, sun_path) + n + 1);
    return true;
}

static RexxArrayObject unixTooLong(RexxMethodContext *context, bool abstract)
{
    UnixAddr a;
    std::string text = abstract
        ? "name too long: at most " + std::to_string(sizeof(a.sun_path) - 1) + " bytes after the null byte"
        : "path too long: at most " + std::to_string(sizeof(a.sun_path) - 1) + " bytes on this system";
    return errorArray(context, text, "ENAMETOOLONG", ENAMETOOLONG, "", "SOCKET");
}

// What is at path: 0 nothing, 1 a socket's file, 2 anything else.
static int unixWhatIsThere(const char *path)
{
#ifdef _WIN32
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA(path, &data);
    if (h == INVALID_HANDLE_VALUE)
    {
        return 0;
    }
    FindClose(h);
    bool socketFile = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                      data.dwReserved0 == IO_REPARSE_TAG_AF_UNIX;
    return socketFile ? 1 : 2;
#else
    struct stat st;
    if (lstat(path, &st) != 0)
    {
        return 0;
    }
    return S_ISSOCK(st.st_mode) ? 1 : 2;
#endif
}

// The identity of the file at path: its device and inode (Windows: volume
// and file index). false if there is none.
static bool unixFileId(const std::string &path, unsigned long long &dev, unsigned long long &ino)
{
#ifdef _WIN32
    HANDLE h = CreateFileA(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info;
    bool ok = GetFileInformationByHandle(h, &info) != 0;
    CloseHandle(h);
    if (!ok)
    {
        return false;
    }
    dev = info.dwVolumeSerialNumber;
    ino = ((unsigned long long)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    return true;
#else
    struct stat st;
    if (lstat(path.c_str(), &st) != 0 || !S_ISSOCK(st.st_mode))
    {
        return false;
    }
    dev = (unsigned long long)st.st_dev;
    ino = (unsigned long long)st.st_ino;
    return true;
#endif
}

static bool unixRemove(const std::string &path)
{
#ifdef _WIN32
    return DeleteFileA(path.c_str()) != 0;
#else
    return unlink(path.c_str()) == 0;
#endif
}

// A path as a full one, so that the file is found again when the server is
// closed although the program changed its directory meanwhile.
static std::string unixFullPath(const char *path)
{
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetFullPathNameA(path, sizeof(buf), buf, nullptr);
    if (n == 0 || n >= sizeof(buf))
    {
        return path;
    }
    return std::string(buf, n);
#else
    if (path[0] == '/')
    {
        return path;
    }
    char buf[4096];
    if (getcwd(buf, sizeof(buf)) == nullptr)
    {
        return path;
    }
    return std::string(buf) + "/" + path;
#endif
}

// closeSock's: a UnixServerSocket's file goes, if it is still its own.
static void removeUnixFile(Sock *s)
{
    if (s == nullptr || s->unixPath.empty())
    {
        return;
    }
    unsigned long long dev = 0, ino = 0;
    if (unixFileId(s->unixPath, dev, ino) && dev == s->unixDev && ino == s->unixIno)
    {
        unixRemove(s->unixPath);
    }
    s->unixPath.clear();
}

// The socket of AF_UNIX, or an error result (not supported here: our text).
static RexxArrayObject unixSocket(RexxMethodContext *context, sock_t &fd)
{
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd == BAD_SOCKET)
    {
        int e = lastError();
#ifdef _WIN32
        if (e == WSAEAFNOSUPPORT || e == WSAEPROTONOSUPPORT || e == WSAESOCKTNOSUPPORT)
#else
        if (e == EAFNOSUPPORT || e == EPROTONOSUPPORT)
#endif
        {
            return errorArray(context, UNIX_NOT_HERE, "EAFNOSUPPORT", e, systemText(e), "SOCKET");
        }
        return errorResult(context, e);
    }
    prepareSocket(fd);
    setBlocking(fd, false);
    return NULLOBJECT;
}

// "OK" and a Pointer to the Sock, for TCPSocket's init to adopt.
static RexxArrayObject unixDone(RexxMethodContext *context, Sock *s)
{
    s->unixWaiting = false;
    s->unixTarget.clear();
    rememberPeer(s);
    return statusResult(context, "OK", context->NewPointer(s));
}

// One step of a UnixSocket's connect, SLICE_MS at most: "OK" and the
// Pointer; "AGAIN", the Pointer and the seconds left; "TIMEOUT"; or an
// error (the Sock is freed then).
static RexxArrayObject unixStep(RexxMethodContext *context, Sock *s, double timeout)
{
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    UnixAddr a;
    socklen_type len = 0;
    unixAddress(s->unixTarget, s->unixTargetAbstract, a, len);
    for (;;)
    {
        int e = 0;
        if (s->unixWaiting)
        {
            // EINPROGRESS: done when the socket can be written to
            int err = 0;
            int w = waitSlice(s->fd, POLLOUT, hasDeadline, deadline, &err);
            if (w == 1)
            {
                int soErr = 0;
                socklen_type soLen = sizeof(soErr);
                getsockopt(s->fd, SOL_SOCKET, SO_ERROR, (char *)&soErr, &soLen);
                if (soErr == 0)
                {
                    return unixDone(context, s);
                }
                e = soErr;
            }
            else if (w == 0)
            {
                freeSock(s);
                return statusResult(context, "TIMEOUT");
            }
            else if (w == 2)
            {
                RexxArrayObject r = context->NewArray(3);
                context->ArrayAppendString(r, "AGAIN", 5);
                context->ArrayAppend(r, context->NewPointer(s));
                context->ArrayAppend(r, context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
                return r;
            }
            else
            {
                e = err;
            }
        }
        else if (connect(s->fd, (struct sockaddr *)&a, len) == 0)
        {
            return unixDone(context, s);
        }
        else
        {
            e = lastError();
#ifdef _WIN32
            if (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY)
#else
            if (e == EINPROGRESS || e == EALREADY)
#endif
            {
                s->unixWaiting = true;
                continue;
            }
#ifndef _WIN32
            if (e == EISCONN)
            {
                return unixDone(context, s);
            }
            if (e == EINTR)
            {
                e = 0;                       // another try
            }
#endif
        }
        // The server's queue is full: Linux's EAGAIN (it would keep the client
        // waiting), Windows' WSAENOBUFS. Refused at once, as the other
        // systems do (measured: P16's test_a_full_queue), so that a program
        // meets the same on all of them.
#ifdef _WIN32
        if (e == WSAENOBUFS)
#else
        if (e == EAGAIN)
#endif
        {
            freeSock(s);
#ifdef _WIN32
            return errorArray(context, "connection refused (the server's queue is full)", "ECONNREFUSED",
                              WSAECONNREFUSED, systemText(e), "SOCKET");
#else
            return errorArray(context, "connection refused (the server's queue is full)", "ECONNREFUSED",
                              ECONNREFUSED, systemText(e), "SOCKET");
#endif
        }
        if (e != 0)
        {
            // A path that is not there: so said on every system (Windows
            // names it otherwise). An abstract name that nobody has: refused.
            if (!s->unixTargetAbstract && unixWhatIsThere(s->unixTarget.c_str()) == 0)
            {
                freeSock(s);
                return errorArray(context, "no such file", "ENOENT", ENOENT, "", "SOCKET");
            }
            RexxArrayObject r = errorResult(context, e);
            freeSock(s);
            return r;
        }
        if (hasDeadline && msLeft(hasDeadline, deadline) <= 0)
        {
            freeSock(s);
            return statusResult(context, "TIMEOUT");
        }
        if (Clock::now() >= sliceEnd)
        {
            RexxArrayObject r = context->NewArray(3);
            context->ArrayAppendString(r, "AGAIN", 5);
            context->ArrayAppend(r, context->NewPointer(s));
            context->ArrayAppend(r, context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            return r;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// nUnixConnect(path, abstract, timeout): see unixStep; timeout < 0: as
// long as it takes. abstract: path is an abstract name, without its NUL.
RexxMethod3(RexxArrayObject, unix_connect, CSTRING, path, logical_t, abstract, double, timeout)
{
#ifndef UNIX_ABSTRACT
    if (abstract)
    {
        return unixNoAbstract(context);
    }
#endif
    UnixAddr a;
    socklen_type len = 0;
    if (!unixAddress(path, abstract != 0, a, len))
    {
        return unixTooLong(context, abstract != 0);
    }
    if (!abstract && unixWhatIsThere(path) == 0)
    {
        return errorArray(context, "no such file", "ENOENT", ENOENT, "", "SOCKET");
    }
    sock_t fd;
    RexxArrayObject bad = unixSocket(context, fd);
    if (bad != NULLOBJECT)
    {
        return bad;
    }
    Sock *s = new Sock(fd);
    s->unixTarget = path;
    s->unixTargetAbstract = abstract != 0;
    return unixStep(context, s, timeout);
}

// nUnixConnectMore(pointer, timeout): goes on with a connect that returned
// "AGAIN".
RexxMethod2(RexxArrayObject, unix_connect_more, POINTER, p, double, timeout)
{
    return unixStep(context, (Sock *)p, timeout);
}

// nUnixDrop(pointer): a connect given up (HALT).
RexxMethod1(RexxObjectPtr, unix_drop, POINTER, p)
{
    freeSock((Sock *)p);
    return NULLOBJECT;
}

// nUnixListen(path, abstract, replace, backlog): "OK" and a Pointer, for
// TCPServerSocket's init to adopt; or an error. A file at path that is a
// socket's: replaced if replace, else EADDRINUSE; anything else, EEXIST.
// An abstract name has no file: one in use is EADDRINUSE, replace or not.
RexxMethod4(RexxArrayObject, unix_listen, CSTRING, path, logical_t, abstract, logical_t, replace, int, backlog)
{
#ifndef UNIX_ABSTRACT
    if (abstract)
    {
        return unixNoAbstract(context);
    }
#endif
    UnixAddr a;
    socklen_type len = 0;
    if (!unixAddress(path, abstract != 0, a, len))
    {
        return unixTooLong(context, abstract != 0);
    }
    if (backlog <= 0)
    {
        backlog = SOMAXCONN;
    }
    int there = abstract ? 0 : unixWhatIsThere(path);
    if (there == 2)
    {
        return errorArray(context, "file exists and is not a socket", "EEXIST", EEXIST, "", "SOCKET");
    }
    if (there == 1)
    {
        if (!replace)
        {
#ifdef _WIN32
            return errorResult(context, WSAEADDRINUSE);
#else
            return errorResult(context, EADDRINUSE);
#endif
        }
        unixRemove(path);
    }
    sock_t fd;
    RexxArrayObject bad = unixSocket(context, fd);
    if (bad != NULLOBJECT)
    {
        return bad;
    }
    // Not bindAndListen: Windows refuses SO_EXCLUSIVEADDRUSE on AF_UNIX
    // (then bind fails, "operation not supported": measured), and a path is
    // taken or not without it.
    if (bind(fd, (struct sockaddr *)&a, len) != 0 || listen(fd, backlog) != 0)
    {
        int err = lastError();
        closesock(fd);
        return errorResult(context, err);
    }
    Sock *s = new Sock(fd);
    std::string full = abstract ? "" : unixFullPath(path);
    if (!abstract && unixFileId(full, s->unixDev, s->unixIno))
    {
        s->unixPath = full;
    }
    return statusResult(context, "OK", context->NewPointer(s));
}

/*----------------------------------------------------------------------------*/
/* Pairs and datagrams (P16's rest)                                           */
/*                                                                            */
/* UnixSocket~pair: two UnixSockets connected to each other, without a path   */
/* (socketpair). Winsock has no socketpair: there the pair is made as Python  */
/* makes its own, from a connection, here over a listener of AF_UNIX on a     */
/* path in the temporary directory, removed as soon as the two ends are       */
/* connected. UnixDatagramSocket: a datagram socket of AF_UNIX (SOCK_DGRAM),  */
/* on a path, an abstract name (Linux) or none; Windows' AF_UNIX has no       */
/* datagrams (48.3). Its receive is UDPSocket's (udpReceive); send waits, a   */
/* slice at a time, while the receiver's queue is full (Linux EAGAIN, the     */
/* BSDs and macOS ENOBUFS): a datagram of AF_UNIX is not lost on the way.     */
/*----------------------------------------------------------------------------*/

static const char *const UNIX_DGRAM_NOT_HERE = "Unix datagram sockets are not supported on this system";

// The socket of AF_UNIX for datagrams, or an error result.
static RexxArrayObject unixDatagramSocket(RexxMethodContext *context, sock_t &fd)
{
    fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd == BAD_SOCKET)
    {
        int e = lastError();
#ifdef _WIN32
        if (e == WSAEAFNOSUPPORT || e == WSAEPROTONOSUPPORT || e == WSAESOCKTNOSUPPORT || e == WSAEPROTOTYPE ||
            e == WSAEINVAL)
        {
            return errorArray(context, UNIX_DGRAM_NOT_HERE, "ESOCKTNOSUPPORT", e, systemText(e), "SOCKET");
        }
#else
        if (e == EAFNOSUPPORT || e == EPROTONOSUPPORT || e == EPROTOTYPE)
        {
            return errorArray(context, UNIX_DGRAM_NOT_HERE, "ESOCKTNOSUPPORT", e, systemText(e), "SOCKET");
        }
#endif
        return errorResult(context, e);
    }
    prepareSocket(fd);
    setBlocking(fd, false);
    return NULLOBJECT;
}

// A Sock for one end of a pair, or of a datagram socket.
static Sock *unixEnd(sock_t fd, bool dgram, bool connected)
{
    Sock *s = new Sock(fd);
    s->unixDgram = dgram;
    s->connected = connected;
    if (dgram)
    {
        s->dgramCreds = askForSenders(fd);
        unixWidenReceive(fd);
    }
    return s;
}

#ifdef _WIN32
// Whether the end Windows' pair accepted (b) is the one it connected (a):
// b's peer is this process (SIO_AF_UNIX_GETPEERPID), and 16 random bytes
// written on a arrive on b. a and b are blocking here.
static bool pairIsOurs(sock_t a, sock_t b)
{
    ULONG pid = 0;
    DWORD bytes = 0;
    if (WSAIoctl(b, SIO_AF_UNIX_GETPEERPID, nullptr, 0, &pid, sizeof(pid), &bytes, nullptr, nullptr) != 0
        || pid != (ULONG)GetCurrentProcessId())
    {
        return false;
    }
    unsigned token[4];
    if (!systemRandom(token, sizeof(token)))
    {
        return false;
    }
    if (send(a, (const char *)token, (int)sizeof(token), 0) != (int)sizeof(token))
    {
        return false;
    }
    DWORD ms = 5000;                   // ours is already there: never long
    setsockopt(b, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    unsigned got[4] = {0, 0, 0, 0};
    int have = 0;
    while (have < (int)sizeof(got))
    {
        int r = recv(b, (char *)got + have, (int)sizeof(got) - have, 0);
        if (r <= 0)
        {
            return false;
        }
        have += r;
    }
    ms = 0;
    setsockopt(b, SOL_SOCKET, SO_RCVTIMEO, (const char *)&ms, sizeof(ms));
    return memcmp(token, got, sizeof(token)) == 0;
}
#endif

// nPair(kind): "OK" and two Pointers, for the class's init to adopt; or an
// error. kind "STREAM" (UnixSocket) or "DGRAM" (UnixDatagramSocket).
RexxMethod1(RexxArrayObject, unix_pair, CSTRING, kind)
{
    bool dgram = strcmp(kind, "DGRAM") == 0;
    sock_t fds[2] = {BAD_SOCKET, BAD_SOCKET};
#ifdef _WIN32
    if (dgram)
    {
        return errorArray(context, UNIX_DGRAM_NOT_HERE, "ESOCKTNOSUPPORT", WSAESOCKTNOSUPPORT, "", "SOCKET");
    }
    char dir[MAX_PATH + 1];
    DWORD n = GetTempPathA(sizeof(dir), dir);
    if (n == 0 || n >= sizeof(dir))
    {
        return errorResult(context, (int)GetLastError());
    }
    // A connection over a path of our own, made and removed at once. Another
    // process that reaches the path between listen and our connect could be
    // the one accepted (CPython's CVE-2024-3219): the accepted end must be
    // ours, by its peer's process id and a random token sent across, else
    // both are closed and it is tried again on another path (Rony,
    // 11/12/2026).
    int e = 0;
    bool made = false;
    for (int tries = 0; tries < 8 && !made; tries++)
    {
        char name[64];
        snprintf(name, sizeof(name), "oosockets-%lu-%08x%08x.sock", (unsigned long)GetCurrentProcessId(),
                 nameRandom(), nameRandom());
        std::string path = std::string(dir, n) + name;
        UnixAddr a;
        socklen_type len = 0;
        if (!unixAddress(path, false, a, len))
        {
            return unixTooLong(context, false);
        }
        sock_t listener;
        RexxArrayObject bad = unixSocket(context, listener);
        if (bad != NULLOBJECT)
        {
            return bad;
        }
        setBlocking(listener, true);
        e = 0;
        fds[0] = fds[1] = BAD_SOCKET;
        if (bind(listener, (struct sockaddr *)&a, len) != 0 || listen(listener, 1) != 0)
        {
            e = lastError();
        }
        // The tests (OOSOCKETS_TEST_PAIR_DELAY, ms): a first try that waits
        // here, so that another process can connect first.
        int pairDelay = tries == 0 && e == 0 ? testMs("OOSOCKETS_TEST_PAIR_DELAY") : 0;
        if (pairDelay > 0)
        {
            Sleep((DWORD)pairDelay);
        }
        if (e == 0)
        {
            fds[0] = socket(AF_UNIX, SOCK_STREAM, 0);
            if (fds[0] == BAD_SOCKET || connect(fds[0], (struct sockaddr *)&a, len) != 0)
            {
                e = lastError();
            }
        }
        if (e == 0)
        {
            fds[1] = accept(listener, nullptr, nullptr);
            if (fds[1] == BAD_SOCKET)
            {
                e = lastError();
            }
        }
        closesock(listener);
        DeleteFileA(path.c_str());
        if (e == 0)
        {
            made = pairIsOurs(fds[0], fds[1]);
        }
        if (!made)
        {
            for (sock_t &fd : fds)
            {
                if (fd != BAD_SOCKET)
                {
                    closesock(fd);
                    fd = BAD_SOCKET;
                }
            }
            if (e != 0)
            {
                break;                 // an error of the system: not tried again
            }
        }
    }
    if (!made)
    {
        return errorResult(context, e != 0 ? e : WSAECONNREFUSED);
    }
#else
    if (socketpair(AF_UNIX, dgram ? SOCK_DGRAM : SOCK_STREAM, 0, fds) != 0)
    {
        return errorResult(context, errno);
    }
#endif
    RexxArrayObject r = context->NewArray(3);
    context->ArrayAppendString(r, "OK", 2);
    for (sock_t fd : fds)
    {
        prepareSocket(fd);
        setBlocking(fd, false);
        Sock *end = unixEnd(fd, dgram, dgram);
        end->pairMade = true;
#ifdef _WIN32
        end->pairPid = (long long)GetCurrentProcessId();
#else
        end->pairPid = (long long)getpid();
        end->pairUid = (unsigned long long)geteuid();
#endif
        context->ArrayAppend(r, context->NewPointer(end));
    }
    return r;
}

// Whether a file or name is to be bound to: the checks of unix_listen, for
// path ("" none). NULLOBJECT when it can be.
static RexxArrayObject unixBindable(RexxMethodContext *context, const char *path, bool abstract, bool replace)
{
    if (abstract || path[0] == '\0')
    {
        return NULLOBJECT;
    }
    int there = unixWhatIsThere(path);
    if (there == 2)
    {
        return errorArray(context, "file exists and is not a socket", "EEXIST", EEXIST, "", "SOCKET");
    }
    if (there == 1)
    {
        if (!replace)
        {
#ifdef _WIN32
            return errorResult(context, WSAEADDRINUSE);
#else
            return errorResult(context, EADDRINUSE);
#endif
        }
        unixRemove(path);
    }
    return NULLOBJECT;
}

// A Unix datagram socket without a path given: bound to a name of the
// system's choice (see unix_dgram_open). "OK" and a Pointer, or an error
// (the socket closed).
static RexxArrayObject unixAutoName(RexxMethodContext *context, sock_t fd)
{
#ifdef UNIX_ABSTRACT
    struct sockaddr_un un;
    memset(&un, 0, sizeof(un));
    un.sun_family = AF_UNIX;
    if (bind(fd, (struct sockaddr *)&un, (socklen_type)sizeof(sa_family_t)) != 0)   // autobind
    {
        int err = lastError();
        closesock(fd);
        return errorResult(context, err);
    }
    return statusResult(context, "OK", context->NewPointer(unixEnd(fd, true, false)));
#elif defined(_WIN32)
    closesock(fd);                     // no Unix datagrams on Windows: not reached
    return errorResult(context, WSAESOCKTNOSUPPORT);
#else
    const char *tmp = getenv("TMPDIR");
    std::string dir = tmp != nullptr && tmp[0] != '\0' ? tmp : "/tmp";
    if (dir[dir.size() - 1] != '/')
    {
        dir += '/';
    }
    int err = 0;
    for (int tries = 0; tries < 16; tries++)
    {
        char name[64];
        snprintf(name, sizeof(name), "oosockets-%ld-%08x.sock", (long)getpid(), nameRandom());
        std::string path = dir + name;
        UnixAddr a;
        socklen_type len = 0;
        if (!unixAddress(path, false, a, len))
        {
            closesock(fd);
            return unixTooLong(context, false);
        }
        if (bind(fd, (struct sockaddr *)&a, len) == 0)
        {
            Sock *s = unixEnd(fd, true, false);
            if (unixFileId(path, s->unixDev, s->unixIno))
            {
                s->unixPath = path;
            }
            return statusResult(context, "OK", context->NewPointer(s));
        }
        err = lastError();
        if (err != EADDRINUSE)
        {
            break;
        }
    }
    closesock(fd);
    return errorResult(context, err);
#endif
}

// nUnixOpen(path, abstract, replace): a UnixDatagramSocket's socket, bound
// to path (or the abstract name), or to nothing if path is "": "OK" and a
// Pointer, for UDPSocket's init to adopt; or an error. Its file is removed
// when it is closed, as a UnixServerSocket's.
RexxMethod3(RexxArrayObject, unix_dgram_open, CSTRING, path, logical_t, abstract, logical_t, replace)
{
#ifndef UNIX_ABSTRACT
    if (abstract)
    {
        return unixNoAbstract(context);
    }
#endif
    UnixAddr a;
    socklen_type len = 0;
    bool bound = path[0] != '\0';
    if (bound && !unixAddress(path, abstract != 0, a, len))
    {
        return unixTooLong(context, abstract != 0);
    }
    sock_t fd;
    RexxArrayObject bad = unixDatagramSocket(context, fd);
    if (bad != NULLOBJECT)
    {
        return bad;
    }
    if (!bound)
    {
        // No path: a name of the system's choice, so that what it sends can
        // be answered on every system (Rony, 11/12/2026): Linux's autobind
        // (an abstract name, five hexadecimal digits), elsewhere a path in
        // the temporary directory, removed when it is closed.
        return unixAutoName(context, fd);
    }
    bad = unixBindable(context, path, abstract != 0, replace != 0);
    if (bad != NULLOBJECT)
    {
        closesock(fd);
        return bad;
    }
    if (bound && bind(fd, (struct sockaddr *)&a, len) != 0)
    {
        int err = lastError();
        closesock(fd);
        return errorResult(context, err);
    }
    Sock *s = unixEnd(fd, true, false);
    if (bound && !abstract)
    {
        std::string full = unixFullPath(path);
        if (unixFileId(full, s->unixDev, s->unixIno))
        {
            s->unixPath = full;
        }
    }
    return statusResult(context, "OK", context->NewPointer(s));
}

// What a datagram to a path that is not there says on every system.
static RexxArrayObject unixNoFile(RexxMethodContext *context)
{
    return errorArray(context, "no such file", "ENOENT", ENOENT, "", "SOCKET");
}

// nUnixSend(data, path, abstract, timeout): one datagram to path (to the
// connected peer if path is ""): "OK"; "AGAIN" and the seconds left, while
// the receiver's queue is full (called again then, for HALT); "TIMEOUT"; or
// an error; "NOMEMORY" and the seconds left (0: no more), Linux, as AGAIN.
// timeout < 0: as long as it takes.
RexxMethod5(RexxArrayObject, unix_dgram_send, CSELF, cself, RexxStringObject, data, CSTRING, path,
            logical_t, abstract, double, timeout)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET || s->closing)
    {
        return closedResult(context);
    }
#ifndef UNIX_ABSTRACT
    if (abstract)
    {
        return unixNoAbstract(context);
    }
#endif
    const char *p = context->StringData(data);
    size_t size = context->StringLength(data);
    UnixAddr a;
    socklen_type len = 0;
    bool to = path[0] != '\0';
    if (to && !unixAddress(path, abstract != 0, a, len))
    {
        return unixTooLong(context, abstract != 0);
    }
    bool hasDeadline = timeout >= 0;
    Clock::time_point deadline = deadlineFrom(hasDeadline ? timeout : 0);
    Clock::time_point sliceEnd = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    bool widened = false;
    for (;;)
    {
        long n = -1;
        int e = 0;
#ifdef OOSOCKETS_TEST_SWITCHES
        // OOSOCKETS_TEST_NO_MEMORY: how many tries find no memory (Linux)
        static std::atomic<int> tried{0};
        int without = testMs("OOSOCKETS_TEST_NO_MEMORY");
        if (without <= 0)
        {
            tried = 0;
        }
        else if (tried++ < without)
        {
            e = ENOBUFS;
        }
        if (e == 0)
#endif
        {
            n = to ? (long)sendto(s->fd, p, (int)size, SEND_FLAGS, (struct sockaddr *)&a, len)
                   : (long)send(s->fd, p, (int)size, SEND_FLAGS);
            e = n >= 0 ? 0 : lastError();
        }
        if (n >= 0)
        {
            return statusResult(context, "OK");
        }
        if (interrupted(e))
        {
            continue;
        }
#ifndef _WIN32
        // Too long for the send buffer: a larger one, once (P16's (e)).
        if (e == EMSGSIZE && !widened)
        {
            widened = true;
            if (unixWidenSend(s->fd, size))
            {
                continue;
            }
        }
  #ifdef __linux__
        // Linux's full queue is EAGAIN; ENOBUFS, that it has no memory now
        // for all but 69,632 bytes of the datagram in one piece. It may
        // have it later; never above some size: 4,263,616 bytes on x86_64
        // (measured), more on 64-bit ARM.
        if (e == ENOBUFS)
        {
    #ifdef __x86_64__
            if (size > 4263616)
            {
                return errorResult(context, EMSGSIZE);
            }
    #endif
            if (s->closing)
            {
                return closedResult(context);
            }
            bool over = hasDeadline && Clock::now() >= deadline;
            if (over || Clock::now() >= sliceEnd)
            {
                return statusResult(context, "NOMEMORY", over ? context->WholeNumber(0)
                                                              : context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
  #endif
#endif
#ifdef _WIN32
        if (wouldBlock(e) || e == WSAENOBUFS)
#else
        if (wouldBlock(e) || e == ENOBUFS)
#endif
        {
            // The receiver's queue is full: it empties as the receiver reads.
            // (On macOS and the BSDs ENOBUFS may also be a datagram bigger
            // than the receiver's whole buffer: the timeout says both.)
            if (s->closing)
            {
                return closedResult(context);
            }
            if (hasDeadline && Clock::now() >= deadline)
            {
#ifdef UNIX_DGRAM_ENOBUFS_EITHER
                if (e == ENOBUFS)
                {
                    return statusResult(context, "TIMEOUT", context->String("ENOBUFS"));
                }
#endif
                return statusResult(context, "TIMEOUT");
            }
            if (Clock::now() >= sliceEnd)
            {
                return statusResult(context, "AGAIN", context->DoubleToObject(secondsLeft(hasDeadline, deadline)));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        if (to && !abstract && unixWhatIsThere(path) == 0)
        {
            return unixNoFile(context);
        }
        return errorResult(context, e);
    }
}

// nUnixConnect(path, abstract): from now on its datagrams go to path, and
// only path's are received.
RexxMethod3(RexxArrayObject, unix_dgram_connect, CSELF, cself, CSTRING, path, logical_t, abstract)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
#ifndef UNIX_ABSTRACT
    if (abstract)
    {
        return unixNoAbstract(context);
    }
#endif
    UnixAddr a;
    socklen_type len = 0;
    if (!unixAddress(path, abstract != 0, a, len))
    {
        return unixTooLong(context, abstract != 0);
    }
    if (connect(s->fd, (struct sockaddr *)&a, len) != 0)
    {
        int e = lastError();
        if (!abstract && unixWhatIsThere(path) == 0)
        {
            return unixNoFile(context);
        }
        return errorResult(context, e);
    }
    s->connected = true;
    return statusResult(context, "OK");
}

// nUnixDisconnect: undoes nUnixConnect. Linux takes AF_UNSPEC; the BSDs
// and macOS disconnect first and then refuse the address (EAFNOSUPPORT,
// EINVAL): disconnected all the same, if the socket has no peer any more.
RexxMethod1(RexxArrayObject, unix_dgram_disconnect, CSELF, cself)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    struct sockaddr sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_family = AF_UNSPEC;
    if (connect(s->fd, &sa, sizeof(sa)) != 0)
    {
        int e = lastError();
        struct sockaddr_storage peer;
        socklen_type peerLen = sizeof(peer);
        if (getpeername(s->fd, (struct sockaddr *)&peer, &peerLen) == 0)
        {
            return errorResult(context, e);
        }
    }
    s->connected = false;
    return statusResult(context, "OK");
}

/*----------------------------------------------------------------------------*/
/* The peer's credentials (P16's rest)                                        */
/*                                                                            */
/* Of a connected UnixSocket: the peer's process (its id) and its user, as    */
/* the system tells them, from the time of the connection: Linux and OpenBSD  */
/* SO_PEERCRED; macOS getpeereid and LOCAL_PEERPID; FreeBSD and DragonFly     */
/* LOCAL_PEERCRED (the process from FreeBSD 13 on only); NetBSD LOCAL_PEEREID;*/
/* Solaris and illumos getpeerucred; Windows SIO_AF_UNIX_GETPEERPID, and the  */
/* user of that process (its token: a peer of another user may refuse it).    */
/* A user's id is a number (uid) on Unix, a SID ("S-1-5-21-...") on Windows;  */
/* its name the account's ("josep"; Windows "DOMAIN\josep"), or, on Unix, the */
/* number where the system has no account of that id (as ls -l shows it).     */
/*----------------------------------------------------------------------------*/

struct PeerCred
{
    long long pid = -1;                // -1: the system does not say
    bool hasUid = false;
    unsigned long long uid = 0;        // Unix
    std::string sid;                   // Windows
    std::string name;
    int userErr = 0;                   // Windows: why the user is not known
    bool ended = false;                // Windows: no process of that id, or another one
};

static RexxArrayObject peerNotHere(RexxMethodContext *context, const char *what)
{
#ifdef _WIN32
    int e = WSAEOPNOTSUPP;
#else
    int e = EOPNOTSUPP;
#endif
    return errorArray(context, std::string("the peer's ") + what + " is not known on this system", "EOPNOTSUPP", e,
                      "", "SOCKET");
}

// 0, or the system's error. The user's name only if wantName. since
// (Windows): when the socket was made; 0, not checked.
static int peerCredentials(sock_t fd, PeerCred &c, bool wantName, unsigned long long since = 0)
{
#if defined(_WIN32)
    DWORD pid = 0, bytes = 0;
    if (WSAIoctl(fd, SIO_AF_UNIX_GETPEERPID, nullptr, 0, &pid, sizeof(pid), &bytes, nullptr, nullptr) != 0)
    {
        return lastError();
    }
    c.pid = (long long)pid;
    // Windows tells the process, not its user: the user is that process's,
    // read now. It must still be the same process: made before the socket
    // (else the id has gone to another process). One that has ended is
    // still the peer: Windows keeps it, and its token, while our connection
    // is open, and does not give its id again (measured: Rony,
    // probes/windows-unix-peer, 11/12/2026). Only no process of that id at
    // all is "has ended".
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr && GetLastError() == ERROR_INVALID_PARAMETER)
    {
        c.ended = true;                // no process of that id
        return 0;
    }
    if (process != nullptr)
    {
        FILETIME created, exited, kernel, user;
        if (since != 0 && GetProcessTimes(process, &created, &exited, &kernel, &user))
        {
            unsigned long long at = ((unsigned long long)created.dwHighDateTime << 32) | created.dwLowDateTime;
            c.ended = at > since;
        }
        if (c.ended)
        {
            CloseHandle(process);
            return 0;
        }
    }
    HANDLE token = nullptr;
    if (process == nullptr || !OpenProcessToken(process, TOKEN_QUERY, &token))
    {
        c.userErr = (int)GetLastError();
        if (process != nullptr)
        {
            CloseHandle(process);
        }
        return 0;
    }
    std::vector<char> info(256);
    DWORD need = 0;
    if (!GetTokenInformation(token, TokenUser, info.data(), (DWORD)info.size(), &need))
    {
        info.resize(need);
        if (need == 0 || !GetTokenInformation(token, TokenUser, info.data(), (DWORD)info.size(), &need))
        {
            c.userErr = (int)GetLastError();
            CloseHandle(token);
            CloseHandle(process);
            return 0;
        }
    }
    PSID sid = ((TOKEN_USER *)info.data())->User.Sid;
    char *text = nullptr;
    if (ConvertSidToStringSidA(sid, &text))
    {
        c.sid = text;
        LocalFree(text);
    }
    if (wantName)
    {
        char name[256], domain[256];
        DWORD nameLen = sizeof(name), domainLen = sizeof(domain);
        SID_NAME_USE use;
        if (LookupAccountSidA(nullptr, sid, name, &nameLen, domain, &domainLen, &use))
        {
            c.name = domainLen > 0 ? std::string(domain) + "\\" + name : std::string(name);
        }
        else
        {
            c.name = c.sid;            // an account Windows cannot name: its SID
        }
    }
    CloseHandle(token);
    CloseHandle(process);
    return 0;
#else
#if defined(__linux__) || defined(__OpenBSD__)
  #if defined(__OpenBSD__)
    struct sockpeercred u;
  #else
    struct ucred u;
  #endif
    socklen_t len = sizeof(u);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &u, &len) != 0)
    {
        return errno;
    }
    c.pid = (long long)u.pid;
    c.hasUid = true;
    c.uid = (unsigned long long)u.uid;
#elif defined(__APPLE__)
    uid_t uid;
    gid_t gid;
    if (getpeereid(fd, &uid, &gid) != 0)
    {
        return errno;
    }
    c.hasUid = true;
    c.uid = (unsigned long long)uid;
    pid_t pid = 0;
    socklen_t len = sizeof(pid);
    if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &len) == 0)
    {
        c.pid = (long long)pid;
    }
#elif defined(__FreeBSD__) || defined(__DragonFly__)
    struct xucred x;
    memset(&x, 0, sizeof(x));
    socklen_t len = sizeof(x);
    if (getsockopt(fd, 0, LOCAL_PEERCRED, &x, &len) != 0)
    {
        return errno;
    }
    c.hasUid = true;
    c.uid = (unsigned long long)x.cr_uid;
  #if defined(__FreeBSD_version) && __FreeBSD_version >= 1300000
    c.pid = (long long)x.cr_pid;       // a member of a union since FreeBSD 13
  #endif
#elif defined(__NetBSD__)
    struct unpcbid u;
    socklen_t len = sizeof(u);
    if (getsockopt(fd, 0, LOCAL_PEEREID, &u, &len) != 0)
    {
        return errno;
    }
    c.pid = (long long)u.unp_pid;
    c.hasUid = true;
    c.uid = (unsigned long long)u.unp_euid;
#elif defined(__sun)
    ucred_t *uc = nullptr;
    if (getpeerucred(fd, &uc) != 0)
    {
        return errno;
    }
    c.pid = (long long)ucred_getpid(uc);
    uid_t uid = ucred_geteuid(uc);
    if (uid != (uid_t)-1)
    {
        c.hasUid = true;
        c.uid = (unsigned long long)uid;
    }
    ucred_free(uc);
#else
    uid_t uid;
    gid_t gid;
    if (getpeereid(fd, &uid, &gid) != 0)
    {
        return errno;
    }
    c.hasUid = true;
    c.uid = (unsigned long long)uid;
#endif
    if (wantName && c.hasUid)
    {
        struct passwd pw, *found = nullptr;
        std::vector<char> buf(16384);
        if (getpwuid_r((uid_t)c.uid, &pw, buf.data(), buf.size(), &found) == 0 && found != nullptr &&
            found->pw_name != nullptr)
        {
            c.name = found->pw_name;
        }
        else
        {
            c.name = std::to_string(c.uid);
        }
    }
    return 0;
#endif
}

// nPeer(what): "OK" and the peer's process id ("P"), its user's id ("I")
// or name ("U"); or an error.
RexxMethod2(RexxArrayObject, unix_peer, CSELF, cself, CSTRING, what)
{
    Sock *s = (Sock *)cself;
    if (s == nullptr || s->fd == BAD_SOCKET)
    {
        return closedResult(context);
    }
    PeerCred c;
#ifdef _WIN32
    int e = peerCredentials(s->fd, c, what[0] == 'U', s->madeAt);
#else
    int e = peerCredentials(s->fd, c, what[0] == 'U');
#endif
#ifdef __APPLE__
    if (s->peerPid >= 0)
    {
        c.pid = s->peerPid;            // as it was when the connection was made
    }
#endif
#ifndef _WIN32
    if (s->unixDgram && !s->pairMade)
    {
        // A datagram socket's peer: only an end of a pair has one that the
        // system may tell (Linux: SO_PEERCRED, the pair's maker). connect
        // gives none: Linux answers pid 0 and uid -1, the others an error.
        if (e != 0 || c.pid <= 0)
        {
            c.pid = -1;
        }
        if (e != 0 || (c.hasUid && c.uid == (unsigned long long)(uid_t)-1))
        {
            c.hasUid = false;
        }
        e = 0;
        if (c.pid < 0 && !c.hasUid)
        {
            return errorArray(context, std::string("the peer's ") + (what[0] == 'P' ? "process" : "user") +
                              " is not known: a datagram socket's peer is known only for a pair",
                              "EOPNOTSUPP", EOPNOTSUPP, "", "SOCKET");
        }
    }
    if (s->pairMade && (e != 0 || c.pid < 0 || !c.hasUid))
    {
        // the system does not say for a pair: its maker
        e = 0;
        c.pid = s->pairPid;
        c.hasUid = true;
        c.uid = s->pairUid;
        if (what[0] == 'U')
        {
            struct passwd pw, *found = nullptr;
            std::vector<char> buf(16384);
            if (getpwuid_r((uid_t)c.uid, &pw, buf.data(), buf.size(), &found) == 0 && found != nullptr &&
                found->pw_name != nullptr)
            {
                c.name = found->pw_name;
            }
            else
            {
                c.name = std::to_string(c.uid);
            }
        }
    }
#endif
    if (e != 0)
    {
        return errorResult(context, e);
    }
    std::string value;
    if (what[0] == 'P')
    {
#ifdef __APPLE__
        if (c.pid < 0)
        {
            // macOS tells it only while the peer is there: it ended before
            // the connection was accepted (or adopted) here
            return errorArray(context, "the peer's process has ended", "ESRCH", ESRCH, "", "SOCKET");
        }
#endif
        if (c.pid < 0)
        {
            return peerNotHere(context, "process");
        }
        value = std::to_string(c.pid);
    }
    else
    {
#ifdef _WIN32
        if (c.ended)
        {
            return errorArray(context, "the peer's process has ended", "ESRCH", ERROR_INVALID_PARAMETER,
                              "", "SOCKET");
        }
        if (c.sid.empty())
        {
            int err = c.userErr != 0 ? c.userErr : ERROR_ACCESS_DENIED;
            std::string text = "the peer's user is not known: " + systemText(err);
            return errorArray(context, text, "EACCES", err, systemText(err), "SOCKET");
        }
        value = what[0] == 'I' ? c.sid : c.name;
#else
        if (!c.hasUid)
        {
            return peerNotHere(context, "user");
        }
        value = what[0] == 'I' ? std::to_string(c.uid) : c.name;
#endif
    }
    return statusResult(context, "OK", context->String(value.c_str(), value.size()));
}

// nUserName(uid) (Datagram, class): the name of the user of that id, or the
// id where the system has no name for it (as peerUser).
RexxMethod1(RexxStringObject, unix_user_name, CSTRING, uid)
{
    std::string name = uid;
#ifndef _WIN32
    char *end = nullptr;
    errno = 0;
    unsigned long long id = strtoull(uid, &end, 10);
    if (errno == 0 && end != uid && *end == '\0')
    {
        struct passwd pw, *found = nullptr;
        std::vector<char> buf(16384);
        if (getpwuid_r((uid_t)id, &pw, buf.data(), buf.size(), &found) == 0 && found != nullptr &&
            found->pw_name != nullptr)
        {
            name = found->pw_name;
        }
    }
#endif
    return context->String(name.c_str(), name.size());
}

// nAdopt(pointer): a TCPServerSocket's CSELF that nUnixListen made.
RexxMethod1(RexxObjectPtr, server_adopt, POINTER, p)
{
    setCself(context, (Sock *)p);
    return NULLOBJECT;
}

/*----------------------------------------------------------------------------*/
/* The package                                                                */
/*----------------------------------------------------------------------------*/

static void RexxEntry oosocketsLoader(RexxThreadContext *)
{
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
}

/*----------------------------------------------------------------------------*/
/* Is a host reachable? (P12, Network~isReachable; Rony, 18/12/2026)          */
/*                                                                            */
/* An ICMP echo to every address of the host at once, one a second, until one */
/* of them answers or the time is over. Only the address's own echo reply     */
/* counts, with what we sent in it: never an error of a router's on the way.  */
/*                                                                            */
/* How an echo is sent without administrator's rights (probes/raw):           */
/*   - Windows: IcmpSendEcho2 and Icmp6SendEcho2;                             */
/*   - a socket: SOCK_DGRAM of ICMP (macOS; Linux, if ping_group_range lets   */
/*     the program), else SOCK_RAW (the administrator);                       */
/*   - else the system's own ping, which is set-user-ID root or the like: its */
/*     full path, a numeric address, no shell, and only its exit status is    */
/*     read, 0 or not. It says "no" also when it cannot send (a small         */
/*     container), so it is believed only if it gets an answer of the         */
/*     loopback address too;                                                  */
/*   - else a TCP connection to port 7, where only an answer counts           */
/*     (connected or refused); silence there says nothing: "CANNOT". A        */
/*     firewall or a proxy on the way may answer for every address, so an     */
/*     address that nobody has is asked too, the control (Rony, 20/12/2026):  */
/*     if it is answered, no answer there is the host's: "CANNOT". Linux also */
/*     says who sent an ICMP error: a router's "port unreachable", which      */
/*     reads as a refusal, is never the host's.                               */
/*----------------------------------------------------------------------------*/

#ifdef _WIN32
  #include <icmpapi.h>
#else
  #include <sys/stat.h>
  #include <sys/wait.h>
  #include <signal.h>
  #ifdef __APPLE__
    #include <spawn.h>
  #endif
  #ifdef __linux__
    #include <dirent.h>
    #include <linux/errqueue.h>
    #include <sys/syscall.h>
  #endif
#endif

static const int ECHO_EVERY_MS = 1000;      // between two echoes to an address
static const size_t ECHO_TOKEN = 32;        // the data of an echo, ours only
// Port 7: how long the control must stay silent after the host's answer, and
// how often it is asked meanwhile. Once is not enough: Linux limits the ICMP
// errors it sends to one machine to one a second, after the first six, and
// the one for the host may have been that one (probes/reachable).
static const int ECHO_CONTROL_MS = 1500;
static const int ECHO_CONTROL_EVERY_MS = 400;

enum EchoState
{
    ECHO_ICMP,          // our own echoes
    ECHO_PING,          // the system's ping
    ECHO_TCP,           // connecting to port 7
    ECHO_HEARD,         // port 7 answered: the host, if the control is silent
    ECHO_NO,            // there is no way to the address from here
    ECHO_CANNOT         // it could not be asked
};

// OOSOCKETS_TEST_ECHO, for the tests only: 1, as where a program may not send
// an echo (ping); 2, and there is no ping (port 7); 3, and a ping that cannot
// send (a program that always says no); 4, as 2, and this machine's addresses
// are asked as another machine's, with a control; 5, as 4, on a network that
// answers for every address (the control is the loopback address).
static int echoTest()
{
    return testMs("OOSOCKETS_TEST_ECHO");
}

#ifdef _WIN32

// One address's echoes, in a thread of its own: IcmpCloseHandle waits for an
// echo under way (measured), and the program must not.
struct WinEcho
{
    std::mutex mu;
    struct sockaddr_storage to;
    Clock::time_point deadline;
    bool stop = false;
    bool yes = false;
    bool no = false;                        // no way there
    bool cannot = false;
};

struct WinEchoSent
{
    HANDLE event;
    std::vector<unsigned long long> reply;  // aligned
};

static const int WIN_ECHO_WAIT_MS = 10000;  // a late answer still counts

static void winEchoThread(std::shared_ptr<WinEcho> w)
{
    bool v6 = w->to.ss_family == AF_INET6;
    HANDLE h = v6 ? Icmp6CreateFile() : IcmpCreateFile();
    if (h == INVALID_HANDLE_VALUE)
    {
        std::lock_guard<std::mutex> guard(w->mu);
        w->cannot = true;
        return;
    }
    char data[ECHO_TOKEN];
    memset(data, 'o', sizeof(data));
    size_t size = (v6 ? sizeof(ICMPV6_ECHO_REPLY) : sizeof(ICMP_ECHO_REPLY)) + sizeof(data) + 8 + 64;
    std::vector<std::unique_ptr<WinEchoSent>> sent;
    Clock::time_point next = Clock::now();
    bool yes = false, no = false, cannot = false;
    for (;;)
    {
        {
            std::lock_guard<std::mutex> guard(w->mu);
            if (w->stop)
            {
                break;
            }
        }
        Clock::time_point now = Clock::now();
        if (now >= w->deadline)
        {
            break;
        }
        if (now >= next)
        {
            next = now + std::chrono::milliseconds(ECHO_EVERY_MS);
            long long left = std::chrono::duration_cast<std::chrono::milliseconds>(w->deadline - now).count() + 1;
            DWORD wait = (DWORD)(left < WIN_ECHO_WAIT_MS ? left : WIN_ECHO_WAIT_MS);
            std::unique_ptr<WinEchoSent> one(new WinEchoSent);
            one->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            one->reply.assign(size / 8 + 1, 0);
            DWORD room = (DWORD)(one->reply.size() * 8);
            DWORD rc;
            if (v6)
            {
                struct sockaddr_in6 from;
                memset(&from, 0, sizeof(from));
                from.sin6_family = AF_INET6;
                rc = Icmp6SendEcho2(h, one->event, nullptr, nullptr, &from, (struct sockaddr_in6 *)&w->to, data,
                                    (WORD)sizeof(data), nullptr, one->reply.data(), room, wait);
            }
            else
            {
                rc = IcmpSendEcho2(h, one->event, nullptr, nullptr, ((struct sockaddr_in *)&w->to)->sin_addr.s_addr,
                                   data, (WORD)sizeof(data), nullptr, one->reply.data(), room, wait);
            }
            DWORD e = GetLastError();
            if (rc != 0 || e == ERROR_IO_PENDING)
            {
                if (rc != 0)
                {
                    SetEvent(one->event);
                }
                sent.push_back(std::move(one));
            }
            else
            {
                CloseHandle(one->event);
                if (e == ERROR_ACCESS_DENIED)
                {
                    cannot = true;
                }
                else
                {
                    no = true;
                }
                break;
            }
        }
        std::vector<HANDLE> events;
        for (auto &one : sent)
        {
            events.push_back(one->event);
        }
        if (events.empty())
        {
            Sleep(20);
            continue;
        }
        DWORD got = WaitForMultipleObjects((DWORD)events.size(), events.data(), FALSE, 50);
        if (got >= WAIT_OBJECT_0 + events.size())
        {
            continue;
        }
        std::unique_ptr<WinEchoSent> &one = sent[got - WAIT_OBJECT_0];
        DWORD room = (DWORD)(one->reply.size() * 8);
        if (v6)
        {
            if (Icmp6ParseReplies(one->reply.data(), room) > 0)
            {
                ICMPV6_ECHO_REPLY *r = (ICMPV6_ECHO_REPLY *)one->reply.data();
                yes = r->Status == IP_SUCCESS
                      && memcmp(r->Address.sin6_addr, &((struct sockaddr_in6 *)&w->to)->sin6_addr, 16) == 0;
            }
        }
        else if (IcmpParseReplies(one->reply.data(), room) > 0)
        {
            ICMP_ECHO_REPLY *r = (ICMP_ECHO_REPLY *)one->reply.data();
            yes = r->Status == IP_SUCCESS && r->Address == ((struct sockaddr_in *)&w->to)->sin_addr.s_addr;
        }
        CloseHandle(one->event);
        sent.erase(sent.begin() + (got - WAIT_OBJECT_0));
        if (yes)
        {
            break;
        }
    }
    {
        std::lock_guard<std::mutex> guard(w->mu);
        w->yes = yes;
        w->no = no;
        w->cannot = cannot;
    }
    IcmpCloseHandle(h);                     // waits for what is under way
    for (auto &one : sent)
    {
        CloseHandle(one->event);
    }
}

#else

// The system's ping for a family, or "": a file of root's that nobody else
// may write.
static std::string pingPath(bool v6)
{
    int test = echoTest();
    if (test == 2 || test >= 4)
    {
        return "";
    }
    static const char *const v4[] = { "/sbin/ping", "/usr/sbin/ping", "/bin/ping", "/usr/bin/ping", nullptr };
    static const char *const v6s[] = { "/sbin/ping6", "/usr/sbin/ping6", "/bin/ping6", "/usr/bin/ping6", nullptr };
    static const char *const no[] = { "/bin/false", "/usr/bin/false", nullptr };
    for (int round = 0; round < 2; round++)
    {
        // ping6, and where there is none a ping that does both
        if (round == 0 && !v6 && test != 3)
        {
            continue;
        }
        for (const char *const *p = test == 3 ? no : round == 0 ? v6s : v4; *p != nullptr; p++)
        {
            struct stat st;
            if (stat(*p, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & (S_IWGRP | S_IWOTH)) == 0
                && access(*p, X_OK) == 0)
            {
                return *p;
            }
        }
    }
    return "";
}

// One echo of the system's ping to a numeric address, in a child of its
// own: -1 if it cannot be started. It inherits no file or socket of the
// program's, and only PATH and LC_ALL as its environment; in a process group
// of its own, a Ctrl-C of the terminal's is for the program alone, which
// ends the child.
static pid_t pingStart(const std::string &path, const std::string &address, bool v6)
{
    (void)v6;
    std::vector<std::string> args;
    args.push_back(path.substr(path.rfind('/') + 1));
#if defined(__sun)
    args.push_back("-n");
    if (v6)
    {
        args.push_back("-A");
        args.push_back("inet6");
    }
    args.push_back(address);
    args.push_back("10");
#else
    // busybox's knows no -n, which the others need: no reverse lookup
    char real[PATH_MAX];
    std::string is = realpath(path.c_str(), real) != nullptr ? real : path;
    if (is.substr(is.rfind('/') + 1) != "busybox")
    {
        args.push_back("-n");
    }
    args.push_back("-c");
    args.push_back("1");
    args.push_back(address);
#endif
    std::vector<char *> argv;
    for (std::string &a : args)
    {
        argv.push_back(&a[0]);
    }
    argv.push_back(nullptr);
    char env1[] = "PATH=/usr/bin:/bin:/usr/sbin:/sbin";
    char env2[] = "LC_ALL=C";
    char *envp[] = { env1, env2, nullptr };
#ifdef __APPLE__
    posix_spawn_file_actions_t files;
    posix_spawnattr_t attr;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&files, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&files, 2, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_init(&attr);
    sigset_t none, all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &all);
    posix_spawnattr_setpgroup(&attr, 0);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK
                                    | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = -1;
    int rc = posix_spawn(&pid, path.c_str(), &files, &attr, argv.data(), envp);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&files);
    return rc == 0 ? pid : -1;
#else
  #ifdef __linux__
    int top = 1024;                         // where there is no close_range
    if (DIR *d = opendir("/proc/self/fd"))
    {
        while (struct dirent *e = readdir(d))
        {
            top = std::max(top, atoi(e->d_name));
        }
        closedir(d);
    }
  #endif
    // all signals held, so that none of the program's handlers runs in the
    // child; there, from here to execve, only what is safe after a fork of a
    // program with threads
    sigset_t all, before;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &before);
    pid_t pid = fork();
    if (pid == 0)
    {
        setpgid(0, 0);
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = SIG_DFL;
        for (int i = 1; i < 32; i++)
        {
            sigaction(i, &sa, nullptr);
        }
        int in = open("/dev/null", O_RDWR);
        if (in < 0 || dup2(in, 0) < 0 || dup2(in, 1) < 0 || dup2(in, 2) < 0)
        {
            _exit(127);
        }
  #ifdef __linux__
    #ifdef SYS_close_range
        if (syscall(SYS_close_range, 3u, ~0u, 0u) != 0)
    #endif
        {
            for (int fd = 3; fd <= top; fd++)
            {
                close(fd);
            }
        }
  #else
        closefrom(3);
  #endif
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        execve(path.c_str(), argv.data(), envp);
        _exit(127);
    }
    pthread_sigmask(SIG_SETMASK, &before, nullptr);
    return pid;
#endif
}

// A child's end: 0 it still runs, 1 it got an answer, 2 it did not (or
// nobody knows).
static int pingEnded(pid_t pid)
{
    int status = 0;
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == 0 || (r < 0 && errno == EINTR))
    {
        return 0;
    }
    return r == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 1 : 2;
}

// Ends a child and waits for it, so that no zombie is left.
static void pingStop(pid_t pid)
{
    auto wait = [pid]()
    {
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
    };
    if (kill(pid, SIGKILL) == 0 || errno == ESRCH)
    {
        wait();
        return;
    }
    // it may not be killed (its user is another): it ends by itself, soon
    keepLibraryLoaded();
    try
    {
        std::thread(wait).detach();
    }
    catch (...)
    {
    }
}

#endif

// An address asked.
struct EchoTo
{
    struct sockaddr_storage to;
    socklen_type len = 0;
    std::string text;
    EchoState state = ECHO_CANNOT;
    int err = 0;                            // ECHO_CANNOT: why
    sock_t fd = BAD_SOCKET;                 // ECHO_ICMP on Unix, ECHO_TCP
    Clock::time_point next;                 // ECHO_ICMP, ECHO_PING: the next one
    Clock::time_point heard;                // ECHO_HEARD: since when
    bool byOther = false;                   // ECHO_CANNOT: what answers is not the host
#ifdef _WIN32
    std::shared_ptr<WinEcho> win;
#else
    unsigned short id = 0;
    unsigned short seq = 0;
    std::vector<pid_t> pings;
#endif
    bool v6() const { return to.ss_family == AF_INET6; }
};

enum ControlState
{
    CONTROL_NONE,       // not begun
    CONTROL_WAITS,      // silent so far
    CONTROL_SILENT,     // nothing can come: there is no way there
    CONTROL_ANSWERED    // what answers on port 7 is not the host
};

struct EchoRun
{
    std::vector<EchoTo> all;
    std::vector<EchoTo> control[2];         // IPv4's, IPv6's: port 7 of nobody's address
    ControlState controls[2] = { CONTROL_NONE, CONTROL_NONE };
    Clock::time_point controlNext[2];
    Clock::time_point deadline;
    char token[ECHO_TOKEN];
#ifndef _WIN32
    std::string ping[2];                    // IPv4's, IPv6's
    pid_t check[2] = { -1, -1 };            // an echo to the loopback address
    int checked[2] = { 0, 0 };              // 1 it answered, 2 it did not
#endif
    ~EchoRun() { end(); }
    void end();
};

static void echoClose(EchoTo &a)
{
    if (a.fd != BAD_SOCKET)
    {
        closesock(a.fd);
        a.fd = BAD_SOCKET;
    }
#ifdef _WIN32
    if (a.win)
    {
        std::lock_guard<std::mutex> guard(a.win->mu);
        a.win->stop = true;
    }
#else
    for (pid_t p : a.pings)
    {
        pingStop(p);
    }
    a.pings.clear();
#endif
}

void EchoRun::end()
{
    for (EchoTo &a : all)
    {
        echoClose(a);
    }
    for (std::vector<EchoTo> &family : control)
    {
        for (EchoTo &a : family)
        {
            echoClose(a);
        }
    }
#ifndef _WIN32
    for (pid_t &p : check)
    {
        if (p > 0)
        {
            pingStop(p);
        }
        p = -1;
    }
#endif
}

static bool echoNoWay(int e)
{
#ifdef _WIN32
    return e == WSAENETUNREACH || e == WSAEHOSTUNREACH || e == WSAEADDRNOTAVAIL || e == WSAEAFNOSUPPORT;
#else
    return e == ENETUNREACH || e == EHOSTUNREACH || e == EADDRNOTAVAIL || e == EAFNOSUPPORT;
#endif
}

static bool echoRefused(int e)
{
#ifdef _WIN32
    return e == WSAECONNREFUSED;
#else
    return e == ECONNREFUSED;
#endif
}

// Whether an address is this machine's own: what answers there is this
// machine, whatever is on the network.
static bool echoOwn(const EchoTo &a)
{
    if (echoTest() >= 4)
    {
        return false;
    }
    if (a.v6())
    {
        const struct in6_addr &ip = ((const struct sockaddr_in6 *)&a.to)->sin6_addr;
        if (IN6_IS_ADDR_LOOPBACK(&ip) || IN6_IS_ADDR_UNSPECIFIED(&ip))
        {
            return true;
        }
    }
    else
    {
        unsigned long ip = ntohl(((const struct sockaddr_in *)&a.to)->sin_addr.s_addr);
        if ((ip >> 24) == 127 || ip == 0)
        {
            return true;
        }
    }
    std::string mine;
    int port;
    addressText((struct sockaddr *)&a.to, mine, port);
    std::vector<Iface> interfaces;
    int e = 0;
    listInterfaces(interfaces, e);          // if it cannot: a control, the safe side
    for (const Iface &i : interfaces)
    {
        for (const std::string &text : i.addresses)
        {
            if (text == mine)
            {
                return true;
            }
        }
    }
    return false;
}

enum Port7
{
    PORT7_ANSWERED,     // connected, or refused
    PORT7_WAITS,
    PORT7_NOTHING,      // it cannot be made, or nobody answered
    PORT7_ROUTER        // refused by another machine than the one asked
};

// What the error of a connection to port 7 says; the socket is closed.
static Port7 echoPort7(EchoTo &a, int e)
{
    Port7 r = e == 0 ? PORT7_ANSWERED : PORT7_NOTHING;
    if (echoRefused(e))
    {
        r = PORT7_ANSWERED;
#ifdef __linux__
        // An ICMP error says who sent it (the kernel keeps it for a
        // connection being made, see IP_RECVERR; one that does not keeps
        // nothing here, and the control remains).
        char control[512];
        char data[64];
        struct iovec iov = { data, sizeof(data) };
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        m.msg_iov = &iov;
        m.msg_iovlen = 1;
        m.msg_control = control;
        m.msg_controllen = sizeof(control);
        if (recvmsg(a.fd, &m, MSG_ERRQUEUE | MSG_DONTWAIT) >= 0)
        {
            for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c != nullptr; c = CMSG_NXTHDR(&m, c))
            {
                bool v4 = c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_RECVERR;
                bool v6 = c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_RECVERR;
                struct
                {
                    struct sock_extended_err err;
                    struct sockaddr_in6 from;       // a sockaddr_in for IPv4
                } got;
                memset(&got, 0, sizeof(got));
                if ((!v4 && !v6) || c->cmsg_len < CMSG_LEN(sizeof(got.err)))
                {
                    continue;
                }
                memcpy(&got, CMSG_DATA(c), std::min(sizeof(got), (size_t)(c->cmsg_len - CMSG_LEN(0))));
                const struct sockaddr_in6 *to = (const struct sockaddr_in6 *)&a.to;
                bool same = v4
                    ? ((struct sockaddr_in *)&got.from)->sin_addr.s_addr
                          == ((const struct sockaddr_in *)&a.to)->sin_addr.s_addr
                    : memcmp(&got.from.sin6_addr, &to->sin6_addr, 16) == 0;
                if ((got.err.ee_origin == SO_EE_ORIGIN_ICMP || got.err.ee_origin == SO_EE_ORIGIN_ICMP6) && !same)
                {
                    r = PORT7_ROUTER;
                }
            }
        }
#endif
    }
    echoClose(a);
    return r;
}

// Begins a connection to port 7.
static Port7 echoConnect(EchoTo &a)
{
    a.fd = socket(a.to.ss_family, SOCK_STREAM, IPPROTO_TCP);
    if (a.fd == BAD_SOCKET)
    {
        return PORT7_NOTHING;
    }
    prepareSocket(a.fd);
    setBlocking(a.fd, false);
#ifdef __linux__
    int on = 1;
    setsockopt(a.fd, a.v6() ? IPPROTO_IPV6 : IPPROTO_IP, a.v6() ? IPV6_RECVERR : IP_RECVERR, &on, sizeof(on));
#endif
    struct sockaddr_storage to = a.to;
    ((struct sockaddr_in *)&to)->sin_port = htons(7);       // the same place in a sockaddr_in6
    int e = 0;
    if (connect(a.fd, (struct sockaddr *)&to, a.len) != 0)
    {
        e = lastError();
    }
#ifdef _WIN32
    bool waits = e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    bool waits = e == EINPROGRESS || e == EINTR;
#endif
    return waits ? PORT7_WAITS : echoPort7(a, e);
}

// How a connection that echoConnect began is now.
static Port7 echoConnected(EchoTo &a)
{
    struct pollfd one;
    one.fd = a.fd;
    one.events = POLLOUT;
    one.revents = 0;
    if (pollsock(&one, 1, 0) <= 0 || one.revents == 0)
    {
        return PORT7_WAITS;
    }
    int e = 0;
    socklen_type len = sizeof(e);
    getsockopt(a.fd, SOL_SOCKET, SO_ERROR, (char *)&e, &len);
    return echoPort7(a, e);
}

// The control of a family: port 7 of an address that the RFCs keep for
// examples (5737, 3849), which nobody has. The first begins before the
// host's connection, so that a firewall that answers for all answers it
// first.
static void controlAsk(EchoRun *run, int f)
{
    EchoTo c;
    memset(&c.to, 0, sizeof(c.to));
    bool own = echoTest() == 5;
    if (f == 1)
    {
        struct sockaddr_in6 *to = (struct sockaddr_in6 *)&c.to;
        to->sin6_family = AF_INET6;
        inet_pton(AF_INET6, own ? "::1" : "2001:db8::1", &to->sin6_addr);
        c.len = (socklen_type)sizeof(*to);
    }
    else
    {
        struct sockaddr_in *to = (struct sockaddr_in *)&c.to;
        to->sin_family = AF_INET;
        inet_pton(AF_INET, own ? "127.0.0.1" : "203.0.113.1", &to->sin_addr);
        c.len = (socklen_type)sizeof(*to);
    }
    run->controlNext[f] = Clock::now() + std::chrono::milliseconds(ECHO_CONTROL_EVERY_MS);
    Port7 r = echoConnect(c);
    if (r == PORT7_WAITS)
    {
        run->control[f].push_back(c);
        run->controls[f] = CONTROL_WAITS;
    }
    else if (r != PORT7_NOTHING)
    {
        run->controls[f] = CONTROL_ANSWERED;
    }
    else if (run->controls[f] == CONTROL_NONE)
    {
        run->controls[f] = CONTROL_SILENT;
    }
}

// What has come for the controls of a family, if anything.
static void controlLook(EchoRun *run, int f)
{
    for (EchoTo &c : run->control[f])
    {
        if (c.fd != BAD_SOCKET)
        {
            Port7 r = echoConnected(c);
            if (r == PORT7_ANSWERED || r == PORT7_ROUTER)
            {
                run->controls[f] = CONTROL_ANSWERED;
            }
        }
    }
}

// The last way: a connection to port 7. true: answered already, and by the
// host for certain.
static bool echoTcp(EchoRun *run, EchoTo &a)
{
    echoClose(a);
    a.state = ECHO_CANNOT;
#ifdef _WIN32
    a.err = WSAEACCES;
#else
    a.err = EACCES;
#endif
    bool own = echoOwn(a);
    int f = a.v6() ? 1 : 0;
    if (!own && run->controls[f] == CONTROL_NONE)
    {
        controlAsk(run, f);
    }
    Port7 r = echoConnect(a);
    if (r == PORT7_ANSWERED && own)
    {
        return true;
    }
    if (r == PORT7_ANSWERED || r == PORT7_WAITS)
    {
        a.state = r == PORT7_ANSWERED ? ECHO_HEARD : ECHO_TCP;
        a.heard = Clock::now();
    }
    a.byOther = r == PORT7_ROUTER;
    return false;
}

#ifndef _WIN32

static unsigned short echoChecksum(const unsigned char *p, size_t n)
{
    unsigned long sum = 0;
    for (size_t i = 0; i + 1 < n; i += 2)
    {
        sum += (unsigned long)(p[i] << 8 | p[i + 1]);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xffff) + (sum >> 16);
    }
    return (unsigned short)~sum;
}

// Our own echo. An error of the way's passes (another goes in a second); one
// that says that the program may not is the address's.
static void echoSend(EchoRun *run, EchoTo &a)
{
    unsigned char p[8 + ECHO_TOKEN];
    memset(p, 0, 8);
    p[0] = a.v6() ? 128 : 8;
    p[4] = (unsigned char)(a.id >> 8);
    p[5] = (unsigned char)a.id;
    a.seq++;
    p[6] = (unsigned char)(a.seq >> 8);
    p[7] = (unsigned char)a.seq;
    memcpy(p + 8, run->token, ECHO_TOKEN);
    if (!a.v6())                            // ICMPv6's: the system's
    {
        unsigned short sum = echoChecksum(p, sizeof(p));
        p[2] = (unsigned char)(sum >> 8);
        p[3] = (unsigned char)sum;
    }
    if (sendto(a.fd, (const char *)p, sizeof(p), SEND_FLAGS, (struct sockaddr *)&a.to, a.len) < 0)
    {
        int e = lastError();
        if (e == EACCES || e == EPERM)
        {
            echoClose(a);
            a.state = ECHO_CANNOT;
            a.err = e;
        }
    }
}

// What has arrived: true, the address's answer to an echo of ours.
static bool echoReceive(EchoRun *run, EchoTo &a)
{
    unsigned char buf[2048];
    for (int i = 0; i < 1000; i++)
    {
        struct sockaddr_storage from;
        socklen_type len = sizeof(from);
        memset(&from, 0, sizeof(from));
        long n = (long)recvfrom(a.fd, (char *)buf, sizeof(buf), 0, (struct sockaddr *)&from, &len);
        if (n < 0)
        {
            if (interrupted(lastError()))
            {
                continue;
            }
            return false;
        }
        const unsigned char *p = buf;
        // IPv4: a raw socket, and macOS's other one, give the IP header
        // (an ICMP echo's first byte, 0 or 8, cannot be its)
        if (!a.v6() && n >= 20 && (p[0] >> 4) == 4)
        {
            long header = (p[0] & 15) * 4;
            if (n < header)
            {
                continue;
            }
            p += header;
            n -= header;
        }
        if (n < (long)(8 + ECHO_TOKEN) || p[0] != (a.v6() ? 129 : 0) || p[1] != 0 || from.ss_family != a.to.ss_family)
        {
            continue;
        }
        bool same = a.v6()
            ? memcmp(&((struct sockaddr_in6 *)&from)->sin6_addr, &((struct sockaddr_in6 *)&a.to)->sin6_addr, 16) == 0
            : ((struct sockaddr_in *)&from)->sin_addr.s_addr == ((struct sockaddr_in *)&a.to)->sin_addr.s_addr;
        // The id is not looked at: Linux puts its own in it. The data, which
        // is random, and the sequence number say that the echo was ours.
        unsigned seq = (unsigned)(p[6] << 8 | p[7]);
        if (same && seq >= 1 && seq <= a.seq && memcmp(p + 8, run->token, ECHO_TOKEN) == 0)
        {
            return true;
        }
    }
    return false;
}

// Whether the system knows a way to the address (a UDP socket connected:
// nothing is sent).
static bool echoHasWay(const EchoTo &a)
{
    sock_t fd = socket(a.to.ss_family, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == BAD_SOCKET)
    {
        return !echoNoWay(lastError());
    }
    struct sockaddr_storage to = a.to;
    ((struct sockaddr_in *)&to)->sin_port = htons(7);
    bool way = connect(fd, (struct sockaddr *)&to, a.len) == 0 || !echoNoWay(lastError());
    closesock(fd);
    return way;
}
#endif

// The first way that an address can be asked. true: answered already.
static bool echoBegin(EchoRun *run, EchoTo &a)
{
    a.next = Clock::now();
#ifdef _WIN32
    if (echoTest() != 0)
    {
        return echoTcp(run, a);
    }
    a.win = std::make_shared<WinEcho>();
    a.win->to = a.to;
    a.win->deadline = run->deadline;
    a.state = ECHO_ICMP;
    keepLibraryLoaded();
    try
    {
        std::thread(winEchoThread, a.win).detach();
    }
    catch (...)
    {
        return echoTcp(run, a);
    }
    return false;
#else
    if (!echoHasWay(a))
    {
        a.state = ECHO_NO;
        return false;
    }
    if (echoTest() == 0)
    {
        int protocol = a.v6() ? (int)IPPROTO_ICMPV6 : (int)IPPROTO_ICMP;
  #if defined(__linux__) || defined(__APPLE__)
        a.fd = socket(a.to.ss_family, SOCK_DGRAM, protocol);
  #endif
        if (a.fd == BAD_SOCKET)
        {
            a.fd = socket(a.to.ss_family, SOCK_RAW, protocol);
        }
        if (a.fd != BAD_SOCKET)
        {
            prepareSocket(a.fd);
            setBlocking(a.fd, false);
            a.state = ECHO_ICMP;
            return false;
        }
    }
    int f = a.v6() ? 1 : 0;
    if (run->ping[f].empty())
    {
        run->ping[f] = pingPath(a.v6());
    }
    if (!run->ping[f].empty() && run->checked[f] != 2)
    {
        if (run->check[f] <= 0 && run->checked[f] == 0)
        {
            run->check[f] = pingStart(run->ping[f], a.v6() ? "::1" : "127.0.0.1", a.v6());
            if (run->check[f] <= 0)
            {
                run->checked[f] = 2;
            }
        }
        if (run->checked[f] != 2)
        {
            a.state = ECHO_PING;
            return false;
        }
    }
    return echoTcp(run, a);
#endif
}

// nStart(addresses, timeout): the echoes begin. "OK", or an error.
RexxMethod2(RexxArrayObject, echo_start, RexxArrayObject, addresses, double, timeout)
{
    std::unique_ptr<EchoRun> run(new EchoRun);
    run->deadline = deadlineFrom(timeout);
    if (!systemRandom(run->token, ECHO_TOKEN))
    {
        return errorArray(context, "the system gives no random numbers", "EIO", 0, "", "SOCKET");
    }
    size_t n = context->ArrayItems(addresses);
    for (size_t i = 1; i <= n; i++)
    {
        EchoTo a;
        a.text = context->ObjectToStringValue(context->ArrayAt(addresses, i));
        struct addrinfo hints;
        memset(&hints, 0, sizeof(hints));
        hints.ai_flags = AI_NUMERICHOST;
        hints.ai_socktype = SOCK_DGRAM;
        struct addrinfo *ai = nullptr;
        if (getaddrinfo(a.text.c_str(), nullptr, &hints, &ai) != 0 || ai == nullptr)
        {
            continue;                       // resolve gave it: it is one
        }
        memset(&a.to, 0, sizeof(a.to));
        memcpy(&a.to, ai->ai_addr, ai->ai_addrlen);
        a.len = (socklen_type)ai->ai_addrlen;
        freeaddrinfo(ai);
#ifndef _WIN32
        a.id = (unsigned short)random();
#endif
        run->all.push_back(a);
    }
    context->SetObjectVariable("CSELF", context->NewPointer(run.release()));
    return statusResult(context, "OK");
}

// nWait(): up to a slice of the wait. "YES", an address has answered; "NO",
// none has and the time is over (or there is no way to any); "AGAIN"; an
// error, when none has and some could not be asked.
RexxMethod1(RexxArrayObject, echo_wait, CSELF, cself)
{
    EchoRun *run = (EchoRun *)cself;
    if (run == nullptr)
    {
        return closedResult(context);
    }
    Clock::time_point slice = Clock::now() + std::chrono::milliseconds(SLICE_MS);
    for (;;)
    {
        Clock::time_point now = Clock::now();
        bool over = now >= run->deadline;
        std::vector<struct pollfd> p;
        bool busy = false;                  // an address may still answer
        bool children = false;
#ifndef _WIN32
        for (int f = 0; f < 2; f++)
        {
            if (run->check[f] > 0)
            {
                int ended = pingEnded(run->check[f]);
                if (ended != 0)
                {
                    run->check[f] = -1;
                    run->checked[f] = ended;
                }
            }
        }
#endif
        for (EchoTo &a : run->all)
        {
            if (a.state == ECHO_CANNOT && a.err == 0)       // not begun
            {
                if (echoBegin(run, a))
                {
                    return statusResult(context, "YES");
                }
            }
            if (a.state == ECHO_ICMP)
            {
#ifdef _WIN32
                bool no, cannot;
                {
                    std::lock_guard<std::mutex> guard(a.win->mu);
                    if (a.win->yes)
                    {
                        return statusResult(context, "YES");
                    }
                    no = a.win->no;
                    cannot = a.win->cannot;
                }
                if (no)
                {
                    a.state = ECHO_NO;
                }
                else if (cannot && echoTcp(run, a))
                {
                    return statusResult(context, "YES");
                }
                children = true;            // a short wait: nothing to poll
#else
                if (echoReceive(run, a))
                {
                    return statusResult(context, "YES");
                }
                if (now >= a.next && !over)
                {
                    a.next = now + std::chrono::milliseconds(ECHO_EVERY_MS);
                    echoSend(run, a);
                }
#endif
            }
#ifndef _WIN32
            if (a.state == ECHO_PING)
            {
                int f = a.v6() ? 1 : 0;
                for (size_t i = 0; i < a.pings.size(); )
                {
                    int ended = pingEnded(a.pings[i]);
                    if (ended == 1)
                    {
                        a.pings.erase(a.pings.begin() + i);
                        return statusResult(context, "YES");
                    }
                    if (ended == 2)
                    {
                        a.pings.erase(a.pings.begin() + i);
                        continue;
                    }
                    i++;
                }
                if (run->checked[f] == 2)
                {
                    if (echoTcp(run, a))         // this ping cannot send
                    {
                        return statusResult(context, "YES");
                    }
                }
                else
                {
                    children = true;
                    // at most three at once, each of which waits for some
                    // ten seconds: a late answer counts too
                    if (now >= a.next && !over && a.pings.size() < 3)
                    {
                        a.next = now + std::chrono::milliseconds(ECHO_EVERY_MS);
                        pid_t child = pingStart(run->ping[f], a.text, a.v6());
                        if (child > 0)
                        {
                            a.pings.push_back(child);
                        }
                    }
                }
            }
#endif
            if (a.state == ECHO_TCP)
            {
                Port7 r = echoConnected(a);
                if (r == PORT7_ANSWERED)
                {
                    if (echoOwn(a))
                    {
                        return statusResult(context, "YES");
                    }
                    a.state = ECHO_HEARD;
                    a.heard = Clock::now();
                }
                else if (r != PORT7_WAITS)
                {
                    a.state = ECHO_CANNOT;  // silence, or a router's word
                    a.byOther = r == PORT7_ROUTER;
                }
            }
        }
        // The controls after the hosts: what has come for a host is believed
        // only if, by then, nothing has come for nobody.
        for (int f = 0; f < 2; f++)
        {
            controlLook(run, f);
            for (const EchoTo &a : run->all)
            {
                if (a.state == ECHO_HEARD && (a.v6() ? 1 : 0) == f && run->controls[f] == CONTROL_WAITS
                    && now >= run->controlNext[f] && !over)
                {
                    controlAsk(run, f);
                }
            }
        }
        for (EchoTo &a : run->all)
        {
            ControlState control = run->controls[a.v6() ? 1 : 0];
            if ((a.state == ECHO_TCP || a.state == ECHO_HEARD) && control == CONTROL_ANSWERED && !echoOwn(a))
            {
                echoClose(a);
                a.state = ECHO_CANNOT;
                a.byOther = true;
            }
            if (a.state == ECHO_HEARD
                && (over || control == CONTROL_SILENT || now >= a.heard + std::chrono::milliseconds(ECHO_CONTROL_MS)))
            {
                return statusResult(context, "YES");
            }
            if (a.state != ECHO_NO && a.state != ECHO_CANNOT)
            {
                busy = true;
            }
            if (a.fd != BAD_SOCKET)
            {
                struct pollfd one;
                one.fd = a.fd;
                one.events = a.state == ECHO_TCP ? POLLOUT : POLLIN;
                one.revents = 0;
                p.push_back(one);
            }
        }
        for (const std::vector<EchoTo> &family : run->control)
        {
            for (const EchoTo &c : family)
            {
                if (c.fd != BAD_SOCKET)
                {
                    struct pollfd one;
                    one.fd = c.fd;
                    one.events = POLLOUT;
                    one.revents = 0;
                    p.push_back(one);
                }
            }
        }
        if (over || !busy)
        {
            // Nobody answered: "no" only if every address was asked.
            for (EchoTo &a : run->all)
            {
                bool unknown = a.state == ECHO_CANNOT || a.state == ECHO_TCP;
#ifndef _WIN32
                unknown = unknown || (a.state == ECHO_PING && run->checked[a.v6() ? 1 : 0] != 1);
#endif
                if (unknown)
                {
#ifdef _WIN32
                    int e = a.err != 0 ? a.err : WSAEACCES;
#else
                    int e = a.err != 0 ? a.err : EACCES;
#endif
                    return errorArray(context, "cannot send an echo here: "
                                      + (a.byOther ? "port 7's answers here come from the network, not from the host"
                                                   : errorText(e)), errInfo(e).name, e,
                                      systemText(e), "SOCKET");
                }
            }
            return statusResult(context, "NO");
        }
        if (now >= slice)
        {
            return statusResult(context, "AGAIN");
        }
        Clock::time_point until = run->deadline < slice ? run->deadline : slice;
        for (EchoTo &a : run->all)
        {
            Clock::time_point then = until;
            if (a.state == ECHO_HEARD)
            {
                then = std::min(a.heard + std::chrono::milliseconds(ECHO_CONTROL_MS),
                                std::max(run->controlNext[a.v6() ? 1 : 0], now));
            }
#ifndef _WIN32
            else if (a.state == ECHO_ICMP)
            {
                then = a.next;
            }
#endif
            until = then < until ? then : until;
        }
        int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(until - now).count() + 1;
        if (children && ms > 5)
        {
            ms = 5;                         // a child's end, a thread's word
        }
        if (p.empty())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            continue;
        }
        pollsock(p.data(), (unsigned)p.size(), ms);         // what came is looked at above
    }
}

// nEnd: the echoes end, and their sockets and children with them.
RexxMethod1(int, echo_end, CSELF, cself)
{
    EchoRun *run = (EchoRun *)cself;
    if (run != nullptr)
    {
        context->SetObjectVariable("CSELF", context->NewPointer(nullptr));
        delete run;
    }
    return 0;
}

static RexxMethodEntry oosockets_methods[] =
{
    REXX_METHOD(socket_connect,  socket_connect),
    REXX_METHOD(socket_hostname, socket_hostname),
    REXX_METHOD(socket_canonname, socket_canonname),
    REXX_METHOD(socket_interfaces, socket_interfaces),
    REXX_METHOD(socket_local_addresses, socket_local_addresses),
    REXX_METHOD(socket_local_host_name, socket_local_host_name),
    REXX_METHOD(network_dns_setup, network_dns_setup),
    REXX_METHOD(network_to_ascii, network_to_ascii),
    REXX_METHOD(network_system_proxy, network_system_proxy),
    REXX_METHOD(network_to_unicode, network_to_unicode),
    REXX_METHOD(socket_connect_more, socket_connect_more),
    REXX_METHOD(socket_tls_more, socket_tls_more),
    REXX_METHOD(socket_adopt,    socket_adopt),
    REXX_METHOD(unix_connect,    unix_connect),
    REXX_METHOD(unix_connect_more, unix_connect_more),
    REXX_METHOD(unix_drop,       unix_drop),
    REXX_METHOD(unix_listen,     unix_listen),
    REXX_METHOD(unix_peer,       unix_peer),
    REXX_METHOD(unix_user_name,  unix_user_name),
    REXX_METHOD(unix_pair,       unix_pair),
    REXX_METHOD(unix_dgram_open, unix_dgram_open),
    REXX_METHOD(unix_dgram_send, unix_dgram_send),
    REXX_METHOD(unix_dgram_connect, unix_dgram_connect),
    REXX_METHOD(unix_dgram_disconnect, unix_dgram_disconnect),
    REXX_METHOD(server_adopt,    server_adopt),
    REXX_METHOD(sock_adopt_handle, sock_adopt_handle),
    REXX_METHOD(sock_handles,    sock_handles),
    REXX_METHOD(sock_detach,     sock_detach),
    REXX_METHOD(socket_send_urgent, socket_send_urgent),
    REXX_METHOD(socket_read_urgent, socket_read_urgent),
    REXX_METHOD(socket_at_mark,  socket_at_mark),
    REXX_METHOD(socket_urgent_inline, socket_urgent_inline),
    REXX_METHOD(dtls_handles,    dtls_handles),
    REXX_METHOD(socket_recv,     socket_recv),
    REXX_METHOD(socket_peek,     socket_peek),
    REXX_METHOD(socket_send,     socket_send),
    REXX_METHOD(socket_shutdown, socket_shutdown),
    REXX_METHOD(socket_nodelay,  socket_nodelay),
    REXX_METHOD(socket_keepalive, socket_keepalive),
    REXX_METHOD(socket_keep_option, socket_keep_option),
    REXX_METHOD(socket_linger_wait, socket_linger_wait),
    REXX_METHOD(socket_abort,    socket_abort),
    REXX_METHOD(sock_buffer_size, sock_buffer_size),
    REXX_METHOD(sock_option,     sock_option),
    REXX_METHOD(socket_options,  socket_options),
    REXX_METHOD(tls_openssl_version, tls_openssl_version),
    REXX_METHOD(socket_resolve,  socket_resolve),
    REXX_METHOD(sockets_poll,    sockets_poll),
    REXX_METHOD(echo_start,      echo_start),
    REXX_METHOD(echo_wait,       echo_wait),
    REXX_METHOD(echo_end,        echo_end),
    REXX_METHOD(sock_close,      sock_close),
    REXX_METHOD(sock_free,       sock_free),
    REXX_METHOD(sock_address,    sock_address),
    REXX_METHOD(server_listen,   server_listen),
    REXX_METHOD(server_accept,   server_accept),
    REXX_METHOD(server_through,  server_through),
    REXX_METHOD(socket_relay,    socket_relay),
    REXX_METHOD(udp_adopt_relay, udp_adopt_relay),
    REXX_METHOD(server_serve_tls, server_serve_tls),
    REXX_METHOD(socket_starttls, socket_starttls),
    REXX_METHOD(socket_through_tls, socket_through_tls),
    REXX_METHOD(socket_held, socket_held),
    REXX_METHOD(socket_revocation_fetched, socket_revocation_fetched),
    REXX_METHOD(tls_clear_revocation_cache, tls_clear_revocation_cache),
    REXX_METHOD(tls_clear_sessions, tls_clear_sessions),
    REXX_METHOD(socket_session_good, socket_session_good),
    REXX_METHOD(socket_resumed, socket_resumed),
    REXX_METHOD(dtls_session_good, dtls_session_good),
    REXX_METHOD(dtls_resumed, dtls_resumed),
    REXX_METHOD(socket_starttls_server, socket_starttls_server),
    REXX_METHOD(socket_tlsinfo,  socket_tlsinfo),
    REXX_METHOD(socket_peer_certificates, socket_peer_certificates),
    REXX_METHOD(socket_accepted_issuers, socket_accepted_issuers),
    REXX_METHOD(tls_sha256,      tls_sha256),
    REXX_METHOD(proxy_digest,    proxy_digest),
    REXX_METHOD(proxy_logon_start, proxy_logon_start),
    REXX_METHOD(proxy_logon_step, proxy_logon_step),
    REXX_METHOD(proxy_logon_end, proxy_logon_end),
    REXX_METHOD(proxy_logon_wrap, proxy_logon_wrap),
    REXX_METHOD(proxy_logon_unwrap, proxy_logon_unwrap),
    REXX_METHOD(socket_through_messages, socket_through_messages),
    REXX_METHOD(gate_leave_write, gate_leave_write),
    REXX_METHOD(gate_leave_read, gate_leave_read),
    REXX_METHOD(proxy_random_hex, proxy_random_hex),
    REXX_METHOD(tls_short_lived, tls_short_lived),
    REXX_METHOD(tls_store_problem, tls_store_problem),
    REXX_METHOD(socket_stapled,  socket_stapled),
    REXX_METHOD(tls_digest,      tls_digest),
    REXX_METHOD(dtls_stapled,    dtls_stapled),
    REXX_METHOD(server_tls,      server_tls),
    REXX_METHOD(crl_parse,       crl_parse),
    REXX_METHOD(dtls_server_renew, dtls_server_renew),
    REXX_METHOD(crl_entry,       crl_entry),
    REXX_METHOD(crl_count,       crl_count),
    REXX_METHOD(crl_signer,      crl_signer),
    REXX_METHOD(crl_free,        crl_free),
    REXX_METHOD(tls_check_identity, tls_check_identity),
    REXX_METHOD(tls_ocsp_for,    tls_ocsp_for),
    REXX_METHOD(tls_staple_check, tls_staple_check),
    REXX_METHOD(tls_load_certificates, tls_load_certificates),
    REXX_METHOD(udp_open,        udp_open),
    REXX_METHOD(udp_connect,     udp_connect),
    REXX_METHOD(udp_disconnect,     udp_disconnect),
    REXX_METHOD(udp_send,        udp_send),
    REXX_METHOD(udp_receive,     udp_receive),
    REXX_METHOD(udp_peek,        udp_peek),
    REXX_METHOD(udp_available,   udp_available),
    REXX_METHOD(udp_broadcast,   udp_broadcast),
    REXX_METHOD(raw_open,        raw_open),
    REXX_METHOD(raw_adopt_handle, raw_adopt_handle),
    REXX_METHOD(raw_info,        raw_info),
    REXX_METHOD(raw_header,      raw_header),
    REXX_METHOD(raw_connect,     raw_connect),
    REXX_METHOD(raw_disconnect,  raw_disconnect),
    REXX_METHOD(raw_send,        raw_send),
    REXX_METHOD(raw_receive,     raw_receive),
    REXX_METHOD(raw_available,   raw_available),
    REXX_METHOD(mcast_group,     mcast_group),
    REXX_METHOD(mcast_option,    mcast_option),
    REXX_METHOD(dtls_connect,    dtls_connect),
    REXX_METHOD(dtls_more,       dtls_more),
    REXX_METHOD(dtls_revocation_fetched, dtls_revocation_fetched),
    REXX_METHOD(dtls_listen,     dtls_listen),
    REXX_METHOD(dtls_accept,     dtls_accept),
    REXX_METHOD(dtls_adopt,      dtls_adopt),
    REXX_METHOD(dtls_send,       dtls_send),
    REXX_METHOD(dtls_receive,    dtls_receive),
    REXX_METHOD(dtls_peek,       dtls_peek),
    REXX_METHOD(dtls_info,       dtls_info),
    REXX_METHOD(dtls_peer_certificates, dtls_peer_certificates),
    REXX_METHOD(dtls_accepted_issuers, dtls_accepted_issuers),
    REXX_METHOD(dtls_handshake,  dtls_handshake),
    REXX_METHOD(dtls_address,    dtls_address),
    REXX_METHOD(dtls_option,     dtls_option),
    REXX_METHOD(dtls_buffer_size, dtls_buffer_size),
    REXX_METHOD(dtls_close,      dtls_close),
    REXX_METHOD(dtls_free,       dtls_free),
    REXX_LAST_METHOD()
};

#ifndef OOSOCKETS_VERSION
  #define OOSOCKETS_VERSION "0.0.0"        // CMakeLists.txt's project version
#endif

// testSwitches (for the tests: ::routine ... external "LIBRARY oosockets
// oosockets_test_switches"): whether this build reads the tests' switches
// (OOSOCKETS_TEST_*: see testMs).
RexxRoutine0(logical_t, oosockets_test_switches)
{
#ifdef OOSOCKETS_TEST_SWITCHES
    return 1;
#else
    return 0;
#endif
}

// stapleTestRefresh (oosockets.cls): the seconds until a response a server
// fetches to staple is fetched again (OOSOCKETS_TEST_STAPLE_REFRESH, whole
// seconds, 1 to 60, for the tests); .nil if not set, and always in a build
// without the tests' switches (Rony's F1).
RexxRoutine0(RexxObjectPtr, oosockets_test_staple_refresh)
{
#ifdef OOSOCKETS_TEST_SWITCHES
    int ms = testMs("OOSOCKETS_TEST_STAPLE_REFRESH");    // the variable is in seconds
    if (ms > 0 && ms <= 60)
    {
        return context->WholeNumber(ms);
    }
#endif
    return context->Nil();
}

// stapleTestUnchecked (oosockets.cls): whether a response given to staple
// is taken unchecked (OOSOCKETS_TEST_STAPLE_UNCHECKED a positive number,
// read as the other switches are, also on Windows, for the tests);
// false in a build without the tests' switches (Rony's F1).
RexxRoutine0(logical_t, oosockets_test_staple_unchecked)
{
#ifdef OOSOCKETS_TEST_SWITCHES
    return testMs("OOSOCKETS_TEST_STAPLE_UNCHECKED") > 0;   // a positive number: on
#else
    return false;
#endif
}

static RexxRoutineEntry oosockets_routines[] =
{
    REXX_TYPED_ROUTINE(oosockets_test_staple_unchecked, oosockets_test_staple_unchecked),
    REXX_TYPED_ROUTINE(oosockets_test_switches, oosockets_test_switches),
    REXX_TYPED_ROUTINE(oosockets_test_staple_refresh, oosockets_test_staple_refresh),
    REXX_LAST_ROUTINE()
};

static RexxPackageEntry oosockets_package_entry =
{
    STANDARD_PACKAGE_HEADER
    REXX_INTERPRETER_5_0_0,
    "oosockets",
    OOSOCKETS_VERSION,
    oosocketsLoader,
    nullptr,
    oosockets_routines,
    oosockets_methods
};

OOREXX_GET_PACKAGE(oosockets);
