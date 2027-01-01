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

/* oosockets.cls: TCP and UDP sockets for ooRexx, IPv4 and IPv6, with TLS.

   s = .TCPSocket~new("localhost", 8888)   -- connects: IPv6 or IPv4
   s~lineOut("Hello")                      -- a socket is a Rexx stream
   say s~lineIn
   s~close

   srv = .TCPServerSocket~new(8888)        -- every address, IPv6 and IPv4
   client = srv~accept                     -- waits; returns a .TCPSocket

   Failing to connect (or to listen) is a SYNTAX condition, 48.3:
     "Socket error: connection refused (localhost, port 8888)".
   Once connected, the end of the connection, a timeout or an error is
   NOTREADY, as for any stream.

   Writes go out when written, unless s~bufferOutput = .true; then they
   are kept until the buffer fills, flush, close, or a read that has to
   wait (so a request is never left in the buffer while its reply is
   awaited).

   s = .TLSSocket~new("www.example.com", 443)   -- certificate verified
   srv = .TLSServerSocket~new(9999, .TLSOptions~new~~certificate("srv.p12", "pw"))

   u = .UDPSocket~new                      -- UDP: datagrams, not a stream
   u~send("ping", "localhost", 5000)
   d = u~receive                           -- a .Datagram: data, address, port

   .Network has the lookups (resolve, hostName...), this machine's
   interfaces, and select, which waits on sockets of any of the classes.
   .SocketLoop serves many sockets in one activity, with a message for each
   that has something to do.
   .URL takes a URL apart: scheme, host, port, path...

   s = .TLSSocket~viaProxy(.Network~proxyFor(host), host, 443)
                                           -- through a proxy, if there is one

   Strings are bytes, and so is the network: nothing is converted.      */

::requires "oosockets" LIBRARY

/* HALT (Ctrl-C). The methods that wait for the network trap HALT and pass
   it on to their caller ("halted: raise propagate"), so that it reaches
   the program at the line that called them, and its own SIGNAL ON HALT
   catches it: without that, a HALT raised inside a method of this package
   would end the program from there, past the program's own trap.      */


/*============================================================================*/
/* TCPSocket: a connected TCP socket, either end                              */
/*============================================================================*/

::class TCPSocket public subclass InputOutputStream inherit SocketOutput OptionsByName ReadGate

/* ---- the native layer (oosockets.cpp) ---------------------------------- */
::method nConnect  private external "LIBRARY oosockets socket_connect"
::method nConnectMore private external "LIBRARY oosockets socket_connect_more"
::method nTLSMore  private external "LIBRARY oosockets socket_tls_more"
::method nRevocationFetched private external "LIBRARY oosockets socket_revocation_fetched"
::method nAdopt    private external "LIBRARY oosockets socket_adopt"
::method nRecv     private unguarded external "LIBRARY oosockets socket_recv"
::method nPeek     private unguarded external "LIBRARY oosockets socket_peek"
::method nSend     private unguarded external "LIBRARY oosockets socket_send"
::method nShutdown private unguarded external "LIBRARY oosockets socket_shutdown"
::method nNoDelay  private unguarded external "LIBRARY oosockets socket_nodelay"
::method nKeepAlive private unguarded external "LIBRARY oosockets socket_keepalive"
::method nKeepOption private unguarded external "LIBRARY oosockets socket_keep_option"
::method nLingerWait private unguarded external "LIBRARY oosockets socket_linger_wait"
::method nAbort    private unguarded external "LIBRARY oosockets socket_abort"
::method nBufferSize private unguarded external "LIBRARY oosockets sock_buffer_size"
::method nOption    private unguarded external "LIBRARY oosockets sock_option"
::method optionWho  private unguarded
  return "TCPSocket"
::method nClose    private unguarded external "LIBRARY oosockets sock_close"
::method nFree     private external "LIBRARY oosockets sock_free"
::method nAddress  private unguarded external "LIBRARY oosockets sock_address"
::method nStartTLS private external "LIBRARY oosockets socket_starttls"
::method nStartTLSServer private external "LIBRARY oosockets socket_starttls_server"
::method nThroughTLS private external "LIBRARY oosockets socket_through_tls"
::method nThroughMessages private external "LIBRARY oosockets socket_through_messages"
::method nHeld private unguarded external "LIBRARY oosockets socket_held"
::method nTLSInfo  private unguarded external "LIBRARY oosockets socket_tlsinfo"
::method nPeerCertificates private unguarded external "LIBRARY oosockets socket_peer_certificates"
::method nSessionGood private unguarded external "LIBRARY oosockets socket_session_good"
::method nResumed private unguarded external "LIBRARY oosockets socket_resumed"
::method nStapled private unguarded external "LIBRARY oosockets socket_stapled"
::method nAcceptedIssuers private unguarded external "LIBRARY oosockets socket_accepted_issuers"
::method nHandles  private unguarded external "LIBRARY oosockets sock_handles"
::method nDetach   private unguarded external "LIBRARY oosockets sock_detach"
::method nAdoptHandle class private external "LIBRARY oosockets sock_adopt_handle"
::method nSendUrgent private unguarded external "LIBRARY oosockets socket_send_urgent"
::method nReadUrgent private unguarded external "LIBRARY oosockets socket_read_urgent"
::method nAtMark     private unguarded external "LIBRARY oosockets socket_at_mark"
::method nUrgentInline private unguarded external "LIBRARY oosockets socket_urgent_inline"

/* ---- class methods ------------------------------------------------------ */

/** A StringTable of every name option knows, the same on every system
    (see OptionsByName, below), with the value the option of a new TCPSocket
    has on this system; .nil for an option this system has not (as it is
    configured), and where no value is known (SO_ERROR; TCP_KEEPIDLE on a
    Windows that sets it and cannot read it). A new table at every call.
    Every socket class has its own, with the values of a new socket of its
    kind. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("TCP", "IPv4")
  all["SO_ERROR"] = .nil
  all["SO_KEEPALIVE"] = 0
  all["SO_LINGER"] = "0 0"
  all["SO_RCVTIMEO"] = 0
  all["SO_REUSEADDR"] = 0
  all["SO_REUSEPORT"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_TYPE"] = "STREAM"
  all["TCP_NODELAY"] = 0
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

/* ---- making one --------------------------------------------------------- */

/** viaProxy(proxy, host, port [, connectTimeout [, proxyOptions]]) (class
    method, P19): a TCPSocket connected to host and port through a proxy: its
    URL, a string or a URL, "http://[user:password@]proxy:port" (HTTP's
    CONNECT), "https://..." (the same, over TLS to the proxy, whose
    certificate is checked: with proxyOptions, a TLSOptions, or as the system
    says; what goes to the host is in clear for the proxy, so secure is
    .false),
    "socks5://..." (SOCKS5; the name is looked up here) or "socks5h://..."
    (the proxy looks it up), "socks4://..." and "socks4a://..." the same with
    SOCKS4, which has a user but no password; .nil, no proxy: as new.
    Network~proxyFor says which. Or an Array of them, .nil a direct
    connection (Network~proxiesFor's): tried in turn, the next only when one
    cannot be reached. connectTimeout is for it all. What fails is 48.3; when it was the
    proxy that refused, additional[5] is "PROXY". remoteAddress is the
    proxy's. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, host, port, connectTimeout = .nil, proxyOptions = .nil
  call checkProxyOptions proxyOptions
  if proxy == .nil then return self~new(host, port, connectTimeout)
  if proxy~isA(.Array) then return self~viaEach(proxy, host, port, connectTimeout, .nil, proxyOptions)
  return self~new(.ProxyRoute~new(proxy, host, port, connectTimeout, 48.3, proxyOptions))
halted:
  raise propagate

-- viaProxy with an Array of proxies (Network~proxiesFor's): tried in turn,
-- .nil a direct connection; the next only when one cannot be reached (no
-- connection to the proxy, or to the host directly), not when a proxy
-- refuses; a TLS connection to a proxy that fails is one that cannot be
-- reached, as in the browsers. All in connectTimeout. options: a TLSSocket's,
-- or .nil; proxyOptions, those of the TLS to a proxy, or .nil.
::method viaEach class private unguarded
  signal on halt name halted
  use arg list, host, port, connectTimeout, options, proxyOptions
  tls = self~isSubclassOf(.TLSSocket) | self == .TLSSocket
  if list~items == 0 then raise syntax 88.917 array("proxy", "must be .nil, a proxy's URL or an Array of them; found an empty Array")
  timeout = checkTimeout(connectTimeout, "viaProxy", "connectTimeout")
  started = .DateTime~new
  -- what is wrong in any of them, before connecting to the first; those that
  -- cannot give Network~proxyProtection's protection are passed over
  use = .array~new; open = .nil
  do i = 1 to list~last
    if list[i] == .nil then do
      use~append(.nil)
      iterate
    end
    do
      x = .ProxyRoute~new(list[i], host, port, .nil)
      use~append(list[i])
    catch c = syntax
      if notProtected(c) then do
        open = c
        iterate
      end
      if c~code == 88.917, c~additional[1] == "proxy" then
        raise syntax 88.917 array("proxy", "item" i c~additional[2])
      raise syntax (c~code) additional (c~additional)
    end
  end
  if use~items == 0 then do
    if tls then raise syntax 48.4 additional (open~additional)
    raise syntax 48.3 additional (open~additional)
  end
  list = use; last = use~items
  do i = 1 to last
    left = timeout
    if timeout \== .nil then left = max(0.001, timeout - (.DateTime~new - started)~totalSeconds)
    p = list[i]
    do
      if p == .nil then do
        if tls then return self~new(host, port, options, left)
        return self~new(host, port, left)
      end
      if tls then return self~new(.ProxyRoute~new(p, host, port, left, 48.4, proxyOptions), options)
      return self~new(.ProxyRoute~new(p, host, port, left, 48.3, proxyOptions))
    catch c = syntax
      goOn = i < last & c~code~left(3) == "48."
      if goOn then do
        if p == .nil then goOn = wordPos(c~additional[5], "SOCKET NAME") > 0
        else goOn = c~additional[1]~startsWith("no connection to the proxy:") | -
                    c~additional[1]~startsWith("no TLS connection to the proxy:") | notProtected(c)
      end
      if timeout \== .nil, timeout - (.DateTime~new - started)~totalSeconds <= 0 then goOn = .false
      if \goOn then raise syntax (c~code) additional (c~additional)
    end
  end
halted:
  raise propagate

/** new(host, port [, connectTimeout [, localAddress [, localPort]]]):
    connects. port is a number, or a service name ("http"). connectTimeout
    in seconds (fractions allowed); without it, the system's. In place of
    host, an array (or another collection) of addresses or names: they are
    tried in the order given, and the first that answers is the connection.
    localAddress and localPort, the connection's own end: by default the
    system chooses both; with an address, only the host's addresses of its
    family are tried; with a port, one address at a time (each
    has its quarter of a second, the last one the time left). */
::method init
  expose buffer atEnd closed st desc name lineEnd readTimeout writeTimeout peerHost peerPort tls keepIdle keepInterval keepCount linger inputShut peerChain
  signal on halt name halted          -- to the caller: see "halted" below
  self~init:super
  buffer = ""; atEnd = .false; closed = .false; inputShut = .false
  peerChain = .nil
  keepIdle = .nil; keepInterval = .nil; keepCount = .nil; linger = .nil
  st = "READY"; desc = "READY:"
  lineEnd = "0d0a"x
  readTimeout = .nil; writeTimeout = .nil
  tls = .false

  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- from TCPServerSocket~accept
    use arg pointer, unixPath = .nil
    self~nAdopt(pointer)
    tls = self~nTLSInfo[4] == 1                -- from TLSServerSocket~accept
    if unixPath \== .nil then do                -- a UnixSocket (P16): known by its path
      peerHost = unixPath; peerPort = ""
      name = unixShown(unixPath)
      if name == "" then name = "a Unix domain socket without a path"   -- adopted (P13), a pair
      return
    end
    peerHost = self~remoteAddress; peerPort = self~remotePort
    name = hostAndPort(peerHost, peerPort)
    return
  end

  route = .nil; whom = ""
  if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route
    host = route~proxy~host; port = route~proxy~port; connectTimeout = route~timeLeft
    localAddress = ""; localPort = 0
    whom = "no connection to the proxy: "
  end
  else use strict arg host, port, connectTimeout = .nil, localAddress = "", localPort = 0
  -- In place of the host, a collection of addresses (or names): tried in
  -- the order given.
  addresses = .nil
  if host~isA(.Collection) then do
    addresses = itemsOf(host)
    if addresses~items == 0 then raise syntax 88.917 array("host", "must not be an empty collection")
    do i = 1 to addresses~items
      a = addresses[i]
      if a~isA(.String) then
        if a \== "", a~verify(" " || "09"x, "M") == 0 then iterate
      raise syntax 88.917 array("host", "item" i "must be an address or a name; found" a)
    end
    host = addresses~makeString("L", ", ")
  end
  host = host~string; port = port~string
  if host == "" then raise syntax 88.908 array("host")
  if port~dataType("W") then do
    if port < 0 | port > 65535 then
      raise syntax 88.907 array("port", 0, 65535, port)
    port = port + 0
  end
  else if port == "" then raise syntax 88.908 array("port")
  timeout = checkTimeout(connectTimeout, "TCPSocket~new", "connectTimeout")
  if timeout == .nil then timeout = -1
  -- The client's own end (P7): "" (or .nil) any address, 0 (or .nil) a
  -- port of the system's choice.
  localAddress = checkLocalAddress(localAddress)
  localPort = checkLocalPort(localPort)

  name = hostAndPort(host, port)
  peerHost = host; peerPort = port
  -- without a connectTimeout, the lookups have Network~lookupTimeout
  looking = .Network~lookupLeft
  if addresses == .nil then r = self~nConnect(host, port, timeout, 0, localAddress, localPort, looking)
  else r = self~nConnect(addresses~makeString("L", " "), port, timeout, 1, localAddress, localPort, looking)
  loop while r[1] == "AGAIN"                 -- see "HALT" in oosockets.cpp
    r = self~nConnectMore(r[2])
  end
  select
    when r[1] == "OK" then
      if addresses \== .nil then do           -- the one that answered
        peerHost = self~remoteAddress
        name = hostAndPort(peerHost, port)
      end
    when r[1] == "TIMEOUT" then
      raise syntax (errorCode(self)) additional (failureItems(whom"timed out (" || host || ", port" port")", "ETIMEDOUT", 0, "", "SOCKET"))
    otherwise
      raise syntax (errorCode(self)) additional (failureItems(whom || r[2] "(" || host || ", port" port")", r[3], r[4], r[5], r[6]))
  end
  if route \== .nil then do
    why = self~tlsToProxy(route)
    if why \== .nil then do
      self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
      raise syntax (errorCode(self)) additional (failureItems(why[1] "(" || host || ", port" port")", why[2], why[3], why[4], "PROXY"))
    end
    self~throughProxy(route)
  end
  return
halted:
  raise propagate

/* ---- through a proxy (P19) ----------------------------------------------- */

-- Connected to route's proxy: asks it for the connection to the host. If it
-- does not give it, the socket is closed and a SYNTAX condition raised.
::method throughProxy private
  expose closed st desc name peerHost peerPort readTimeout writeTimeout proxyTls
  signal on halt name halted
  use arg route
  select case route~proxy~scheme
    when "http", "https" then why = self~askHttpProxy(route)
    when "socks4", "socks4a" then why = self~askSocks4Proxy(route)
    otherwise why = self~askSocksProxy(route)
  end
  if why == .nil, route~command \== "CONNECT" then return   -- TCPServerSocket's, or UDPSocket's, from here on
  if why == .nil then do
    if route~proxy~scheme == "https" then do
      self~nThroughTLS                       -- the TLS made is the proxy's; the socket has none
      proxyTls = .true
    end
    peerHost = route~host; peerPort = route~port   -- startTLS's name, and the errors'
    name = hostAndPort(peerHost, peerPort)
    readTimeout = .nil; writeTimeout = .nil
    return
  end
  self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
  through = "through" hostAndPort(route~proxy~host, route~proxy~port)")"
  select
    when route~command == "BIND" then text = why[1] "(listening" through
    when route~port == 0 then text = why[1] "(datagrams" through
    otherwise text = why[1] "(" || route~host || ", port" route~port"," through
  end
  raise syntax (errorCode(self)) additional (failureItems(text, why[2], why[3], "", "PROXY"))
halted:
  raise propagate

-- The TLS handshake with an https:// proxy, just connected to: .nil (also
-- for another proxy, which has none), or an Array: why not, the error's name,
-- its number and the system's text. http/1.1 is what we speak to it.
::method tlsToProxy private
  expose proxyDers
  signal on halt name halted
  use arg route
  if route~proxy~scheme \== "https" then return .nil
  left = route~timeLeft
  if left == .nil then left = -1
  else left = max(0, left)
  options = route~options
  if options == .nil then options = .TLSOptions~new
  else options = options~copy
  options~protocols = .array~of("http/1.1")
  r = self~shakeHands(route~proxy~host, options, left, route~proxy~port)
  no = "no TLS connection to the proxy: "
  select case r[1]
    when "OK" then do
      presented = self~nPeerCertificates
      if \options~pinned(presented) then return .array~of(no"certificate is not one of those pinned", "", 0, "")
      proxyDers = presented[2]               -- for proxyCertificate
      self~nSessionGood
      return .nil
    end
    when "TIMEOUT" then return .array~of(no"timed out", "ETIMEDOUT", 0, "")
    otherwise return .array~of(no || r[2], r[3], r[4], r[5])
  end
halted:
  raise propagate

-- HTTP's CONNECT (RFC 9110, 9.3.6): .nil, or an Array: why not, the
-- error's name and its number (HTTP's). The first request goes without a
-- user or a password, and the next answers what the proxy asked for, with the
-- first of Negotiate (Kerberos, RFC 4559), Digest (RFC 7616), NTLM and Basic
-- (RFC 7617) that it offers and that can begin here: a password never goes
-- in clear to a proxy that takes anything better. Once an answer made with the
-- user's password has gone out and the proxy refuses it, no weaker one is
-- tried: an account may be locked after a few failures. The same connection,
-- if the proxy keeps it, else a new one.
::method askHttpProxy private
  signal on halt name halted
  use arg route
  why = self~askHttp(route)
  self~endLogon
  return why
halted:
  self~endLogon
  raise propagate

::method askHttp private
  expose logon
  signal on halt name halted
  use arg route
  crlf = "0D0A"x
  where = hostAndPort(route~host, route~port)
  user = route~proxy~user
  auth = ""; sent = ""; stale = .false; steps = 0; methods = .nil; troubles = ""; known = .true
  loop
    request = "CONNECT" where "HTTP/1.1" || crlf || "Host:" where || crlf
    if auth \== "" then request ||= "Proxy-Authorization:" auth || crlf
    why = self~tellProxy(route, request || crlf)
    if why \== .nil then return self~betweenSteps(why, sent, steps)
    a = self~hearHttpProxy(route)
    if a~isA(.Array) then return self~betweenSteps(a, sent, steps)
    code = a~code
    if code < 300 then do
      -- Kerberos' answer, if the proxy gives one (squid gives none)
      token = proxyToken(a~challenges, "Negotiate")
      if sent == "NEGOTIATE", token \== "" then do
        r = self~logonStep(route, token)
        if r[1] == "TIMEOUT" then return r[2]
        if r[1] == "NO" then return .array~of("the proxy did not prove who it is (Negotiate:" r[2]")", "EACCES", code)
      end
      return .nil
    end
    if code \== 407 & code \== 401 then leave
    names = ""
    do c over a~challenges
      names ||= " " || c[1]
    end
    auth = ""
    select
      when sent == "" then do                  -- the proxy asks: with what to answer it
        methods = proxyMethods(route, a~challenges)
        known = methods~items > 0 | knownChallenge(a~challenges)
        if methods~items == 0 then leave
      end
      -- a Digest nonce that has only run out: once more, with the new one
      when sent == "DIGEST" then do
        if stale then leave
        c = digestChallenge(a~challenges)
        if c == .nil then leave
        if c["stale"] == .nil then leave
        if c["stale"]~lower \== "true" then leave
        stale = .true
        methods = .array~of(.array~of("DIGEST", "Digest", c))
      end
      -- the next step of a method that has several
      when sent == "NTLM" | sent == "NEGOTIATE" then do
        token = proxyToken(a~challenges, scheme)
        if token == "" then do
          -- NTLM not even begun: nothing of the password has been sent
          if sent \== "NTLM" | steps > 1 then leave
          troubles ||= "; NTLM: the proxy did not go on with it"
          if methods~items == 0 then do
            sent = ""
            leave
          end
          a~keeps = .false                     -- squid takes no other method on this connection
        end
        else do
          if \more | steps == 5 then leave     -- it had all it needs, or none takes so many
          r = self~logonStep(route, token)
          if r[1] == "TIMEOUT" then return r[2]
          if r[1] == "NO" then return .array~of("the proxy's answer cannot be used ("scheme":" r[2]")", "EPROTO", code)
          if r[2] == "" then leave             -- nothing more to say, and refused
          if \a~keeps then return self~betweenSteps(.array~of("", "EOF", 0), sent, steps)
          auth = scheme encoded(r[2])
          more = r[1] == "MORE"
          steps += 1
        end
      end
      otherwise leave
    end
    -- what is left of the answer, or a new connection
    if a~keeps then why = self~leaveBody(route, a)
    else why = self~proxyAgain(route)
    if why \== .nil then return why
    -- the first method that can begin here
    loop while auth == "", methods~items > 0
      m = methods[1]; methods~delete(1)
      scheme = m[2]
      select case m[1]
        when "DIGEST" then auth = self~digestAnswer(route, m[3], where)
        when "BASIC" then do
          if \.Network~proxyBasic, route~proxy~scheme \== "https" then
            return .array~of("the proxy asks for the password as Basic, in clear, and Network~proxyBasic is .false:" (code a~reason)~strip || troubles, "EACCES", code)
          auth = "Basic" encoded(user":"route~password)
        end
        otherwise                              -- NEGOTIATE, NTLM
          self~startLogon(route, m[1])
          r = self~logonStep(route, "")
          if r[1] == "TIMEOUT" then return r[2]
          if r[1] == "NO", r[3] then           -- it counts as a failure there
            return .array~of("Kerberos did not accept the user and the password:" r[2], "EACCES", code)
          if r[1] \== "NO" then auth = scheme encoded(r[2])
          else if m[1] == "NTLM" then troubles ||= "; NTLM:" r[2]
          else troubles ||= "; Kerberos:" r[2]
          more = r[1] == "MORE"
          steps = 1
      end
      if auth \== "" then sent = m[1]
    end
    if auth == "" then do
      sent = ""
      leave
    end
  end
  answer = (code a~reason)~strip
  select
    when code == 401, sent \== "", user \== .nil then   -- tinyproxy's
      return .array~of("the proxy did not accept the user and the password:" answer || troubles, "EACCES", code)
    when code \== 407 & (code \== 401 | sent == "") then do
      select case code
        when 401, 403 then n = "EACCES"
        when 504      then n = "ETIMEDOUT"
        otherwise          n = "HTTP"
      end
      return .array~of("the proxy refused the connection:" answer, n, code)
    end
    when \known, names \== "" then do
      names = urlVisible(names~space(1, ","))
      return .array~of("the proxy asks for a kind of authentication that is not known here:" names~left(min(100, names~length)), "EACCES", code)
    end
    when user == .nil, sent \== "" then
      return .array~of("the proxy did not accept the user who is logged on ("scheme"):" answer || troubles, "EACCES", code)
    when user == .nil then return .array~of("the proxy asks for a user and a password:" answer || troubles, "EACCES", code)
    when sent == "", troubles \== "" then
      return .array~of("the proxy asks for a kind of authentication that cannot be used here:" answer || troubles, "EACCES", code)
    otherwise return .array~of("the proxy did not accept the user and the password:" answer || troubles, "EACCES", code)
  end
halted:
  raise propagate

-- why, an error while a proxy is heard; if it closed the connection between
-- NTLM's two steps, which both need the same one, that says so.
::method betweenSteps private
  use arg why, sent, steps
  if sent == "NTLM", steps == 1, why[2] == "EOF" then
    return .array~of("the proxy closed the connection between NTLM's two steps", "EOF", 0)
  return why

-- Negotiate, NTLM and SOCKS5's Kerberos (proxyauth.h): what the steps need,
-- for route's proxy and its user, or for the one who is logged on. service,
-- the proxy's name for Kerberos.
::method startLogon private
  expose logon proxyDers
  signal on halt name halted
  use arg route, kind, service = (.Network~proxyService)
  if service == .nil then service = "HTTP"
  self~endLogon
  user = route~proxy~user; domain = ""
  if user \== .nil, user~pos("\") > 0 then parse var user domain "\" user
  host = .Network~toASCII(route~proxy~host)~strip("T", ".")
  certificate = ""
  if route~proxy~scheme == "https", proxyDers~items > 0 then certificate = proxyDers[1]
  logon = self~nLogonStart(kind, host, user, domain, route~password, certificate, service)
  if logon == .nil then do
    drop logon
    raise syntax (errorCode(self)) additional (failureItems("the system gives no random numbers (" || -
      route~host || ", port" route~port", through" hostAndPort(route~proxy~host, route~proxy~port)")", "EIO", 0, "", "SOCKET"))
  end
  return
halted:
  raise propagate

::method endLogon private
  expose logon
  signal on halt name halted
  if \var("logon") then return
  pointer = logon
  drop logon
  self~nLogonEnd(pointer)
  return
halted:
  raise propagate

-- A step: an Array, "DONE" or "MORE" and the token to send; "NO", why,
-- whether it was the user or the password, and whether Kerberos knows no such
-- service; or "TIMEOUT" and askHttpProxy's.
::method logonStep private
  expose logon
  signal on halt name halted
  use arg route, token
  r = self~nLogonStep(logon, token)
  loop while r[1] == "AGAIN"                   -- see "HALT" in oosockets.cpp
    left = route~timeLeft
    if left \== .nil, left <= 0 then
      return .array~of("TIMEOUT", .array~of("Kerberos did not answer in time", "ETIMEDOUT", 0))
    r = self~nLogonStep(logon)
  end
  if r[1] == "NO" then r[2] = urlVisible(r[2]~left(min(200, r[2]~length)))
  return r
halted:
  raise propagate

::method nLogonStart private external "LIBRARY oosockets proxy_logon_start"
::method nLogonStep private external "LIBRARY oosockets proxy_logon_step"
::method nLogonEnd private external "LIBRARY oosockets proxy_logon_end"
::method nLogonWrap private external "LIBRARY oosockets proxy_logon_wrap"
::method nLogonUnwrap private external "LIBRARY oosockets proxy_logon_unwrap"

-- Reads the body of an answer (hearHttpProxy's) whose connection is used
-- again: .nil, or why not.
::method leaveBody private
  signal on halt name halted
  use arg route, a
  if \a~chunked then do
    if a~length == 0 then return .nil
    r = self~hearProxy(route, a~length)
    if r[1] \== "OK" then return r[2]
    return .nil
  end
  bad = .array~of("the proxy did not answer as an HTTP proxy", "EPROTO", 0)
  room = 1048576; trailer = .false
  loop
    line = ""
    do until line~right(1) == "0A"x
      r = self~hearProxy(route, 1)
      if r[1] \== "OK" then return r[2]
      line ||= r[2]
      room -= 1
      if line~length > 8192 | room < 0 then return bad
    end
    line = line~strip("T", "0A"x)~strip("T", "0D"x)
    if trailer then do
      if line == "" then return .nil
      iterate
    end
    parse var line size ";" .
    size = size~strip
    if size == "" | size~length > 8 | size~verify(xrange("0", "9") || "abcdefABCDEF") > 0 then return bad
    size = size~x2d
    if size == 0 then do
      trailer = .true
      iterate
    end
    room -= size
    if room < 0 then return bad
    r = self~hearProxy(route, size + 2)        -- and its CR LF
    if r[1] \== "OK" then return r[2]
    if r[2]~right(2) \== "0D0A"x then return bad
  end
halted:
  raise propagate

-- An HTTP proxy's answer, after the 1xx: a Directory (code, reason,
-- challenges: an Array of Arrays, the scheme and a Directory of its
-- parameters, by lowercase name; keeps: whether the connection can be used
-- again; length: the bytes of the body, unless it is chunked), or an Array: why not (see
-- askHttpProxy). It is read byte by byte, so that no byte of the host's is
-- read; at most 16,384 bytes.
::method hearHttpProxy private
  signal on halt name halted
  use arg route
  room = 16384
  loop until code >= 200                     -- 1xx: another answer follows
    code = ""; reason = ""; version = ""
    headers = .array~new
    loop first = .true by 0
      line = .mutableBuffer~new
      do until ch == "0A"x
        r = self~hearProxy(route, 1)
        if r[1] \== "OK" then return r[2]
        ch = r[2]
        line~append(ch)
        room -= 1
        if room < 0 then return .array~of("the proxy's answer is longer than 16384 bytes", "EPROTO", 0)
      end
      line = line~string~strip("T", "0A"x)~strip("T", "0D"x)
      if first then do
        parse var line version code reason
        if version~left(5) \== "HTTP/" | code~length \== 3 | code~verify("0123456789") > 0 then
          return .array~of("the proxy did not answer as an HTTP proxy", "EPROTO", 0)
        first = .false
      end
      else if line == "" then leave
      else if line~left(1) == " " | line~left(1) == "09"x, headers~items > 0 then
        headers[headers~items] ||= " " || line~strip   -- an old folded line
      else headers~append(line)
    end
  end
  a = .directory~new
  a~code = code
  a~reason = urlVisible(reason~strip~left(min(100, reason~strip~length)))
  a~challenges = .array~new
  connection = ""; length = .nil; chunked = .false; strange = .false
  do h over headers
    parse var h name ":" value
    select case name~strip~lower
      when "proxy-authenticate" then
        do c over proxyChallenges(value)
          a~challenges~append(c)
        end
      when "connection", "proxy-connection" then connection ||= "," || value~lower
      when "content-length" then do
        value = value~strip
        if value~length > 0, value~length < 10, value~verify("0123456789") == 0 then length = value + 0
        else strange = .true                   -- not to be trusted: not used again
      end
      when "transfer-encoding" then
        if value~strip~lower == "chunked", \chunked then chunked = .true
        else strange = .true
      otherwise nop
    end
  end
  words = connection~translate(" ", ",")~space(1)
  if version == "HTTP/1.0" then a~keeps = wordPos("keep-alive", words) > 0
  else a~keeps = wordPos("close", words) == 0
  if version == "HTTP/1.0" & chunked | strange then a~keeps = .false
  if \chunked, length == .nil then a~keeps = .false
  if length \== .nil, length > 1048576 then a~keeps = .false
  a~length = length
  a~chunked = chunked
  return a
halted:
  raise propagate

-- A new connection to the proxy, for the second request when it closed the
-- first: .nil, or why not (see askHttpProxy).
::method proxyAgain private
  expose buffer atEnd
  signal on halt name halted
  use arg route
  self~nFree
  buffer = ""; atEnd = .false
  timeout = route~timeLeft
  if timeout == .nil then timeout = -1
  else if timeout <= 0 then return .array~of("the proxy did not answer in time", "ETIMEDOUT", 0)
  r = self~nConnect(route~proxy~host, route~proxy~port, timeout, 0, "", 0, .Network~lookupLeft)
  loop while r[1] == "AGAIN"
    r = self~nConnectMore(r[2])
  end
  select case r[1]
    when "OK" then return self~tlsToProxy(route)
    when "TIMEOUT" then return .array~of("no connection to the proxy: timed out", "ETIMEDOUT", 0)
    otherwise return .array~of("no connection to the proxy:" r[2], r[3], r[4])
  end
halted:
  raise propagate

-- Digest's Proxy-Authorization (RFC 7616) for a challenge's parameters; the
-- method is CONNECT, but in the tests.
::method digestAnswer private
  signal on halt name halted
  use arg route, p, where, method = "CONNECT"
  algorithm = digestAlgorithm(p)
  hash = algorithm~changeStr("-sess", "")
  user = route~proxy~user; password = route~password
  realm = p["realm"]; if realm == .nil then realm = ""
  nonce = p["nonce"]; if nonce == .nil then nonce = ""
  qops = ""
  if p["qop"] \== .nil then qops = p["qop"]~lower~translate(" ", ",")~space(1)
  qop = ""
  if wordPos("auth", qops) > 0 then qop = "auth"
  else if wordPos("auth-int", qops) > 0 then qop = "auth-int"
  cnonce = self~nRandomHex(16)
  if cnonce == .nil then
    raise syntax (errorCode(self)) additional (failureItems("the system gives no random numbers (" || -
      route~host || ", port" route~port", through" hostAndPort(route~proxy~host, route~proxy~port)")", "EIO", 0, "", "SOCKET"))
  ha1 = self~nDigest(hash, user":"realm":"password)
  if algorithm~endsWith("-sess") then ha1 = self~nDigest(hash, ha1":"nonce":"cnonce)
  a2 = method":"where
  if qop == "auth-int" then a2 ||= ":" || self~nDigest(hash, "")
  ha2 = self~nDigest(hash, a2)
  if qop == "" then response = self~nDigest(hash, ha1":"nonce":"ha2)
  else response = self~nDigest(hash, ha1":"nonce":00000001:"cnonce":"qop":"ha2)
  hashed = .false
  if p["userhash"] \== .nil then hashed = p["userhash"]~lower == "true"
  if hashed then answer = 'Digest username="'self~nDigest(hash, user":"realm)'"'
  else if user~verify(xrange("20"x, "7E"x)) == 0, user~pos('"') == 0, user~pos("\") == 0 then
    answer = 'Digest username="'user'"'
  else answer = "Digest username*=UTF-8''" || digestEncoded(user)
  answer ||= ', realm="'quotedText(realm)'", nonce="'quotedText(nonce)'", uri="'where'", algorithm='algorithm
  answer ||= ', response="'response'"'
  if qop \== "" then answer ||= ", qop="qop", nc=00000001, cnonce=" || '"'cnonce'"'
  if p["opaque"] \== .nil then answer ||= ', opaque="'quotedText(p["opaque"])'"'
  if hashed then answer ||= ", userhash=true"
  return answer
halted:
  raise propagate

::method nDigest private external "LIBRARY oosockets proxy_digest"
::method nRandomHex private external "LIBRARY oosockets proxy_random_hex"

-- SOCKS5 (RFC 1928; 1929 for the user and the password, 1961 for Kerberos): as
-- askHttpProxy; the numbers are SOCKS5's. The proxy chooses among the methods
-- offered. The password goes in clear, and whoever is on the way can choose the
-- method: with Network~proxyBasic .false it is not offered (Rony, 24/12/2026).
-- Kerberos is offered as for an HTTP proxy; if the proxy chooses it and it
-- cannot begin here, again without it, on a new connection; and if the proxy
-- does not take enciphered messages, again with messages that are only signed.
-- Kerberos is SOCKS5's only protection: with Network~proxyProtection nothing
-- else is offered, and nothing less taken.
-- BIND for anyone, of a proxy reached over IPv6: "every address" is asked for
-- as ::, and if the proxy refuses that (Dante does), again as 0.0.0.0, on a new
-- connection: others would listen on IPv4 only, or say so (Rony, 26/12/2026).
::method askSocksProxy private
  signal on halt name halted
  use arg route
  kerberos = route~proxy~user \== .nil | .Network~proxyLogon \== "NONE"
  protection = route~protection
  encipher = .true; troubles = ""; anyIPv6 = .true
  loop
    why = self~askSocks(route, kerberos, encipher, troubles, anyIPv6)
    self~endLogon                            -- what the socket goes through, it has
    if why == .nil then return .nil
    select case why[1]
      when .nil then do                      -- Kerberos cannot begin: why
        if protection \== "NONE" then return .array~of(tooOpen(protection, "Kerberos cannot be used here:" why[2]), "EACCES", 0)
        kerberos = .false; troubles = "; Kerberos:" why[2]
      end
      when .false then do                    -- so that who cuts the connection gains nothing
        if protection == "ENCIPHERED" then return .array~of(tooOpen(protection, "the proxy does not encipher"), "EPROTO", 0)
        encipher = .false
      end
      when .true then anyIPv6 = .false       -- BIND: :: was refused
      otherwise return why
    end
    why = self~proxyAgain(route)
    if why \== .nil then return why
  end
halted:
  self~endLogon
  raise propagate

-- One connection's worth of it: as askSocksProxy; or an Array whose first item
-- is .nil (without Kerberos, and why), .false (without enciphering) or .true
-- (0.0.0.0 in place of ::).
::method askSocks private
  signal on halt name halted
  use arg route, kerberos, encipher, troubles, anyIPv6
  user = route~proxy~user
  protected = route~protection \== "NONE"
  methods = "00"x
  if protected then methods = ""
  withPassword = user \== .nil & .Network~proxyBasic & \protected
  if withPassword then methods = "02"x || methods
  if kerberos then methods = "01"x || methods
  why = self~tellProxy(route, "05"x || methods~length~d2c || methods)
  if why \== .nil then return why
  r = self~hearProxy(route, 2)
  if r[1] \== "OK" then return r[2]
  other = .array~of("the proxy did not answer as a SOCKS5 proxy", "EPROTO", 0)
  if r[2]~left(1) \== "05"x then return other
  method = r[2]~right(1)
  select
    when method == "00"x, \protected then nop
    when method == "01"x, kerberos then do
      why = self~socksKerberos(route, encipher)
      if why \== .nil then return why
    end
    when method == "02"x, withPassword then do
      why = self~tellProxy(route, "01"x || user~length~d2c || user || route~password~length~d2c || route~password)
      if why \== .nil then return why
      r = self~hearProxy(route, 2)
      if r[1] \== "OK" then return r[2]
      if r[2]~right(1) \== "00"x then
        return .array~of("the proxy did not accept the user and the password" || troubles, "EACCES", r[2]~right(1)~c2d)
    end
    when method == "FF"x, protected then
      return .array~of(tooOpen(route~protection, "the proxy does not take Kerberos, which is SOCKS5's only protection"), "EACCES", 255)
    when method == "FF"x, user == .nil then return .array~of("the proxy asks for a user and a password" || troubles, "EACCES", 255)
    when method == "FF"x, \withPassword then
      return .array~of("the proxy asks for authentication, and SOCKS5 would send the password in clear, but Network~proxyBasic is .false" || troubles, "EACCES", 255)
    when method == "FF"x, troubles \== "" then
      return .array~of("the proxy asks for a kind of authentication that cannot be used here" || troubles, "EACCES", 255)
    when method == "FF"x then return .array~of("the proxy asks for a kind of authentication that is not known here", "EACCES", 255)
    otherwise return other
  end
  v4 = ipv4Bytes(route~address); v6 = ipv6Bytes(route~address)
  select
    when v4 \== .nil then address = "01"x || v4
    when v6 \== .nil then address = "04"x || v6
    otherwise address = "03"x || route~address~length~d2c || route~address
  end
  overIPv6 = self~remoteAddress~pos(":") > 0
  asksIPv6 = .false
  select case route~command
    when "BIND" then do
      asksIPv6 = overIPv6 & anyIPv6 & route~host == ""
      if asksIPv6 then address = "04"x || copies("00"x, 16)
      request = "050200"x || address || route~port~d2c(2)
    end
    -- UDP ASSOCIATE: where our datagrams will come from; behind a NAT we do not
    -- know. Of the connection's kind: Dante refuses the other
    when "UDP" then do
      if overIPv6 then request = "050300 04"x || copies("00"x, 18)
      else request = "050300 01 00000000 0000"x
    end
    otherwise request = "050100"x || address || route~port~d2c(2)
  end
  why = self~tellProxy(route, request)
  if why \== .nil then return why
  reply = ""
  loop
    n = socksReplyNeeds(reply, 5)
    if n == 0 then leave
    r = self~hearProxy(route, n)
    if r[1] \== "OK" then return r[2]
    reply ||= r[2]
  end
  -- the address it connected from is of no use here; the one it listens on, or
  -- takes the datagrams at, is
  r = socksReply(reply, 5, route~command)
  -- refused, and not because it has no BIND (7)
  if asksIPv6, r[1] \== .nil, r[3] \== 0, r[3] \== 7 then return .array~of(.true)
  if r[1] \== .nil then return r
  if route~command \== "CONNECT" then self~listensThere(r[2], r[3], route)
  return .nil
halted:
  raise propagate

-- SOCKS5's Kerberos (RFC 1961), which the proxy has chosen: the logon, and the
-- agreement on the messages; from then on all goes in them. .nil, or as
-- askSocks. The user's ticket is not handed over to the proxy (delegation,
-- which the RFC wants), and nothing goes unprotected, which some proxies allow.
::method socksKerberos private
  expose logon proxySigned
  signal on halt name halted
  use arg route, encipher
  services = .Network~proxyService
  if services == .nil then services = "rcmd socks"     -- Dante's and curl's; the RFC's
  kind = "SOCKS"
  if route~command == "UDP" then kind = "SOCKSUDP"
  do service over services~makeArray(" ")
    self~startLogon(route, kind, service)
    r = self~logonStep(route, "")
    if r[1] \== "NO" then leave
    if \r[4] then leave
  end
  if r[1] == "TIMEOUT" then return r[2]
  if r[1] == "NO", r[3] then return .array~of("Kerberos did not accept the user and the password:" r[2], "EACCES", 0)
  if r[1] == "NO" then return .array~of(.nil, r[2])
  if route~proxy~user == .nil then refused = "the proxy did not accept the user who is logged on (Kerberos)"
  else refused = "the proxy did not accept the user and the password (Kerberos)"
  steps = 0
  loop
    if r[2] \== "" then do
      why = self~tellMessage(route, "01"x, r[2])
      if why \== .nil then return why
    end
    if r[1] == "DONE" then leave
    steps += 1
    if steps > 5 then return .array~of(refused, "EACCES", 0)
    a = self~hearMessage(route, "01"x)
    -- Dante says no by closing the connection, others with the RFC's FF
    if a[1] == "REFUSED" then return .array~of(refused, "EACCES", a[3])
    if a[1] \== "OK" then return a[2]
    r = self~logonStep(route, a[2])
    if r[1] == "TIMEOUT" then return r[2]
    if r[1] == "NO" then return .array~of("the proxy did not prove who it is (Kerberos:" r[2]")", "EACCES", 0)
  end
  -- 1, signed; 2, enciphered too. What is asked for is signed itself
  level = self~nLogonWrap(logon, (1 + encipher)~d2c, .false)
  if level == .nil then return .array~of("Kerberos cannot protect the connection to the proxy", "EPROTO", 0)
  why = self~tellMessage(route, "02"x, level)
  if why \== .nil then return why
  a = self~hearMessage(route, "02"x)
  if a[1] == "REFUSED" then do
    if encipher then return .array~of(.false)
    return .array~of("the proxy does not protect the connection as asked (Kerberos)", "EPROTO", a[3])
  end
  if a[1] \== "OK" then return a[2]
  level = self~nLogonUnwrap(logon, a[2])
  if level \== "01"x & level \== "02"x then
    return .array~of("the proxy does not protect the connection as asked (Kerberos)", "EPROTO", 0)
  if level == "01"x, route~protection == "ENCIPHERED" then
    return .array~of(tooOpen("ENCIPHERED", "the proxy only signs"), "EPROTO", 0)
  self~nThroughMessages(logon, level == "02"x)
  proxySigned = .true
  return .nil
halted:
  raise propagate

-- One of RFC 1961's messages before the connection goes in them: 1, the type,
-- two bytes with the length, and that.
::method tellMessage private
  signal on halt name halted
  use arg route, type, token
  if token~length > 65535 then return .array~of("Kerberos' ticket is too long for a proxy", "EMSGSIZE", 0)
  return self~tellProxy(route, "01"x || type || token~length~d2c(2) || token)
halted:
  raise propagate

-- "OK" and what it has; "REFUSED", "" and the number; or "ERROR" and why.
::method hearMessage private
  signal on halt name halted
  use arg route, type
  r = self~hearProxy(route, 2)
  if r[1] \== "OK" then do
    if wordPos(r[2][2], "EOF ECONNRESET EPIPE ECONNABORTED") > 0 then return .array~of("REFUSED", "", 0)
    return r
  end
  if r[2] == "01FF"x then return .array~of("REFUSED", "", 255)
  if r[2] \== "01"x || type then return .array~of("ERROR", .array~of("the proxy did not answer as a SOCKS5 proxy", "EPROTO", 0))
  r = self~hearProxy(route, 2)
  if r[1] \== "OK" then return r
  if r[2] == "0000"x then return .array~of("OK", "")
  return self~hearProxy(route, r[2]~c2d)
halted:
  raise propagate

-- SOCKS4, and SOCKS4a for a name that the proxy looks up: as askHttpProxy;
-- the numbers are SOCKS4's (90 to 93). The user is the "user id", sent as
-- it is; there is no password.
::method askSocks4Proxy private
  signal on halt name halted
  use arg route
  user = route~proxy~user
  if user == .nil then user = ""
  v4 = ipv4Bytes(route~address)
  bind = route~command == "BIND"
  if bind then command = "0402"x
  else command = "0401"x
  if v4 \== .nil then request = command || route~port~d2c(2) || v4 || user || "00"x
  else request = command || route~port~d2c(2) || "00000001"x || user || "00"x || route~address || "00"x
  why = self~tellProxy(route, request)
  if why \== .nil then return why
  r = self~hearProxy(route, 8)
  if r[1] \== "OK" then return r[2]
  r = socksReply(r[2], 4, route~command)
  if r[1] \== .nil then return r
  if bind then self~listensThere(r[2], r[3], route)
  return .nil
halted:
  raise propagate

/* A server socket behind a SOCKS proxy (BIND: TCPServerSocket~viaProxy) has
   this TCPSocket, the connection to the proxy. The proxy answers twice: at
   once, with the address it listens on (listensThere), and when somebody has
   connected (peerStep), and from then on this is the connection with that
   peer (peerCame). */
::method listensThere private
  expose boundAddress boundPort
  signal on halt name halted
  use arg boundAddress, boundPort, route
  -- "every address" is the proxy's own, as this machine sees it
  if boundAddress == "0.0.0.0" | boundAddress == "::" then boundAddress = self~remoteAddress
  -- A private address is no use to a peer outside: see outsideAddress. But a
  -- peer that is known to have a private one itself is inside, as the proxy
  -- (Rony, 27/12/2026). An association's is relayAt's affair.
  if route~command == "BIND", \privateAddress(route~address) then
    boundAddress = outsideAddress(boundAddress, self)
  return
halted:
  raise propagate

-- For UDPSocket's and DTLSSocket's viaProxy: an association (nRelay), which
-- takes this connection.
::method nRelay package external "LIBRARY oosockets socket_relay"

::attribute boundAddress package get unguarded
::attribute boundPort package get unguarded

-- Waits for the second answer, a slice at most: "OK" and its bytes; "AGAIN" and
-- the seconds left; "TIMEOUT"; or what went wrong, then and ever after. What
-- comes after the answer is not read: it is the peer's, TLS's perhaps. All that
-- has been taken is in answered in the clause that takes it, so that a HALT
-- loses nothing. Called by who holds the server's read gate.
::method peerStep package unguarded
  expose answered
  signal on halt name halted
  use arg version, timeout
  if \var("answered") then answered = .array~new
  loop
    r = answeredSoFar(answered)
    if r[1] \== "OK" then return r
    n = socksReplyNeeds(r[2], version)
    if n == 0 then return r
    answered~append(self~nRecv(n, timeout))
    r = answered~lastItem
    if r[1] == "AGAIN" | r[1] == "TIMEOUT" then do
      answered~delete(answered~last)       -- nothing came
      return r
    end
  end
halted:
  raise propagate

-- Whether the second answer is there, or never will be.
::method peerAnswered package unguarded
  expose answered closed
  signal on halt name halted
  use arg version
  if closed then return .true
  if \var("answered") then return .false
  r = answeredSoFar(answered)
  if r[1] \== "OK" then return .true
  return socksReplyNeeds(r[2], version) == 0
halted:
  raise propagate

-- Somebody has connected: known by the address that the proxy says.
::method peerCame package
  expose name peerHost peerPort readTimeout writeTimeout tls throughAddress throughPort
  signal on halt name halted
  use arg address, port, secure
  throughAddress = address; throughPort = port
  peerHost = address; peerPort = port
  name = hostAndPort(address, port)
  readTimeout = .nil; writeTimeout = .nil
  tls = secure
  return
halted:
  raise propagate

-- Sends bytes to the proxy: .nil, or why not (see askHttpProxy).
::method tellProxy private
  expose writeTimeout
  signal on halt name halted
  use arg route, bytes
  left = route~timeLeft
  if left \== .nil, left <= 0 then return .array~of("the proxy did not answer in time", "ETIMEDOUT", 0)
  writeTimeout = left
  why = .nil
  do
    self~charOut(bytes)
  catch notready
    why = self~proxyFailure
  end
  return why
halted:
  raise propagate

-- The next n bytes from the proxy: "OK" and them, or "ERROR" and why not.
-- What the host sends stays in the stream; BIND's second answer, and the TLS
-- that may follow it, in the system: no more than n is taken from it.
::method hearProxy private
  expose readTimeout
  signal on halt name halted
  use arg route, n
  left = route~timeLeft
  if left \== .nil, left <= 0 then
    return .array~of("ERROR", .array~of("the proxy did not answer in time", "ETIMEDOUT", 0))
  if route~command == "BIND" then do
    bytes = ""
    if left == .nil then left = -1
    loop while bytes~length < n
      r = self~nRecv(n - bytes~length, left)
      loop while r[1] == "AGAIN"
        r = self~nRecv(n - bytes~length, r[2])
      end
      select case r[1]
        when "OK" then bytes ||= r[2]
        when "EOF" then return .array~of("ERROR", .array~of("the proxy closed the connection", "EOF", 0))
        when "TIMEOUT" then return .array~of("ERROR", .array~of("the proxy did not answer in time", "ETIMEDOUT", 0))
        otherwise return .array~of("ERROR", .array~of("the connection to the proxy failed:" r[2], r[3], r[4]))
      end
      if route~timeLeft \== .nil then left = max(0, route~timeLeft)
    end
    return .array~of("OK", bytes)
  end
  readTimeout = left
  why = .nil
  do
    bytes = self~charIn(, n)
  catch notready
    why = self~proxyFailure
  end
  if why \== .nil then return .array~of("ERROR", why)
  return .array~of("OK", bytes)
halted:
  raise propagate

::method proxyFailure private
  f = self~failure
  if f[6] == "TIMEOUT" then return .array~of("the proxy did not answer in time", "ETIMEDOUT", 0)
  if f[2] == "EOF" then return .array~of("the proxy closed the connection", "EOF", 0)
  return .array~of("the connection to the proxy failed:" f[1], f[2], f[3])

::method uninit
  self~endLogon
  self~nFree

/* ---- native handles (P13) ------------------------------------------------ */

/** adopt(handle) (class method): a TCPSocket of a connected TCP socket that
    the program got from elsewhere (inetd's standard input, another
    library): its handle, a whole number (see handle). From then on the
    TCPSocket has it, and closes it. A handle that is no socket is a SYNTAX
    condition, 48.3; a socket of another kind, 88.917. */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "TCP")
  call adoptFailed r, handle, "a connected TCP socket"
  return self~new(r[2])
halted:
  raise propagate

/** handle: the system's socket, a whole number (a file descriptor; on
    Windows, a SOCKET), for a program that hands it to another library or
    process; .nil once closed. The TCPSocket still has it, and closes it.
    What is read from it or written to it directly goes past the TCPSocket:
    past what it has read and not given yet, past what bufferOutput keeps,
    and, once TLS is on, past TLS (in the clear, which breaks the
    connection). */
::method handle unguarded
  signal on halt name halted
  use strict arg
  h = self~nHandles
  if h~items == 0 then return .nil
  return h[1]
halted:
  raise propagate

/** handles: an Array of the system's sockets (see handle): one for a
    TCPSocket; empty once closed. */
::method handles unguarded
  signal on halt name halted
  use strict arg
  return self~nHandles
halted:
  raise propagate

/** detach: the handle (see handle), which the TCPSocket gives up without
    closing it: the TCPSocket is closed, the socket is not. What
    bufferOutput kept is sent first. A SYNTAX condition if the TCPSocket is
    closed, or has read bytes it has not given yet (they would be lost), or
    has TLS on (its state cannot go with the handle): 48.3. */
::method detach unguarded
  expose closed st desc buffer tls name
  use strict arg
  signal on halt name halted
  self~enterRead(.context)
  do
    self~enterWrite(.context)
    do
      if closed then
        raise syntax 48.3 additional (failureItems("the socket is closed (" || name || ")", "EBADF", 0, "", "SOCKET"))
      if tls then
        raise syntax 48.3 additional (failureItems("cannot detach a connection that has TLS on (" || name || ")", "EINVAL", 0, "", "SOCKET"))
      if buffer \== "" then
        raise syntax 48.3 additional (failureItems("cannot detach: the socket has read" buffer~length "bytes not taken yet (" || name || ")", "EINVAL", 0, "", "SOCKET"))
      if \self~sendKept("HELD") then
        raise syntax 48.3 additional (failureItems("cannot detach: what bufferOutput kept could not be sent (" || name || ")", "EIO", 0, "", "SOCKET"))
      r = self~nDetach
      if r[1] \== "OK" then
        raise syntax 48.3 additional (failureItems(r[2] "(" || name || ")", r[3], r[4], r[5], r[6]))
      closed = .true
      st = "UNKNOWN"; desc = "UNKNOWN:"
    finally
      self~leaveWrite(.context)
    end
  finally
    self~leaveRead(.context)
  end
  return r[2]
halted:
  self~leaveWrite(.context)
  self~leaveRead(.context)
  raise propagate

/* ---- urgent data (P5) ---------------------------------------------------- */

/* TCP's urgent data: one byte that the peer can read apart from the stream,
   before what was sent ahead of it (Telnet's interrupt, FTP's ABOR). RFC
   9293 (3.8.5) says new applications should not use it: implementations
   differ (Windows points the urgent pointer past the byte, as RFC 793 did),
   and middleboxes may clear it. Not with TLS: the byte would go past it
   (SYNTAX 48.4, EOPNOTSUPP). */

/** sendUrgent(byte): sends one byte as urgent data, after what
    bufferOutput kept. Waits, at most writeTimeout, only if the system
    takes nothing more now. Returns 0; if it fails, NOTREADY, and 1. */
::method sendUrgent unguarded
  expose name writeTimeout closed st desc
  signal on halt name halted
  use strict arg byte
  if \byte~isA(.String) then
    raise syntax 88.917 array("byte", "must be one byte; found" byte)
  if byte~length \== 1 then
    raise syntax 88.917 array("byte", "must be one byte; found" byte~length "bytes")
  self~noTlsForUrgent("sendUrgent")
  self~enterWrite(.context)
  do
    ok = self~sendKept("HELD")
    if ok then do
      if closed then do
        self~stopped("closed")
        ok = .false
      end
      else do
        timeout = writeTimeout
        if timeout == .nil then timeout = -1
        r = self~nSendUrgent(byte, timeout)
        loop while r[1] == "AGAIN"           -- see "HALT" in oosockets.cpp
          r = self~nSendUrgent(byte, r[2])
        end
        select
          when r[1] == "OK" then nop
          when r[1] == "TIMEOUT" then do
            self~stopped("TIMEOUT"); ok = .false
          end
          otherwise
            self~failed(r); ok = .false
        end
      end
    end
  finally
    self~leaveWrite(.context)
  end
  if ok then return 0
  raise notready description(name) additional(self) return (1)
halted:
  self~leaveWrite(.context)
  raise propagate

/** readUrgent: the urgent byte that has arrived and was not read yet;
    "" if none has (or, with urgentInline, since it comes in the stream).
    Never waits: Network~select with mode "U" waits for one. If it fails,
    NOTREADY, and "". */
::method readUrgent unguarded
  expose name closed st desc
  signal on halt name halted
  use strict arg
  self~noTlsForUrgent("readUrgent")
  if closed then do
    self~stopped("closed")
    raise notready description(name) additional(self) return ("")
  end
  r = self~nReadUrgent
  if r[1] == "OK" then return r[2]
  if r[1] == "NONE" then return ""
  self~failed(r)
  raise notready description(name) additional(self) return ("")
halted:
  raise propagate

/** atUrgentMark: .true when the next byte the program reads is where the
    urgent byte was sent (the mark): all that was sent before it has been
    read (SIOCATMARK, and nothing left in the TCPSocket's own buffer). On
    Windows, .true when urgent data waits to be read (Winsock's
    SIOCATMARK says that instead). If it fails, NOTREADY, and .false. */
::method atUrgentMark unguarded
  expose name closed st desc buffer
  signal on halt name halted
  use strict arg
  self~noTlsForUrgent("atUrgentMark")
  if closed then do
    self~stopped("closed")
    raise notready description(name) additional(self) return (.false)
  end
  r = self~nAtMark
  if r[1] == "OK" then return r[2] == 1 & buffer == ""
  self~failed(r)
  raise notready description(name) additional(self) return (.false)
halted:
  raise propagate

/** .false (the default): an urgent byte is read apart, by readUrgent.
    .true: it stays in the stream, at its place (SO_OOBINLINE). */
::attribute urgentInline get unguarded
  signal on halt name halted
  use strict arg
  r = self~nUrgentInline(-1)
  if r[1] == "OK" then return r[2] == 1
  return .false
halted:
  raise propagate
::attribute urgentInline set unguarded
  expose name
  signal on halt name halted
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("urgentInline", value)
  r = self~nUrgentInline(value)
  if r[1] \== "OK" then do
    self~failed(r)
    raise notready description(name) additional(self)
  end
  return
halted:
  raise propagate

-- Urgent data and TLS: the byte would go past TLS.
::method noTlsForUrgent private unguarded
  expose tls name proxyTls proxySigned
  signal on halt name halted
  use arg who
  if \tls, var("proxySigned") then
    raise syntax (errorCode(self)) additional (failureItems("urgent data would go past the proxy's Kerberos (" || name || ")", "EOPNOTSUPP", 0, "", "PROXY"))
  if tls | var("proxyTls") then
    raise syntax 48.4 additional (failureItems("urgent data would go past TLS (" || name || ")", "EOPNOTSUPP", 0, "", "TLS"))
  return
halted:
  raise propagate

/* ---- input -------------------------------------------------------------- */

/** One line. A line ends with LF; a CR before it is removed. Waits until
    a whole line arrives. At the end of the connection, a last line
    without LF is returned; after it, NOTREADY. */
::method lineIn unguarded
  expose buffer atEnd closed st desc name readTimeout
  signal on halt name halted
  use strict arg line = .nil, count = 1
  if line \== .nil then
    raise syntax 93.958
  if count \== 1 then do
    if count == 0 then return ""
    raise syntax 93.914 array("count", "0, 1", count)
  end
  self~enterRead(.context)                             -- see ReadGate
  do
    loop
      p = buffer~pos("0a"x)
      if p > 0 then do
        line = buffer~left(p - 1); buffer = buffer~substr(p + 1)
        if line~right(1) == "0d"x then line = line~left(line~length - 1)
        self~ready
        return line
      end
      if atEnd | closed then do
        if buffer \== "" then do
          line = buffer; buffer = ""
          if line~right(1) == "0d"x then line = line~left(line~length - 1)
          self~ready
          return line
        end
        self~endOfStream
        raise notready description(name) additional(self) return ""
      end
      r = self~fill(readTimeout)             -- "EOF": round again, to the end
      if r == "TIMEOUT" | r == "ERROR" then
        raise notready description(name) additional(self) return ""
    end
  finally
    self~leaveRead(.context)
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

/** charIn(, n): exactly n bytes (default 1), waiting for them; fewer only
    at the end of the connection, and then NOTREADY. */
::method charIn unguarded
  expose buffer atEnd closed name readTimeout
  signal on halt name halted
  use strict arg start = .nil, length = 1
  if start \== .nil then
    raise syntax 93.958
  if \isWhole(length) then raise syntax 93.906 array("length", length)
  if length < 0 then
    raise syntax 93.906 array("length", length)
  if length == 0 then return ""
  self~enterRead(.context)                             -- see ReadGate
  do
    loop while buffer~length < length
      if atEnd | closed then do
        data = buffer; buffer = ""
        self~endOfStream
        raise notready description(name) additional(self) return (data)
      end
      r = self~fill(readTimeout)             -- "EOF": round again, to the end
      if r == "TIMEOUT" | r == "ERROR" then
        raise notready description(name) additional(self) return ""
    end
    data = buffer~left(length); buffer = buffer~substr(length + 1)
    self~ready
  finally
    self~leaveRead(.context)
  end
  return data
halted:
  self~leaveRead(.context)
  raise propagate

/** read([max]): whatever has arrived, up to max bytes (default 65536),
    waiting only if nothing has. At the end of the connection, NOTREADY
    and "". */
::method read unguarded
  expose buffer atEnd closed name readTimeout
  signal on halt name halted
  use strict arg max = 65536
  if \isWhole(max) then raise syntax 93.907 array("max", max)
  if max < 1 then
    raise syntax 93.907 array("max", max)
  self~enterRead(.context)                             -- see ReadGate
  do
    if buffer == "", \(atEnd | closed) then do
      r = self~fill(readTimeout)             -- "EOF": round again, to the end
      if r == "TIMEOUT" | r == "ERROR" then
        raise notready description(name) additional(self) return ""
    end
    if buffer == "" then do
      self~endOfStream
      raise notready description(name) additional(self) return ""
    end
    if buffer~length < max then buffer ||= self~arrivedSince(max - buffer~length, .false)
    data = buffer~left(min(max, buffer~length)); buffer = buffer~substr(data~length + 1)
    self~ready
  finally
    self~leaveRead(.context)
  end
  return data
halted:
  self~leaveRead(.context)
  raise propagate

/** peek([max]): what read(max) would return, up to max bytes (default
    65536), left where it is: the next read returns it again. Waits as
    read does (readTimeout) when nothing has arrived; at the end of the
    connection, NOTREADY and "", as read. Bytes that peek has seen and the
    program has not read are not "data that arrived before the TLS
    handshake": a server that serves TLS and plain text on one port can
    look at the first byte (a TLS handshake begins with "16"x) and then
    call startTLSServer. */
::method peek unguarded
  expose buffer atEnd closed name readTimeout
  signal on halt name halted
  use strict arg max = 65536
  if \isWhole(max) then raise syntax 93.907 array("max", max)
  if max < 1 then
    raise syntax 93.907 array("max", max)
  self~enterRead(.context)                             -- see ReadGate
  do
    -- What is in the buffer, read would return first; else it is looked
    -- at where it is (the system, or TLS), and not taken into the buffer.
    if buffer == "", \(atEnd | closed) then do
      r = self~peekWire(max, readTimeout)
      if r[1] == "OK" then do
        self~ready
        return r[2]
      end
      if r[1] == "TIMEOUT" | r[1] == "ERROR" then
        raise notready description(name) additional(self) return ""
    end
    if buffer == "" then do
      self~endOfStream
      raise notready description(name) additional(self) return ""
    end
    data = buffer~left(min(max, buffer~length))
    if data~length < max then data ||= self~arrivedSince(max - data~length, .true)
    self~ready
  finally
    self~leaveRead(.context)
  end
  return data
halted:
  self~leaveRead(.context)
  raise propagate

/** chars: the bytes that have arrived; 1 if none have yet but the
    connection is open (more may come); 0 at its end. Never waits: not
    for a read that waits in another activity either (what arrives then
    is that read's, and the answer is 1; 0 once the socket is closed, as
    select then says it is ready: Rony, 4/12/2026). */
::method chars unguarded
  expose buffer atEnd closed st inputShut
  signal on halt name halted
  use strict arg
  if inputShut then return 0
  if closed, self~readBusy then return 0
  if buffer \== "" then return buffer~length
  if atEnd | closed | st == "ERROR" then return 0
  return self~look("C")
halted:
  raise propagate

/** lines: 1 while the connection can still deliver a line, 0 at its end.
    Never waits, as chars. */
::method lines unguarded
  expose buffer atEnd closed st inputShut
  signal on halt name halted
  use strict arg option = "N"
  if inputShut then return 0
  if closed, self~readBusy then return 0
  if buffer \== "" then return 1
  if atEnd | closed | st == "ERROR" then return 0
  return self~look("L")
halted:
  raise propagate

/** available: the bytes read and charIn can return without waiting; 0 if
    none have arrived, and at the end. Never waits: while a read waits in
    another activity, 0 (what arrives is that read's). */
::method available unguarded
  signal on halt name halted
  use strict arg
  return self~look("A")
halted:
  raise propagate

-- chars, lines and available: what has arrived comes into the buffer,
-- without waiting, and then the answer. While a read is under way in
-- another activity the buffer is that read's: 1 for chars and lines (more
-- may come; 0 if the socket is closed), 0 for available.
::method look private unguarded
  expose buffer atEnd closed st inputShut
  signal on halt name halted
  use arg what
  if inputShut then do
    self~drainInput
    return 0
  end
  if \self~tryEnterRead(.context) then do
    if what == "A" | closed then return 0
    return 1
  end
  do
    if \(atEnd | closed), st \== "ERROR" then
      if what == "A" | buffer == "" then self~fill(0, .true)
    select
      when what == "A" then n = buffer~length
      when buffer \== "" then do
        n = 1
        if what == "C" then n = buffer~length
      end
      when atEnd | closed | st == "ERROR" then n = 0
      otherwise n = 1
    end
  finally
    self~leaveRead(.context)
  end
  return n
halted:
  self~leaveRead(.context)
  raise propagate

/* ---- output ------------------------------------------------------------- */

/** lineOut(text): the text and a line end (CRLF unless lineEnd says
    otherwise). 0 when written; 1 and NOTREADY when not. */
::method lineOut unguarded
  expose lineEnd name
  signal on halt name halted
  use strict arg text = .nil
  if text == .nil then return 0
  if self~put(text~string || lineEnd) then return 0
  raise notready description(name) additional(self) return (1)
halted:
  raise propagate

/** charOut(text): the bytes. 0 when written; else the number of bytes
    not written, and NOTREADY. */
::method charOut unguarded
  expose name
  signal on halt name halted
  use strict arg text = .nil, start = .nil
  if start \== .nil then
    raise syntax 93.958
  if text == .nil then return 0
  text = text~string
  if self~put(text) then return 0
  raise notready description(name) additional(self) return (text~length)
halted:
  raise propagate

/** say(text): as lineOut, so that a socket can be .output's destination. */
::method say unguarded
  expose lineEnd name
  signal on halt name halted
  use strict arg text = ""
  if self~put(text~string || lineEnd) then return 0
  raise notready description(name) additional(self) return (1)
halted:
  raise propagate

/** flush: sends what bufferOutput has kept. "READY:" when sent (or when
    nothing was kept); else NOTREADY, and the description. */
::method flush unguarded
  expose desc name
  use strict arg
  signal on halt name halted
  if self~sendKept then return "READY:"
  raise notready description(name) additional(self) return (desc)
halted:
  raise propagate

/* ---- the connection ----------------------------------------------------- */

/** close: sends what bufferOutput has kept, then closes the connection.
    "READY:"; if what was kept could not be sent, NOTREADY and that
    description (the socket is closed all the same). Closing twice is
    harmless. With linger set, close first tells the peer that nothing
    more is coming and waits, at most that long, until the peer has closed
    its end too; if it has not, or the connection breaks, NOTREADY
    ("NOTREADY:TIMEOUT", or the error's description). */
::method close unguarded
  expose closed st desc name linger
  use strict arg
  signal on halt name halted
  sent = .true
  -- not behind a write under way in another activity: that write sends
  -- what was kept, and the close makes it end (its result says how)
  if \closed then sent = self~sendKept("TRY")
  self~drainInput               -- after shutdownInput: unread bytes would reset
  failure = desc
  if sent, \closed, linger \== .nil then do
    self~nShutdown                           -- what fails here, the wait reports
    r = self~nLingerWait(linger)
    loop while r[1] == "AGAIN"               -- see "HALT" in oosockets.cpp
      r = self~nLingerWait(r[2])
    end
    select
      when r[1] == "OK" then nop
      when r[1] == "TIMEOUT" then do
        sent = .false; failure = "NOTREADY:TIMEOUT"
        self~stopped("TIMEOUT")
      end
      otherwise
        sent = .false; failure = errorDescription(r)
        self~failedWith(r)
    end
  end
  self~nClose
  closed = .true
  st = "UNKNOWN"; desc = "UNKNOWN:"
  if sent then return "READY:"
  raise notready description(name) additional(self) return (failure)
halted:                         -- closed all the same (Rony, 26/12/2026): what was still kept is lost
  closed = .true
  st = "UNKNOWN"; desc = "UNKNOWN:"
  self~nClose
  self~dropKept
  raise propagate

/** abort: drops the connection at once (a TCP reset). What bufferOutput
    has kept, and what the system has not sent yet, is lost; the peer's
    next read or write fails ("connection reset by peer") instead of
    reading the end of the stream. "READY:". Harmless on a closed socket. */
::method abort unguarded
  expose closed st desc
  signal on halt name halted
  use strict arg
  -- The state first: a read or a write waiting in another activity fails
  -- once the socket goes (nAbort), and says so (ERROR:); set after it, the
  -- state could come last and hide that (Windows, bugs chain, 10/12/2026).
  closed = .true
  st = "UNKNOWN"; desc = "UNKNOWN:"
  self~nAbort
  self~dropKept                 -- a write under way drops it itself as it fails
  return "READY:"
halted:                         -- dropped all the same (nAbort twice is harmless)
  closed = .true
  st = "UNKNOWN"; desc = "UNKNOWN:"
  self~nAbort
  raise propagate

/** shutdownOutput: tells the peer nothing more is coming (it reads the
    end of the stream); this end can still read. */
::method shutdownOutput unguarded
  expose name
  use strict arg
  signal on halt name halted
  if \self~sendKept then
    raise notready description(name) additional(self) return (1)
  r = self~nShutdown
  if r[1] == "OK" then return 0
  self~failed(r)
  raise notready description(name) additional(self) return (1)
halted:
  raise propagate

/** shutdownInput: this end reads no more (Java's shutdownInput). From now
    on every read is at the end of the stream (NOTREADY, "NOTREADY:EOF"),
    chars, lines and available are 0, and what had arrived and was not read
    is dropped; writing goes on as before. What the peer sends afterwards
    is taken in and thrown away whenever this socket is used (to read, to
    write, in select, at close): the peer is not told, and its writes go on
    succeeding. A read waiting in another activity ends as at the end of
    the stream. 0; on a closed socket, NOTREADY and 1. The systems' own
    shutdown of the input is not used: what it does differs from system to
    system (on Windows and macOS the connection is reset when the peer goes
    on sending). */
::method shutdownInput unguarded
  expose closed inputShut name st desc
  signal on halt name halted
  use strict arg
  if closed then do
    self~stopped("closed")
    raise notready description(name) additional(self) return (1)
  end
  inputShut = .true             -- a read under way sees it within a slice
  self~drainInput
  return 0
halted:
  raise propagate

::method state unguarded
  expose st
  use strict arg
  return st

/** As for streams: "READY:", "NOTREADY:EOF", "NOTREADY:TIMEOUT",
    "ERROR:ECONNRESET connection reset by peer", "UNKNOWN:" once closed. */
::method description unguarded
  expose desc
  use strict arg
  return desc

/** failure: why the last read or write (or close, with linger) that raised
    NOTREADY could not go on, as an Array: the items that the additional
    array of a SYNTAX condition of ooSockets has (the text, the error's
    name, its number, the system's text, the layer, and the kind of
    failure, "TIMEOUT", "CLOSED", "CERTIFICATE"...; five more for a revoked
    certificate). What works afterwards does not take it back. .nil while
    there was none. */
::method failure unguarded
  expose lastFailure
  use strict arg
  if \var("lastFailure") then return .nil
  return lastFailure~copy

/** remoteAddress, remotePort: the other end's; through a proxy, the proxy's,
    but for a connection accepted there (TCPServerSocket~viaProxy), which has
    those of who connected, as the proxy says. */
::method remoteAddress unguarded
  expose throughAddress
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] \== "OK" then return ""
  if var("throughAddress") then return throughAddress
  return r[2]
halted:
  raise propagate

::method remotePort unguarded
  expose throughPort
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] \== "OK" then return 0
  if var("throughPort") then return throughPort
  return r[3]
halted:
  raise propagate

::method localAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method localPort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** The line end lineOut writes: "0d0a"x (CRLF) unless set. */
::attribute lineEnd get unguarded
::attribute lineEnd set unguarded
  expose lineEnd
  use strict arg value
  lineEnd = value~string

/** Seconds a read may wait (fractions allowed); .nil, the default: as
    long as it takes. An expired timeout is NOTREADY ("NOTREADY:TIMEOUT");
    the socket stays usable. */
::attribute readTimeout get unguarded
::attribute readTimeout set unguarded
  expose readTimeout
  use strict arg value
  readTimeout = checkTimeout(value, "TCPSocket~readTimeout=", "value")

/** Seconds a write may wait; .nil, the default: as long as it takes. */
::attribute writeTimeout get unguarded
::attribute writeTimeout set unguarded
  expose writeTimeout
  use strict arg value
  writeTimeout = checkTimeout(value, "TCPSocket~writeTimeout=", "value")

/** .true when writes are kept in a buffer, .false (the default) when each
    goes out when written. Set to .true (a 65536-byte buffer), to a
    number of bytes, or to .false (which sends what was kept). 1 and 0
    are .true and .false. */
::attribute bufferOutput get unguarded
  use strict arg
  return self~keepSize > 0
::attribute bufferOutput set unguarded
  expose name
  signal on halt name halted
  use strict arg value
  select
    when value == .true then size = 65536
    when value == .false then size = 0
    when isWhole(value), value > 0 then size = value + 0
    otherwise
      raise syntax 88.917 array("bufferOutput", "must be .true, .false or a positive whole number of bytes; found" value)
  end
  self~enterWrite(.context)                            -- see SocketOutput
  do
    ok = self~sendKept("HELD")
    if ok then self~keepSize = size
  finally
    self~leaveWrite(.context)
  end
  if \ok then
    raise notready description(name) additional(self)
  return
halted:
  self~leaveWrite(.context)
  raise propagate

/** .true when small writes go out at once (TCP_NODELAY), .false (the
    system's default) when the system may wait briefly to join them
    (Nagle's algorithm). */
::attribute noDelay get unguarded
  signal on halt name halted
  use strict arg
  r = self~nNoDelay(-1)
  if r[1] == "OK" then return r[2] == 1
  return .false
halted:
  raise propagate
::attribute noDelay set unguarded
  expose name
  signal on halt name halted
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("noDelay", value)
  r = self~nNoDelay(value)
  if r[1] \== "OK" then do
    self~failed(r)
    raise notready description(name) additional(self)
  end
  return
halted:
  raise propagate

/** .false (the default): a connection without traffic is never checked.
    .true: the system probes the peer now and then (TCP keep-alive), and a
    peer that is gone makes a waiting read, or the next read or write,
    fail. When and how often: keepAliveIdle, keepAliveInterval and
    keepAliveCount, each the system's own until it is set (typically the
    first probe after two hours). 1 and 0 are .true and .false. */
::attribute keepAlive get unguarded
  signal on halt name halted
  use strict arg
  r = self~nKeepAlive(-1)
  if r[1] \== "OK" then return .false
  return r[2] == 1
halted:
  raise propagate
::attribute keepAlive set unguarded
  signal on halt name halted
  use strict arg value
  select
    when value == .true then r = self~nKeepAlive(1)
    when value == .false then r = self~nKeepAlive(0)
    otherwise
      raise syntax 88.927 array("keepAlive", value)
  end
  if r[1] \== "OK" then self~optionFailed(r)
  return
halted:
  raise propagate

/** The seconds without traffic before the first keep-alive probe: a whole
    number, 1 or more. Reads back what was set, or .nil while it is the
    system's own (often two hours). It counts once keepAlive is .true, and
    does not turn the probes on itself. Where the system cannot set it for
    one socket (OpenBSD), SYNTAX 48.3 (ENOPROTOOPT). */
::attribute keepAliveIdle get unguarded
  expose keepIdle
  signal on halt name halted
  use strict arg
  return keepIdle
halted:
  raise propagate
::attribute keepAliveIdle set unguarded
  expose keepIdle
  signal on halt name halted
  use strict arg value
  if \value~isA(.String) then signal bad
  if \value~dataType("W") then signal bad
  if value < 1 then signal bad
  r = self~nKeepOption("D", value + 0)
  if r[1] \== "OK" then self~optionFailed(r)
  keepIdle = value + 0
  return
bad:
  raise syntax 88.905 array("keepAliveIdle", value)
halted:
  raise propagate

/** The seconds between two keep-alive probes that get no answer
    (TCP_KEEPINTVL): a whole number, 1 or more. Reads back what was set, or
    .nil while it is the system's own (often 75 seconds). Where the system
    cannot set it for one socket, SYNTAX 48.3 (ENOPROTOOPT). See
    keepAlive, which turns the probes on. */
::attribute keepAliveInterval get unguarded
  expose keepInterval
  signal on halt name halted
  use strict arg
  return keepInterval
halted:
  raise propagate
::attribute keepAliveInterval set unguarded
  expose keepInterval
  signal on halt name halted
  use strict arg value
  if \value~isA(.String) then signal bad
  if \value~dataType("W") then signal bad
  if value < 1 then signal bad
  r = self~nKeepOption("I", value + 0)
  if r[1] \== "OK" then self~optionFailed(r)
  keepInterval = value + 0
  return
bad:
  raise syntax 88.905 array("keepAliveInterval", value)
halted:
  raise propagate

/** How many keep-alive probes without an answer end the connection
    (TCP_KEEPCNT): a whole number, 1 or more. Reads back what was set, or
    .nil while it is the system's own. As keepAliveInterval. */
::attribute keepAliveCount get unguarded
  expose keepCount
  signal on halt name halted
  use strict arg
  return keepCount
halted:
  raise propagate
::attribute keepAliveCount set unguarded
  expose keepCount
  signal on halt name halted
  use strict arg value
  if \value~isA(.String) then signal bad
  if \value~dataType("W") then signal bad
  if value < 1 then signal bad
  r = self~nKeepOption("C", value + 0)
  if r[1] \== "OK" then self~optionFailed(r)
  keepCount = value + 0
  return
bad:
  raise syntax 88.905 array("keepAliveCount", value)
halted:
  raise propagate

/** .nil (the default): close returns at once, and the system goes on
    sending what was written; the program does not learn whether it
    arrived. A number of seconds (more than 0, fractions allowed): close
    waits, at most that long, until the peer has closed its end, which it
    does after reading everything; see close. (To drop a connection
    without sending the rest: abort.) */
::attribute linger get unguarded
::attribute linger set unguarded
  expose linger
  use strict arg value
  if value \== .nil then do
    if \value~isA(.String) then signal bad
    if \value~dataType("N") then signal bad
    if value <= 0 then signal bad
    value = value + 0
  end
  linger = value
  return
bad:
  raise syntax 88.917 array("linger", "must be .nil or a number of seconds greater than 0; found" value)

/** The size in bytes of the system's buffer for what arrives (SO_RCVBUF).
    Reading it gives what the system says, which is not always what was
    set: every system has its limits, and Linux reports twice the size
    asked for. 0 on a closed socket. */
::attribute receiveBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("R", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute receiveBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  r = self~nBufferSize("R", checkBufferSize(value, "TCPSocket~receiveBufferSize="))
  if r[1] \== "OK" then self~optionFailed(r)
  return
halted:
  raise propagate

/** The size in bytes of the system's buffer for what is sent (SO_SNDBUF);
    as receiveBufferSize. */
::attribute sendBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("S", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute sendBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  r = self~nBufferSize("S", checkBufferSize(value, "TCPSocket~sendBufferSize="))
  if r[1] \== "OK" then self~optionFailed(r)
  return
halted:
  raise propagate

/* ---- TLS ---------------------------------------------------------------- */

/** startTLS([host [, options]]): TLS on this connection from now on (what
    SMTP, IMAP or FTP do after STARTTLS). host is the name the server's
    certificate must have; without it, the host this socket was made with
    (a UnixSocket without a path has none, and must be given it).
    options: a TLSOptions (certificates trusted, the client's own
    certificate for a server that asks for one, pins). The handshake waits
    at most readTimeout. Not making it is a SYNTAX condition, 48.4, and the
    socket is closed. */
::method startTLS unguarded
  expose peerHost readTimeout
  signal on halt name halted
  use strict arg host = .nil, options = .nil
  if host == .nil then host = peerHost
  self~enterRead(.context)                             -- the handshake reads and writes
  do
    self~enterWrite(.context)
    do
      self~handshake(host~string, options, readTimeout, "TCPSocket~startTLS")
    finally
      self~leaveWrite(.context)
    end
  finally
    self~leaveRead(.context)
  end
  return
halted:
  self~leaveWrite(.context)
  self~leaveRead(.context)
  raise propagate

/** .true once TLS has started (TLSSocket, or startTLS). */
::method secure unguarded
  expose tls
  use strict arg
  return tls

/** resumed: .true if the handshake resumed an earlier session with the peer
    (TLSOptions~resumption); .false otherwise, without TLS too. */
::method resumed unguarded
  use strict arg
  return self~nResumed

/** The TLS protocol in use ("TLSv1.3", "TLSv1.2"); "" without TLS. On a
    socket a TLSServerSocket accepted, whose handshake has not been made
    yet, it is made now, as peerCertificate makes it: waiting at most
    readTimeout, and if it fails NOTREADY is raised and "" returned. */
::method protocol unguarded
  expose name
  use strict arg
  signal on halt name halted
  if \self~handshakeMade then
    raise notready description(name) additional(self) return ("")
  return self~nTLSInfo[2]
halted:
  raise propagate

/** The TLS cipher suite in use ("TLS_AES_256_GCM_SHA384"); "" without TLS.
    As protocol on an accepted socket whose handshake has not been made. */
::method cipher unguarded
  expose name
  use strict arg
  signal on halt name halted
  if \self~handshakeMade then
    raise notready description(name) additional(self) return ("")
  return self~nTLSInfo[3]
halted:
  raise propagate

/** The application protocol chosen in the TLS handshake (ALPN,
    TLSOptions~protocols): "h2", "http/1.1", ...; "" when none was (one end
    offered none), and without TLS. As protocol on an accepted socket
    whose handshake has not been made. */
::method applicationProtocol unguarded
  expose name
  use strict arg
  signal on halt name halted
  if \self~handshakeMade then
    raise notready description(name) additional(self) return ("")
  return self~nTLSInfo[5]
halted:
  raise propagate

/** The name the client asked for in the TLS handshake (SNI): on a socket a
    TLSServerSocket accepted (or after startTLSServer), the one its
    certificate was chosen for (TLSOptions~certificate); on a client's,
    the one it sent (none for an address). "" when there was none, and
    without TLS. As protocol on an accepted socket whose handshake has not
    been made, but if it fails, NOTREADY returns the name asked for: whom
    the client wanted. */
::method serverName unguarded
  expose name
  use strict arg
  signal on halt name halted
  if \self~handshakeMade then
    raise notready description(name) additional(self) return (self~nTLSInfo[6])
  return self~nTLSInfo[6]
halted:
  raise propagate

/** acceptedIssuers: the authorities a server named when it asked this
    client for a certificate (a server with TLSOptions~clientCertificate
    names the certificates it trusts), an array of names in the form of
    Certificate's subject, in the server's order: which of its certificates
    a client could present. Empty when the server did not ask, or named
    none; on a server's socket; and without TLS. (Windows' own TLS decides
    the list a server sends, and gives a client only a TLS 1.2 server's:
    see the chapter.) */
::method acceptedIssuers unguarded
  expose tls
  signal on halt name halted
  use strict arg
  if \tls then return .array~new
  return issuerNames(self~nAcceptedIssuers)
halted:
  raise propagate

/** peerCertificate: the certificate the other end presented in the TLS
    handshake, a Certificate: the server's, for a client; the client's, for
    a server that asked for one (TLSOptions~clientCertificate). .nil
    without TLS, and when the other end presented none. It has been
    verified: the handshake fails otherwise. On a socket a TLSServerSocket
    accepted, whose handshake has not been made yet (it happens on the
    first read or write), it is made now, waiting at most readTimeout; if
    it fails, NOTREADY is raised, as a read would, and .nil returned. Still
    there once the socket is closed. */
::method peerCertificate unguarded
  expose name
  use strict arg
  signal on halt name halted
  chain = self~peerChain
  if chain == .nil then
    raise notready description(name) additional(self) return (.nil)
  if chain~items == 0 then return .nil
  return chain[1]
halted:
  raise propagate

/** peerCertificates: an array of the certificates the other end presented,
    its own first, then the one that signed it, and so on, as far as it
    sent them (the root is usually not sent). Empty without TLS and when
    it presented none. Only the first has been verified for what it is; the
    others helped. As peerCertificate otherwise. */
::method peerCertificates unguarded
  expose name
  use strict arg
  signal on halt name halted
  chain = self~peerChain
  if chain == .nil then
    raise notready description(name) additional(self) return (.array~new)
  return chain~copy
halted:
  raise propagate

/** proxyCertificate: the certificate that the https:// proxy of viaProxy
    presented, a Certificate, verified as proxyOptions said; .nil if the
    connection goes through no such proxy. peerCertificate is the host's.
    Still there once the socket is closed. */
::method proxyCertificate unguarded
  signal on halt name halted
  use strict arg
  chain = self~proxyChain
  if chain~items == 0 then return .nil
  return chain[1]
halted:
  raise propagate

/** proxyCertificates: an array of the certificates that the https:// proxy
    presented, its own first, as peerCertificates has the host's; empty if
    the connection goes through no such proxy. */
::method proxyCertificates unguarded
  signal on halt name halted
  use strict arg
  return self~proxyChain~copy
halted:
  raise propagate

-- The https:// proxy's certificates, as Certificates (made once).
::method proxyChain private unguarded
  expose proxyDers proxyChainKept
  signal on halt name halted
  if var("proxyChainKept") then return proxyChainKept
  if \var("proxyDers") then return .array~new
  proxyChainKept = certificateChain(proxyDers)
  return proxyChainKept
halted:
  raise propagate

/** stapledResponse: the OCSP response the server stapled for its
    certificate, an OCSPResponse, checked in the handshake (see
    TLSOptions~ocspStapling); .nil if it stapled none, the client did not
    ask, on a server's socket, and without TLS. Still there once the
    socket is closed. */
::method stapledResponse unguarded
  expose name
  use strict arg
  signal on halt name halted
  all = self~stapledAll
  if all == .nil then
    raise notready description(name) additional(self) return (.nil)
  if all~items == 0 then return .nil
  return all[1]
halted:
  raise propagate

/** stapledResponses: the OCSP responses the server stapled, an Array with
    one item for each certificate of peerCertificates, in its order: an
    OCSPResponse, or .nil where it stapled none (TLS 1.2 staples only the
    server's own; TLS 1.3 may staple the chain's too, which ooSockets gets
    with OpenSSL 3.6 or later only). As stapledResponse otherwise. */
::method stapledResponses unguarded
  expose name
  use strict arg
  signal on halt name halted
  all = self~stapledAll
  if all == .nil then
    raise notready description(name) additional(self) return (.array~new)
  return all~copy
halted:
  raise propagate

-- The responses, as OCSPResponses (made once), one per certificate of the
-- peer's chain; .nil as peerChain.
::method stapledAll private unguarded
  expose tls stapledKept
  signal on halt name halted
  if symbol("stapledKept") == "VAR" then return stapledKept
  if \tls then return .array~new
  chain = self~peerChain
  if chain == .nil then return .nil
  stapledKept = stapledList(self~nStapled, chain)
  return stapledKept
halted:
  raise propagate

-- The peer's certificates, as Certificates (made once); .nil if the
-- handshake of an accepted socket, made now, failed (the state says how).
-- The native layer keeps them from the end of the handshake on, also once
-- the connection has failed or is closed.
::method peerChain private unguarded
  expose tls peerChain
  signal on halt name halted
  if peerChain \== .nil then return peerChain
  if \tls then return .array~new
  if \self~handshakeMade then return .nil
  r = self~nPeerCertificates
  if r[1] \== "OK" then return .array~new
  peerChain = certificateChain(r[2])
  return peerChain
halted:
  raise propagate

-- Makes the handshake of a socket a TLSServerSocket accepted, if it has not
-- been made yet (it happens on the first read or write, or here: for
-- peerCertificate, protocol and cipher), waiting at most readTimeout.
-- .false if it failed: the state says how, as after a read.
::method handshakeMade private unguarded
  expose tls readTimeout st desc
  signal on halt name halted
  if \tls then return .true
  r = self~nPeerCertificates
  if r[1] \== "PENDING" then return .true      -- made, or no TLS any more
  timeout = readTimeout
  if timeout == .nil then timeout = -1
  self~enterRead(.context)                             -- the handshake reads and writes
  do
    self~enterWrite(.context)
    do
      r = self~nTLSMore(timeout)
      loop while r[1] == "AGAIN" | r[1] == "REVOCATION"
        if r[1] == "AGAIN" then r = self~nTLSMore(r[2])
        else r = self~nTLSMore(self~fetchRound(r))   -- see fetchRound
      end
    finally
      self~leaveWrite(.context)
    end
  finally
    self~leaveRead(.context)
  end
  select
    when r[1] == "OK" then return .true
    when r[1] == "TIMEOUT" then do
      self~stopped("TIMEOUT")
    end
    -- as a read's: "ERROR:TLS handshake failed: ..."
    when r[6] == "SOCKET" then self~failed(r)
    when r[2]~abbrev("handshake failed: ") then do
      st = "ERROR"; desc = "ERROR:TLS" r[2]
      self~failedWith(r)
    end
    otherwise
      st = "ERROR"; desc = "ERROR:TLS handshake failed:" r[2]
      self~failedWith(r)
  end
  return .false
halted:
  self~leaveWrite(.context)
  self~leaveRead(.context)
  raise propagate

/** startTLSServer(options): the server's side of TLS on this connection,
    from now on (an SMTP server after STARTTLS). options: a TLSOptions with
    the server's certificate (and clientCertificate, to ask the client for
    one). The handshake is made now, waiting at most readTimeout; not making
    it is a SYNTAX condition, 48.4, and the socket is closed. */
::method startTLSServer unguarded
  expose tls closed st desc peerHost peerPort readTimeout fetchLimit
  signal on halt name halted
  use strict arg options
  settings = serverSettings(options, "TCPSocket~startTLSServer")
  where = self~optionWhere
  self~enterRead(.context)                             -- the handshake reads and writes
  do
    self~enterWrite(.context)
    do
      self~beforeHandshake(where)
      timeout = readTimeout
      if timeout == .nil then timeout = -1
      fetchLimit = options~onlineRevocationTimeout
      r = self~nStartTLSServer(settings, timeout)
      loop while r[1] == "AGAIN" | r[1] == "REVOCATION"
        if r[1] == "AGAIN" then r = self~nTLSMore(r[2])
        else r = self~nTLSMore(self~fetchRound(r))   -- see fetchRound
      end
    finally
      self~leaveWrite(.context)
    end
  finally
    self~leaveRead(.context)
  end
  if r[1] == "OK" then do
    tls = .true
    return
  end
  self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
  if r[1] == "TIMEOUT" then
    raise syntax 48.4 additional (failureItems("timed out" where, "ETIMEDOUT", 0, "", "TLS"))
  raise syntax 48.4 additional (withMore(failureItems(r[2] where, r[3], r[4], r[5], r[6]), r))
halted:
  self~leaveWrite(.context)
  self~leaveRead(.context)
  raise propagate

/** host:port, as given or as accepted ("[::1]:8888" for IPv6). */
/** makeArray: every line until the peer closes its side (arrayIn), so that
    DO line OVER socket reads a connection to its end, as it reads a file
    (Rony's R4, 18/12/2026). A readTimeout that expires ends it too. */
::method makeArray unguarded
  signal on halt name halted
  use strict arg
  return self~arrayIn
halted:
  raise propagate

/** supplier: gives the lines one by one, as they come, each with its number
    as its index: do with item line over socket~supplier works on a
    connection that stays open, without waiting for its end. Making it
    waits for the first line; it ends where lineIn raises NOTREADY (a line
    without its end is given first, as arrayIn gives it). */
::method supplier unguarded
  signal on halt name halted
  use strict arg
  return .LineSupplier~new(self)
halted:
  raise propagate

/** readable([timeout [, mode]]): .true when the socket is ready, waiting
    for it up to timeout seconds (.nil, the default: as long as it takes;
    0: no wait). mode as in Network~select: "R" (default), "L", "W", "U". */
::method readable unguarded
  signal on halt name halted
  use strict arg timeout = .nil, mode = "R"
  return .Network~selectFor(.array~of(self), timeout, mode, "TCPSocket~readable")~items > 0
halted:
  raise propagate

::method string unguarded
  expose name
  use strict arg
  return name

-- SocketLoop: was it closed by this program?
::method closedHere package unguarded
  expose closed
  signal on halt name halted
  return closed
halted:
  raise propagate

-- SocketLoop: has the connection ended, or failed, with nothing left to read?
-- For who writes ("W", "S"), only a failure: a peer that has said all it had
-- to say may still read.
::method overNow package unguarded
  expose buffer atEnd inputShut st
  signal on halt name halted
  use arg mode
  if pos(mode, "WS") > 0 then return st == "ERROR"
  return buffer == "" & (atEnd | inputShut | st == "ERROR")
halted:
  raise propagate

-- SocketLoop: readyNow, but for who writes the end of what is read says nothing.
::method loopReady package unguarded
  expose closed st
  signal on halt name halted
  use arg mode
  if pos(mode, "WS") > 0 then return closed | st == "ERROR"
  return self~readyNow(mode)
halted:
  raise propagate

-- select: ready without asking the system?
::method readyNow package unguarded
  expose buffer atEnd closed st inputShut late
  use arg mode, inside = .false                -- inside: by who holds the read gate
  if closed | st == "ERROR" then return .true
  if var("late"), late \== .nil then return .true
  if mode == "W" then return .false          -- the system's to say, also when the input has ended
  if atEnd | inputShut then return .true
  if mode == "U" then return .false          -- the system's to say (P5)
  if \inside, self~readBusy then return .false   -- what arrives is that read's
  if mode == "R" then return buffer \== ""
  if mode == "L" then return buffer~pos("0a"x) > 0
  return .false

-- select: what has arrived comes into the buffer, without waiting;
-- before that (first), what was kept to send goes out, as much of it as
-- goes without waiting (the rest, before the next read). Neither is done
-- while another activity reads, or writes: that read or write does it.
-- For a SocketLoop (mode: what it waits for), returns whether the socket is
-- ready, or .nil if another activity reads it. Said before the gate is left:
-- who comes next may take a line of the buffer, and the loop, that would only
-- see a read under way, has to look again for the others.
::method fillNow package unguarded
  expose atEnd closed st byLoop
  signal on halt name halted
  use arg first, mode = .nil
  mine = mode \== .nil                         -- a SocketLoop's own look
  self~drainInput
  if atEnd | closed | st == "ERROR" then return .true
  if first, self~keptLength > 0 then do
    r = self~sendKeptNow
    if r \== .nil then
      if r[1] \== "OK", r[1] \== "TIMEOUT" then do
        self~failed(r)
        return .true
      end
  end
  if \self~tryEnterRead(.context) then return .nil
  isReady = .true
  do
    byLoop = mine
    -- again while TLS has more that has arrived: the system does not know of it
    do until r \== "OK" | \self~nHeld
      r = self~fill(0, .true)
    end
    if mine then isReady = self~readyNow(mode, .true)
  finally
    byLoop = .false
    self~leaveRead(.context)
  end
  return isReady
halted:
  byLoop = .false
  self~leaveRead(.context)
  raise propagate

-- The SocketLoop that has this socket, or .nil: told of what others read here.
::method "loop=" package unguarded
  expose loop
  signal on halt name halted
  use arg loop
  return
halted:
  raise propagate
::method loop package unguarded
  expose loop
  signal on halt name halted
  if var("loop") then return loop
  return .nil
halted:
  raise propagate

/* ---- private ------------------------------------------------------------ */

-- The client's side of the TLS handshake. timeout: .nil, as long as it
-- takes. On failure the socket is closed and a SYNTAX condition raised.
-- The caller holds both gates (ReadGate, SocketOutput).
::method handshake private unguarded
  expose closed st desc peerPort tls
  signal on halt name halted
  use arg host, options, timeout, who
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  call checkHostString host
  where = "(" || host || ", port" peerPort")"
  if peerPort == "" then where = "(" || unixShown(host) || ")"   -- a UnixSocket (P16)
  call clientStaples options, where
  if peerPort \== "" then call checkServerName host, where
  self~beforeHandshake(where)
  if options == .nil then options = .TLSOptions~new
  if timeout == .nil then timeout = -1
  r = self~shakeHands(host, options, timeout, peerPort)
  if r[1] == "OK" then do
    tls = .true
    -- TLSOptions~pin: verified as ever, the server's certificate must
    -- also be one of those pinned, before anything is sent or read
    if options~pinned(self~nPeerCertificates) then do
      self~nSessionGood                      -- TLSOptions~resumption: only now
      return
    end
    self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
    raise syntax 48.4 additional (failureItems("certificate is not one of those pinned" where, "", 0, "", "TLS"))
  end
  self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
  if r[1] == "TIMEOUT" then
    raise syntax 48.4 additional (failureItems("timed out" where, "ETIMEDOUT", 0, "", "TLS"))
  raise syntax 48.4 additional (withMore(failureItems(r[2] where, r[3], r[4], r[5], r[6]), r))
halted:
  raise propagate

-- The client's handshake itself, with host or with a proxy: the native
-- layer's last answer. timeout: -1, as long as it takes. port: its sessions
-- are kept by it (resumption); "", a UnixSocket's, which keeps none.
::method shakeHands private unguarded
  signal on halt name halted
  use arg host, options, timeout, port
  where = ""
  if port \== "" then where = "TLS" port
  r = self~nStartTLS(host, options~settings(where), timeout)
  fetching = .nil                            -- see RevocationFetching
  loop while r[1] == "AGAIN" | r[1] == "REVOCATION"
    if r[1] == "AGAIN" then r = self~nTLSMore(r[2])
    else do
      if fetching == .nil then fetching = .RevocationFetching~new(options~onlineRevocationTimeout)
      f = fetching~round(r[3], r[2])
      self~nRevocationFetched(f[1], f[2])
      r = self~nTLSMore(f[3])
    end
  end
  return r
halted:
  raise propagate

-- What must hold before either side's handshake (both gates held).
::method beforeHandshake private unguarded
  expose buffer closed st desc tls inputShut
  signal on halt name halted
  use arg where
  if tls then
    raise syntax 48.4 additional (failureItems("TLS has already started on this connection" where, "", 0, "", "TLS"))
  if closed then
    raise syntax 48.4 additional (failureItems("the socket is closed" where, "EBADF", 0, "", "SOCKET"))
  if inputShut then
    raise syntax 48.4 additional (failureItems("the input has been shut down" where, "", 0, "", "SOCKET"))
  if \self~sendKept("HELD") then
    raise syntax 48.4 additional (failureItems("what was kept to send could not be sent" where, "", 0, "", "SOCKET"))
  if buffer \== "" then do
    -- Bytes that came before the handshake, in clear, would be taken as
    -- if they had come over TLS (the STARTTLS injection attacks).
    self~nClose; closed = .true; st = "UNKNOWN"; desc = "UNKNOWN:"
    raise syntax 48.4 additional (failureItems("data arrived before the TLS handshake" where, "", 0, "", "TLS"))
  end
  return
halted:
  raise propagate

-- What has arrived (up to max bytes) and is not in the buffer yet, for read
-- and, left where it is, for peek (looking .true); "" if nothing has. Never
-- waits. An error is kept for the next read (late): what came before it is
-- returned first. Called by who holds the read gate.
::method arrivedSince private unguarded
  expose atEnd closed inputShut late
  signal on halt name halted
  use arg max, looking
  if atEnd | closed | inputShut then return ""
  if var("late"), late \== .nil then return ""
  if looking then r = self~nPeek(max, 0)
  else r = self~nRecv(max, 0)
  select case r[1]
    when "OK" then return r[2]
    when "EOF" then atEnd = .true
    when "TIMEOUT", "AGAIN", "REVOCATION" then nop
    otherwise late = r
  end
  return ""
halted:
  raise propagate

-- Is there an error that arrivedSince, or a poll, met? The system tells it
-- once; the read that comes next says it, and the state is its. A poll
-- (poll .true) leaves it for that read.
::method lateFailure private unguarded
  expose late
  signal on halt name halted
  use arg poll
  if \var("late") then return .false
  if late == .nil then return .false
  r = late
  if \poll then late = .nil
  self~failed(r)
  return .true
halted:
  raise propagate

-- Reads what arrives into the buffer. "OK", "EOF", "TIMEOUT" or "ERROR";
-- the state is set for the last three, but a poll (chars and lines, which
-- only look: timeout 0, poll .true) leaves it alone when nothing has come.
-- A read whose readTimeout is 0 is not a poll: its NOTREADY has its
-- description, as with any other timeout. Called only by who holds the
-- read gate (ReadGate), so the buffer is its own.
::method fill private unguarded
  expose buffer atEnd closed st desc inputShut late loop byLoop
  signal on halt name halted
  use arg timeout, poll = .false
  if closed then do
    self~stopped("closed")
    return "ERROR"
  end
  if inputShut then do
    self~discardInput
    return "EOF"
  end
  if self~lateFailure(poll) then return "ERROR"
  if timeout == .nil then timeout = -1
  -- About to wait: what was kept goes out first (it may be the request
  -- whose reply this read is waiting for).
  if \poll, self~keptLength > 0 then
    if \self~sendKept then do
      if st == "NOTREADY", desc == "NOTREADY:TIMEOUT" then return "TIMEOUT"
      return "ERROR"
    end
  r = self~nRecv(65536, timeout)
  -- "REVOCATION": see fetchRound (a poll does not wait for it)
  loop while (r[1] == "AGAIN" | (r[1] == "REVOCATION" & \poll)), \inputShut
    if r[1] == "AGAIN" then r = self~nRecv(65536, r[2])   -- see "HALT" in oosockets.cpp
    else r = self~nRecv(65536, self~fetchRound(r))
  end
  if inputShut then do                       -- shutdownInput, while it waited
    self~discardInput
    return "EOF"
  end
  if r[1] == "REVOCATION" then return "TIMEOUT"
  select
    when r[1] == "OK" then do
      buffer = buffer || r[2]
      -- what the reader leaves there, the system does not report again
      if var("loop") then if loop \== .nil then
        if \(var("byLoop") & byLoop == .true) then loop~readElsewhere(self)
      return "OK"
    end
    when r[1] == "EOF" then do
      atEnd = .true
      return "EOF"
    end
    when r[1] == "TIMEOUT" then do
      if \poll then do
        self~stopped("TIMEOUT")
      end
      return "TIMEOUT"
    end
    otherwise
      if poll then late = r                  -- the next read says it: see lateFailure
      self~failed(r)
      return "ERROR"
  end
  return
halted:
  raise propagate

-- As fill, but what has arrived stays where it is (peek): "OK" and the
-- bytes, "EOF", "TIMEOUT" or "ERROR". Called by who holds the read gate.
::method peekWire private unguarded
  expose atEnd closed st desc inputShut
  signal on halt name halted
  use arg max, timeout
  if closed then do
    self~stopped("closed")
    return .array~of("ERROR")
  end
  if inputShut then do
    self~discardInput
    return .array~of("EOF")
  end
  if self~lateFailure(.false) then return .array~of("ERROR")
  if timeout == .nil then timeout = -1
  if self~keptLength > 0 then                -- as fill: what was kept goes first
    if \self~sendKept then do
      if st == "NOTREADY", desc == "NOTREADY:TIMEOUT" then return .array~of("TIMEOUT")
      return .array~of("ERROR")
    end
  r = self~nPeek(max, timeout)
  loop while (r[1] == "AGAIN" | r[1] == "REVOCATION"), \inputShut
    if r[1] == "AGAIN" then r = self~nPeek(max, r[2])     -- see "HALT" in oosockets.cpp
    else r = self~nPeek(max, self~fetchRound(r))         -- see fetchRound
  end
  if inputShut then do                       -- shutdownInput, while it waited
    self~discardInput
    return .array~of("EOF")
  end
  select
    when r[1] == "OK" then return r
    when r[1] == "EOF" then do
      atEnd = .true
      return r
    end
    when r[1] == "TIMEOUT" then do
      self~stopped("TIMEOUT")
      return r
    end
    otherwise
      self~failed(r)
      return .array~of("ERROR")
  end
  return
halted:
  raise propagate

-- Writes all of data (or keeps it, see bufferOutput). .true when written
-- or kept; else the state says why.
::method put private unguarded
  expose closed st desc writeTimeout
  signal on halt name halted
  use arg data
  if closed then do
    self~stopped("closed")
    return .false
  end
  self~drainInput                            -- see shutdownInput
  timeout = writeTimeout
  if timeout == .nil then timeout = -1
  self~enterWrite(.context)                            -- see SocketOutput
  do
    if closed then r = .nil                  -- closed while it waited
    else r = self~keep(data, timeout)
  finally
    self~leaveWrite(.context)
  end
  if r == .nil then do
    self~stopped("closed")
    return .false
  end
  return self~sent(r)
halted:
  self~leaveWrite(.context)
  raise propagate

-- Sends what was kept. .true when sent (or nothing was kept); else the
-- state says why. how: "WAIT", after a write under way in another
-- activity; "TRY", not then (.true: that write sends what was kept, and
-- its result says how it went); "HELD", the caller holds the write gate.
::method sendKept private unguarded
  expose closed st desc writeTimeout
  signal on halt name halted
  use arg how = "WAIT"
  if self~keptLength == 0 then return .true
  if closed then do
    self~stopped("closed")
    return .false
  end
  timeout = writeTimeout
  if timeout == .nil then timeout = -1
  if how == "HELD" then return self~sent(self~sendAllKept(timeout))
  if how == "TRY" then do
    if \self~tryEnterWrite(.context) then return .true
  end
  else self~enterWrite(.context)
  do
    r = self~sendAllKept(timeout, how == "TRY")
  finally
    self~leaveWrite(.context)
  end
  return self~sent(r)
halted:
  self~leaveWrite(.context)
  raise propagate

-- select: sends of what was kept what goes without waiting. nSend's
-- result; .nil while a write is under way (it sends what was kept). By
-- pushKept: of much data, a tenth of a second at most, and the others wait no more.
::method sendKeptNow private unguarded
  signal on halt name halted
  if \self~tryEnterWrite(.context) then return .nil
  do
    r = self~pushKept
  finally
    self~leaveWrite(.context)
  end
  return r
halted:
  self~leaveWrite(.context)
  raise propagate

-- The state after a send's result.
::method sent private unguarded
  expose st desc
  signal on halt name halted
  use arg r
  if r[1] == "OK" then do
    self~ready
    return .true
  end
  if r[1] == "TIMEOUT" then do
    self~stopped("TIMEOUT")
    return .false
  end
  self~failed(r)
  return .false
halted:
  raise propagate

::method ready private unguarded
  expose st desc
  st = "READY"; desc = "READY:"

-- A read found nothing more: the end of the stream, or, if it had not come,
-- the socket closed by this program.
::method endOfStream private unguarded
  expose closed
  signal on halt name halted
  if closed then self~stopped("closed")        -- whatever came before (Rony, 19/12/2026)
  else self~stopped("EOF")
  return
halted:
  raise propagate

-- The state after a read or a write that could not go on: why is "EOF",
-- "TIMEOUT" or "closed" (by this program).
::method stopped private unguarded
  expose st desc
  signal on halt name halted
  use arg why
  st = "NOTREADY"; desc = "NOTREADY:"why
  select case why
    when "EOF" then self~failedWith(.array~of("ERROR", "end of the stream", "EOF", 0, "", "SOCKET"))
    when "TIMEOUT" then self~failedWith(.array~of("ERROR", "timed out", "ETIMEDOUT", 0, "", "SOCKET"))
    otherwise self~failedWith(.array~of("ERROR", "the socket is closed", "EBADF", 0, "", "SOCKET"))
  end
  return
halted:
  raise propagate

-- What failure answers from now on: r, a result of the native layer's.
::method failedWith private unguarded
  expose lastFailure
  signal on halt name halted
  use arg r
  lastFailure = withMore(failureItems(r[2] self~optionWhere, r[3], r[4], r[5], r[6]), r)
  return
halted:
  raise propagate

-- After shutdownInput: what has arrived is taken in and dropped, without
-- waiting, unless a read under way in another activity is doing it.
::method drainInput private unguarded
  expose inputShut closed
  signal on halt name halted
  if \inputShut | closed then return
  if \self~tryEnterRead(.context) then return
  do
    self~discardInput
  finally
    self~leaveRead(.context)
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

-- The same, by who holds the read gate: the buffer is dropped, the input
-- is at its end, and what the system has is read and thrown away (as much
-- as comes without waiting, up to 64 reads at a time; TLS records too, so
-- that the peer's close_notify and TLS's own messages are taken in).
::method discardInput private unguarded
  expose buffer atEnd closed
  signal on halt name halted
  buffer = ""; atEnd = .true
  if closed then return
  do 64
    r = self~nRecv(65536, 0)
    if r[1] \== "OK" then leave
  end
  return
halted:
  raise propagate

::method failed private unguarded
  expose closed st desc
  signal on halt name halted
  use arg r
  -- closed by this program, while this call waited in another activity
  if closed | r[3] == "EBADF" | r[3] == "ENOTSOCK" then do
    self~stopped("closed")
    return
  end
  st = "ERROR"; desc = errorDescription(r)
  self~failedWith(r)
  return
halted:
  raise propagate

-- A server's read, write or handshake that answers "REVOCATION" waits for
-- the checks after its handshake (see "Checks after the handshake" in
-- oosockets.cpp): what they need is fetched (RevocationFetching, with the
-- server's TLSOptions~onlineRevocationTimeout for all of it), and the
-- seconds left of the call's own timeout (-1, none) are returned, to call
-- it again. Nothing has been read or sent meanwhile.
::method fetchRound private unguarded
  expose fetching fetchLimit
  signal on halt name halted
  use arg r
  if var("fetchLimit") == 0 then fetchLimit = 10
  if var("fetching") == 0 then fetching = .RevocationFetching~new(fetchLimit)
  else if fetching == .nil then fetching = .RevocationFetching~new(fetchLimit)
  f = fetching~round(r[3], r[2])
  self~nRevocationFetched(f[1], f[2])
  return f[3]
halted:
  raise propagate

-- TLSServerSocket~accept: the server's TLSOptions~onlineRevocationTimeout.
::method "fetchLimit=" package unguarded
  expose fetchLimit
  use arg fetchLimit

-- option's names that are this class's attributes (OptionsByName).
::method optionOfMine private unguarded
  expose linger readTimeout writeTimeout
  signal on halt name halted
  use arg name, set, value
  select case name
    when "SO_RCVTIMEO" then return optionMilliseconds("TCPSocket", name, set, readTimeout, "readTimeout")
    when "SO_SNDTIMEO" then return optionMilliseconds("TCPSocket", name, set, writeTimeout, "writeTimeout")
    when "SO_REUSEADDR", "SO_REUSEPORT" then return optionReuse("TCPSocket", name, set, 0)
    when "SO_LINGER" then do
      if set then do
        -- "onoff seconds", as the system's structure
        if \value~isA(.String) then signal badLinger
        parse var value onOff seconds rest
        if rest \== "" | \onOff~dataType("W") | \seconds~dataType("N") then signal badLinger
        if onOff < 0 | seconds < 0 then signal badLinger
        select
          when onOff = 0 then self~linger = .nil
          when seconds = 0 then
            raise syntax 88.937 array("SO_LINGER with 0 seconds", "the abort method")
          otherwise self~linger = seconds
        end
      end
      if linger == .nil then return "0 0"
      return "1" linger
    end
    when "TCP_KEEPIDLE" then if set then do
      self~keepAliveIdle = value
      return value + 0
    end
    when "TCP_KEEPINTVL" then if set then do
      self~keepAliveInterval = value
      return value + 0
    end
    when "TCP_KEEPCNT" then if set then do
      self~keepAliveCount = value
      return value + 0
    end
    otherwise nop
  end
  return .nil
badLinger:
  raise syntax 88.917 array("value", "of SO_LINGER must be two numbers, on or off (1 or 0) and the seconds; found" value)
halted:
  raise propagate

-- The attribute an option's name is (read on a closed socket, the name
-- answers as the attribute); "" for the others.
::method optionAttribute private unguarded
  use arg name
  select case name
    when "SO_KEEPALIVE" then return "keepAlive"
    when "TCP_NODELAY" then return "noDelay"
    when "SO_RCVBUF" then return "receiveBufferSize"
    when "SO_SNDBUF" then return "sendBufferSize"
    when "TCP_KEEPIDLE" then return "keepAliveIdle"
    when "TCP_KEEPINTVL" then return "keepAliveInterval"
    when "TCP_KEEPCNT" then return "keepAliveCount"
    when "SO_OOBINLINE" then return "urgentInline"
    otherwise return ""
  end

::method optionWhere private unguarded
  expose peerHost peerPort
  if peerPort == "" then return "(" || unixShown(peerHost) || ")"   -- a UnixSocket (P16)
  return "(" || peerHost || ", port" peerPort")"

-- An option could not be set: SYNTAX 48.3, 48.4 for a TLS
-- class (the stream's state is not
-- touched: the connection is as good as it was).
::method optionFailed private unguarded
  signal on halt name halted
  use arg r
  raise syntax (errorCode(self)) additional (failureItems(r[2] self~optionWhere, r[3], r[4], r[5], r[6]))
halted:
  raise propagate


/*============================================================================*/
/* SocketOutput: TCPSocket's write buffer                                     */
/*============================================================================*/

/* A mixin, so that its write gate is a scope of its own. A write may wait
   (writeTimeout, a peer that does not read), and nothing that must never
   wait (select, close, abort) may wait behind it: so no method here is
   guarded, and none holds a lock while it waits. Instead, one activity at
   a time writes: enterWrite waits until no other does (a short guarded
   section), notes in writing whose it is, and lets the lock go;
   leaveWrite, in a FINALLY clause, clears it however the write ends (sent,
   NOTREADY, SYNTAX). A HALT is taken after any clause, FINALLY itself and
   what is in there too, so who enters also leaves at its HALT label:
   leaveWrite is one clause (native), and does nothing for who has not, or
   no longer has, the gate. Who: its .context. tryEnterWrite takes the gate only if it is free, without
   waiting. Data is kept and sent in order, whichever activity sends it;
   keep, sendAllKept, sendAll and dropKept are called only by who holds
   the gate. Results are nSend's.                                         */

-- TCPSocket~supplier's: one line at a time, read when it is asked for.
::class LineSupplier subclass Supplier private

::method init
  expose stream line number available
  signal on halt name halted
  use strict arg stream
  self~init:super(.array~new, .array~new)
  number = 0; available = .true
  self~next
  return
halted:
  raise propagate

::method next
  expose stream line number available
  signal on halt name halted
  signal on notready name ended
  use strict arg
  if \available then raise syntax 93.937
  line = stream~lineIn
  number += 1
  return
ended:
  available = .false
  return
halted:
  raise propagate

::method available
  expose available
  use strict arg
  return available

::method item
  expose line available
  use strict arg
  if \available then raise syntax 93.937
  return line

::method index
  expose number available
  use strict arg
  if \available then raise syntax 93.937
  return number

::class SocketOutput mixinclass Object

-- Waits until no other activity writes, and writes from now on: who, the
-- caller's .context.
::method enterWrite private unguarded
  expose writing
  signal on halt name halted
  use arg who
  guard on
  if var("writing") == 0 then writing = .false
  guard on when writing == .false
  writing = who
  guard off
  return
halted:
  raise propagate

-- As enterWrite, but only if no other activity writes now: .true if the
-- gate was taken, .false (without waiting) if not.
::method tryEnterWrite private unguarded
  expose writing
  signal on halt name halted
  use arg who
  guard on
  if var("writing") == 0 then writing = .false
  if writing \== .false then do
    guard off
    return .false
  end
  writing = who
  guard off
  return .true
halted:
  raise propagate

-- leaveWrite(who): guarded, for a moment (see gate_leave_write).
::method leaveWrite private external "LIBRARY oosockets gate_leave_write"

-- keep(data, timeout): sends data at once if nothing is kept and no
-- buffer is set; else adds it to what is kept, and sends all of it when
-- the buffer is full.
::method keep private unguarded
  expose kept keepSize front
  signal on halt name halted
  use arg data, timeout
  if var("kept") == 0 then kept = .mutableBuffer~new
  if var("keepSize") == 0 then keepSize = 0
  size = kept~length                         -- of front too: see pushNow
  if var("front") then if front \== .nil then size = self~keptLength
  if keepSize == 0, size == 0 then return self~sendAll(data, timeout)
  kept~append(data)
  if size + data~length < keepSize then return .array~of("OK", 0)
  return self~sendAllKept(timeout)
halted:
  raise propagate

-- Sends all that is kept. On a timeout, or a HALT, what did not go out stays
-- kept; on an error, it is dropped (the connection is broken). closing: close's,
-- whose HALT loses it anyway: copying it back would only make the HALT wait
-- (0.2 s for 200 MB on Linux, much more on a slow machine).
::method sendAllKept private unguarded
  expose kept front
  use arg timeout, closing = .false
  -- how many bytes went out, and the last result counted there: in one
  -- variable, since a HALT may come between any two clauses, and what went
  -- out must not be sent again
  gone = .array~of(0, .nil); r = .nil
  signal on halt name halted
  if var("kept") == 0 then kept = .mutableBuffer~new
  -- what pushNow has in front of it goes first: one clause, see pushNow
  if var("front") then if front \== .nil then
    if front[3] == kept then kept = .mutableBuffer~new(front[1]~substr(front[2] + 1) || kept~string)
  if kept~length == 0 then return .array~of("OK", 0)
  data = kept~string
  r = self~nSend(data, timeout, 0)
  loop while r[1] == "AGAIN" | r[1] == "REVOCATION"   -- see "HALT" in oosockets.cpp
    if r[1] == "REVOCATION" then             -- see fetchRound: nothing went out
      r = self~nSend(data, self~fetchRound(r), gone[1])
    else do
      gone = .array~of(gone[1] + r[2], r)
      r = self~nSend(data, r[3], gone[1])
    end
  end
  if r[1] == "TIMEOUT" then kept = .mutableBuffer~new(data~substr(gone[1] + r[2] + 1))
  else kept = .mutableBuffer~new
  return r
halted:
  if closing then kept = .mutableBuffer~new
  else if r \== .nil then do                  -- else nothing went out
    count = gone[1]
    if r \== gone[2], wordPos(r[1], "AGAIN TIMEOUT OK") > 0 then count += r[2]
    kept = .mutableBuffer~new(data~substr(count + 1))
  end
  raise propagate

-- nSend, going on after each "AGAIN" (see "HALT" in oosockets.cpp); the
-- count of bytes sent in the result is the whole call's.
::method sendAll private unguarded
  signal on halt name halted
  use arg data, timeout
  total = 0
  r = self~nSend(data, timeout, 0)
  loop while r[1] == "AGAIN" | r[1] == "REVOCATION"
    if r[1] == "REVOCATION" then             -- see fetchRound: nothing went out
      r = self~nSend(data, self~fetchRound(r), total)
    else do
      total += r[2]
      r = self~nSend(data, r[3], total)
    end
  end
  if r~items > 1, r[2]~dataType("W") then r[2] = r[2] + total
  return r
halted:
  raise propagate

-- SocketLoop: keeps text (.nil, none) and sends of all that is kept what goes
-- without waiting (later: nothing now, more is waiting already). An Array: did
-- it go well, and how many bytes are still kept; .nil if text is .nil and a
-- write is under way in another activity.
::method pushNow package unguarded
  expose kept
  signal on halt name halted
  use arg text, later = .false
  if text == .nil then do
    if \self~tryEnterWrite(.context) then return .nil
  end
  else self~enterWrite(.context)
  r = .array~of("OK")
  do
    if var("kept") == 0 then kept = .mutableBuffer~new
    if text \== .nil then kept~append(text)
    if \later then r = self~pushKept
  finally
    self~leaveWrite(.context)
  end
  good = r[1] == "OK" | r[1] == "TIMEOUT"
  if \good then self~failed(r)
  return .array~of(good, self~keptLength)
halted:
  self~leaveWrite(.context)
  raise propagate

-- pushNow's sending. Much that a slow peer takes little by little is not to be
-- copied for every little (100 MB: minutes): it is moved, once, to front, an
-- Array of the data, how much of it has gone, the buffer kept that comes after
-- it, and the last result counted. front counts only while its buffer is
-- kept: so that one clause puts both in order, or away (a HALT may come after
-- any).
::method pushKept private unguarded
  expose kept front
  r = .nil
  signal on halt name halted
  loop
    if \self~hasFront then do
      if kept~length < 262144 then return self~sendAllKept(0)
      after = .mutableBuffer~new
      front = .array~of(kept~string, 0, after, .nil)
      kept = after
    end
    r = self~nSend(front[1], 0, front[2])
    if r[1] == "REVOCATION" then             -- see fetchRound: nothing went out
      r = self~nSend(front[1], self~fetchRound(r), front[2])
    if wordPos(r[1], "AGAIN TIMEOUT OK") == 0 then do
      if r[1] \== "REVOCATION" then kept = .mutableBuffer~new
      else r = .array~of("TIMEOUT", 0)
      return r
    end
    front = .array~of(front[1], front[2] + r[2], front[3], r)
    if r[1] \== "OK" then return .array~of("TIMEOUT", r[2])
    front = .nil
  end
halted:
  if r \== .nil, self~hasFront then
    if r \== front[4], wordPos(r[1], "AGAIN TIMEOUT OK") > 0 then
      front = .array~of(front[1], front[2] + r[2], front[3], r)
  raise propagate

::method hasFront private unguarded
  expose kept front
  signal on halt name halted
  if var("front") == 0 then return .false
  if front == .nil then return .false
  return front[3] == kept
halted:
  raise propagate

-- SocketLoop: is anything kept?
::method keepsSome package unguarded
  signal on halt name halted
  return self~keptLength > 0
halted:
  raise propagate

-- Forgets what is kept (TCPSocket~abort). Not while a write is under way:
-- that write fails, and drops it itself.
::method dropKept private unguarded
  expose kept
  signal on halt name halted
  if \self~tryEnterWrite(.context) then return
  if var("kept") then kept = .mutableBuffer~new
  self~leaveWrite(.context)
  return
halted:
  self~leaveWrite(.context)
  raise propagate

-- Bytes kept, without the gate.
::method keptLength private unguarded
  expose kept front
  signal on halt name halted
  if var("kept") == 0 then return 0
  if var("front") then if front \== .nil then
    if front[3] == kept then return front[1]~length - front[2] + kept~length
  return kept~length
halted:
  raise propagate

::attribute keepSize get private unguarded
  expose keepSize
  if var("keepSize") == 0 then return 0
  return keepSize
::attribute keepSize set private unguarded     -- by who holds the gate
  expose keepSize
  use arg keepSize


/*============================================================================*/
/* ReadGate: the reads under way, for every class                             */
/*============================================================================*/

/* What may wait for data (TCPSocket's read, charIn and lineIn; accept;
   receive) is unguarded, and holds no lock while it waits: select,
   readable, chars, lines, available and close must never wait behind it.
   Instead it enters this gate in a short guarded section, and leaves it
   in a FINALLY clause, however it ends (data, the end, NOTREADY, SYNTAX),
   and at its HALT label: see SocketOutput. From the gate's first clause on, the others see the read: select
   and readable leave the socket alone (not ready, unless closed); chars
   and lines answer 1, available 0. A mixin, so that the gate's lock is a
   scope of its own.

   enterRead(.true), a TCPSocket's reads and the servers' accept: one at a
   time, the next waits for the gate (the buffer and the order of the
   stream are one reader's). enterRead(.false), receive of UDPSocket and
   DTLSSocket: several at once, as before, each with its own timeout (each
   datagram goes to one of them). tryEnterRead: the gate only if no read
   is under way, without waiting (chars, lines, available, select).     */

::class ReadGate mixinclass Object

-- Notes a read, who's (the caller's .context); with exclusive (the default),
-- first waits until no other read is under way. reader is who reads alone, or
-- .false; sharing, how many others do, those in sharers. Each is set in one
-- clause, so that a HALT finds nothing half done.
::method enterRead private unguarded
  expose reader sharing sharers
  signal on halt name halted
  use arg who, exclusive = .true
  guard on
  if var("reader") == 0 then do
    sharing = 0; reader = .false
  end
  if exclusive then do
    guard on when reader == .false & sharing == 0
    reader = who
  end
  else do
    if var("sharers") == 0 then sharers = .IdentityTable~new
    sharers[who] = who; sharing = sharers~items
  end
  guard off
  return
halted:
  raise propagate

-- The gate, only if no read is under way: .true if taken, .false (without
-- waiting) if not.
::method tryEnterRead private unguarded
  expose reader sharing
  signal on halt name halted
  use arg who
  guard on
  if var("reader") == 0 then do
    sharing = 0; reader = .false
  end
  if reader \== .false | sharing > 0 then do
    guard off
    return .false
  end
  reader = who
  guard off
  return .true
halted:
  raise propagate

-- leaveRead(who): guarded, for a moment (see gate_leave_read).
::method leaveRead private external "LIBRARY oosockets gate_leave_read"

-- select: is a read under way (in another activity)? Without waiting.
::method readBusy package unguarded
  expose reader sharing
  if var("reader") == 0 then return .false
  return reader \== .false | sharing > 0


/*============================================================================*/
/* OptionsByName: the system's socket options, for TCPSocket, TCPServerSocket and   */
/* UDPSocket                                                                  */
/*============================================================================*/

/* The options a program needs are attributes (noDelay, keepAlive, linger,
   receiveBufferSize, broadcast...). option reaches the others, and those
   too, by the names the systems give them: .TCPSocket~options lists the
   names this system has.

   s~option("SO_DONTROUTE", 1)
   say s~option("SO_RCVLOWAT")

   An option that is on or off takes and returns 1 or 0, the others whole
   numbers; SO_TYPE returns STREAM, DGRAM or RAW; SO_LINGER is two numbers,
   "1 5" or "0 0", and is the linger attribute; SO_RCVTIMEO and SO_SNDTIMEO
   are the timeout attributes in milliseconds (0: none), and cannot be set
   here. A name that is not in the list, a value of the wrong kind, and
   setting what can only be read are SYNTAX 88.9xx; what the system
   refuses, and a closed socket, SYNTAX 48.3 (48.4 for a TLS class)
   with the system's name for the error (ENOPROTOOPT, EINVAL, EACCES...).

   A class that inherits this has the methods nOption (the native one:
   it needs the class's own socket), optionOfMine(name, set, value), which
   answers the names that are its own attributes (.nil for the others),
   optionAttribute(name), the attribute a name is ("" for the others), and
   optionWho and optionWhere, for the messages of the errors.              */

::class OptionsByName mixinclass Object

/** options: a StringTable of every name with its value for this socket,
    .nil where this system or this socket has no such option; the indexes
    are those of its class's options, the same on every system (SO_ERROR is
    .nil: reading it clears it, so it is read by name only). On a closed
    socket, a name that is an attribute is what the attribute is then, and
    the others .nil. As annotation and annotations: option is one, by its
    name; options is all. */
::method options unguarded
  signal on halt name halted
  use strict arg
  self~optionsHere("options")
  closed = self~nOption("SO_TYPE", 0, 0)[1] \== "OK"
  all = .StringTable~new
  do n over self~class~options~allIndexes     -- those that apply to it (Rony's R2)
    all[n] = .nil
    if n == "SO_ERROR" then iterate
    if self~optionOutside(n) then iterate
    v = self~optionOfMine(n, .false, .nil)
    if v == .nil then do
      r = self~nOption(n, 0, 0)
      if r[1] == "OK" then v = r[2]
      else if closed then v = self~optionOfClosed(n)
    end
    all[n] = v
  end
  return all
halted:
  raise propagate

/** option(name [, value]): the value of an option of the system's; with a
    value, sets it first. Read on a closed socket, a name that is an
    attribute is what the attribute is then; the others, 48.3 (48.4
    for a TLS class). */
::method option unguarded
  signal on halt name halted
  use strict arg name, value = .nil
  self~optionsHere("option")
  set = arg(2, "E")
  who = self~optionWho
  if \name~isA(.String) then
    raise syntax 88.909 array("name")
  name = name~upper
  mine = self~optionOfMine(name, set, value)
  if mine \== .nil then return mine
  if set then do
    if \value~isA(.String) then signal badValue
    if \value~dataType("W") then signal badValue
    -- the fields of one byte: a system may keep the low byte and say nothing
    least = .nil
    select case name
      when "IP_TOS", "IPV6_TCLASS" then least = 0
      when "IP_TTL" then least = 1
      when "IPV6_UNICAST_HOPS" then least = -1     -- the system's default, as some systems read it
      otherwise nop
    end
    if least \== .nil then
      if value < least | value > 255 then raise syntax 88.907 array("value", least, 255, value)
    r = self~nOption(name, 1, value + 0)
  end
  else r = self~nOption(name, 0, 0)
  select case r[1]
    when "OK" then return r[2]
    when "UNKNOWN" then
      raise syntax 88.917 array("name", "must be an index of ."classShown(self)"~options; found" name)
    when "READONLY" then
      raise syntax 88.936 array(name)
    when "BOOLEAN" then
      raise syntax 88.927 array("value", value)
    otherwise
      -- a closed socket: a name that is an attribute reads as the attribute does
      if \set, r[1] \== "MISSING", self~optionAttribute(name) \== "" then
        if self~nOption("SO_TYPE", 0, 0)[1] \== "OK" then return self~optionOfClosed(name)
      self~optionRefused(name, r)
  end
badValue:
  raise syntax 88.903 array("value", value)
halted:
  raise propagate

-- Whether a name is not this object's at all (a UnixSocket: TCP's): .nil in
-- options, and option raises.
::method optionOutside private unguarded
  return .false

-- Whether this object has options of its own: an accepted DTLSSocket has
-- not (it overrides this). how is "option" or "options".
::method optionsHere private unguarded
  return

-- 48.3 (48.4 for a TLS class): the system refuses the option, or has none of that name
-- ("MISSING": the same condition, so that a program has one to catch).
::method optionRefused private unguarded
  signal on halt name halted
  use arg name, r
  if r[1] == "MISSING" then
    raise syntax (errorCode(self)) additional (failureItems(name || ": not supported on this system" self~optionWhere, "ENOPROTOOPT", r[2], "", "SOCKET"))
  raise syntax (errorCode(self)) additional (failureItems(name || ":" r[2] self~optionWhere, r[3], r[4], r[5], r[6]))
halted:
  raise propagate

-- A closed socket's option whose name is an attribute (optionAttribute):
-- what the attribute answers then, .true and .false as 1 and 0; .nil for
-- the other names.
::method optionOfClosed private unguarded
  use arg name
  attribute = self~optionAttribute(name)
  if attribute == "" then return .nil
  value = self~sendWith(attribute, .array~new)      -- not send: a UDPSocket has its own
  if value == .true then return 1
  if value == .false then return 0
  return value

-- SO_RCVTIMEO, SO_SNDTIMEO: a timeout attribute's seconds, as milliseconds.
::routine optionMilliseconds
  use arg who, name, set, seconds, attribute
  if set then do
    if attribute == "" then raise syntax 88.936 array(name)
    raise syntax 88.937 array(name, "the" attribute "attribute")
  end
  if seconds == .nil then return 0
  return format(seconds * 1000, , 0) + 0

-- SO_REUSEADDR, SO_REUSEPORT: read only, and in our terms, the same on
-- every system: whether this socket shares its address (a TCPServerSocket's
-- port can be taken again at once; a MulticastSocket shares its port), not
-- which option of the system was used for that.
::routine optionReuse
  use arg who, name, set, shares
  if set then raise syntax 88.936 array(name)
  return shares

-- SO_LINGER where there is no connection to close.
::routine optionNoLinger
  use arg who, set
  if set then raise syntax 88.938 array("SO_LINGER", "a" who, "a TCPSocket")
  return "0 0"


/*============================================================================*/
/* TLSSocket: a TCPSocket over TLS                                            */
/*============================================================================*/

/* new(host, port [, options [, connectTimeout [, localAddress
   [, localPort]]]]): connects, and makes the TLS handshake (localAddress
   and localPort as for TCPSocket~new). The server's certificate must be good for host: the
   system decides (its trusted roots, its rules), unless options trust
   certificates explicitly; then only those count. There is no way to turn
   verification off. Not making the connection is a SYNTAX condition,
   48.4: "TLS error: certificate has expired (expired.badssl.com, port
   443)". connectTimeout, in seconds, covers the connection and the
   handshake together.

   Once connected, a TLSSocket is a TCPSocket: the same methods, the same
   NOTREADY. A peer that closes without TLS's own close (close_notify) is
   taken as the end of the stream, as most HTTP servers do it.          */

::class TLSSocket public subclass TCPSocket

/** viaProxy(proxy, host, port [, options [, connectTimeout [,
    proxyOptions]]]) (class method): as TCPSocket's; the proxy only passes the
    bytes on, and the TLS handshake is with host. options is for the host
    alone, and proxyOptions for an https:// proxy alone. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, host, port, options = .nil, connectTimeout = .nil, proxyOptions = .nil
  call checkProxyOptions proxyOptions
  if proxy == .nil then return self~new(host, port, options, connectTimeout)
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  call clientStaples options, "(" || host~string || ", port" port~string || ")"
  if proxy~isA(.Array) then return self~viaEach(proxy, host, port, connectTimeout, options, proxyOptions)
  return self~new(.ProxyRoute~new(proxy, host, port, connectTimeout, 48.4, proxyOptions), options)
halted:
  raise propagate

::method init
  signal on halt name halted
  if arg() == 1, arg(1)~isA(.Pointer) then do  -- from TLSServerSocket~accept
    self~init:super(arg(1))
    return
  end
  if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route, options
    self~init:super(route)
    if route~command == "BIND" then return   -- TLSServerSocket's: the peer is still to come
    timeout = route~timeLeft
    if timeout \== .nil then timeout = max(0, timeout)
    self~handshake(route~host, options, timeout, "TLSSocket~viaProxy")
    return
  end
  use strict arg host, port, options = .nil, connectTimeout = .nil, localAddress = "", localPort = 0
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  if host~isA(.Collection) then
    raise syntax 88.938 array("A collection of addresses", "TLSSocket~new", "TCPSocket~new, then startTLS with the name the server's certificate has")
  call checkHostString host~string           -- before connecting
  call clientStaples options, "(" || host~string || ", port" port~string || ")"
  timeout = checkTimeout(connectTimeout, "TLSSocket~new", "connectTimeout")
  started = .DateTime~new
  self~init:super(host, port, timeout, localAddress, localPort)
  if timeout \== .nil then
    timeout = max(0, timeout - (.DateTime~new - started)~totalSeconds)
  self~handshake(host~string, options, timeout, "TLSSocket~new")
  return
halted:
  raise propagate

/** adopt(handle [, host [, options [, connectTimeout]]]) (class method): a
    TLSSocket of a connected TCP socket the program got from elsewhere (see
    TCPSocket~adopt), with the handshake made at once, as startTLS makes
    it: host, the name the server's certificate must have (without it, the
    peer's address); options, a TLSOptions; connectTimeout, in seconds, the
    handshake's limit (without it, none). A handshake that fails is a
    SYNTAX condition, 48.4, and the socket is closed. */
::method adopt class
  signal on halt name halted
  use strict arg handle, host = .nil, options = .nil, connectTimeout = .nil
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  if host \== .nil then call checkHostString host~string
  timeout = checkTimeout(connectTimeout, "TLSSocket~adopt", "connectTimeout")
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "TCP")
  call adoptFailed r, handle, "a connected TCP socket"
  s = self~new(r[2])
  s~readTimeout = timeout                    -- the handshake's
  s~startTLS(host, options)
  s~readTimeout = .nil
  return s
halted:
  raise propagate


/*============================================================================*/
/* TLSOptions: optional settings for TLS                                      */
/*============================================================================*/

/*   opts = .TLSOptions~new~~trust("mySrv.pem")
     s = .TLSSocket~new("localhost", 9999, opts)

   Nothing in it turns verification off. One TLSOptions says the same for
   whichever end uses it: trust, whose certificates this end takes (the
   server's, for a client; its clients', for a server that asks for them);
   certificate, this end's own (a server's always; a client's, for a server
   that asks for one); clientCertificate, whether a server asks; pin, the
   server's certificate a client insists on; revocationList, the lists the
   peer's chain is checked against.

   No method that sets something returns a value: "~~" sets several things
   in one instruction (Rony, 19/12/2026).

   Every file a TLSOptions names (trust's, certificate's, revocationList's)
   is read again when it changes: at a handshake, at most once a second,
   when its size or its time has changed, and not until it has been left
   alone for a second (a file being written is not read half way). A file
   that then cannot be used (or has been removed) leaves the last good one
   in use, and problems says so.                                         */

::class TLSOptions public

::method nLoad private external "LIBRARY oosockets tls_load_certificates"
::method nOpenSSLVersion class private external "LIBRARY oosockets tls_openssl_version"

/** openSSLVersion (class method): the version of the OpenSSL that
    ooSockets uses ("OpenSSL 3.5.1 1 Jul 2025"), loading it if it has not
    yet; .nil if there is none. Any OpenSSL from 3.0 on is taken, the
    newest found (Rony, 6/12/2026). On Windows TLS is Schannel's whatever
    this says, unless OOSOCKETS_TLS=openssl; OpenSSL is DTLS's. */
::method openSSLVersion class
  signal on halt name halted
  use strict arg
  return self~nOpenSSLVersion
halted:
  raise propagate
::method nCheckIdentity private external "LIBRARY oosockets tls_check_identity"
::method nStoreProblem private external "LIBRARY oosockets tls_store_problem"
::method nClearRevocationCache class private external "LIBRARY oosockets tls_clear_revocation_cache"
::method nOcspFor private external "LIBRARY oosockets tls_ocsp_for"
::method nStapleCheck private external "LIBRARY oosockets tls_staple_check"

/** clearRevocationCache (class method): forgets what online checking and
    fetchIntermediates have fetched (revocation lists, OCSP responses,
    intermediate certificates), which the process keeps for every
    connection: a list and a response until their next update, an
    intermediate for a day. */
::method clearRevocationCache class
  signal on halt name halted
  use strict arg
  self~nClearRevocationCache
  return
halted:
  raise propagate

-- How many times clearSessions has been called.
::method sessionsCleared class package unguarded
  expose cleared
  if \var("cleared") then return 0
  return cleared

/** clearSessions (class method): forgets the sessions that clients and
    servers keep in this process (resumption): the next connection to each
    server makes a full handshake. */
::method clearSessions class
  expose cleared
  signal on halt name halted
  use strict arg
  cleared = self~sessionsCleared + 1       -- Windows' own servers: see TLSServerSocket's renew
  self~nClearSessions
  return
halted:
  raise propagate
::method nClearSessions class private external "LIBRARY oosockets tls_clear_sessions"

::method init
  expose trusts minVersion maxVersion clientCertificate pins identities protocols lists version lastLook ocspStapling -
         ocspMaxAge onlineRevocation onlineRevocationTimeout fetchIntermediates resumption
  use strict arg
  trusts = .array~new                        -- each a Directory: file, password, ders; its file's state
  minVersion = "1.2"
  maxVersion = "1.3"
  clientCertificate = "none"
  ocspStapling = "request"                   -- Rony's (i), 13/12/2026: must-staple enforced
  ocspMaxAge = 86400
  onlineRevocation = "none"
  onlineRevocationTimeout = 10
  fetchIntermediates = .true
  resumption = .false
  pins = .array~new
  identities = .array~new                    -- file, password, names, given, der, data, staples; its file's state
  protocols = .array~new
  lists = .array~new                         -- file (.nil: lists given), lists, certificates; its file's state
  version = 0                                -- one more each time what it says changes
  lastLook = 0                               -- when its files were last looked at (fullDate)

/** copy: another TLSOptions with the same settings, and lists of its own:
    a certificate trusted, a pin or a revocation list added to one is not in
    the other. */
::method copy
  use strict arg
  new = self~copy:super
  new~ownLists
  return new

-- A copy's lists and their entries (which change as their files do), its own.
::method ownLists package
  expose trusts pins identities protocols lists
  pins = pins~copy
  protocols = protocols~copy
  trusts = ownEntries(trusts)
  lists = ownEntries(lists)
  identities = ownEntries(identities)
  do e over identities
    e~staples = ownEntries(e~staples)
    do st over e~staples                       -- being fetched for the other: this one fetches it too
      if st~hasIndex("BUSY") then st~busy = 0
    end
  end

/** trust(file [, password]): trusts the certificates in file (PEM, DER, or
    a PKCS#12 keystore with its password, as Java's keytool makes them),
    and from then on only the certificates trusted so: the system's roots
    no longer count. May be called more than once. A file that cannot be
    used is a SYNTAX condition, 48.4. For a client, the certificates its
    server's is checked with; for a server that asks its clients for a
    certificate (clientCertificate), those theirs are checked with. */
::method trust
  expose trusts version
  signal on halt name halted
  use strict arg file, password = ""
  file = file~string; password = password~string
  r = self~nLoad(file, password)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems("cannot use" file":" r[2], r[3], r[4], r[5], r[6]))
  e = .directory~new
  e~file = file; e~password = password; e~ders = r[2]
  call fileRead e
  trusts~append(e)
  version += 1
  return
halted:
  raise propagate

/** certificate(file [, password [, names [, response]]]): this end's
    certificate and its private key, in file: a PKCS#12 keystore with its
    password (as keytool makes them), or PEM with both. What a TLSServerSocket presents
    to its clients; and what a client (TLSSocket, startTLS, DTLSSocket)
    presents to a server that asks for one (mutual TLS). A file
    that cannot be used is a SYNTAX condition, 48.4.
    A server may be given several, each for the names in names (a string,
    or an array of them; "*.example.org" is any one label before
    example.org); without names, the DNS names among the certificate's own
    alternative names. To each client it presents the one for the name the
    client asked for (SNI, serverName), the first given when the client
    asked for none, or for a name none of them has. A client may be given
    several too: to a server that asks for one, it presents the first whose
    chain has one of the authorities the server names (acceptedIssuers);
    the first given when none has, or the server names none, or the system
    does not show them (Windows' own TLS with TLS 1.3).
    A server's response is what it staples (OCSP, RFC 6960) to a client
    that asks for it (ocspStapling): a file (DER, as "openssl ocsp
    -respout" writes it) or an OCSPResponse, for this certificate; or an
    Array of those, the certificate's first, then one for each certificate
    of its chain (.nil where there is none), which go to a client in TLS
    1.3 with OpenSSL 3.6 or later (only the first otherwise). A file is
    read again when it changes, as the others (problems). A response that
    is not successful, is not for the certificate, or has expired, is a
    SYNTAX condition, 48.4; so is, where ooSockets' OpenSSL is 3.6 or
    later, one whose CertID's name hash is over the issuer's subject while
    the certificate's issuer field is encoded otherwise: OpenSSL 3.6 and
    later staple only a response hashed over the field (RFC 6960 4.1.1). In
    place of a response, "fetch": the server fetches it itself from the
    OCSP responder (http://) the certificate names, when it is made, and
    again when half of the response's validity has gone, while it waits
    in accept (see fetchStaples): nothing runs in between, so a program
    that ends without closing its server ends. A response fetched is
    checked as a client checks one stapled (ocspStapling: for the
    certificate, signed by its issuer or a responder its issuer made for
    OCSP, the responder's certificate checked against the revocation lists
    given, current) before it is stapled; a "revoked" one is stapled as it
    is. A response that cannot be fetched, or fails that check, leaves the
    last good one stapled while it is current, and problems says why; with
    no current one, none is stapled. "fetch" for a certificate that names
    no http:// OCSP responder is a SYNTAX condition, 88.938. The request
    needs the issuer's certificate: from file, from those trusted (trust),
    or else fetched from the certificate's caIssuers addresses (http://),
    which must have signed it; with none of those, 48.4. Windows' own TLS
    cannot staple: a server with a response, or "fetch", needs OpenSSL
    there (OOSOCKETS_TLS=openssl), else making it is 48.4 "OCSP stapling
    needs OpenSSL". */
::method certificate
  expose identities version ocspMaxAge
  signal on halt name halted
  use strict arg file, password = "", names = .nil, response = .nil
  file = file~string; password = password~string
  e = .directory~new
  e~file = file; e~password = password; e~given = names \== .nil
  if e~given then e~names = sniNames(names, "names")
  why = self~identityRead(e)
  if why \== "" then
    raise syntax 48.4 additional (failureItems("cannot use" file":" why, "", 0, "", "TLS"))
  e~staples = .array~new
  if response \== .nil then do
    if response~isA(.Array) then list = response
    else list = .array~of(response)
    last = list~last                           -- .nil where there is none, the last aside
    if last == .nil then last = 0
    do i = 1 to last
      one = list[i]
      st = .directory~new
      st~place = i
      if one == .nil then do
        st~file = .nil; st~response = .nil
      end
      else if \one~isA(.OCSPResponse), one~string~lower == "fetch" then do
        st~file = .nil; st~response = .nil; st~fetch = .true
        st~busy = 0; st~problem = ""
        r = self~fetchSetup(st, e)
        if r[1] == "NOSOURCE" then
          raise syntax 88.938 array('"fetch"', .Certificate~new(r[3])~subject", which" r[2]~substr(4), "a file or an OCSPResponse")
        if r[1] \== "OK" then
          raise syntax 48.4 additional (failureItems("cannot use" file": cannot fetch its OCSP response:" r[2], "", 0, "", "TLS"))
      end
      else if one~isA(.OCSPResponse) then do
        st~file = .nil; st~response = one
        why = stapleProblem(one, self~stapleFor(e, i), ocspMaxAge)
        if why \== "" then
          raise syntax 48.4 additional (failureItems("cannot use" one":" why, "", 0, "", "TLS"))
      end
      else do
        st~file = one~string
        why = stapleRead(st, self~stapleFor(e, i), ocspMaxAge)
        if why \== "" then
          raise syntax 48.4 additional (failureItems("cannot use" st~file":" why, "", 0, "", "TLS"))
      end
      e~staples~append(st)
    end
  end
  identities~append(e)
  version += 1
  return
halted:
  raise propagate

-- Reads a certificate's file into e (its bytes, the certificate, the names
-- it is for): "" if it can be used, else why not (e unchanged).
::method identityRead private
  signal on halt name halted
  use arg e
  bytes = fileBytes(e~file)
  if bytes[1] \== "OK" then return bytes[2]
  r = self~nCheckIdentity(e~file, e~password, bytes[2])
  if r[1] \== "OK" then return r[2]
  if \e~given then e~names = dnsNames(.Certificate~new(r[2])~names)
  e~data = bytes[2]; e~der = r[2]
  call fileRead e
  return ""
halted:
  raise propagate

::method stapleFor private
  signal on halt name halted
  use arg e, place
  r = self~nOcspFor(e~data, e~password, place, self~trusted)
  if r[1] == "ERROR" then do
    if place == 1 then return .array~of(.Certificate~new(e~der), .nil)
    return .array~of(.nil, .nil)
  end
  issuer = .nil
  if r[4] \== "" then issuer = .Certificate~new(r[4])
  return .array~of(.Certificate~new(r[3]), issuer)
halted:
  raise propagate

::method staples package
  expose identities
  do e over identities
    do st over e~staples
      if st~hasIndex("FETCH") | st~response \== .nil | st~file \== .nil then return .true
    end
  end
  return .false

-- What the server asks to fetch st, a response to staple for the place-th
-- certificate of e's chain ("fetch"): its certificate, the responders, the
-- request, kept in st; due at once. The result of nOcspFor. The issuer's
-- certificate, which the request needs, from e's file or the trusted ones,
-- or else fetched from the certificate's caIssuers addresses (Rony's (d),
-- 15/12/2026), within the server's limit (serverFetchLimit).
::method fetchSetup private
  signal on halt name halted
  use arg st, e
  r = self~nOcspFor(e~data, e~password, st~place, self~trusted)
  if r[1] == "NOISSUER", r[7]~items > 0 then do
    numeric digits 20
    started = .DateTime~new~fullDate
    limit = self~serverFetchLimit
    got = .array~new; notes = .array~new
    do url over r[7]
      left = limit - (.DateTime~new~fullDate - started) / 1000000
      if left <= 0 then do
        notes~append(url": timed out")
        leave
      end
      f = httpFetch(url, "", left, "CERT")
      if f[1] == "OK" then got~append(f[2])
      else notes~append(url":" f[2])
    end
    if got~items > 0 then r2 = self~nOcspFor(e~data, e~password, st~place, self~trusted, got)
    else r2 = r
    if r2[1] == "NOISSUER" then do
      if notes~items == 0 then notes~append(r[7][1]": not its issuer")
      r2[2] = r[2]", nor could it be fetched from" notes~makeString("L", "; ")
    end
    r = r2
  end
  if r[1] \== "OK" then return r
  st~cert = .Certificate~new(r[3])
  st~issuer = .Certificate~new(r[4])
  st~urls = r[5]; st~ocspAsk = r[6]
  if st~place == 1 then st~name = "the OCSP response for" e~file
  else st~name = "the OCSP response for certificate" st~place "of" e~file
  st~due = 0
  return r
halted:
  raise propagate

-- How long a server's fetching may take (certificate's "fetch"):
-- onlineRevocationTimeout, or 10 seconds when that is .nil, since nothing
-- else limits a server's, and a responder that never stops sending would
-- hold it for ever (Rony's S3, 15/12/2026).
::method serverFetchLimit private
  signal on halt name halted
  limit = self~onlineRevocationTimeout
  if limit == .nil then limit = 10
  return limit
halted:
  raise propagate

/* fetchStaples: fetches the responses to staple that are due
   (certificate's "fetch"), each from its responders in turn (the
   certificate's OCSP addresses, http://), all within
   onlineRevocationTimeout (10 seconds when .nil: serverFetchLimit), over
   ooSockets' own TCPSocket (as online checking: httpFetch). A response is
   due when the server is made, and then when half of its validity has
   gone (from its thisUpdate to its nextUpdate, or ocspMaxAge without one),
   but not sooner than a minute after it was fetched; one that could not
   be fetched, or failed its check, five minutes later
   (OOSOCKETS_TEST_STAPLE_REFRESH, seconds, replaces both: the tests). What
   is fetched counts for every server with this TLSOptions, which makes its
   context again (version). Called when a server is made, and by
   stapleTick while one waits in accept: no alarm, no activity of its own
   in between, so nothing keeps the process once the program ends (Rony's
   S2, 15/12/2026: ooRexx keeps a process while an .Alarm is pending). */
::method fetchStaples package unguarded
  signal on halt name halted
  jobs = self~staplesDue
  if jobs~items == 0 then return
  f = .RevocationFetching~new(self~serverFetchLimit)
  do st over jobs
    done = .false
    do
      got = .nil; why = "it names no http:// OCSP responder"; from = ""
      do url over st~urls
        r = f~round(.array~of(.array~of("OCSP", url, st~ocspAsk, "")), -1)
        from = url
        if r[1][1][3] \== .nil then do
          got = r[1][1][3]
          leave
        end
        why = r[1][1][4]
      end
      self~stapleFetched(st, got, from, why)
      done = .true
    finally
      if \done then st~busy = 0                -- a HALT is no failure: it stays due
    end
  end
  return
halted:                                      -- what is left is due as before
  if var("jobs") then do st over jobs
    st~busy = 0
  end
  raise propagate

-- The responses to staple that are due, each marked as being fetched. busy is
-- until when the mark counts, later than its fetching can last: fetchStaples
-- takes its marks away at a HALT, but one may end it anywhere, and what it
-- left marked is due again then (Rony, 25/12/2026).
::method staplesDue private
  expose identities
  signal on halt name halted
  numeric digits 20
  now = .DateTime~new~toTimeZone(0)~fullDate
  jobs = .array~new
  do e over identities
    do st over e~staples
      if \st~hasIndex("FETCH") then iterate
      if st~busy > now | st~urls~items == 0 | st~due > now then iterate
      jobs~append(st)
      st~busy = now + (self~serverFetchLimit + 5) * 1000000
    end
  end
  return jobs
halted:
  if var("jobs") then do st over jobs
    st~busy = 0
  end
  raise propagate

/* stapleTick: called by a server while it waits in accept, every slice:
   when a response to staple is due, fetches it in a short-lived activity,
   which ends when it is fetched (within serverFetchLimit); the server
   makes its context again at its next slice (renew). */
::method stapleTick package unguarded
  signal on halt name halted
  wait = self~nextStapleDue
  if wait == .nil then return
  if wait > 0 then return
  reply                                      -- the rest in an activity of its own, which ends here
  signal on halt name ended                  -- no one to pass it on to
  self~fetchStaples
ended:
  return
halted:
  raise propagate

/* nextStapleDue: the seconds until a response to staple is next due
   (fetchStaples), 0 if one is now; .nil if none is to be fetched. */
::method nextStapleDue package
  expose identities
  signal on halt name halted
  numeric digits 20
  now = .DateTime~new~toTimeZone(0)~fullDate
  next = .nil
  do e over identities
    do st over e~staples
      if \st~hasIndex("FETCH") then iterate
      if st~urls~items == 0 then iterate
      due = st~due
      if st~busy > now then due = now + 1000000     -- being fetched: look again in a second
      if next == .nil then next = due
      else next = min(next, due)
    end
  end
  if next == .nil then return .nil
  return max(0, (next - now) / 1000000)
halted:
  raise propagate

-- What fetching st gave: data (the response's bytes; .nil if none came),
-- from the responder at url; why, if none.
::method stapleFetched private
  expose version ocspMaxAge
  signal on halt name halted
  use arg st, data, url, why
  numeric digits 20
  now = .DateTime~new~toTimeZone(0)~fullDate
  st~busy = 0
  if data \== .nil then do
    r = .nil
    do
      r = .OCSPResponse~new(data)
    catch syntax
      r = .nil
    end
    d = .nil
    if r == .nil then why = "not an OCSP response"
    else if r~status \== "successful" then why = "its status is" r~status
    else do
      d = r~statusOf(st~cert, st~issuer)
      if d == .nil then why = "it is not for" st~cert~subject", serial" st~cert~serial
      else if r~expired(ocspMaxAge) then why = "it has expired"
      else do
        -- checked as a client checks it: whoever is on the plain HTTP path
        -- could send one (Rony's S1, 15/12/2026)
        c = self~nStapleCheck(data, st~cert~der, st~issuer~der, self~listSettings, ocspMaxAge)
        if c[1] \== "OK" then do
          why = c[2]; d = .nil
        end
        else do
          why = fieldHashProblem(r, st~cert)
          if why \== "" then d = .nil
        end
      end
    end
    if d \== .nil, \r~expired(ocspMaxAge) then do
      st~response = r
      st~fetchedAt = utcText(.DateTime~new~toTimeZone(0))
      st~problem = ""
      version += 1
      -- when it is due, last: a HALT before leaves it due (it is fetched again)
      -- half its validity (ocspMaxAge without nextUpdate), a minute at least
      this = d~thisUpdate~fullDate
      if d~nextUpdate \== .nil then till = d~nextUpdate~fullDate
      else till = this + ocspMaxAge * 1000000
      st~due = max(this + (till - this) % 2, now + 60000000)
      wait = stapleTestRefresh()
      if wait \== .nil then st~due = now + wait * 1000000
      return
    end
  end
  if url \== "" then why = url":" why
  text = "cannot fetch" st~name":" why
  if st~response \== .nil, \st~response~expired(ocspMaxAge) then
    text = text "(still stapling the one fetched" st~fetchedAt")"
  else do
    text = text"; none is stapled"
    if st~response \== .nil then do           -- expired: the servers make their context without it
      st~response = .nil
      version += 1
    end
  end
  st~problem = text
  wait = stapleTestRefresh()
  if wait == .nil then wait = 300
  st~due = now + wait * 1000000
  return
halted:
  raise propagate

/** revocationList(source): checks the peer's chain against the revocation
    lists in source, a file (DER, or PEM with any number of lists, "X509
    CRL", and certificates, "CERTIFICATE", the issuers of indirect lists),
    or a RevocationList. Giving a list asks for the check: every
    certificate of the chain but its anchor, against the lists that cover
    it (its issuer's, of its scope: RFC 5280's partitioned, delta and
    indirect lists too), by ooSockets itself, the same on every system,
    inside the handshake. A revoked certificate fails it ("certificate has
    been revoked: CN=..., serial ... (keyCompromise, 2026-12-01)", the
    certificate's subject, serial, reason, date and place in the chain as
    the condition's additional items 7 to 11); so does a list that covers
    a certificate and has expired, or whose signature does not verify. May
    be called more than once. A file that cannot be used, a list that has already expired, or a list whose issuer's
    certificate is already there (in the list's file, or trusted before)
    and does not verify its signature, is a SYNTAX condition, 48.4. */
::method revocationList
  expose lists version
  signal on halt name halted
  use strict arg source
  e = .directory~new
  if source~isA(.RevocationList) then do
    if source~expired then
      raise syntax 48.4 additional (failureItems("cannot use the revocation list of" source~issuer": it expired on" utcText(source~nextUpdate), "", 0, "", "TLS"))
    why = source~signerProblem(self~trusted)
    if why \== "" then
      raise syntax 48.4 additional (failureItems("cannot use the revocation list of" source~issuer":" why, "", 0, "", "TLS"))
    e~file = .nil; e~lists = .array~of(source); e~certificates = .array~new
  end
  else do
    e~file = source~string
    why = listsRead(e, self~trusted)
    if why \== "" then
      raise syntax 48.4 additional (failureItems("cannot use" e~file":" why, "", 0, "", "TLS"))
  end
  lists~append(e)
  version += 1
  return
halted:
  raise propagate

/** revocationLists: the RevocationList objects in use, an Array (for each
    file, those last read well). */
::method revocationLists
  expose lists
  signal on halt name halted
  use strict arg
  self~refresh
  all = .array~new
  do e over lists
    do l over e~lists
      all~append(l)
    end
  end
  return all
halted:
  raise propagate

/** problems: an Array of texts, one for each file this TLSOptions names
    that has changed and could not be used ("cannot use server.p12: the
    private key is not the certificate's (still using the one read
    2026-12-12 10:00:00 UTC)"), or has been removed; empty when there are
    none. A file that later reads well takes its text off. */
::method problems
  expose trusts identities lists
  signal on halt name halted
  use strict arg
  self~refresh
  texts = .array~new
  do group over .array~of(trusts, identities, lists)
    do e over group
      if e~hasIndex("PROBLEM"), e~problem \== "" then texts~append(e~problem)
    end
  end
  -- the responses to staple
  do e over identities
    do st over e~staples
      if st~hasIndex("PROBLEM"), st~problem \== "" then texts~append(st~problem)
      else if st~response \== .nil, st~response~expired(self~ocspMaxAge) then
        texts~append("cannot staple" stapleName(st)": it has expired; none is stapled")
    end
  end
  -- Windows' own TLS: a certificate file whose intermediates it cannot send
  do e over identities
    text = self~nStoreProblem(e~file)
    if text \== "" then texts~append(text)
  end
  return texts
halted:
  raise propagate

-- How many times what it says has changed (its files read again): a
-- server makes its context again when this changes.
::method version package
  expose version
  signal on halt name halted
  self~refresh
  return version
halted:
  raise propagate

-- Looks at its files, at most once a second: each one that has changed,
-- and has been left alone for a second, is read again (see above).
::method refresh private
  expose trusts identities lists version lastLook
  signal on halt name halted
  numeric digits 20                          -- microseconds since the year 1
  now = .DateTime~new~fullDate
  if now - lastLook < 1000000 then return
  lastLook = now
  do e over trusts
    if fileChanged(e, now) then do
      r = self~nLoad(e~file, e~password)
      if r[1] == "OK" then do
        e~ders = r[2]
        call fileRead e
        version += 1
      end
      else call fileRefused e, r[2]
    end
  end
  do e over identities
    if fileChanged(e, now) then do
      why = self~identityRead(e)
      if why == "" then do
        version += 1
        do st over e~staples                   -- "fetch": for the certificate as it is now
          if \st~hasIndex("FETCH") then iterate
          st~response = .nil
          r = self~fetchSetup(st, e)
          if r[1] == "OK" then st~problem = ""
          else do
            st~urls = .array~new
            st~problem = "cannot fetch the OCSP response for" e~file":" r[2]
          end
        end
      end
      else call fileRefused e, why
    end
    do st over e~staples
      if st~file == .nil then iterate
      if fileChanged(st, now) then do
        why = stapleRead(st, self~stapleFor(e, st~place), self~ocspMaxAge)
        if why == "" then version += 1
        else call fileRefused st, why
      end
    end
  end
  do e over lists
    if e~file == .nil then iterate
    if fileChanged(e, now) then do
      why = listsRead(e, self~trusted)
      if why == "" then version += 1
      else call fileRefused e, why
    end
  end
  return
halted:
  raise propagate

/** The first certificate's file and password, as an array, or .nil if
    none was given (for TLSServerSocket and startTLSServer). */
::method identity package
  expose identities
  if identities~items == 0 then return .nil
  return .array~of(identities[1]~file, identities[1]~password)

/** How many certificates were given (certificate). */
::method identityCount package
  expose identities
  return identities~items

/** protocols: the application protocols this end speaks over TLS (ALPN,
    RFC 7301), an array of names, the preferred first ("h2", "http/1.1");
    empty (the default), none. A client offers them, and a server chooses
    the first of its own that the client offers (applicationProtocol); a
    client that offers some, none of them the server's, fails the
    handshake (no_application_protocol), as RFC 7301 wants. A client that
    offers none gets none, from any server. Each name is 1 to 255 bytes.
    For TLS and DTLS alike (DTLSSocket, DTLSServerSocket). */
::attribute protocols get
  expose protocols
  use strict arg
  return protocols~copy
::attribute protocols set
  expose protocols
  use strict arg value
  if \value~isA(.Array) then
    raise syntax 88.914 array("protocols", "Array")
  list = .array~new
  do item over value~allItems
    name = item~string
    if name~length < 1 | name~length > 255 then
      raise syntax 88.917 array("protocols", "must be names of 1 to 255 bytes; found" '"'name'"')
    list~append(name)
  end
  protocols = list

/** The certificates trusted, as an array of DER strings (a copy). */
::method trusted
  expose trusts
  signal on halt name halted
  use strict arg
  all = .array~new
  do e over trusts
    do d over e~ders
      all~append(d)
    end
  end
  return all
halted:
  raise propagate

/** clientCertificate: whether a server asks its clients for a certificate
    (mutual TLS): "none" (the default), it does not; "request", it asks,
    and a client may have none; "require", a client that presents none
    fails the handshake. A certificate a client presents is verified either
    way, with the certificates trusted (trust), and one that is not good
    fails the handshake; the server reads it with peerCertificate. A server
    that asks must say whose certificates it takes (trust: the clients'
    own, or their CA's): without, making the server is a SYNTAX condition,
    88.938. It names them to its clients (acceptedIssuers). Nothing to a
    client. */
::attribute clientCertificate get
::attribute clientCertificate set
  expose clientCertificate
  use strict arg value
  mode = value~string~lower
  if \.array~of("none", "request", "require")~hasItem(mode) then
    raise syntax 88.916 array("clientCertificate", '"none", "request", "require"', value)
  clientCertificate = mode

/** pin(fingerprint): a client takes a server only if its certificate has
    this SHA-256 fingerprint (64 hexadecimal digits, as Certificate's
    fingerprint; colons and blanks between them are allowed), besides
    verifying it as ever. May be called more than once: any of those
    pinned will do. A server cannot pin: it trusts
    its clients' certificates themselves (trust). */
::method pin
  expose pins
  use strict arg fingerprint
  f = fingerprint~string~changeStr(":", "")~space(0)~upper
  if f~length \== 64 | \f~dataType("X") then
    raise syntax 88.917 array("fingerprint", "must be a SHA-256 fingerprint, 64 hexadecimal digits; found" fingerprint)
  pins~append(f)

/** The fingerprints pinned, as an array (a copy). */
::method pins
  expose pins
  use strict arg
  return pins~copy

-- Whether a client may go on with the server whose certificates r has (a
-- result of nPeerCertificates): nothing pinned, or its certificate is.
::method pinned package
  expose pins
  use arg r
  if pins~items == 0 then return .true
  if r[1] \== "OK" then return .false
  if r[2]~items == 0 then return .false
  return pins~hasItem(.Certificate~fingerprintOf(r[2][1]))

-- What the native layer takes (TlsSettings in oosockets.cpp): its files
-- looked at first (refresh).
::method settings package
  expose minVersion maxVersion identities clientCertificate protocols lists ocspStapling ocspMaxAge onlineRevocation -
         fetchIntermediates resumption pins
  signal on halt name halted
  use arg where = ""                         -- for its sessions: the socket's kind and, a client's, the port
  if resumption, where \== "" then where ||= "/" || pins~makeString("L", " ")
  else where = ""
  self~refresh
  file = ""; password = ""
  if identities~items > 0 then do
    file = identities[1]~file; password = identities[1]~password
  end
  ids = .array~new
  do id over identities
    staple = .array~new                        -- an expired response is not stapled
    do st over id~staples
      if st~response == .nil then staple~append("")
      else if st~response~expired(ocspMaxAge), \stapleTestUnchecked() then staple~append("")
      else staple~append(st~response~der)
    end
    fetch = 0
    do st over id~staples
      if st~hasIndex("FETCH") then fetch = 1
    end
    ids~append(.array~of(id~file, id~password, id~names~copy, id~data, staple, fetch))
  end
  l = self~listSettings
  return .array~of(self~trusted, minVersion, file, password, clientCertificate, protocols~copy, ids, l[8], l[9], -
                   ocspStapling, ocspMaxAge, onlineRevocation, (fetchIntermediates == .true)~string, maxVersion, where)
halted:
  raise propagate

-- settings' [1] (the trusted certificates), [8] (the revocation lists, each
-- with its file's problem) and [9] (their files' certificates), the others
-- .nil: what the native layer checks a certificate against (nStapleCheck).
::method listSettings private
  expose lists
  signal on halt name halted
  listed = .array~new; certs = .array~new
  do e over lists
    problem = ""
    if e~hasIndex("PROBLEM") then problem = e~problem
    do l over e~lists
      listed~append(.array~of(l, problem))
    end
    do c over e~certificates
      certs~append(c)
    end
  end
  a = .array~new(9)
  a[1] = self~trusted; a[8] = listed; a[9] = certs
  return a
halted:
  raise propagate

/** ocspStapling: whether a client asks the server to staple an OCSP
    response (RFC 6960, 6066), which says its certificate has not been
    revoked: "request" (the default), it asks, and checks a response if
    the server sends one; "require", a server that sends none fails the
    handshake ("the server sent no OCSP response"); "none", it does not
    ask. A certificate that demands stapling (RFC 7633, "must-staple")
    fails without one with "request" too. Asking costs a few bytes, and
    nothing is fetched for it on any system. A response is checked by
    ooSockets itself, the same on every system, inside the handshake: for
    the certificate, signed by its issuer or by a responder its issuer
    made for OCSP (whose own certificate is checked against the
    revocation lists given, and online as the chain's unless it has
    id-pkix-ocsp-nocheck), current (with five minutes' leeway; see
    ocspMaxAge). A "revoked" one fails ("certificate has been revoked:
    ..."; the condition's additional items 7 to 11 as for revocationList);
    an "unknown" one, or one that is not successful (tryLater, unsigned),
    counts as none; one that cannot be used fails ("OCSP response is not
    valid: ..."). In TLS 1.3 a server may staple responses for its chain
    too: checked the same where ooSockets' OpenSSL gives them (3.6 on); one
    for a certificate the server sent that the chain as built does not use
    (a cross-signed intermediate) is left alone. The client reads them with
    stapledResponse. Nothing to a server, which staples what it is given
    (certificate). */
::attribute ocspStapling get
::attribute ocspStapling set
  expose ocspStapling
  use strict arg value
  mode = value~string~lower
  if \.array~of("none", "request", "require")~hasItem(mode) then
    raise syntax 88.916 array("ocspStapling", '"none", "request", "require"', value)
  ocspStapling = mode

/** ocspMaxAge: how old, in seconds, an OCSP response that says nothing of
    its next update (no nextUpdate) may be, counted from its thisUpdate:
    86400 (a day) by default. A whole number of 1 or more. */
::attribute ocspMaxAge get
::attribute ocspMaxAge set
  expose ocspMaxAge
  use strict arg value
  if \isWhole(value) then
    raise syntax 88.905 array("ocspMaxAge", value)
  if value < 1 then
    raise syntax 88.905 array("ocspMaxAge", value)
  ocspMaxAge = value + 0

/** onlineRevocation: whether a client asks the certificates' own sources
    whether they have been revoked: "none" (the default), it does not;
    "soft" or "hard", it does, for each certificate of the server's chain
    but its anchor that no revocation list given (revocationList) and no
    response stapled (ocspStapling) speaks for: the OCSP responders its
    authority information access names first, then the revocation lists
    its CRL distribution points name. Only http:// addresses (the lists
    and responses are signed; ldap:// ones are not asked), over ooSockets'
    own TCPSocket, the same on every system, inside the handshake, within
    onlineRevocationTimeout. What is fetched is kept for the process
    (clearRevocationCache). A revoked certificate always fails the
    handshake, as with revocationList. With "soft", a source that cannot
    be reached, does not answer in time, or answers with something that
    cannot be used counts as no answer, and the handshake goes on. With
    "hard", every certificate must get an answer ("revocation status not
    known: CN=...: ..." otherwise), also one that names no source, except
    a short-lived one (a server's certificate valid for at most 7 days, or
    10 if issued before 2026-03-15: the CA/Browser Forum's rule), which
    needs none. Asking a CA's responder tells it which certificate is
    checked, and so roughly which server the program talks to: one reason
    it is off by default. A server cannot ask (OpenSSL can stop only a
    client's handshake for it): making one with "soft" or "hard" is a
    SYNTAX condition, 88.938. */
::attribute onlineRevocation get
::attribute onlineRevocation set
  expose onlineRevocation
  use strict arg value
  mode = value~string~lower
  if \.array~of("none", "soft", "hard")~hasItem(mode) then
    raise syntax 88.916 array("onlineRevocation", '"none", "soft", "hard"', value)
  onlineRevocation = mode

/** onlineRevocationTimeout: the seconds one handshake may spend fetching
    (onlineRevocation, fetchIntermediates), all of it together; 10 by
    default; .nil, no limit of its own. The handshake's own timeout
    (connectTimeout) counts too. A source that does not answer within it
    is one that cannot be reached. It is also the limit of a server's
    fetching of its own responses (certificate's "fetch"), for which .nil
    means 10 seconds: nothing else limits a server's. */
::attribute onlineRevocationTimeout get
::attribute onlineRevocationTimeout set
  expose onlineRevocationTimeout
  use strict arg value
  onlineRevocationTimeout = checkTimeout(value, "TLSOptions~onlineRevocationTimeout=", "value")

/** fetchIntermediates: whether a client fetches an intermediate
    certificate that the server did not send, from the address (caIssuers,
    http:// only) in the certificate that needs it, as macOS and Windows
    do themselves: .true (the default), or .false, never, on any system
    (also macOS's and Windows' own fetching is switched off then; an
    intermediate Windows has already fetched in the process is still used,
    since it keeps them). Within
    onlineRevocationTimeout, kept for a day (clearRevocationCache). A
    server never fetches. The address is the server certificate's, read
    before the chain is trusted, so the server decides where the client
    sends a request (browsers do the same); one with what a URI does not
    allow is never asked. Where that matters, switch it off. */
::attribute fetchIntermediates get
::attribute fetchIntermediates set
  expose fetchIntermediates
  use strict arg value
  if value \== .true, value \== .false then
    raise syntax 88.927 array("fetchIntermediates", value)
  fetchIntermediates = (value == .true)

/** resumption: whether a client may resume an earlier session with the same
    server, which makes the handshake shorter: .false (the default), or .true.
    The sessions a server gives are kept in memory, for the process, by the
    host, the port and what these settings say: with others, or once these
    change, a full handshake is made. The server's certificate is checked on
    a resumed session as on any other: its dates, its name, the pins, the
    revocation lists, the stapled response, and online; a session that is no
    longer good is not used. No data is sent early (0-RTT). See resumed, of the
    sockets, and clearSessions.
    A server's (TLSServerSocket, DTLSServerSocket): whether it lets its clients
    resume. Each server socket keeps its own sessions, in memory, at most 1000,
    each only once its client has passed every check; the client's certificate
    is checked again before one is used. */
::attribute resumption get
::attribute resumption set
  expose resumption
  use strict arg value
  if value \== .true, value \== .false then
    raise syntax 88.927 array("resumption", value)
  resumption = (value == .true)

/** The oldest TLS version accepted: "1.2" (the default) or "1.3"; not
    above maxVersion (88.917). For DTLS, DTLS's of the same number. Also as
    protocol says it ("TLSv1.3", "DTLSv1.3"), or "TLS1.3"; it reads "1.3". */
::attribute minVersion get
::attribute minVersion set
  expose minVersion maxVersion
  use strict arg value
  value = versionNumber(value~string)
  if value \== "1.2", value \== "1.3" then
    raise syntax 88.916 array("minVersion", '"1.2", "1.3"', value)
  if value > maxVersion then
    raise syntax 88.917 array("minVersion", "must not be above maxVersion ("maxVersion"); found" value)
  minVersion = value

/** The newest TLS version spoken: "1.3" (the default: the newest the
    system's TLS has) or "1.2", for a peer whose TLS 1.3 does not work, or
    to test TLS 1.2; not below minVersion (88.917). On every system (OpenSSL,
    Windows' own TLS). For DTLS, DTLS's of the same number. */
::attribute maxVersion get
::attribute maxVersion set
  expose minVersion maxVersion
  use strict arg value
  value = versionNumber(value~string)
  if value \== "1.2", value \== "1.3" then
    raise syntax 88.916 array("maxVersion", '"1.2", "1.3"', value)
  if value < minVersion then
    raise syntax 88.917 array("maxVersion", "must not be below minVersion ("minVersion"); found" value)
  maxVersion = value

/** What these settings are, in a line: "TLS 1.2-1.3, trust: 1 certificate,
    revocation: soft, stapling: request, 1 pin" (no password, no file).
    Said: the versions, whom it trusts and the stapling always; the rest
    where it is set. */
::method string
  expose minVersion maxVersion clientCertificate pins identities protocols lists ocspStapling onlineRevocation -
         resumption
  use strict arg
  signal on novalue name plain               -- asked for before init has ended
  versions = minVersion
  if maxVersion \== minVersion then versions ||= "-"maxVersion
  t = "TLS" versions
  trusts = self~trusted~items
  if trusts == 0 then t ||= ", trust: system"
  else t ||= ", trust:" counted(trusts, "certificate")
  if identities~items > 0 then t ||= ", own:" counted(identities~items, "certificate")
  if clientCertificate \== "none" then t ||= ", client certificate:" clientCertificate
  if lists~items > 0 then t ||= "," counted(lists~items, "revocation list")
  if onlineRevocation \== "none" then t ||= ", revocation:" onlineRevocation
  t ||= ", stapling:" ocspStapling
  if pins~items > 0 then t ||= "," counted(pins~items, "pin")
  if protocols~items > 0 then t ||= ", protocols:" protocols~makeString("L", " ")
  if resumption then t ||= ", resumption"
  return t
plain:
  return "a TLSOptions"

::routine counted
  use arg n, what
  if n == 1 then return n what
  return n what"s"

-- "TLSv1.3", "TLS1.3", "DTLSv1.3" (in any case) as "1.3"; the rest as it is.
::routine versionNumber
  use arg value
  v = value~upper
  if v~startsWith("D") then v = v~substr(2)
  if \v~startsWith("TLS") then return value
  v = v~substr(4)
  if v~startsWith("V") then v = v~substr(2)
  if v == "1.2" | v == "1.3" then return v
  return value

/*============================================================================*/
/* Certificate: an X.509 certificate, read                                    */
/*============================================================================*/

/* What peerCertificate and peerCertificates return: whom a TLS (or DTLS)
   connection is with.

     c = s~peerCertificate
     say c~subject          -- CN=www.example.org,O=Example,C=AT
     say c~issuer           -- CN=Example CA,O=Example,C=AT
     say c~notAfter         -- 2027-03-01T12:00:00.000000 (a .DateTime, UTC)
     say c~names~makeString("L", ", ")   -- www.example.org, example.org
     say c~fingerprint      -- 64 hexadecimal digits (SHA-256): TLSOptions~pin

   The certificate is read here, in Rexx, from its bytes (DER), so that
   every field reads the same on every system, whichever TLS made the
   connection (OpenSSL, Schannel).                                       */

::class Certificate public

::method nSha256 class private external "LIBRARY oosockets tls_sha256"
::method nShortLived private external "LIBRARY oosockets tls_short_lived"

/** fingerprintOf(der) (class method): the SHA-256 of der, as 64
    hexadecimal digits. */
::method fingerprintOf class
  signal on halt name halted
  use strict arg der
  r = self~nSha256(der~string)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(r[2], r[3], r[4], r[5], r[6]))
  return r[2]~c2x
halted:
  raise propagate

/** selfSigned(file [, names [, days [, key]]]) (class method): makes a
    certificate to try things out with, signed by itself, and its private
    key, and writes both to file (PEM), which only its owner can read: what
    TLSOptions~certificate takes. Returns the Certificate, without the key:
    its pem is what the other end trusts (TLSOptions~trust).
      names: the DNS names ("*." and a name for any one label before it) and
        IP addresses it is for, a string or an Array of them; localhost,
        127.0.0.1 and ::1 if not given.
      days: how long it is valid, 1 to 825 (macOS takes none that is valid
        for longer), from an hour ago, for the clocks that are behind.
      key: "P-256" or "RSA" (3,072 bits), in any case.
    It is for servers and for clients, and is no authority: its key cannot
    sign other certificates. A file that exists already, or cannot be
    written, is a SYNTAX condition, 48.4; whatever fails, no file is left.
    (Agreed with Rony, 31/12/2026.) */
::method selfSigned class unguarded
  signal on halt name halted
  written = ""
  use strict arg file, names = .nil, days = 365, key = "P-256"
  file = file~string
  if file == "" then raise syntax 88.908 array("file")
  if file~pos("00"x) > 0 then
    raise syntax 88.917 array("file", "must not have a NUL character")
  if names == .nil then names = .array~of("localhost", "127.0.0.1", "::1")
  names = certificateNames(names)
  days = days~string
  if \isWhole(days) then raise syntax 88.903 array("days", days)
  if days < 1 | days > 825 then raise syntax 88.907 array("days", 1, 825, days)
  rsa = key~string~upper
  if wordPos(rsa, "P-256 RSA") == 0 then
    raise syntax 88.916 array("key", '"P-256", "RSA"', key)
  rsa = rsa == "RSA"
  path = .File~new(file)~absolutePath
  if .File~new(path)~exists then                    -- before a key is made for nothing
    raise syntax 48.4 additional (failureItems("cannot write" file": the file exists already", "EEXIST", 0, "", "TLS"))

  r = self~nMakeKey(rsa)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(r[2], r[3], r[4], r[5], r[6]))
  k = certificateKey(r, rsa)
  spki = k[1]; private = k[2]
  serial = "01"x || r[3]~substr(2)                   -- 15 random bytes; positive, and never shorter

  algorithm = "300A06082A8648CE3D040302"x                            -- ecdsa-with-SHA256
  if rsa then algorithm = "300D06092A864886F70D01010B0500"x          -- sha256WithRSAEncryption
  -- a fixed name: it says what this is, and has no limit to go over (64)
  name = derMade("30", derMade("31", derMade("30", "0603550403"x || derMade("0C", "ooSockets test certificate"))))
  from = .DateTime~new~toUtcTime~addHours(-1)
  until = from~addDays(days)~addSeconds(-1)          -- both ends count (RFC 5280, 4.1.2.5)
  -- the key's own mark: two certificates with this same name are told apart by it
  bits = derItems(spki, derItem(spki, 1)~start, derItem(spki, 1)~length)[2]~value(spki)~substr(2)
  h = self~nSha256(bits)
  if h[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(h[2], h[3], h[4], h[5], h[6]))
  mark = h[2]~left(20)                               -- RFC 7093, 2, method 1
  usage = "03020780"x                                -- digitalSignature
  if rsa then usage = "030205A0"x                    -- and keyEncipherment: NSS wants it
  extensions = -
    derExtension("551D13", .true, "3000"x) ||,                         -- basicConstraints: no authority
    derExtension("551D0F", .true, usage) ||,                           -- keyUsage
    derExtension("551D25", .false, "301406082B0601050507030106082B06010505070302"x) ||, -- serverAuth, clientAuth
    derExtension("551D0E", .false, derMade("04", mark)) ||,            -- subjectKeyIdentifier
    derExtension("551D23", .false, derMade("30", derMade("80", mark))) ||, -- authorityKeyIdentifier
    derExtension("551D11", .false, derMade("30", names))               -- subjectAltName
  tbs = derMade("30", "A003020102"x || derMade("02", serial) || algorithm || name ||,
    derMade("30", derMadeTime(from) || derMadeTime(until)) || name || spki ||,
    derMade("A3", derMade("30", extensions)))
  s = self~nSign(r[2], rsa, tbs)
  if s[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(s[2], s[3], s[4], s[5], s[6]))
  signature = s[2]
  if r[4] == "RAW", \rsa then                        -- Windows: the two numbers
    signature = derMade("30", derNumber(signature~left(32)) || derNumber(signature~substr(33)))
  certificate = self~new(derMade("30", tbs || algorithm || derMade("03", "00"x || signature)))
  text = certificate~pem || pemMade("PRIVATE KEY", private)
  written = self~nWritePrivate(path, text)
  if written[1] \== "OK" then
    raise syntax 48.4 additional (failureItems("cannot write" file":" written[2], written[3], written[4], written[5], written[6]))
  return certificate
halted:
  if written~isA(.Array) then                        -- a HALT before it could be returned
    if written[1] == "OK" then call sysFileDelete path
  raise propagate
::method nMakeKey class private unguarded external "LIBRARY oosockets tls_make_key"
::method nSign class private unguarded external "LIBRARY oosockets tls_sign"
::method nWritePrivate class private unguarded external "LIBRARY oosockets tls_write_private"

/** new(data): the certificate in data, a string: its DER bytes, or PEM
    (the first certificate of it). What is not a certificate is a SYNTAX
    condition, 88.917. */
::method init
  expose der subject issuer notBefore notAfter names serial fingerprint
  signal on halt name halted
  use strict arg data
  der = data~string
  begin = "-----BEGIN CERTIFICATE-----"
  p = der~pos(begin)
  if p > 0 then do
    q = der~pos("-----END CERTIFICATE-----", p)
    if q == 0 then signal notOne
    b64 = der~substr(p + begin~length, q - p - begin~length)~space(0)~translate("", "0d0a09"x)~space(0)
    signal on syntax name notOne             -- not base64
    der = b64~decodeBase64
    signal off syntax
  end
  subject = ""; issuer = ""; notBefore = .nil; notAfter = .nil; names = .array~new; serial = ""
  if \self~read then signal notOne
  fingerprint = self~class~fingerprintOf(der)
  return
notOne:
  raise syntax 88.917 array("data", "must be a certificate (DER or PEM)")
halted:
  raise propagate

/** The subject, whom the certificate is for, as a distinguished name in
    RFC 4514's form: "CN=www.example.org,O=Example,C=AT". */
::attribute subject get
/** The issuer, who signed it, in the same form. */
::attribute issuer get
/** From when and until when it is valid: .DateTime objects, in UTC. */
::attribute notBefore get
::attribute notAfter get
/** Its serial number, in hexadecimal. */
::attribute serial get
/** Its SHA-256 fingerprint: 64 hexadecimal digits (TLSOptions~pin). */
::attribute fingerprint get
/** The certificate's bytes (DER). */
::attribute der get

/** The subject's alternative names, an array (a copy): the DNS names and
    IP addresses the certificate is for (what a client checks the host
    name against), and its mail addresses and URIs. */
::method names
  expose names
  use strict arg
  return names~copy

/** isShortLived: whether the certificate is a short-lived subscriber
    certificate as the CA/Browser Forum's Baseline Requirements say (1.6.1,
    6.3.2): not an authority's, issued on or after 2026-03-15 and valid for
    at most 7 days (604,800 seconds, both ends counted), or issued on or
    after 2024-03-15 and valid for at most 10 days. Such a certificate
    needs no revocation information: with TLSOptions~onlineRevocation
    "hard", one that names no source of it is accepted. */
::method isShortLived
  expose der
  signal on halt name halted
  use strict arg
  return self~nShortLived(der)
halted:
  raise propagate

/** The certificate as PEM: base64 between BEGIN and END CERTIFICATE lines. */
::method pem
  expose der
  use strict arg
  return pemMade("CERTIFICATE", der)

/** The subject, so that say c shows whom it is for. */
::method string
  expose subject
  use strict arg
  return subject

-- Reads the fields from der (X.509, RFC 5280): .false if it is not one.
--   Certificate ::= SEQUENCE { tbsCertificate, signatureAlgorithm, signature }
--   TBSCertificate ::= SEQUENCE { [0] version, serialNumber, signature,
--     issuer, validity, subject, subjectPublicKeyInfo, ..., [3] extensions }
::method read private
  expose der subject issuer notBefore notAfter names serial
  signal on halt name halted
  t = derItem(der, 1)
  if t == .nil then return .false
  if t~tag \== "30" | t~next \== der~length + 1 then return .false
  tbs = derItem(der, t~start)
  if tbs == .nil then return .false
  if tbs~tag \== "30" then return .false
  items = derItems(der, tbs~start, tbs~length)
  if items == .nil then return .false
  i = 1
  if items~items >= 1, items[1]~tag == "A0" then i = 2      -- version
  if items~items < i + 5 then return .false
  if items[i]~tag \== "02" then return .false
  serial = items[i]~value(der)~c2x
  if serial~length > 2, serial~left(2) == "00" then serial = serial~substr(3)   -- the sign's byte
  issuer = distinguishedName(der, items[i + 2])
  subject = distinguishedName(der, items[i + 4])
  if issuer == .nil | subject == .nil then return .false
  validity = items[i + 3]
  if validity~tag \== "30" then return .false
  times = derItems(der, validity~start, validity~length)
  if times == .nil then return .false
  if times~items \== 2 then return .false
  notBefore = derTime(times[1]~tag, times[1]~value(der))
  notAfter = derTime(times[2]~tag, times[2]~value(der))
  if notBefore == .nil | notAfter == .nil then return .false
  do j = i + 6 to items~items
    if items[j]~tag == "A3" then do                -- extensions
      list = derItem(der, items[j]~start)
      if list == .nil then return .false
      extensions = derItems(der, list~start, list~length)
      if extensions == .nil then return .false
      do e over extensions
        parts = derItems(der, e~start, e~length)
        if parts == .nil then return .false
        if parts~items < 2 then iterate
        if parts[1]~value(der)~c2x \== "551D11" then iterate   -- 2.5.29.17, subjectAltName
        general = derItem(der, parts~lastItem~start)             -- inside the OCTET STRING
        if general == .nil then return .false
        entries = derItems(der, general~start, general~length)
        if entries == .nil then return .false
        do n over entries
          v = n~value(der)
          select case n~tag
            when "82", "81", "86" then names~append(v)     -- dNSName, rfc822Name, URI
            when "87" then do                              -- iPAddress
              a = addressText(v)
              if a \== "" then names~append(a)
            end
            otherwise nop
          end
        end
      end
    end
  end
  return .true
halted:
  raise propagate


/*============================================================================*/
/* RevocationList: a certificate revocation list (X.509 CRL), read            */
/*============================================================================*/

/* What TLSOptions~revocationList takes besides a file: a list in memory,
   fetched or made by the program.

     l = .RevocationList~read("ca.crl")
     say l~issuer           -- CN=Example CA,O=Example
     say l~nextUpdate       -- a .DateTime, UTC (.nil if the list has none)
     say l~count            -- how many certificates it names
     say l~isRevoked("0A1B2C")
     o = .TLSOptions~new~~revocationList(l)

   Its header is read here, in Rexx, as Certificate's fields are; its
   entries by ooSockets' native layer, once (a list of 100,000 entries in
   about a tenth of a second).                                           */

::class RevocationList public

::method nParse private external "LIBRARY oosockets crl_parse"
::method nEntry private external "LIBRARY oosockets crl_entry"
::method nCount private external "LIBRARY oosockets crl_count"
::method nFree  private external "LIBRARY oosockets crl_free"
::method nSigner private external "LIBRARY oosockets crl_signer"

-- Why the list cannot be used with these certificates (DER strings): its
-- issuer's among them do not verify its signature, or may not sign lists;
-- "" if one verifies it, or none is its issuer's.
::method signerProblem package
  signal on halt name halted
  use arg certs
  return self~nSigner(certs)
halted:
  raise propagate

/** read(file) (class method): the first revocation list in file (DER, or
    PEM: "X509 CRL"). A file that cannot be read, or has no list, is a
    SYNTAX condition, 48.4. */
::method read class
  signal on halt name halted
  use strict arg file
  e = .directory~new
  e~file = file~string
  e~any = .true                              -- an expired one too
  why = listsRead(e)
  if why \== "" then
    raise syntax 48.4 additional (failureItems("cannot use" e~file":" why, "", 0, "", "TLS"))
  return e~lists[1]
halted:
  raise propagate

/** new(data): the list in data, a string: its DER bytes, or PEM (the first
    list of it, "X509 CRL"). What is not a revocation list is a SYNTAX
    condition, 88.917. */
::method init
  expose der issuer thisUpdate nextUpdate number deltaOf scope
  signal on halt name halted
  use strict arg data
  der = data~string
  if der~pos("-----BEGIN") > 0 then do
    der = .nil
    do b over pemBlocks(data~string)
      if b[1] == "X509 CRL" then do
        der = b[2]
        leave
      end
    end
    if der == .nil then signal notOne
  end
  issuer = ""; thisUpdate = .nil; nextUpdate = .nil; number = .nil; deltaOf = .nil; scope = .nil
  if \self~readHeader then signal notOne
  r = self~nParse(der)
  if r[1] \== "OK" then do
    if r[2] == "not a revocation list" then signal notOne
    raise syntax 88.917 array("data", "must be a revocation list ooSockets can use;" r[2])
  end
  return
notOne:
  raise syntax 88.917 array("data", "must be a revocation list (DER or PEM)")
halted:
  raise propagate

::method uninit
  self~nFree

/** The issuer, whose list it is, as a distinguished name in RFC 4514's
    form: "CN=Example CA,O=Example". */
::attribute issuer get
/** When it was made, and when the next one is due (.nil if the list does
    not say): .DateTime objects, in UTC. */
::attribute thisUpdate get
::attribute nextUpdate get
/** Its number (cRLNumber), in hexadecimal; .nil if it has none. */
::attribute number get
/** For a delta list, the number of the complete list it adds to
    (deltaCRLIndicator), in hexadecimal; .nil for a complete list. */
::attribute deltaOf get
/** What it covers, when it says (its issuing distribution point): a
    Directory with names (an Array: the distribution point's names, URIs
    as they are, directory names as distinguished names), onlyUserCerts,
    onlyCACerts, onlyAttributeCerts, indirect (.true or .false), and
    reasons (an Array of the reasons it is for; .nil, all). .nil for a list
    that covers all of its issuer's certificates. */
::attribute scope get
/** The list's bytes (DER). */
::attribute der get

/** How many certificates it names. */
::method count
  signal on halt name halted
  use strict arg
  return self~nCount
halted:
  raise propagate

/** entry(serial): what the list says of the certificate with this serial
    number (hexadecimal, as Certificate's serial; colons and blanks between
    the digits are allowed): a Directory with serial, date (when it was
    revoked, a .DateTime in UTC), reason ("keyCompromise",
    "certificateHold", ...; "unspecified" if the list gives none),
    invalidityDate (.nil if none) and issuer (the certificate's issuer;
    another one's in an indirect list); .nil if the list does not name it. */
::method entry
  signal on halt name halted
  use strict arg serial
  s = serial~string~changeStr(":", "")~space(0)
  if s == "" | \s~dataType("X") then
    raise syntax 88.917 array("serial", "must be hexadecimal digits; found" serial)
  r = self~nEntry(s)
  if r == .nil then return .nil
  d = .directory~new
  d~serial = r[1]
  d~date = derTime("18", r[2])
  d~reason = r[3]
  if d~reason == "" then d~reason = "unspecified"
  d~invalidityDate = .nil
  if r[4] \== "" then d~invalidityDate = derTime("18", r[4])
  if r[5] == "" then d~issuer = self~issuer
  else d~issuer = distinguishedName(r[5], derItem(r[5], 1))
  return d
halted:
  raise propagate

/** isRevoked(serial): .true if the list names the certificate as revoked
    (a delta list's removeFromCRL does not: it takes one off hold). */
::method isRevoked
  signal on halt name halted
  use strict arg serial
  e = self~entry(serial)
  if e == .nil then return .false
  return e~reason \== "removeFromCRL"
halted:
  raise propagate

-- Whether it has expired: its nextUpdate has gone.
::method expired package
  expose nextUpdate
  signal on halt name halted
  numeric digits 20                          -- microseconds since the year 1
  if nextUpdate == .nil then return .false
  return nextUpdate~fullDate < .DateTime~new~toTimeZone(0)~fullDate
halted:
  raise propagate

/** The list as PEM, between BEGIN and END X509 CRL lines. */
::method pem
  expose der
  use strict arg
  nl = "0a"x
  b64 = der~encodeBase64~translate("", "0d0a"x)~space(0)
  out = "-----BEGIN X509 CRL-----" || nl
  do i = 1 to b64~length by 64
    out = out || b64~substr(i, 64)~strip("T") || nl
  end
  return out || "-----END X509 CRL-----" || nl

/** "revocation list of" its issuer. */
::method string
  expose issuer
  use strict arg
  return "revocation list of" issuer

-- Reads the header (RFC 5280, 5.1): .false if it is not a list.
--   TBSCertList ::= SEQUENCE { version OPTIONAL, signature, issuer, thisUpdate,
--     nextUpdate OPTIONAL, revokedCertificates OPTIONAL, [0] crlExtensions OPTIONAL }
::method readHeader private
  expose der issuer thisUpdate nextUpdate number deltaOf scope
  signal on halt name halted
  t = derItem(der, 1)
  if t == .nil then return .false
  if t~tag \== "30" | t~next \== der~length + 1 then return .false
  parts = derItems(der, t~start, t~length)
  if parts == .nil then return .false
  if parts~items \== 3 | parts[1]~tag \== "30" then return .false
  items = derItems(der, parts[1]~start, parts[1]~length)
  if items == .nil then return .false
  i = 1
  if items~items >= 1, items[1]~tag == "02" then i = 2
  if items~items < i + 2 then return .false
  issuer = distinguishedName(der, items[i + 1])
  if issuer == .nil then return .false
  thisUpdate = derTime(items[i + 2]~tag, items[i + 2]~value(der))
  if thisUpdate == .nil then return .false
  j = i + 3
  if j <= items~items, (items[j]~tag == "17" | items[j]~tag == "18") then do
    nextUpdate = derTime(items[j]~tag, items[j]~value(der))
    if nextUpdate == .nil then return .false
    j = j + 1
  end
  if j <= items~items, items[j]~tag == "30" then j = j + 1      -- the entries: read natively
  if j > items~items then return .true
  if items[j]~tag \== "A0" then return .false
  list = derItem(der, items[j]~start)
  if list == .nil then return .false
  extensions = derItems(der, list~start, list~length)
  if extensions == .nil then return .false
  do e over extensions
    p = derItems(der, e~start, e~length)
    if p == .nil then return .false
    if p~items < 2 then return .false
    v = derItem(der, p~lastItem~start)                      -- inside the OCTET STRING
    if v == .nil then return .false
    select case p[1]~value(der)~c2x
      when "551D14" then number = hexNumber(v~value(der))   -- cRLNumber
      when "551D1B" then deltaOf = hexNumber(v~value(der))  -- deltaCRLIndicator
      when "551D1C" then scope = listScope(der, v)          -- issuingDistributionPoint
      otherwise nop
    end
  end
  return .true
halted:
  raise propagate


/*============================================================================*/
/* OCSPResponse: an OCSP response (RFC 6960), read                            */
/*============================================================================*/

/* What a server staples (TLSOptions~certificate's fourth argument) and a
   client gets (stapledResponse): what a CA's responder says of
   certificates.

     r = s~stapledResponse
     say r~status                      -- successful
     say r~responder                   -- CN=Example CA
     d = r~statusOf(s~peerCertificate)
     say d~status d~thisUpdate         -- good 2026-12-13T10:00:00.000000

   Read here, in Rexx, from its bytes (DER), as Certificate, so that every
   field reads the same on every system. A client that asks for stapling
   checks the server's response itself, in the handshake (see
   TLSOptions~ocspStapling).                                              */

::class OCSPResponse public

::method nDigest class private external "LIBRARY oosockets tls_digest"

/** read(file) (class method): the response in file (DER, as "openssl ocsp
    -respout" writes it). A file that cannot be read, or holds no response,
    is a SYNTAX condition, 48.4. */
::method read class
  signal on halt name halted
  use strict arg file
  bytes = fileBytes(file~string)
  if bytes[1] \== "OK" then
    raise syntax 48.4 additional (failureItems("cannot use" file":" bytes[2], "", 0, "", "TLS"))
  r = .nil
  do
    r = self~new(bytes[2])
  catch syntax
    raise syntax 48.4 additional (failureItems("cannot use" file": not an OCSP response", "", 0, "", "TLS"))
  end
  return r
halted:
  raise propagate

/** new(data): the response in data, its DER bytes. What is not an OCSP
    response is a SYNTAX condition, 88.917. */
::method init
  expose der status responder producedAt certificates responses
  signal on halt name halted
  use strict arg data
  der = data~string
  status = ""; responder = ""; producedAt = .nil; certificates = .array~new; responses = .array~new
  if \self~readAll then
    raise syntax 88.917 array("data", "must be an OCSP response (DER)")
  return
halted:
  raise propagate

/** Its status, the responder's answer as a whole: "successful", or
    "malformedRequest", "internalError", "tryLater", "sigRequired",
    "unauthorized" (then it says nothing of any certificate). */
::attribute status get
/** Who signed it: a distinguished name ("CN=Example CA"), or the SHA-1 of
    its key in hexadecimal; "" if it is not successful. */
::attribute responder get
/** When it was signed: a .DateTime, in UTC; .nil if it is not successful. */
::attribute producedAt get
/** The response's bytes (DER). */
::attribute der get

/** The certificates it carries (a responder's own, when the CA lets
    another sign for it), an Array of Certificate objects (a copy). */
::method certificates
  expose certificates
  use strict arg
  return certificates~copy

/** What it says, an Array (a copy) of Directories, one per certificate it
    speaks of: serial (hexadecimal, as Certificate's serial), status
    ("good", "revoked", "unknown"), revokedAt (a .DateTime, .nil unless
    revoked), reason ("keyCompromise", ...; "unspecified" if a revoked one
    gives none; .nil unless revoked), thisUpdate and nextUpdate (.DateTime
    objects in UTC; nextUpdate .nil if it gives none), and hashAlgorithm
    ("SHA-1", "SHA-256", "SHA-384", "SHA-512", or the OID), issuerNameHash
    and issuerKeyHash (hexadecimal), which say whose certificate it is. */
::method responses
  expose responses
  use strict arg
  out = .array~new
  do d over responses
    out~append(d~copy)
  end
  return out

-- The certificate a stapled response was checked for in the handshake, and
-- the issuer it was checked with: statusOf uses that issuer for that
-- certificate when given none.
::method checkedWith package
  expose checkedFor checkedIssuer
  use arg checkedFor, checkedIssuer

/** statusOf(certificate [, issuer]): what it says of certificate (a
    Certificate), one of responses' Directories (a copy); .nil if it says
    nothing of it. With issuer (the Certificate that signed it), only an
    answer for that issuer's certificate counts (its name and key, as the
    response's CertID hashes them); without, one for the certificate's
    serial number and issuer's name (as the certificate names it), or, for
    a response a server stapled, with the issuer the handshake checked it
    with. */
::method statusOf
  expose responses checkedFor checkedIssuer
  signal on halt name halted
  use strict arg certificate, issuer = .nil
  if \certificate~isA(.Certificate) then
    raise syntax 88.914 array("certificate", "Certificate")
  if issuer \== .nil, \issuer~isA(.Certificate) then
    raise syntax 88.914 array("issuer", "Certificate")
  want = certificate~serial~strip("L", "0")
  field = certIssuerField(certificate~der)
  if issuer == .nil, var("checkedFor"), checkedFor \== .nil, checkedFor~der == certificate~der then
    issuer = checkedIssuer
  if issuer \== .nil then parts = certIdParts(issuer~der)
  do d over responses
    if d~serial~strip("L", "0") \== want then iterate
    -- the name hash: over the certificate's issuer field (RFC 6960 4.1.1),
    -- or over the issuer's subject (as OpenSSL makes it); serials are
    -- unique only per issuer (Rony's (d), (h), 13/12/2026)
    fieldHash = ""
    if field \== .nil then fieldHash = self~class~nDigest(d~hashOid, field)~c2x
    if issuer \== .nil then do
      if parts == .nil then return .nil
      nameHash = self~class~nDigest(d~hashOid, parts[1])~c2x
      keyHash = self~class~nDigest(d~hashOid, parts[2])~c2x
      if keyHash \== d~issuerKeyHash then iterate
      if nameHash \== d~issuerNameHash, fieldHash \== d~issuerNameHash then iterate
    end
    else if fieldHash \== d~issuerNameHash then iterate
    return d~copy
  end
  return .nil
halted:
  raise propagate

-- Whether it has expired for a client that takes maxAge seconds for one
-- without nextUpdate: every answer's nextUpdate has gone (or its
-- thisUpdate is older than maxAge). One that is not successful has.
::method expired package
  expose status responses
  signal on halt name halted
  use arg maxAge = 86400
  numeric digits 20                          -- microseconds since the year 1
  if status \== "successful" | responses~items == 0 then return .true
  now = .DateTime~new~toTimeZone(0)~fullDate
  do d over responses
    if d~nextUpdate \== .nil then do
      if d~nextUpdate~fullDate >= now then return .false
    end
    else if now - d~thisUpdate~fullDate <= maxAge * 1000000 then return .false
  end
  return .true
halted:
  raise propagate

/** "OCSP response of" its responder. */
::method string
  expose responder status
  use strict arg
  if status \== "successful" then return "OCSP response:" status
  return "OCSP response of" responder

-- Reads it all (RFC 6960, 4.2.1): .false if it is not a response.
--   OCSPResponse ::= SEQUENCE { responseStatus ENUMERATED,
--     responseBytes [0] EXPLICIT SEQUENCE { responseType, response OCTET STRING } OPTIONAL }
--   BasicOCSPResponse ::= SEQUENCE { tbsResponseData, signatureAlgorithm,
--     signature, certs [0] EXPLICIT SEQUENCE OF Certificate OPTIONAL }
--   ResponseData ::= SEQUENCE { version [0] OPTIONAL, responderID,
--     producedAt, responses SEQUENCE OF SingleResponse, [1] extensions OPTIONAL }
::method readAll private
  expose der status responder producedAt certificates responses
  signal on halt name halted
  t = derItem(der, 1)
  if t == .nil then return .false
  if t~tag \== "30" | t~next \== der~length + 1 then return .false
  top = derItems(der, t~start, t~length)
  if top == .nil then return .false
  if top~items < 1 | top[1]~tag \== "0A" | top[1]~length \== 1 then return .false
  code = top[1]~value(der)~c2d
  names = .array~of("successful", "malformedRequest", "internalError", "tryLater", "", "sigRequired", "unauthorized")
  if code + 1 > names~items then return .false
  status = names[code + 1]
  if status == "" then return .false
  if status \== "successful" then return top~items == 1
  if top~items \== 2 | top[2]~tag \== "A0" then return .false
  rb = derItem(der, top[2]~start)
  if rb == .nil then return .false
  p = derItems(der, rb~start, rb~length)
  if p == .nil then return .false
  if p~items \== 2 | p[1]~tag \== "06" | p[2]~tag \== "04" then return .false
  if p[1]~value(der)~c2x \== "2B0601050507300101" then return .false   -- id-pkix-ocsp-basic
  b = derItem(der, p[2]~start)
  if b == .nil then return .false
  basic = derItems(der, b~start, b~length)
  if basic == .nil then return .false
  if basic~items < 3 | basic[1]~tag \== "30" then return .false
  if basic~items > 3, basic[4]~tag == "A0" then do
    w = derItem(der, basic[4]~start)
    if w == .nil then return .false
    cs = derItems(der, w~start, w~length)
    if cs == .nil then return .false
    do c over cs
      x = .nil
      do
        x = .Certificate~new(der~substr(c~at, c~next - c~at))
      catch syntax
        return .false
      end
      certificates~append(x)
    end
  end
  data = derItems(der, basic[1]~start, basic[1]~length)
  if data == .nil then return .false
  i = 1
  if data~items >= 1, data[1]~tag == "A0" then i = 2      -- version
  if data~items < i + 2 then return .false
  id = derItem(der, data[i]~start)
  if id == .nil then return .false
  select case data[i]~tag
    when "A1" then responder = distinguishedName(der, id)
    when "A2" then responder = id~value(der)~c2x
    otherwise return .false
  end
  if responder == .nil then return .false
  if data[i + 1]~tag \== "18" then return .false
  producedAt = derTime("18", data[i + 1]~value(der))
  if producedAt == .nil then return .false
  if data[i + 2]~tag \== "30" then return .false
  list = derItems(der, data[i + 2]~start, data[i + 2]~length)
  if list == .nil then return .false
  do one over list
    d = singleResponse(der, one)
    if d == .nil then return .false
    responses~append(d)
  end
  return .true
halted:
  raise propagate

-- One SingleResponse (RFC 6960, 4.2.1) as a Directory (see responses);
-- .nil if it is not one.
--   SingleResponse ::= SEQUENCE { certID, certStatus, thisUpdate,
--     nextUpdate [0] EXPLICIT OPTIONAL, [1] extensions OPTIONAL }
--   CertID ::= SEQUENCE { hashAlgorithm, issuerNameHash, issuerKeyHash, serialNumber }
::routine singleResponse
  signal on halt name halted
  use arg der, one
  if one~tag \== "30" then return .nil
  f = derItems(der, one~start, one~length)
  if f == .nil then return .nil
  if f~items < 3 | f[1]~tag \== "30" then return .nil
  id = derItems(der, f[1]~start, f[1]~length)
  if id == .nil then return .nil
  if id~items \== 4 | id[1]~tag \== "30" | id[2]~tag \== "04" | id[3]~tag \== "04" | id[4]~tag \== "02" then return .nil
  alg = derItems(der, id[1]~start, id[1]~length)
  if alg == .nil then return .nil
  if alg~items < 1 | alg[1]~tag \== "06" then return .nil
  d = .directory~new
  d~hashOid = alg[1]~value(der)~c2x
  select case d~hashOid
    when "2B0E03021A" then d~hashAlgorithm = "SHA-1"
    when "608648016503040201" then d~hashAlgorithm = "SHA-256"
    when "608648016503040202" then d~hashAlgorithm = "SHA-384"
    when "608648016503040203" then d~hashAlgorithm = "SHA-512"
    otherwise d~hashAlgorithm = oidText(alg[1]~value(der))
  end
  d~issuerNameHash = id[2]~value(der)~c2x
  d~issuerKeyHash = id[3]~value(der)~c2x
  d~serial = hexNumber(id[4]~value(der))
  d~revokedAt = .nil; d~reason = .nil; d~nextUpdate = .nil
  select case f[2]~tag
    when "80" then d~status = "good"
    when "82" then d~status = "unknown"
    when "A1" then do
      d~status = "revoked"
      info = derItems(der, f[2]~start, f[2]~length)
      if info == .nil then return .nil
      if info~items < 1 | info[1]~tag \== "18" then return .nil
      d~revokedAt = derTime("18", info[1]~value(der))
      if d~revokedAt == .nil then return .nil
      d~reason = "unspecified"
      if info~items > 1, info[2]~tag == "A0" then do
        r = derItem(der, info[2]~start)
        if r == .nil then return .nil
        reasons = .array~of("unspecified", "keyCompromise", "cACompromise", "affiliationChanged", "superseded", -
                            "cessationOfOperation", "certificateHold", "", "removeFromCRL", "privilegeWithdrawn", "aACompromise")
        n = r~value(der)~c2d
        if n + 1 <= reasons~items, reasons[n + 1] \== "" then d~reason = reasons[n + 1]
      end
    end
    otherwise return .nil
  end
  if f[3]~tag \== "18" then return .nil
  d~thisUpdate = derTime("18", f[3]~value(der))
  if d~thisUpdate == .nil then return .nil
  if f~items > 3, f[4]~tag == "A0" then do
    n = derItem(der, f[4]~start)
    if n == .nil then return .nil
    d~nextUpdate = derTime(n~tag, n~value(der))
    if d~nextUpdate == .nil then return .nil
  end
  return d
halted:
  raise propagate

-- An OID's bytes in numbers ("1.2.840.113549"), as attributeName writes
-- one it does not know.
::routine oidText
  signal on halt name halted
  use arg v
  numeric digits max(20, v~length * 3)       -- an arc may be a UUID, of 128 bits
  out = ""
  n = 0
  do i = 1 to v~length
    b = v~subchar(i)~c2d
    n = n * 128 + b // 128
    if b < 128 then do
      -- the first number is 40 times the first arc (0, 1 or 2), and the second
      if out == "" then out = min(n % 40, 2)"."n - 40 * min(n % 40, 2)
      else out = out"."n
      n = 0
    end
  end
  return out
halted:
  raise propagate

-- What a certificate's CertID hashes (RFC 6960, 4.1.1): its subject (the
-- Name's DER) and its public key (the BIT STRING's bits), an Array; .nil
-- if der is not a certificate.
::routine certIdParts
  signal on halt name halted
  use arg der
  t = derItem(der, 1)
  if t == .nil then return .nil
  tbs = derItem(der, t~start)
  if tbs == .nil then return .nil
  items = derItems(der, tbs~start, tbs~length)
  if items == .nil then return .nil
  i = 1
  if items~items >= 1, items[1]~tag == "A0" then i = 2
  if items~items < i + 6 then return .nil
  subject = items[i + 4]
  spki = derItems(der, items[i + 5]~start, items[i + 5]~length)
  if spki == .nil then return .nil
  if spki~items \== 2 | spki[2]~tag \== "03" | spki[2]~length < 1 then return .nil
  return .array~of(der~substr(subject~at, subject~next - subject~at), spki[2]~value(der)~substr(2))
halted:
  raise propagate

-- The issuer field of the certificate der (its Name, as DER), as an OCSP
-- CertID hashes it (RFC 6960 4.1.1); .nil if it cannot be read.
::routine certIssuerField
  signal on halt name halted
  use arg der
  t = derItem(der, 1)
  if t == .nil then return .nil
  tbs = derItem(der, t~start)
  if tbs == .nil then return .nil
  items = derItems(der, tbs~start, tbs~length)
  if items == .nil then return .nil
  i = 1
  if items~items >= 1, items[1]~tag == "A0" then i = 2
  if items~items < i + 3 then return .nil
  f = items[i + 2]
  return der~substr(f~at, f~next - f~at)
halted:
  raise propagate


-- One item of DER (tag, length, value) in a string.
::class DerItem private
::attribute at             -- where it starts
::attribute tag            -- its tag, in hexadecimal ("30")
::attribute start          -- where its value starts
::attribute length         -- and how long it is
::attribute next           -- where the next item starts
::method init
  expose at tag start length next
  use arg at, tag, start, length, next
::method value
  expose start length
  use arg d
  return d~substr(start, length)

-- The item at p of d; .nil if there is none whole.
::routine derItem
  signal on halt name halted
  use arg d, p
  if p + 1 > d~length then return .nil
  at = p
  tag = d~subchar(p)~c2x
  if tag~x2d // 32 == 31 then return .nil    -- a tag of several bytes: a certificate has none
  l = d~subchar(p + 1)~c2d
  p = p + 2
  if l >= 128 then do
    n = l - 128
    if n == 0 | n > 4 | p + n - 1 > d~length then return .nil
    l = d~substr(p, n)~c2d
    p = p + n
  end
  if p + l - 1 > d~length then return .nil
  return .DerItem~new(at, tag, p, l, p + l)
halted:
  raise propagate

-- The items that fill the length bytes of d from p, as an array; .nil if
-- they do not fill them exactly.
::routine derItems
  signal on halt name halted
  use arg d, p, length
  items = .array~new
  stop = p + length
  loop while p < stop
    t = derItem(d, p)
    if t == .nil then return .nil
    if t~next > stop then return .nil
    items~append(t)
    p = t~next
  end
  return items
halted:
  raise propagate

-- A Name (RFC 5280), a SEQUENCE of sets of attribute and value, as RFC
-- 4514 writes it: the last first, "CN=localhost,O=Example"; .nil if it is
-- not one.
::routine distinguishedName
  signal on halt name halted
  use arg d, name
  if name~tag \== "30" then return .nil
  sets = derItems(d, name~start, name~length)
  if sets == .nil then return .nil
  out = .array~new
  do set over sets
    if set~tag \== "31" then return .nil
    pairs = derItems(d, set~start, set~length)
    if pairs == .nil then return .nil
    texts = .array~new
    do pair over pairs
      av = derItems(d, pair~start, pair~length)
      if av == .nil then return .nil
      if av~items \== 2 then return .nil
      if av[1]~tag \== "06" then return .nil
      type = attributeName(av[1]~value(d))
      -- a type without a name: its value is "#" and the hexadecimal of its
      -- DER, whatever it is (RFC 4514, 2.4)
      if type~verify("0123456789.") == 0 then
        texts~append(type"=#" || d~substr(av[2]~at, av[2]~next - av[2]~at)~c2x)
      else texts~append(type"="attributeValue(d, av[2]))
    end
    out~append(texts~makeString("L", "+"))
  end
  text = ""
  do i = out~items to 1 by -1
    text = text || out[i]
    if i > 1 then text = text","
  end
  return text
halted:
  raise propagate

-- An attribute's name: the short ones of RFC 4514 and, for the other types
-- certificates use, OpenSSL's; else its object identifier in numbers.
::routine attributeName
  signal on halt name halted
  use arg oid
  hex = oid~c2x
  select case hex
    when "550403" then return "CN"
    when "550406" then return "C"
    when "550407" then return "L"
    when "550408" then return "ST"
    when "55040A" then return "O"
    when "55040B" then return "OU"
    when "550409" then return "STREET"
    when "550405" then return "serialNumber"
    when "550404" then return "SN"
    when "55042A" then return "GN"
    when "55040C" then return "title"
    when "0992268993F22C640119" then return "DC"
    when "0992268993F22C640101" then return "UID"
    when "2A864886F70D010901" then return "emailAddress"
    when "550411" then return "postalCode"
    when "55040F" then return "businessCategory"
    when "550441" then return "pseudonym"
    when "55042B" then return "initials"
    when "550461" then return "organizationIdentifier"
    when "2B0601040182373C020103" then return "jurisdictionC"
    when "2B0601040182373C020102" then return "jurisdictionST"
    when "2B0601040182373C020101" then return "jurisdictionL"
    otherwise nop
  end
  return oidText(oid)
halted:
  raise propagate

-- An attribute's value as RFC 4514 writes it: its text in UTF-8, the
-- characters with a meaning there escaped, and the control characters
-- (below 32, and 127) as "\" and two hexadecimal digits, so that a name is
-- always one line; what is not a string, "#" and its bytes in hexadecimal.
::routine attributeValue
  signal on halt name halted
  use arg d, item
  v = item~value(d)
  select case item~tag
    when "0C", "13", "16", "12", "1A" then text = v     -- UTF8, Printable, IA5, Numeric, Visible
    when "14" then text = utf8Of(v, 1)                   -- Teletex: taken as Latin-1
    when "1E" then text = utf8Of(v, 2)                   -- BMPString
    when "1C" then text = utf8Of(v, 4)                   -- UniversalString
    otherwise return "#" || d~substr(item~at, item~next - item~at)~c2x
  end
  out = ""
  do i = 1 to text~length
    c = text~subchar(i)
    select
      when '"+,;<>\'~pos(c) > 0 then out = out"\"c
      when c << " " | c == "7F"x then out = out"\"c~c2x
      when c == " ", (i == 1 | i == text~length) then out = out"\ "
      when c == "#", i == 1 then out = out"\#"
      otherwise out = out || c
    end
  end
  return out
halted:
  raise propagate

-- The characters of v, each of size bytes (big-endian), as UTF-8.
::routine utf8Of
  signal on halt name halted
  use arg v, size
  out = ""
  do i = 1 to v~length - size + 1 by size
    n = v~substr(i, size)~c2d
    select
      when n < 128 then out = out || n~d2c
      when n < 2048 then out = out || (192 + n % 64)~d2c || (128 + n // 64)~d2c
      when n < 65536 then
        out = out || (224 + n % 4096)~d2c || (128 + n % 64 // 64)~d2c || (128 + n // 64)~d2c
      otherwise
        out = out || (240 + n % 262144 // 8)~d2c || (128 + n % 4096 // 64)~d2c || (128 + n % 64 // 64)~d2c || (128 + n // 64)~d2c
    end
  end
  return out
halted:
  raise propagate

-- UTCTime ("17", YYMMDDHHMMSSZ: 50 to 99 are 19xx) or GeneralizedTime
-- ("18", YYYYMMDDHHMMSSZ) as a .DateTime in UTC; .nil if it is neither.
::routine derTime
  signal on halt name halted
  use arg tag, v
  select
    when tag == "17", v~length == 13 then do
      parse var v yy +2 rest
      if \yy~dataType("W") then return .nil
      if yy >= 50 then v = "19" || v
      else v = "20" || v
    end
    when tag == "18", v~length == 15 then nop
    otherwise return .nil
  end
  parse var v year +4 month +2 day +2 hours +2 minutes +2 seconds +2 z
  if z \== "Z" | v~left(14)~verify("0123456789") > 0 then return .nil
  signal on syntax name notOne               -- the 31st of February
  return .DateTime~new(year, month, day, hours, minutes, seconds, 0, 0)
notOne:
  return .nil
halted:
  raise propagate

/*----------------------------------------------------------------------------*/
/* DER written (Certificate~selfSigned)                                       */
/*----------------------------------------------------------------------------*/

-- An item: its tag (hexadecimal), its length and its value.
::routine derMade
  use arg tag, value
  l = value~length
  if l < 128 then return tag~x2c || l~d2c || value
  l = l~d2c
  return tag~x2c || (128 + l~length)~d2c || l || value

-- A positive INTEGER from its bytes, which may begin with zeros: as few as
-- it needs, and a zero before a first bit that would make it negative.
::routine derNumber
  use arg bytes
  bytes = bytes~strip("L", "00"x)
  if bytes == "" then bytes = "00"x
  if bytes~subchar(1)~c2d >= 128 then bytes = "00"x || bytes
  return derMade("02", bytes)

::routine derExtension
  use arg oid, critical, value
  mark = ""
  if critical then mark = "0101FF"x
  return derMade("30", derMade("06", oid~x2c) || mark || derMade("04", value))

-- A time (a .DateTime, UTC) as RFC 5280 wants it: UTCTime until 2049,
-- GeneralizedTime from 2050 on.
::routine derMadeTime
  use arg t
  s = t~year~right(4, 0)t~month~right(2, 0)t~day~right(2, 0)
  s ||= t~hours~right(2, 0)t~minutes~right(2, 0)t~seconds~right(2, 0)"Z"
  if t~year < 2050 then return derMade("17", s~substr(3))
  return derMade("18", s)

-- Bytes as PEM.
::routine pemMade
  use arg label, bytes
  nl = "0a"x
  b64 = bytes~encodeBase64~translate("", "0d0a"x)~space(0)
  out = "-----BEGIN" label"-----" || nl
  do i = 1 to b64~length by 64
    out = out || b64~substr(i, 64)~strip("T") || nl
  end
  return out || "-----END" label"-----" || nl

-- What nMakeKey gave, as an Array: the public key (SubjectPublicKeyInfo) and
-- the private one (PKCS#8, RFC 5958).
::routine certificateKey
  use arg r, rsa
  zero = "020100"x; one = "020101"x
  algorithm = "301306072A8648CE3D020106082A8648CE3D030107"x          -- ecPublicKey, P-256
  if rsa then algorithm = "300D06092A864886F70D0101010500"x          -- rsaEncryption
  if r[4] == "DER" then do
    public = r[5]; private = r[6]
  end
  else if rsa then do
    numbers = r~section(5)~makeArray                -- e, n, p, q, dp, dq, the coefficient, d
    do i = 1 to 8
      numbers[i] = derNumber(numbers[i])
    end
    public = derMade("30", algorithm || derMade("03", "00"x || derMade("30", numbers[2] || numbers[1])))
    private = derMade("30", zero || numbers[2] || numbers[1] || numbers[8] || numbers[3] || numbers[4] ||,
      numbers[5] || numbers[6] || numbers[7])
  end
  else do                                           -- X and Y, 32 bytes each, zeros and all; d too
    point = derMade("03", "0004"x || r[5])
    public = derMade("30", algorithm || point)
    private = derMade("30", one || derMade("04", r[6]) || derMade("A1", point))
  end
  return .array~of(public, derMade("30", zero || algorithm || derMade("04", private)))

-- selfSigned's names as subjectAltName's entries: DNS names in their ASCII
-- form (R3), as TCPSocket takes them, and addresses; each once.
::routine certificateNames
  signal on halt name halted
  use arg value
  if value~isA(.Array) then items = value~allItems
  else items = .array~of(value)
  entries = .array~new
  do item over items
    n = item~string
    entry = .nil
    address = ipv4Bytes(n)
    if address == .nil, n~pos("%") == 0 then address = ipv6Bytes(n)
    if address \== .nil then entry = derMade("87", address)
    else do
      rest = n; any = ""
      if n~left(2) == "*." then parse var n any +2 rest
      r = .Network~nToASCII(rest)
      if r[1] == "OK" then do
        rest = r[2]~lower
        if rest~right(1) == "." then rest = rest~left(rest~length - 1)
        if certificateName(rest), rest~length + any~length <= 253 then entry = derMade("82", any || rest)
      end
    end
    if entry == .nil then
      raise syntax 88.917 array("names", 'must be host names or IP addresses; found "'shownBytes(n)'"')
    if \entries~hasItem(entry) then entries~append(entry)
  end
  if entries~isEmpty then raise syntax 88.917 array("names", "must have at least one name")
  return entries~makeString("L", "")
halted:
  raise propagate

-- Whether name, in its ASCII form, is one for a certificate: labels of 1 to
-- 63 letters, digits, "-" and "_", the last not a number (which would be an
-- address written wrong).
::routine certificateName
  use arg name
  if name == "" then return .false
  if name~verify("abcdefghijklmnopqrstuvwxyz0123456789-_.") > 0 then return .false
  if name~right(1) == "." then return .false
  do part over name~makeArray(".")
    if part == "" | part~length > 63 then return .false
  end
  return part~verify("0123456789") > 0

-- An address of a certificate's alternative names, 4 or 16 bytes, as text
-- ("127.0.0.1", "::1": RFC 5952); "" for any other length.
::routine addressText
  use arg v
  if v~length == 4 then
    return v~subchar(1)~c2d"."v~subchar(2)~c2d"."v~subchar(3)~c2d"."v~subchar(4)~c2d
  if v~length \== 16 then return ""
  -- an IPv4 address mapped into IPv6: "::ffff:192.0.2.1" (RFC 5952, 5)
  if v~left(12) == "00000000000000000000FFFF"x then return "::ffff:"addressText(v~right(4))
  groups = .array~new
  do i = 1 to 15 by 2
    groups~append(v~substr(i, 2)~c2x~strip("L", "0")~lower)
    if groups~lastItem == "" then groups[groups~items] = "0"
  end
  -- the longest run of two or more zero groups, the first of the longest,
  -- becomes "::"
  best = 0; bestLength = 1; run = 0
  do i = 1 to 8
    if groups[i] == "0" then do
      run = run + 1
      if run > bestLength then do
        best = i - run + 1; bestLength = run
      end
    end
    else run = 0
  end
  if best == 0 then return groups~makeString("L", ":")
  left = ""; right = ""
  do i = 1 to best - 1
    left = left || groups[i]
    if i < best - 1 then left = left":"
  end
  do i = best + bestLength to 8
    right = right || groups[i]
    if i < 8 then right = right":"
  end
  return left"::"right


/*============================================================================*/
/* TCPServerSocket: a listening TCP socket                                    */
/*============================================================================*/

::class TCPServerSocket public inherit OptionsByName ReadGate

::method nListen private external "LIBRARY oosockets server_listen"
::method nServerAdopt private external "LIBRARY oosockets server_adopt"
::method nHandles private unguarded external "LIBRARY oosockets sock_handles"
::method nDetach  private unguarded external "LIBRARY oosockets sock_detach"
::method nAdoptHandle class private external "LIBRARY oosockets sock_adopt_handle"
::method nAccept private unguarded external "LIBRARY oosockets server_accept"
::method nClose  private unguarded external "LIBRARY oosockets sock_close"
::method nFree   private external "LIBRARY oosockets sock_free"
::method nAddress private unguarded external "LIBRARY oosockets sock_address"
::method nBufferSize private unguarded external "LIBRARY oosockets sock_buffer_size"
::method nOption    private unguarded external "LIBRARY oosockets sock_option"
::method nThrough private external "LIBRARY oosockets server_through"
::method nServeTLS private unguarded external "LIBRARY oosockets server_serve_tls"
::method optionWho  private unguarded
  return "TCPServerSocket"

/** viaProxy(proxy [, peer [, connectTimeout]]) (class method): a server socket
    that listens at a SOCKS proxy (its BIND: see TCPSocket~viaProxy for its
    URL), so that somebody outside can connect to this program. localAddress
    and localPort are where the proxy listens: what the other side is to be
    told. peer, a host, is the only one that may connect; without it, or .nil,
    anyone. The proxy gives one connection for each request: accept returns
    it (its remoteAddress and remotePort are the peer's, as the proxy says)
    and another accept is a SYNTAX condition, 48.3. proxy .nil: a server
    socket of this machine, on every address and a port that is free, which
    takes as many as come (from peer only). Or an Array of them
    (Network~proxiesFor's): those that are no SOCKS proxies are passed over,
    and the next one is tried when one cannot be reached, or does not listen
    for others; connectTimeout is for it all. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, peer = .nil, connectTimeout = .nil
  return self~viaBind(proxy, peer, connectTimeout, .array~new)
halted:
  raise propagate

-- viaProxy's, a TLSServerSocket's too: options is an Array with its TLSOptions
-- (empty for a TCPServerSocket).
::method viaBind class private unguarded
  signal on halt name halted
  use arg proxy, peer, connectTimeout, options
  timeout = checkTimeout(connectTimeout, "viaProxy", "connectTimeout")
  started = .DateTime~new
  if options~items == 0 then code = 48.3
  else code = 48.4
  if peer \== .nil then call checkBindPeer peer
  use = proxiesWith(proxy, "BIND", code)
  last = use~items
  do i = 1 to last
    left = timeout
    if timeout \== .nil then left = max(0.001, timeout - (.DateTime~new - started)~totalSeconds)
    p = use[i]
    do
      if p == .nil then do
        if options~items == 0 then s = self~new(0)
        else s = self~new(0, options[1])
        if peer \== .nil then do
          do
            only = .Network~resolve(peer, left)
          catch c = syntax
            s~close
            raise syntax (code) additional (c~additional)
          end
          s~onlyFrom(only)
        end
        return s
      end
      route = .ProxyRoute~new(p, peer, 0, left, code, .nil, "BIND")
      if options~items == 0 then return self~new(route)
      return self~new(route, options[1])
    catch c = syntax
      goOn = i < last & anotherProxyMay(p, c)
      if timeout \== .nil, timeout - (.DateTime~new - started)~totalSeconds <= 0 then goOn = .false
      if \goOn then raise syntax (c~code) additional (c~additional)
    end
  end
halted:
  raise propagate

/** new(port [, address [, backlog]]): listens. port 0 asks the system for
    a free one (see localPort). Without an address, on every address,
    IPv6 and IPv4. */
::method init
  expose port closed acceptTimeout where through waiting waitsAt
  signal on halt name halted
  if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route
    closed = .false; acceptTimeout = .nil
    self~nThrough                              -- no socket of its own
    waiting = self~connectionThrough(route)    -- the connection to the proxy, until accept gives it
    through = route
    port = waiting~boundPort; waitsAt = waiting~boundAddress
    where = waiting~boundAddress", port" port", through" hostAndPort(route~proxy~host, route~proxy~port)
    return
  end
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- a UnixServerSocket's (P16), or adopted (P13)
    use strict arg pointer, unixPath = .nil
    self~nServerAdopt(pointer)
    port = 0; closed = .false; acceptTimeout = .nil
    if unixPath \== .nil then do
      where = unixShown(unixPath)
      if where == "" then where = "a Unix domain socket without a path"
      return
    end
    port = self~localPort
    where = "port" port
    return
  end
  use strict arg port, address = "", backlog = 0
  port = port~string; address = address~string
  if \port~dataType("W") then
    raise syntax 88.903 array("port", port)
  if port < 0 | port > 65535 then
    raise syntax 88.907 array("port", 0, 65535, port)
  if \isWhole(backlog) then raise syntax 88.904 array("backlog", backlog)
  if backlog < 0 then
    raise syntax 88.904 array("backlog", backlog)
  port = port + 0
  closed = .false; acceptTimeout = .nil
  r = self~nListen(port, address, backlog, .Network~lookupLeft)
  loop while r[1] == "LOOKUP"                -- a name's lookup: see "Lookups" in oosockets.cpp
    r = self~nListen(port, address, backlog, r[2])
  end
  if r[1] \== "OK" then do
    where = "port" port
    if address \== "" then where = address || "," where
    if r[1] == "TIMEOUT" then               -- Network~lookupTimeout
      raise syntax (errorCode(self)) additional (failureItems("timed out (" || where || ")", "ETIMEDOUT", 0, "", "SOCKET"))
    raise syntax (errorCode(self)) additional (failureItems(r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
  end
  if port == 0 then port = self~localPort
  where = "port" port
  return
halted:
  raise propagate

-- The connection to the proxy that is to listen for this server.
::method connectionThrough private
  signal on halt name halted
  use arg route
  return .TCPSocket~new(route)
halted:
  raise propagate

-- What a server socket behind a proxy has: the ProxyRoute, or .nil.
::method isThrough private unguarded
  expose through
  return var("through")

-- select: the socket the system is to be asked about, for this server; .nil, none.
::method waitedOn package unguarded
  expose through waiting
  if \var("through") then return self
  return waiting

-- select: what the proxy has said comes in, without waiting, unless an accept
-- in another activity is waiting for it.
::method hearNow package unguarded
  expose through waiting
  signal on halt name halted
  if \var("through") then return
  if \self~tryEnterRead(.context) then return
  do
    if waiting \== .nil then waiting~peerStep(socksVersion(through), 0)
  finally
    self~leaveRead(.context)
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

-- viaProxy without a proxy, with a peer: the addresses that may connect.
::method onlyFrom package
  expose allowed
  use arg allowed

-- accept, behind a proxy: the second answer of BIND. The read gate is held.
::method acceptThrough private unguarded
  expose through waiting where closed
  signal on halt name halted
  use arg timeout
  if waiting == .nil then
    raise syntax (errorCode(self)) additional (failureItems("the proxy gives a server socket one connection, and this one has had its own (accepting on" where || ")", "EINVAL", 0, "", "PROXY"))
  version = socksVersion(through)
  s = waiting
  r = s~peerStep(version, timeout)
  loop while r[1] == "AGAIN"                 -- see "HALT" in oosockets.cpp
    self~acceptWaiting
    r = s~peerStep(version, r[2])
  end
  if closed then                             -- by another activity: the systems say it each in its way
    raise syntax (errorCode(self)) additional (failureItems("the server socket is closed (" || where || ")", "EBADF", 0, "", "SOCKET"))
  if r[1] == "TIMEOUT" then return .nil
  if r[1] == "OK" then do
    r = socksReply(r[2], version, "BIND")
    if r[1] == .nil then do
      who = r[2]; whosePort = r[3]
      if \through~mayConnect(who) then
        r = .array~of("the proxy let another one connect," hostAndPort(who, whosePort), "EACCES", 0)
      else do
        secure = self~serveThrough(s)
        s~peerCame(who, whosePort, secure)
        waiting = .nil
        return s
      end
    end
    else r[1] = r[1]~changeStr("the proxy could not listen:", "the proxy got no connection:")
    layer = "PROXY"; system = ""
  end
  else if r[1] == "EOF" then do
    r = .array~of("the proxy closed the connection", "EOF", 0); layer = "PROXY"; system = ""
  end
  else do
    layer = r[6]; system = r[5]
    r = .array~of(r[2], r[3], r[4])
  end
  waiting = .nil
  s~close
  raise syntax (errorCode(self)) additional (failureItems(r[1] "(accepting on" where || ")", r[2], r[3], system, layer))
halted:
  raise propagate

-- What the connection that came needs: nothing. Returns whether it is TLS's.
::method serveThrough private unguarded
  return .false

::method uninit
  self~nFree

/** adopt(handle) (class method): a TCPServerSocket of a TCP socket that
    listens, that the program got from elsewhere (inetd, systemd's socket
    activation: LISTEN_FDS, the handles from 3 on): its handle, a whole
    number (see handle). From then on the TCPServerSocket has it, and
    closes it. A handle that is no socket is a SYNTAX condition, 48.3; a
    socket of another kind, 88.917. */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "TCPSERVER")
  call adoptFailed r, handle, "a TCP socket that listens"
  return self~new(r[2])
halted:
  raise propagate

/** handle: the system's socket the server listens on, a whole number (a
    file descriptor; on Windows, a SOCKET); .nil once closed. On a name
    with several addresses, or on every address where that is two sockets
    (OpenBSD, DragonFly), the first one's: see handles. */
::method handle unguarded
  signal on halt name halted
  use strict arg
  h = self~handles
  if h~items == 0 then return .nil
  return h[1]
halted:
  raise propagate

/** handles: an Array of the system's sockets it listens on: one, or one
    for each address of a name (or two for every address on OpenBSD and
    DragonFly, where no socket takes IPv6 and IPv4); empty once closed. */
::method handles unguarded
  expose through waiting
  signal on halt name halted
  use strict arg
  if var("through") then do                  -- behind a proxy: the connection to it
    if waiting == .nil then return .array~new
    return waiting~handles
  end
  return self~nHandles
halted:
  raise propagate

/** detach: the handle, which the server gives up without closing it (see
    TCPSocket~detach): the server is closed, the socket is not. Of a server
    on several sockets (see handles), a SYNTAX condition, 48.3. */
::method detach unguarded
  expose closed where
  use strict arg
  signal on halt name halted
  self~enterRead(.context)                             -- not under an accept
  do
    if closed then
      raise syntax 48.3 additional (failureItems("the server socket is closed (" || where || ")", "EBADF", 0, "", "SOCKET"))
    if self~isThrough then
      raise syntax 48.3 additional (failureItems("cannot detach: the server socket is the proxy's (" || where || ")", "EINVAL", 0, "", "PROXY"))
    r = self~nDetach
    if r[1] \== "OK" then
      raise syntax 48.3 additional (failureItems("cannot detach:" r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
    closed = .true
  finally
    self~leaveRead(.context)
  end
  return r[2]
halted:
  self~leaveRead(.context)
  raise propagate

/** accept: waits for a client and returns its .TCPSocket. With an
    acceptTimeout that expires, returns .nil. */
-- Called by accept every slice it waits (SLICE_MS, see "HALT" in
-- oosockets.cpp): nothing; a TLSServerSocket fetches its responses to
-- staple there when they are due.
::method acceptWaiting package unguarded
  return

::method accept unguarded
  expose closed acceptTimeout where allowed
  use strict arg
  signal on halt name halted
  if closed then
    raise syntax (errorCode(self)) additional (failureItems("the server socket is closed (" || where || ")", "EBADF", 0, "", "SOCKET"))
  timeout = acceptTimeout
  if timeout == .nil then timeout = -1
  self~enterRead(.context)                             -- one accept at a time: see ReadGate
  do
    if self~isThrough then return self~acceptThrough(timeout)
    started = .DateTime~new
    loop
      r = self~nAccept(timeout)
      loop while r[1] == "AGAIN"             -- see "HALT" in oosockets.cpp
        self~acceptWaiting
        r = self~nAccept(r[2])
      end
      if r[1] \== "OK" | \var("allowed") then leave
      s = self~accepted(r[2])                -- viaProxy's peer, without a proxy
      if allowed~hasItem(s~remoteAddress) then return s
      s~abort
      if acceptTimeout \== .nil then timeout = max(0, acceptTimeout - (.DateTime~new - started)~totalSeconds)
    end
  finally
    self~leaveRead(.context)
  end
  select
    when r[1] == "OK" then return self~accepted(r[2])
    when r[1] == "TIMEOUT" then return .nil
    otherwise
      raise syntax (errorCode(self)) additional (failureItems(r[2] "(accepting on" where || ")", r[3], r[4], r[5], r[6]))
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

::method close unguarded
  expose closed through waiting
  signal on halt name halted
  use strict arg
  closed = .true                -- first: an accept it wakes must see it
  if var("through"), waiting \== .nil then waiting~close
  self~nClose
  return "READY:"
halted:                         -- closed all the same (nClose twice is harmless)
  closed = .true
  if var("through"), waiting \== .nil then waiting~close
  self~nClose
  raise propagate

-- The TCPSocket for an accepted connection.
::method accepted private
  signal on halt name halted
  use arg pointer
  return .TCPSocket~new(pointer)
halted:
  raise propagate

/** readable([timeout]): .true when a client is waiting to be accepted,
    waiting for one up to timeout seconds (.nil, the default: as long as
    it takes; 0: no wait). See Network~select. */
::method readable unguarded
  signal on halt name halted
  use strict arg timeout = .nil, mode = "R"
  return .Network~selectFor(.array~of(self), timeout, mode, "TCPServerSocket~readable")~items > 0
halted:
  raise propagate

-- SocketLoop: see TCPSocket's.
::method closedHere package unguarded
  expose closed
  signal on halt name halted
  return closed
halted:
  raise propagate
::method overNow package unguarded
  signal on halt name halted
  return .false
halted:
  raise propagate
::method loopReady package unguarded
  signal on halt name halted
  use arg mode
  return self~readyNow(mode)
halted:
  raise propagate

::method readyNow package unguarded
  expose closed through waiting
  signal on halt name halted
  use arg mode
  if closed then return .true
  if \var("through") then return .false
  if mode \== "R" & mode \== "L" then return .false
  if self~readBusy then return .false
  if waiting == .nil then return .true
  return waiting~peerAnswered(socksVersion(through))
halted:
  raise propagate

/** localAddress, localPort: where it listens; behind a proxy, where the proxy
    does. */
::method localAddress unguarded
  expose closed through waitsAt
  signal on halt name halted
  use strict arg
  if var("through") then do
    if closed then return ""
    return waitsAt
  end
  r = self~nAddress("L")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method localPort unguarded
  expose closed through port
  signal on halt name halted
  use strict arg
  if var("through") then do
    if closed then return 0
    return port
  end
  r = self~nAddress("L")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** localAddresses (P15): an Array of the addresses the server listens on,
    localAddress's first: one, unless the server was made with a name that
    has several ("localhost": ::1 and 127.0.0.1). Empty once closed. */
::method localAddresses unguarded
  signal on halt name halted
  use strict arg
  if self~isThrough then do
    if self~localAddress == "" then return .array~new
    return .array~of(self~localAddress)
  end
  r = self~nAddress("A")
  if r[1] == "OK" then return r[2]
  return .array~new
halted:
  raise propagate

/** Seconds accept may wait; .nil, the default: as long as it takes. */
::attribute acceptTimeout get unguarded
::attribute acceptTimeout set unguarded
  expose acceptTimeout
  use strict arg value
  acceptTimeout = checkTimeout(value, "TCPServerSocket~acceptTimeout=", "value")

/** The size in bytes of the system's buffers for what arrives (SO_RCVBUF)
    and for what is sent (SO_SNDBUF): the connections accepted from now on
    start with these sizes. Reading gives what the system says (see
    TCPSocket~receiveBufferSize); 0 on a closed server socket. */
::attribute receiveBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("R", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute receiveBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~bufferSize("R", checkBufferSize(value, "TCPServerSocket~receiveBufferSize="))
  return
halted:
  raise propagate

::attribute sendBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("S", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute sendBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~bufferSize("S", checkBufferSize(value, "TCPServerSocket~sendBufferSize="))
  return
halted:
  raise propagate

/** options (class method): as TCPSocket's, with the values of a new
    TCPServerSocket made without an address. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("TCP", "IPv6")
  all["SO_ERROR"] = .nil
  all["SO_LINGER"] = "0 0"
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = 1
  all["SO_REUSEPORT"] = 0
  all["SO_TYPE"] = "STREAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

-- option's names that are this class's attributes (OptionsByName). The
-- sizes go through the attributes, which see to the sockets accepted.
::method optionOfMine private unguarded
  expose acceptTimeout
  signal on halt name halted
  use arg name, set, value
  if self~isThrough then raise syntax 88.938 array("option", "a server socket behind a proxy", "the TCPSocket that accept returns")
  select case name
    when "SO_RCVTIMEO" then return optionMilliseconds("TCPServerSocket", name, set, acceptTimeout, "acceptTimeout")
    when "SO_SNDTIMEO" then return optionMilliseconds("TCPServerSocket", name, set, .nil, "")
    when "SO_REUSEADDR" then return optionReuse("TCPServerSocket", name, set, 1)
    when "SO_REUSEPORT" then return optionReuse("TCPServerSocket", name, set, 0)
    when "SO_LINGER" then return optionNoLinger("TCPServerSocket", set)
    when "SO_RCVBUF" then if set then do
      self~receiveBufferSize = value
      return self~receiveBufferSize
    end
    when "SO_SNDBUF" then if set then do
      self~sendBufferSize = value
      return self~sendBufferSize
    end
    otherwise nop
  end
  return .nil
halted:
  raise propagate

::method optionAttribute private unguarded
  use arg name
  if name == "SO_RCVBUF" then return "receiveBufferSize"
  if name == "SO_SNDBUF" then return "sendBufferSize"
  return ""

::method optionWhere private unguarded
  expose where
  return "(" || where || ")"

::method bufferSize private unguarded
  expose closed where
  signal on halt name halted
  use arg which, bytes
  if self~isThrough then raise syntax 88.938 array("A buffer's size", "a server socket behind a proxy", "the TCPSocket that accept returns")
  if closed then
    raise syntax (errorCode(self)) additional (failureItems("the server socket is closed (" || where || ")", "EBADF", 0, "", "SOCKET"))
  r = self~nBufferSize(which, bytes)
  if r[1] \== "OK" then
    raise syntax (errorCode(self)) additional (failureItems(r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
  return
halted:
  raise propagate

::method string unguarded
  expose port
  use strict arg
  return "a TCPServerSocket on port" port


/*============================================================================*/
/* TLSServerSocket: a listening socket whose connections are TLS              */
/*============================================================================*/

/* new(port, options [, address [, backlog]]): listens, as TCPServerSocket.
   options: a TLSOptions with the server's certificate (certificate(file
   [, password])). accept returns a TLSSocket at once; its TLS handshake
   happens on its first read or write, in the activity that serves it, so
   a client that fails the handshake (a browser that does not trust the
   certificate, a port scanner) or never makes it does not stop the
   server: that socket gets NOTREADY, its description says why ("ERROR:TLS
   handshake failed: tlsv1 alert unknown ca"), and the handshake waits at
   most readTimeout (or writeTimeout, if it starts with a write).      */

::class TLSServerSocket public subclass TCPServerSocket

::method nTLS private external "LIBRARY oosockets server_tls"

/** viaProxy(proxy, options [, peer [, connectTimeout]]) (class method): as
    TCPServerSocket's; options as for new. The TLS is with who connects: the
    proxy only passes it on. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, options, peer = .nil, connectTimeout = .nil
  call serverSettings options, "TLSServerSocket~viaProxy"
  return self~viaBind(proxy, peer, connectTimeout, .array~of(options))
halted:
  raise propagate

::method init
  expose options version cleared
  signal on halt name halted
  listening = .false
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- adopt (P13)
    use strict arg pointer, options
    settings = serverSettings(options, "TLSServerSocket~adopt", "TLS server")
    self~init:super(pointer)
    listening = .true
  end
  else if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route, options
    settings = options~settings("TLS server")
    self~init:super(route)
  end
  else do
    use strict arg port, options, address = "", backlog = 0
    settings = serverSettings(options, "TLSServerSocket~new", "TLS server")
    self~init:super(port, address, backlog)
    listening = .true
  end
  version = options~version
  cleared = .TLSOptions~sessionsCleared
  r = self~nTLS(settings)
  if r[1] \== "OK" then do
    self~close
    raise syntax 48.4 additional (failureItems(r[2], r[3], r[4], r[5], r[6]))
  end
  return
halted:
  if listening == .true then self~close             -- else its port would be taken until the object goes
  raise propagate

/** accept: as TCPServerSocket's, a TLSSocket. Before each, the files of the
    server's TLSOptions are looked at (see TLSOptions), and a client is
    served with those last read well. While it waits, the responses it
    staples (TLSOptions~certificate's "fetch") are fetched again when they
    are due, and used from then on. */
::method accept unguarded
  signal on halt name halted
  use strict arg
  self~acceptWaiting
  forward class (super)
halted:
  raise propagate

-- Each slice accept waits: a response to staple that is due fetched (in an
-- activity that ends with it: TLSOptions~stapleTick), and the context made
-- again once it has been (renew).
::method acceptWaiting package unguarded
  expose options
  signal on halt name halted
  options~stapleTick
  self~renew
  return
halted:
  raise propagate

-- The server's context made again when its TLSOptions' files have changed,
-- or a response to staple has been fetched; or, if it resumes sessions,
-- after clearSessions (Windows' own TLS keeps them with the context).
::method renew private
  expose options version cleared
  signal on halt name halted
  v = options~version; n = .TLSOptions~sessionsCleared
  if v == version, n == cleared | \options~resumption then return
  r = self~nTLS(options~settings("TLS server"))
  if r[1] == "OK" then do
    version = v; cleared = n
  end
  return
halted:
  raise propagate

::method accepted private
  expose options
  signal on halt name halted
  use arg pointer
  s = .TLSSocket~new(pointer)
  s~fetchLimit = options~onlineRevocationTimeout   -- see TCPSocket~fetchRound
  return s
halted:
  raise propagate

::method connectionThrough private
  signal on halt name halted
  use arg route
  return .TLSSocket~new(route, .nil)
halted:
  raise propagate

-- Behind a proxy: the handshake with who came is made on the first read or
-- write, as accepted's.
::method serveThrough private unguarded
  expose options
  signal on halt name halted
  use arg s
  r = self~nServeTLS(s)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(r[2], r[3], r[4], r[5], r[6]))
  s~fetchLimit = options~onlineRevocationTimeout   -- see TCPSocket~fetchRound
  return .true
halted:
  raise propagate

/** adopt(handle, options) (class method): a TLSServerSocket of a TCP
    socket that listens, that the program got from elsewhere (see
    TCPServerSocket~adopt); options, a TLSOptions with the server's
    certificate, as for new. */
::method adopt class
  signal on halt name halted
  use strict arg handle, options
  call serverSettings options, "TLSServerSocket~adopt"
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "TCPSERVER")
  call adoptFailed r, handle, "a TCP socket that listens"
  return self~new(r[2], options)
halted:
  raise propagate

::method string unguarded
  use strict arg
  return "a TLSServerSocket on port" self~localPort


/*============================================================================*/
/* UnixSocket, UnixServerSocket: Unix domain sockets (P16)                    */
/*============================================================================*/

/* A stream socket on a path of the file system instead of an address and a
   port, for programs on one machine: Linux, macOS, the BSDs, Solaris and
   illumos, and Windows 10 (1803) and later. A UnixSocket is a TCPSocket in
   everything else (a stream: lineIn, lineOut, timeouts, NOTREADY, select),
   but for TCP's own attributes (noDelay and keep-alive's).

   srv = .UnixServerSocket~new("/tmp/myapp.sock")
   c = .UnixSocket~new("/tmp/myapp.sock")      -- in another program
   s = srv~accept                              -- a .UnixSocket
   srv~close                                   -- and the file is gone

   Failing to connect, or to listen, is a SYNTAX condition, 48.3:
     "Socket error: connection refused (/tmp/myapp.sock)".              */

::class UnixSocket public subclass TCPSocket

::method nUnixConnect     private external "LIBRARY oosockets unix_connect"
::method nUnixConnectMore private external "LIBRARY oosockets unix_connect_more"
::method nUnixDrop        private external "LIBRARY oosockets unix_drop"
::method optionWho  private unguarded
  return "UnixSocket"

/** adopt(handle) (class method): a UnixSocket of a connected Unix domain
    stream socket that the program got from elsewhere (see TCPSocket~adopt):
    known by its peer's path, if it has one. */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "UNIX")
  call adoptFailed r, handle, "a connected Unix domain stream socket"
  return self~new(r[2], r[3])
halted:
  raise propagate

-- TCPSocket's: there is no proxy to a path
::method viaProxy class
  raise syntax 88.938 array("viaProxy", "a UnixSocket", "a TCPSocket")

/** new(path [, connectTimeout]): connects to the UnixServerSocket on path.
    connectTimeout in seconds (fractions allowed); without it, as long as
    it takes (a server whose queue is full is waited for). */
::method init
  expose path
  signal on halt name halted
  pending = .nil
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- from UnixServerSocket~accept
    use arg pointer, path
    self~init:super(pointer, path)
    return
  end
  use strict arg path, connectTimeout = .nil
  path = checkPath(path)
  timeout = checkTimeout(connectTimeout, "UnixSocket~new", "connectTimeout")
  if timeout == .nil then timeout = -1
  r = self~nUnixConnect(unixName(path), unixAbstract(path), timeout)
  loop while r[1] == "AGAIN"                 -- see "HALT" in oosockets.cpp
    pending = r[2]
    r = self~nUnixConnectMore(pending, r[3])
  end
  pending = .nil
  select
    when r[1] == "OK" then self~init:super(r[2], path)
    when r[1] == "TIMEOUT" then
      raise syntax (errorCode(self)) additional (failureItems("timed out (" || unixShown(path) || ")", "ETIMEDOUT", 0, "", "SOCKET"))
    otherwise
      raise syntax (errorCode(self)) additional (failureItems(r[2] "(" || unixShown(path) || ")", r[3], r[4], r[5], r[6]))
  end
  return
halted:
  if pending \== .nil then self~nUnixDrop(pending)
  raise propagate

/** The path: the server's, at either end; "" for one of a pair. An
    abstract name (Linux) has a NUL byte first, as given. */
::attribute path get unguarded

/* ---- pairs and the peer's credentials (P16's rest) ----------------------- */

::method nPair class private external "LIBRARY oosockets unix_pair"
::method nPeer       private unguarded external "LIBRARY oosockets unix_peer"

/** pair (class method): an Array of two UnixSockets connected to each
    other, without a path (socketpair): for a program that talks to itself,
    one end in each of its activities, or that hands one end to another
    program (see handle). On Windows, which has no socketpair, made from a
    connection over a path in the temporary directory, removed at once. */
::method pair class
  signal on halt name halted
  use strict arg
  r = self~nPair("STREAM")
  if r[1] \== "OK" then
    raise syntax 48.3 additional (failureItems(r[2] "(a pair of Unix domain sockets)", r[3], r[4], r[5], r[6]))
  return .array~of(self~new(r[2], ""), self~new(r[3], ""))
halted:
  raise propagate

/** peerProcess: the id of the peer's process, a whole number, as it was
    when the connection was made. A system that does not tell it: a SYNTAX
    condition, 48.3. */
::method peerProcess unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("P")
halted:
  raise propagate

/** peerUser: the name of the peer's user ("josep"; on Windows
    "DOMAIN\josep"), where the system has no name for its id: the id. */
::method peerUser unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("U")
halted:
  raise propagate

/** peerUserId: the id of the peer's user: on Unix its uid, a whole
    number; on Windows its SID ("S-1-5-21-..."). */
::method peerUserId unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("I")
halted:
  raise propagate

::method peerCredential private unguarded
  signal on halt name halted
  use arg what
  r = self~nPeer(what)                       -- a closed socket: "socket is closed"
  if r[1] \== "OK" then
    raise syntax 48.3 additional (failureItems(r[2] self~optionWhere, r[3], r[4], r[5], r[6]))
  return r[2]
halted:
  raise propagate

/** The values of a new UnixSocket's options on this system (see
    TCPSocket~options): TCP's own are .nil. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("UNIX", "IPv4")
  call optionsWithout all, unixOutside()     -- not a UnixSocket's (optionOutside)
  all["SO_ERROR"] = .nil
  all["SO_LINGER"] = "0 0"
  all["SO_RCVTIMEO"] = 0
  all["SO_REUSEADDR"] = 0
  all["SO_REUSEPORT"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_TYPE"] = "STREAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

-- TCP's own attributes: there is no TCP here. .nil, as in options: not
-- this kind of socket's (Rony, 9/12/2026: .false for noDelay would say
-- that small writes wait); 88.938 to set them.
::attribute noDelay get unguarded
  use strict arg
  return .nil
::attribute noDelay set unguarded
  raise syntax 88.938 array("noDelay", "a UnixSocket", "a TCPSocket")
::attribute keepAlive get unguarded
  use strict arg
  return .nil
::attribute keepAlive set unguarded
  raise syntax 88.938 array("keepAlive", "a UnixSocket", "a TCPSocket")
::attribute keepAliveIdle get unguarded
  use strict arg
  return .nil
::attribute keepAliveIdle set unguarded
  raise syntax 88.938 array("keepAliveIdle", "a UnixSocket", "a TCPSocket")
::attribute keepAliveInterval get unguarded
  use strict arg
  return .nil
::attribute keepAliveInterval set unguarded
  raise syntax 88.938 array("keepAliveInterval", "a UnixSocket", "a TCPSocket")
::attribute keepAliveCount get unguarded
  use strict arg
  return .nil
::attribute keepAliveCount set unguarded
  raise syntax 88.938 array("keepAliveCount", "a UnixSocket", "a TCPSocket")
-- TCP's urgent data (P5), the same
::attribute urgentInline get unguarded
  use strict arg
  return .nil
::attribute urgentInline set unguarded
  raise syntax 88.938 array("urgentInline", "a UnixSocket", "a TCPSocket")
::method sendUrgent unguarded
  use strict arg byte = .nil
  raise syntax 88.938 array("sendUrgent", "a UnixSocket", "a TCPSocket")
::method readUrgent unguarded
  use strict arg
  raise syntax 88.938 array("readUrgent", "a UnixSocket", "a TCPSocket")
::method atUrgentMark unguarded
  use strict arg
  raise syntax 88.938 array("atUrgentMark", "a UnixSocket", "a TCPSocket")

-- option's names of TCP and IP are not a UnixSocket's, on any system
-- (macOS reads TCP_NODELAY of one, Linux refuses it, NetBSD's IP_TOS is
-- anything): .nil in options, 88.938 from option.
::method optionOutside private unguarded
  use arg name
  return unixOutside()~wordPos(name) > 0

::method optionOfMine private unguarded
  use arg name, set, value
  if self~optionOutside(name) then
    raise syntax 88.938 array(name, "a UnixSocket", "a TCPSocket")
  forward class (super)

::method optionAttribute private unguarded
  use arg name
  if unixOutside()~wordPos(name) > 0 then return ""
  forward class (super)


::class UnixServerSocket public subclass TCPServerSocket

::method viaProxy class
  raise syntax 88.938 array("viaProxy", "a UnixServerSocket", "a TCPServerSocket")

::method nUnixListen private external "LIBRARY oosockets unix_listen"
::method optionWho  private unguarded
  return "UnixServerSocket"

-- As a UnixSocket's: TCP's and IP's names are not its own.
::method optionOutside private unguarded
  use arg name
  return unixOutside()~wordPos(name) > 0

::method optionOfMine private unguarded
  use arg name, set, value
  if self~optionOutside(name) then
    raise syntax 88.938 array(name, "a UnixServerSocket", "a TCPServerSocket")
  forward class (super)

/** new(path [, replace [, backlog]]): listens on path, a new file of the
    file system, removed again by close. A socket's file left there (by a
    server that ended without closing) is taken over if replace is .true;
    else, as anything else on path, a SYNTAX condition, 48.3. */
::method init
  expose path
  signal on halt name halted
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- adopt (P13)
    use strict arg pointer, path
    self~init:super(pointer, path)
    return
  end
  use strict arg path, replace = .false, backlog = 0
  path = checkPath(path)
  if replace \== .true & replace \== .false then
    raise syntax 88.927 array("replace", replace)
  if \isWhole(backlog) then raise syntax 88.904 array("backlog", backlog)
  if backlog < 0 then
    raise syntax 88.904 array("backlog", backlog)
  r = self~nUnixListen(unixName(path), unixAbstract(path), replace, backlog)
  if r[1] \== "OK" then
    raise syntax (errorCode(self)) additional (failureItems(r[2] "(" || unixShown(path) || ")", r[3], r[4], r[5], r[6]))
  self~init:super(r[2], path)
  return
halted:
  raise propagate

/** The path it listens on. */
::attribute path get unguarded

::method accepted private
  expose path
  signal on halt name halted
  use arg pointer
  return .UnixSocket~new(pointer, path)
halted:
  raise propagate

/** adopt(handle) (class method): a UnixServerSocket of a Unix domain
    stream socket that listens, that the program got from elsewhere (see
    TCPServerSocket~adopt), known by its path. Its close leaves the path's
    file where it is: the UnixServerSocket did not make it. */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "UNIXSERVER")
  call adoptFailed r, handle, "a Unix domain stream socket that listens"
  return self~new(r[2], r[3])
halted:
  raise propagate

/** The values of a new UnixServerSocket's options on this system (see
    TCPSocket~options). */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("UNIX", "IPv4")
  call optionsWithout all, unixOutside()     -- not a UnixServerSocket's (optionOutside)
  all["SO_ERROR"] = .nil
  all["SO_LINGER"] = "0 0"
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = 1
  all["SO_REUSEPORT"] = 0
  all["SO_TYPE"] = "STREAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

::method string unguarded
  expose path
  use strict arg
  return "a UnixServerSocket on" unixShown(path)


/*============================================================================*/
/* UDPSocket: a UDP socket                                                    */
/*============================================================================*/

/* Not a stream: each send is one datagram, which arrives whole or not at
   all, and receive returns the next one with who sent it.

   s = .UDPSocket~new(5000)                 -- every address, IPv6 and IPv4
   d = s~receive                            -- waits; a .Datagram
   s~send(d~data~upper, d~address, d~port)  -- an answer to its sender

   Every error is a SYNTAX condition, 48.3:
     "Socket error: message too long (localhost, port 5000)".          */

::class UDPSocket public inherit OptionsByName ReadGate

::method nOpen      private external "LIBRARY oosockets udp_open"
::method nAdoptRelay private external "LIBRARY oosockets udp_adopt_relay"
::method nConnect   private external "LIBRARY oosockets udp_connect"
::method nDisconnect private external "LIBRARY oosockets udp_disconnect"
::method nSend      private unguarded external "LIBRARY oosockets udp_send"
::method nReceive   private unguarded external "LIBRARY oosockets udp_receive"
::method nPeek      private unguarded external "LIBRARY oosockets udp_peek"
::method nBroadcast private unguarded external "LIBRARY oosockets udp_broadcast"
::method nAvailable private unguarded external "LIBRARY oosockets udp_available"
::method nBufferSize private unguarded external "LIBRARY oosockets sock_buffer_size"
::method nOption    private unguarded external "LIBRARY oosockets sock_option"
::method optionWho  private unguarded
  return "UDPSocket"
::method nClose     private unguarded external "LIBRARY oosockets sock_close"
::method nFree      private external "LIBRARY oosockets sock_free"
::method nAddress   private unguarded external "LIBRARY oosockets sock_address"
::method nAdopt     private external "LIBRARY oosockets socket_adopt"
::method nHandles   private unguarded external "LIBRARY oosockets sock_handles"
::method nDetach    private unguarded external "LIBRARY oosockets sock_detach"
::method nAdoptHandle class private external "LIBRARY oosockets sock_adopt_handle"

/** viaProxy(proxy [, connectTimeout]) (class method): a UDPSocket whose
    datagrams go through a SOCKS5 proxy (its UDP ASSOCIATE), and come back
    through it: a URL as TCPSocket~viaProxy's, "socks5://" (the names given to
    send and connect are looked up here) or "socks5h://" (the proxy looks them
    up). send, receive, connect and select are as ever, and a Datagram has the
    address of who sent it, not the proxy's. It lasts as long as its connection
    to the proxy: once the proxy ends it, send and receive are a SYNTAX
    condition, 48.3. A datagram that the proxy cannot deliver is lost, and
    nobody says so (after connect, some proxies do: "connection refused", as
    without a proxy); some proxies cut the long ones. connectTimeout is for the
    connection to the proxy, and what is asked of it. proxy .nil: a UDPSocket
    of this machine. Or an Array of them (Network~proxiesFor's): those that are
    no SOCKS5 proxies are passed over, and the next one is tried when one
    cannot be reached, or passes no datagrams on. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, connectTimeout = .nil
  timeout = checkTimeout(connectTimeout, "viaProxy", "connectTimeout")
  started = .DateTime~new
  use = proxiesWith(proxy, "UDP", 48.3)
  last = use~items
  do i = 1 to last
    left = timeout
    if timeout \== .nil then left = max(0.001, timeout - (.DateTime~new - started)~totalSeconds)
    p = use[i]
    if p == .nil then return self~new
    do
      return self~new(.ProxyRoute~new(p, .nil, 0, left, 48.3, .nil, "UDP"))
    catch c = syntax
      goOn = i < last & anotherProxyMay(p, c)
      if timeout \== .nil, timeout - (.DateTime~new - started)~totalSeconds <= 0 then goOn = .false
      if \goOn then raise syntax (c~code) additional (c~additional)
    end
  end
halted:
  raise propagate

/** new([port [, address]]): a UDP socket on port (without it, or 0, one
    the system chooses: see localPort). Without an address, on every
    address, IPv6 and IPv4. With a name, on every address of the name
    ("localhost": ::1 and 127.0.0.1; see localAddresses), as a
    TCPServerSocket: receive takes what comes to any of them. Either way, an
    answer to a datagram leaves from the address the datagram came to (on
    every address, the system says which that was: P26). */
::method init
  expose port closed peer receiveTimeout sendTimeout through
  signal on halt name halted
  if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route
    closed = .false; peer = .nil; receiveTimeout = .nil; sendTimeout = .nil
    control = .TCPSocket~new(route)
    where = relayAt(control, route)          -- where the proxy takes the datagrams
    r = self~nAdoptRelay(control~nRelay(where, control~boundPort, route~proxy~scheme == "socks5", "", ""))
    if r[1] \== "OK" then
      raise syntax 48.3 additional (failureItems(r[2] "(datagrams through" hostAndPort(route~proxy~host, route~proxy~port)")", r[3], r[4], r[5], r[6]))
    through = route
    port = self~localPort
    return
  end
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- adopt (P13)
    use strict arg pointer
    self~nAdopt(pointer)
    closed = .false; peer = .nil; receiveTimeout = .nil; sendTimeout = .nil
    port = self~localPort
    r = self~nAddress("R")                   -- connected: its peer
    if r[1] == "OK" then peer = .array~of(r[2], r[3])
    return
  end
  use strict arg port = 0, address = ""
  port = port~string; address = address~string
  if \port~dataType("W") then
    raise syntax 88.903 array("port", port)
  if port < 0 | port > 65535 then
    raise syntax 88.907 array("port", 0, 65535, port)
  port = port + 0
  closed = .false; peer = .nil; receiveTimeout = .nil; sendTimeout = .nil
  r = self~nOpen(port, address, self~sharesPort, .Network~lookupLeft)
  loop while r[1] == "LOOKUP"                -- a name's lookup: see "Lookups" in oosockets.cpp
    r = self~nOpen(port, address, self~sharesPort, r[2])
  end
  if r[1] \== "OK" then do
    where = "port" port
    if address \== "" then where = address || "," where
    if r[1] == "TIMEOUT" then               -- Network~lookupTimeout
      raise syntax 48.3 additional (failureItems("timed out (" || where || ")", "ETIMEDOUT", 0, "", "SOCKET"))
    raise syntax 48.3 additional (failureItems(r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
  end
  if port == 0 then port = self~localPort
  return
halted:
  raise propagate

::method uninit
  self~nFree

/** send(data, host, port): data as one datagram to host (a name or an
    address) and port. On a connected socket, send(data). */
::method send unguarded
  expose peer sendTimeout through
  signal on halt name halted
  if peer == .nil then do
    use strict arg data, host, port
    host = host~string
    if host == "" then
      raise syntax 88.908 array("host")
    port = checkPort(port, "UDPSocket~send")
    if var("through") then host = relayHost(host)
  end
  else do
    if arg() > 1 then
      raise syntax 88.938 array("A host and port", "a UDPSocket connected to" hostAndPort(peer[1], peer[2]), "send(data)")
    use strict arg data
    host = ""; port = ""
  end
  self~checkOpen
  data = data~string
  left = -1
  if host \== "" then left = .Network~lookupLeft
  limit = -1
  if sendTimeout \== .nil then limit = sendTimeout
  r = self~nSend(data, host, port, left, limit)
  loop while r[1] == "LOOKUP" | r[1] == "AGAIN"
    if r[1] == "LOOKUP" then left = r[2]     -- a name's lookup: see "Lookups" in oosockets.cpp
    else limit = r[2]                        -- the buffer is full: see "HALT" there
    r = self~nSend(data, host, port, left, limit)
  end
  if r[1] == "OK" then return
  self~raiseError(r, host, port)
halted:
  raise propagate

/** receive: waits for the next datagram and returns it as a .Datagram.
    With a receiveTimeout that expires, returns .nil. */
::method receive unguarded
  use strict arg
  signal on halt name halted
  return self~take(.false)
halted:
  raise propagate

/** peek: as receive, but the datagram stays: the next receive (or peek)
    returns it again. Waits as receive does; .nil when receiveTimeout
    expires. */
::method peek unguarded
  use strict arg
  signal on halt name halted
  return self~take(.true)
halted:
  raise propagate

-- receive and peek (peek .true): nReceive or nPeek, which wait in slices.
::method take private unguarded
  expose receiveTimeout late
  signal on halt name halted
  use arg peek
  self~checkOpen
  if var("late"), late \== .nil then do       -- an error that a peek met, and left
    r = late
    if \peek then late = .nil
    self~raiseError(r, "", "")
  end
  timeout = receiveTimeout
  if timeout == .nil then timeout = -1
  self~enterRead(.context, .false)                     -- see ReadGate
  do
    if peek then r = self~nPeek(timeout)
    else r = self~nReceive(timeout)
    loop while r[1] == "AGAIN"               -- see "HALT" in oosockets.cpp
      if peek then r = self~nPeek(r[2])
      else r = self~nReceive(r[2])
    end
  finally
    self~leaveRead(.context)
  end
  select
    when r[1] == "OK" then do
      d = .Datagram~new(r[2], r[3], r[4], r[5])
      if r~items == 7 then d~ipHeader(r[6], r[7])     -- a RawSocket's
      if r~items == 8 then d~sender(r[6], r[7], r[8])  -- a UnixDatagramSocket's
      return d
    end
    when r[1] == "TIMEOUT" then return .nil
    otherwise
      if r~items == 7 then do                  -- "TAKEN": a peek took it off the socket (Linux)
        r~delete(7)
        late = r
      end
      self~raiseError(r, "", "")
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

/** connect(host, port): from now on send(data) goes there, and only its
    datagrams are received. A datagram to a port where nobody listens can
    then make the next receive (or send) fail with "connection refused". */
::method connect
  expose peer late through
  signal on halt name halted
  use strict arg host, port
  host = host~string
  if host == "" then
    raise syntax 88.908 array("host")
  port = checkPort(port, "UDPSocket~connect")
  if var("through") then host = relayHost(host)
  self~checkOpen
  late = .nil                                  -- of the peer before
  r = self~nConnect(host, port, .Network~lookupLeft)
  loop while r[1] == "LOOKUP"                -- a name's lookup: see "Lookups" in oosockets.cpp
    r = self~nConnect(host, port, r[2])
  end
  if r[1] \== "OK" then self~raiseError(r, host, port)
  peer = .array~of(host, port)
  return
halted:
  raise propagate

/** disconnect: undoes connect (P8, Java's DatagramSocket~disconnect):
    send takes a host and a port again, and datagrams from anywhere are
    received. Nothing to undo (not connected, or closed): nothing done. */
::method disconnect
  expose peer closed late
  signal on halt name halted
  use strict arg
  if peer == .nil then return
  late = .nil                                  -- of the peer it had
  if closed then do
    peer = .nil
    return
  end
  r = self~nDisconnect
  if r[1] \== "OK" then self~raiseError(r, "", "")
  peer = .nil
  return
halted:
  raise propagate

/** .true once connect has been made, until disconnect. */
::method connected unguarded
  expose peer
  use strict arg
  return peer \== .nil

::method close unguarded
  expose closed
  signal on halt name halted
  use strict arg
  closed = .true                -- first: a receive it wakes must see it
  self~nClose
  return "READY:"
halted:                         -- closed all the same (nClose twice is harmless)
  closed = .true
  self~nClose
  raise propagate

/* ---- native handles (P13) ------------------------------------------------ */

/** adopt(handle) (class method): a UDPSocket (or a MulticastSocket) of a
    UDP socket that the program got from elsewhere (inetd, systemd, another
    library): its handle, a whole number (see handle); connected, if the
    socket is. From then on it has it, and closes it. A handle that is no
    socket is a SYNTAX condition, 48.3; a socket of another kind, 88.917. */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "UDP")
  call adoptFailed r, handle, "a UDP socket"
  return self~new(r[2])
halted:
  raise propagate

/** handle: the system's socket, a whole number (a file descriptor; on
    Windows, a SOCKET); .nil once closed. Of a UDPSocket on a name with
    several addresses, or one on every address in two (NetBSD, macOS,
    FreeBSD, OpenBSD, DragonFly, Solaris, illumos), the first one's: see
    handles. */
::method handle unguarded
  signal on halt name halted
  use strict arg
  h = self~nHandles
  if h~items == 0 then return .nil
  return h[1]
halted:
  raise propagate

/** handles: an Array of the system's sockets: one, or one for each address
    of a name (or two for every address on NetBSD, macOS, FreeBSD,
    OpenBSD, DragonFly, Solaris and illumos); empty once closed. */
::method handles unguarded
  signal on halt name halted
  use strict arg
  return self~nHandles
halted:
  raise propagate

/** detach: the handle, which the UDPSocket gives up without closing it: it
    is closed, the socket is not. Of one on several sockets (see handles), a
    SYNTAX condition, 48.3. */
::method detach unguarded
  expose closed port through
  use strict arg
  signal on halt name halted
  self~enterRead(.context)                             -- not under a receive
  do
    self~checkOpen
    if var("through") then
      raise syntax 48.3 additional (failureItems("cannot detach: the datagrams go through a proxy (port" port")", "EINVAL", 0, "", "PROXY"))
    r = self~nDetach
    if r[1] \== "OK" then
      raise syntax 48.3 additional (failureItems("cannot detach:" r[2] "(port" port")", r[3], r[4], r[5], r[6]))
    closed = .true
  finally
    self~leaveRead(.context)
  end
  return r[2]
halted:
  self~leaveRead(.context)
  raise propagate

/** Seconds receive may wait; .nil, the default: as long as it takes. */
::attribute receiveTimeout get unguarded
::attribute receiveTimeout set unguarded
  expose receiveTimeout
  use strict arg value
  receiveTimeout = checkTimeout(value, "UDPSocket~receiveTimeout=", "value")

/** Seconds send may wait while the system's buffer for what is sent is full
    (it empties at the network's pace, so this is rare and short); .nil, the
    default: as long as it takes (HALT ends the wait). When they are over,
    a SYNTAX condition, 48.3 "timed out", and the datagram is not sent.
    0: not at all. (Rony's R2, 18/12/2026) */
::attribute sendTimeout get unguarded
::attribute sendTimeout set unguarded
  expose sendTimeout
  use strict arg value
  sendTimeout = checkTimeout(value, "UDPSocket~sendTimeout=", "value")

/** available: the size in bytes of the next datagram that waits, 0 if
    none does (an empty datagram is 0 too). Never waits; while a receive
    waits in another activity, 0 (the datagram is that receive's). */
::method available unguarded
  signal on halt name halted
  use strict arg
  if self~readBusy then return 0
  return self~nAvailable[2]
halted:
  raise propagate

/** .true when datagrams may be sent to broadcast addresses
    (255.255.255.255, or a network's own); .false, the default. */
::attribute broadcast get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBroadcast(-1)
  if r[1] == "OK" then return r[2] == 1
  return .false
halted:
  raise propagate
::attribute broadcast set unguarded
  signal on halt name halted
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("broadcast", value)
  self~checkOpen
  r = self~nBroadcast(value)
  if r[1] \== "OK" then self~raiseError(r, "", "")
  return
halted:
  raise propagate

/** The size in bytes of the system's buffer for the datagrams that arrive
    and are not received yet (SO_RCVBUF): when it is full, the system
    drops what comes. Reading gives what the system says (see
    TCPSocket~receiveBufferSize); 0 on a closed socket. A new UDPSocket has
    room for at least 131072 bytes. */
::attribute receiveBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("R", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute receiveBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  bytes = checkBufferSize(value, "UDPSocket~receiveBufferSize=")
  self~checkOpen
  r = self~nBufferSize("R", bytes)
  if r[1] \== "OK" then self~raiseError(r, "", "")
  return
halted:
  raise propagate

/** The size in bytes of the system's buffer for what is sent (SO_SNDBUF).
    On some systems (macOS) a datagram cannot be bigger than it. */
::attribute sendBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("S", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute sendBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  bytes = checkBufferSize(value, "UDPSocket~sendBufferSize=")
  self~checkOpen
  r = self~nBufferSize("S", bytes)
  if r[1] \== "OK" then self~raiseError(r, "", "")
  return
halted:
  raise propagate

::method localAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method localPort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** localAddresses: an Array of the addresses the socket is on,
    localAddress's first: one, unless the socket was made with a name that
    has several ("localhost": ::1 and 127.0.0.1). Empty once closed. */
::method localAddresses unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("A")
  if r[1] == "OK" then return r[2]
  return .array~new
halted:
  raise propagate

/** The connected peer's address and port ("" and 0 if not connected). Through
    a proxy that looks the names up, a name's address is "" until an answer has
    brought it. */
::method remoteAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method remotePort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

::method string unguarded
  expose port
  use strict arg
  return "a UDPSocket on port" port

/** readable([timeout [, mode]]): .true when a datagram is waiting to be
    received, waiting for one up to timeout seconds (.nil, the default: as
    long as it takes; 0: no wait). See Network~select. */
::method readable unguarded
  signal on halt name halted
  use strict arg timeout = .nil, mode = "R"
  return .Network~selectFor(.array~of(self), timeout, mode, "UDPSocket~readable")~items > 0
halted:
  raise propagate

-- SocketLoop: see TCPSocket's.
::method closedHere package unguarded
  expose closed
  signal on halt name halted
  return closed
halted:
  raise propagate
::method overNow package unguarded
  signal on halt name halted
  return .false
halted:
  raise propagate
::method loopReady package unguarded
  signal on halt name halted
  use arg mode
  return self~readyNow(mode)
halted:
  raise propagate

::method readyNow package unguarded
  expose closed late
  use arg mode
  if closed then return .true
  return mode == "R" & var("late") & late \== .nil      -- an error that a peek left

::method checkOpen private unguarded
  expose closed port
  signal on halt name halted
  if closed then
    raise syntax 48.3 additional (failureItems("the UDP socket is closed (port" port")", "EBADF", 0, "", "SOCKET"))
  return
halted:
  raise propagate

/** options (class method): as TCPSocket's, with the values of a new
    UDPSocket made without an address (a MulticastSocket's own). */
::method options class
  signal on halt name halted
  use strict arg
  shares = self == .MulticastSocket | self~isSubclassOf(.MulticastSocket)
  if shares then all = self~nOptions("MULTICAST", "IPv6")
  else all = self~nOptions("UDP", "IPv6")
  call optionsWithout all, datagramOutside()
  all["SO_ERROR"] = .nil
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = shares + 0
  all["SO_REUSEPORT"] = shares + 0
  all["SO_TYPE"] = "DGRAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

-- option's names that are this class's attributes (OptionsByName).
::method optionOfMine private unguarded
  expose receiveTimeout sendTimeout
  signal on halt name halted
  use arg name, set, value
  select case name
    when "SO_RCVTIMEO" then return optionMilliseconds("UDPSocket", name, set, receiveTimeout, "receiveTimeout")
    when "SO_SNDTIMEO" then return optionMilliseconds("UDPSocket", name, set, sendTimeout, "sendTimeout")
    when "SO_REUSEADDR", "SO_REUSEPORT" then return optionReuse(self~optionWho, name, set, self~isA(.MulticastSocket) + 0)
    when "SO_LINGER" then return optionNoLinger("UDPSocket", set)
    when "SO_RCVBUF" then if set then do      -- a MulticastSocket's two sockets
      self~receiveBufferSize = value
      return self~receiveBufferSize
    end
    when "SO_SNDBUF" then if set then do
      self~sendBufferSize = value
      return self~sendBufferSize
    end
    otherwise nop
  end
  return .nil
halted:
  raise propagate

::method optionAttribute private unguarded
  use arg name
  if name == "SO_RCVBUF" then return "receiveBufferSize"
  if name == "SO_SNDBUF" then return "sendBufferSize"
  if name == "SO_BROADCAST" then return "broadcast"
  return ""

::method optionWhere private unguarded
  expose port peer
  if peer \== .nil then return "(" || peer[1] || ", port" peer[2]")"
  return "(port" port")"

-- .true when other sockets may take the same port (MulticastSocket).
::method sharesPort private unguarded
  return .false

-- 48.3 for a failure; where is host and port, the connected peer's, or
-- this socket's own port.
::method raiseError private unguarded
  expose closed port peer
  signal on halt name halted
  use arg r, host, port2
  if closed then
    raise syntax 48.3 additional (failureItems("the UDP socket is closed (port" port")", "EBADF", 0, "", "SOCKET"))
  select
    when host \== "" then where = host || ", port" port2
    when peer \== .nil then where = peer[1] || ", port" peer[2]
    otherwise where = "port" port
  end
  if r[1] == "TIMEOUT" then                 -- a name's lookup: Network~lookupTimeout
    raise syntax 48.3 additional (failureItems("timed out (" || where || ")", "ETIMEDOUT", 0, "", "SOCKET"))
  raise syntax 48.3 additional (failureItems(r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
halted:
  raise propagate


/*============================================================================*/
/* UnixDatagramSocket: datagrams over Unix domain sockets (P16's rest)        */
/*============================================================================*/

/* A datagram socket on a path of the file system (or, on Linux, an abstract
   name), for programs on one machine: a UDPSocket in everything else
   (receive, peek, receiveTimeout, available, select), with a path in place
   of a host and a port. A datagram is not lost on the way: a send to a
   receiver whose queue is full waits until it has room. Linux, macOS, the
   BSDs, Solaris and illumos; Windows' Unix domain sockets have no
   datagrams (a SYNTAX condition, 48.3).

   srv = .UnixDatagramSocket~new("/tmp/myapp.dgram")
   c = .UnixDatagramSocket~new("/tmp/client.dgram")   -- in another program
   c~send("ping", "/tmp/myapp.dgram")
   d = srv~receive                     -- d~address: "/tmp/client.dgram"
   srv~send("pong", d~address)

   Without a path, a socket can send, but nobody can answer it (Linux: see
   the chapter); pair gives two connected to each other.               */

::class UnixDatagramSocket public subclass UDPSocket

::method viaProxy class
  raise syntax 88.938 array("viaProxy", "a UnixDatagramSocket", "a UDPSocket")

::method nUnixOpen       private external "LIBRARY oosockets unix_dgram_open"
::method nUnixSend       private unguarded external "LIBRARY oosockets unix_dgram_send"
::method nUnixConnect    private external "LIBRARY oosockets unix_dgram_connect"
::method nUnixDisconnect private external "LIBRARY oosockets unix_dgram_disconnect"
::method nPair class     private external "LIBRARY oosockets unix_pair"
::method optionWho  private unguarded
  return "UnixDatagramSocket"

/** new([path [, replace]]): a socket on path, a new file of the file
    system, removed again by close (as a UnixServerSocket's: a socket's file
    left there is taken over if replace is .true; anything else on path, a
    SYNTAX condition, 48.3). Without a path, on a name of the system's
    choice, so that it can be answered: on Linux an abstract name ("@" and
    five hexadecimal digits), elsewhere a path in the temporary directory
    (TMPDIR, or /tmp), removed by close. */
::method init
  expose path peerPath closed sendTimeout
  signal on halt name halted
  closed = .false; peerPath = .nil; sendTimeout = .nil
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- pair, adopt
    use strict arg pointer, path = ""
    self~init:super(pointer)
    r = self~nAddress("R")                   -- connected: its peer's path
    if r[1] == "OK" then peerPath = r[2]
    if path == "" then path = self~localAddress
    return
  end
  use strict arg path = "", replace = .false
  if path \== "" then path = checkPath(path)
  if replace \== .true & replace \== .false then
    raise syntax 88.927 array("replace", replace)
  r = self~nUnixOpen(unixName(path), unixAbstract(path), replace)
  if r[1] \== "OK" then
    raise syntax 48.3 additional (failureItems(r[2] unixWhere(path), r[3], r[4], r[5], r[6]))
  self~init:super(r[2])
  if path == "" then path = self~localAddress  -- the system's choice
  return
halted:
  raise propagate

/** The path it is on ("" none). An abstract name (Linux) has a NUL byte
    first, as given. */
::attribute path get unguarded

/** pair (class method): an Array of two UnixDatagramSockets connected to
    each other, without a path (socketpair). */
::method pair class
  signal on halt name halted
  use strict arg
  r = self~nPair("DGRAM")
  if r[1] \== "OK" then
    raise syntax 48.3 additional (failureItems(r[2] "(a pair of Unix domain datagram sockets)", r[3], r[4], r[5], r[6]))
  return .array~of(self~new(r[2], ""), self~new(r[3], ""))
halted:
  raise propagate

::method nPeer private unguarded external "LIBRARY oosockets unix_peer"

/** peerProcess, peerUser, peerUserId: as UnixSocket's, of the peer of one
    end of a pair (or of an end adopted whose system tells it). A socket
    connected to a path has a peer the systems do not tell (48.3); one not
    connected has none (88.938). Each datagram's sender: Datagram's. */
::method peerProcess unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("P", "peerProcess")
halted:
  raise propagate
::method peerUser unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("U", "peerUser")
halted:
  raise propagate
::method peerUserId unguarded
  signal on halt name halted
  use strict arg
  return self~peerCredential("I", "peerUserId")
halted:
  raise propagate

::method peerCredential private unguarded
  expose peerPath
  signal on halt name halted
  use arg what, name
  self~checkOpen
  if peerPath == .nil then
    raise syntax 88.938 array(name, "a UnixDatagramSocket that is not connected", "Datagram~" || name)
  r = self~nPeer(what)
  if r[1] \== "OK" then self~raiseError(r, "")
  return r[2]
halted:
  raise propagate

/** adopt(handle) (class method): a UnixDatagramSocket of a Unix domain
    datagram socket that the program got from elsewhere (see
    UDPSocket~adopt). */
::method adopt class
  signal on halt name halted
  use strict arg handle
  handle = checkHandle(handle)
  r = self~nAdoptHandle(handle, "UNIXDGRAM")
  call adoptFailed r, handle, "a Unix domain datagram socket"
  return self~new(r[2], "")
halted:
  raise propagate

/** send(data, path): data as one datagram to the socket on path. On a
    connected socket, send(data). Waits while the receiver's queue is
    full, for sendTimeout seconds at most. */
::method send unguarded
  expose peerPath sendTimeout
  signal on halt name halted
  if peerPath == .nil then do
    use strict arg data, to
    to = checkPath(to)
  end
  else do
    if arg() > 1 then
      raise syntax 88.938 array("A path", "a UnixDatagramSocket connected to" unixPeerShown(peerPath), "send(data)")
    use strict arg data
    to = ""
  end
  self~checkOpen
  data = data~string
  limit = -1
  if sendTimeout \== .nil then limit = sendTimeout
  r = self~nUnixSend(data, unixName(to), unixAbstract(to), limit)
  since = .nil
  loop while r[1] == "AGAIN" | r[1] == "NOMEMORY"   -- see "HALT" in oosockets.cpp
    -- Linux has no memory in one piece for it now: until sendTimeout, but never
    -- for ever, since on some machines there is never so much (Rony, 25/12/2026)
    if r[1] == "AGAIN" then since = .nil
    else if since == .nil then since = .DateTime~new
    else if limit < 0, (.DateTime~new - since)~totalSeconds >= 5 then do
      r = .array~of("NOMEMORY", 0)
      leave
    end
    if r[1] == "NOMEMORY", r[2] == 0 then leave
    r = self~nUnixSend(data, unixName(to), unixAbstract(to), r[2])
  end
  if r[1] == "NOMEMORY" then
    r = .array~of("ERROR", "the system has no memory now for a datagram of" data~length "bytes", "ENOBUFS", 0, "", "SOCKET")
  if r[1] == "OK" then return
  if r[1] == "TIMEOUT" then r[3] = data~length   -- for the text (raiseError)
  self~raiseError(r, to)
halted:
  raise propagate

/** Seconds send may wait while the receiver's queue is full; .nil, the
    default: as long as it takes (HALT ends the wait). When they are over,
    a SYNTAX condition, 48.3 "timed out", and the datagram is not sent.
    0: not at all. */
::attribute sendTimeout get unguarded
::attribute sendTimeout set unguarded
  expose sendTimeout
  use strict arg value
  sendTimeout = checkTimeout(value, "UnixDatagramSocket~sendTimeout=", "value")

/** connect(path): from now on send(data) goes there, and only its
    datagrams are received. */
::method connect
  expose peerPath
  signal on halt name halted
  use strict arg to
  to = checkPath(to)
  self~checkOpen
  r = self~nUnixConnect(unixName(to), unixAbstract(to))
  if r[1] \== "OK" then self~raiseError(r, to)
  peerPath = to
  return
halted:
  raise propagate

/** disconnect: undoes connect: send takes a path again, and datagrams from
    anywhere are received. Nothing to undo: nothing done. */
::method disconnect
  expose peerPath closed
  signal on halt name halted
  use strict arg
  if peerPath == .nil then return
  if closed then do
    peerPath = .nil
    return
  end
  r = self~nUnixDisconnect
  if r[1] \== "OK" then self~raiseError(r, "")
  peerPath = .nil
  return
halted:
  raise propagate

::method connected unguarded
  expose peerPath
  use strict arg
  return peerPath \== .nil

::method close unguarded
  expose closed
  signal on halt name halted
  use strict arg
  closed = .true
  forward class (super)
halted:
  raise propagate

::method detach unguarded
  expose closed
  signal on halt name halted
  use strict arg
  h = self~detach:super
  closed = .true
  return h
halted:
  raise propagate

-- Broadcast is an IP socket's: .nil, as in options; 88.938 to set it.
::attribute broadcast get unguarded
  use strict arg
  return .nil
::attribute broadcast set unguarded
  raise syntax 88.938 array("broadcast", "a UnixDatagramSocket", "a UDPSocket")

::method string unguarded
  expose path
  use strict arg
  if path == "" then return "a UnixDatagramSocket without a path"
  return "a UnixDatagramSocket on" unixShown(path)

/** options (class method): as UDPSocket's, with the values of a new
    UnixDatagramSocket: IP's own are .nil. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("UNIXDGRAM", "IPv4")
  call optionsWithout all, unixOutside() datagramOutside()
  all["SO_ERROR"] = .nil
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = 0
  all["SO_REUSEPORT"] = 0
  all["SO_TYPE"] = "DGRAM"
  return all
halted:
  raise propagate

-- IP's names (and TCP's) are not a UnixDatagramSocket's: .nil in options,
-- 88.938 from option.
::method optionOutside private unguarded
  use arg name
  return unixOutside()~wordPos(name) > 0

::method optionOfMine private unguarded
  expose sendTimeout
  use arg name, set, value
  if self~optionOutside(name) then
    raise syntax 88.938 array(name, "a UnixDatagramSocket", "a UDPSocket")
  if name == "SO_SNDTIMEO" then
    return optionMilliseconds("UnixDatagramSocket", name, set, sendTimeout, "sendTimeout")
  forward class (super)

::method optionAttribute private unguarded
  use arg name
  if name == "SO_BROADCAST" then return ""
  forward class (super)

::method optionWhere private unguarded
  expose path peerPath
  if peerPath \== .nil then return unixWhere(peerPath, .true)
  return unixWhere(path)

::method checkOpen private unguarded
  expose closed
  signal on halt name halted
  if closed then
    raise syntax 48.3 additional (failureItems("the Unix datagram socket is closed" self~optionWhere, "EBADF", 0, "", "SOCKET"))
  return
halted:
  raise propagate

-- 48.3 for a failure: where is the path it was about, the connected peer's,
-- or this socket's own.
::method raiseError private unguarded
  signal on halt name halted
  use arg r, to = ""
  self~checkOpen
  if to \== "" then where = unixWhere(to)
  else where = self~optionWhere
  if r[1] == "TIMEOUT" then do
    -- ENOBUFS to the end: on macOS and the BSDs a full queue, or a datagram
    -- bigger than the receiver's whole buffer (P16's (e)); they cannot be
    -- told apart.
    if r[2] == "ENOBUFS" then
      raise syntax 48.3 additional (failureItems("timed out: the receiver's queue stayed full, or the datagram of" r[3] -
        "bytes is bigger than its buffer" where, "ETIMEDOUT", 0, "", "SOCKET"))
    raise syntax 48.3 additional (failureItems("timed out" where, "ETIMEDOUT", 0, "", "SOCKET"))
  end
  raise syntax 48.3 additional (failureItems(r[2] where, r[3], r[4], r[5], r[6]))
halted:
  raise propagate

-- "(path)" for messages; a socket without a path names itself.
::routine unixWhere
  use arg path, peer = .false
  if path == "" & peer then return "(a Unix domain socket without a path)"
  if path == "" then return "(a Unix domain datagram socket without a path)"
  return "(" || unixShown(path) || ")"

::routine unixPeerShown
  use arg path
  if path == "" then return "a Unix domain socket without a path"
  return unixShown(path)


/*============================================================================*/
/* RawSocket: the packets of one IP protocol (P12)                            */
/*============================================================================*/

/* new(protocol [, family]): a socket that sends and receives the packets of
   an IP protocol itself, with no UDP or TCP between: "ICMP" (ping's),
   "ICMPV6", "IGMP", "TCP", "UDP", or a protocol's number, from 1 to 254;
   over "IPv4" or "IPv6" (the protocol's own, ICMPV6's is IPv6; else IPv4).
   A UDPSocket in everything else (receiveTimeout, peek, available, select,
   the options), without ports: send and connect take a host alone.

   s = .RawSocket~new("ICMP")
   s~receiveTimeout = 3
   s~send("0800 0000 1234 0001"x || "hello", "example.com")   -- an echo
   d = s~receive                   -- d~data, d~header, d~hopLimit, d~address

   It receives every packet of its protocol that comes to the machine, not
   only the answers to its own. The systems give raw sockets to an
   administrator only (Windows: ICMP and ICMPV6 to everybody); else a SYNTAX
   condition, 48.3: "Socket error: permission denied (raw sockets need
   administrator rights)".

   The TCP and UDP packets that arrive are received on every system: where
   a raw socket gets none (all but Linux) they are captured, from the moment
   the RawSocket is made. Send works everywhere, but TCP's on Windows 10 and
   11. See "RawSocket" in oosockets.cpp, and capture.h.                    */

::class RawSocket public subclass UDPSocket

::method viaProxy class
  raise syntax 88.938 array("viaProxy", "a RawSocket", "a UDPSocket")

::method nRawOpen       private external "LIBRARY oosockets raw_open"
::method nRawAdoptHandle class private external "LIBRARY oosockets raw_adopt_handle"
::method nRawInfo       private unguarded external "LIBRARY oosockets raw_info"
::method nRawHeader     private unguarded external "LIBRARY oosockets raw_header"
::method nRawConnect    private external "LIBRARY oosockets raw_connect"
::method nRawDisconnect private external "LIBRARY oosockets raw_disconnect"
::method nRawSend       private unguarded external "LIBRARY oosockets raw_send"
::method nRawReceive    private unguarded external "LIBRARY oosockets raw_receive"
::method nRawAvailable  private unguarded external "LIBRARY oosockets raw_available"
::method optionWho  private unguarded
  return "RawSocket"

::method init
  expose protocol family peer closed
  signal on halt name halted
  closed = .false; peer = .nil
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- adopt
    use strict arg pointer
    self~init:super(pointer)
  end
  else do
    use strict arg protocol, family = .nil
    number = checkProtocol(protocol)
    family = checkProtocolFamily(number, family)
    r = self~nRawOpen(number, family~right(1))
    if r[1] \== "OK" then do
      text = r[2]
      if failureKind(r[2], r[3], r[6]) \== "PERMISSION" then
        text = text "(" || protocolShown(number) "over" family || ")"
      raise syntax 48.3 additional (failureItems(text, r[3], r[4], r[5], r[6]))
    end
    self~init:super(r[2])
  end
  r = self~nRawInfo
  protocol = r[2]
  family = "IPv"r[3]
  if r[5] \== "" then peer = r[5]
  return
halted:
  raise propagate

/** The protocol's number (1: ICMP), and the family, "IPv4" or "IPv6". */
::attribute protocol get unguarded
::attribute family get unguarded

/** send(data, host): data as one packet of the protocol to host (a name or
    an address of the socket's family). On a connected socket, send(data).
    The system writes the IP header, unless headerIncluded. ICMP's checksum
    (the third and fourth bytes) is filled in if it is 0, ICMPV6's always;
    the other protocols' is the program's. */
::method send unguarded
  expose peer
  signal on halt name halted
  if peer == .nil then do
    use strict arg data, host
    host = host~string
    if host == "" then
      raise syntax 88.908 array("host")
  end
  else do
    if arg() > 1 then
      raise syntax 88.938 array("A host", "a RawSocket connected to" peer, "send(data)")
    use strict arg data
    host = ""
  end
  self~checkOpen
  data = data~string
  left = -1
  if host \== "" then left = .Network~lookupLeft
  limit = -1
  if self~sendTimeout \== .nil then limit = self~sendTimeout
  r = self~nRawSend(data, host, left, limit)
  loop while r[1] == "LOOKUP" | r[1] == "AGAIN"
    if r[1] == "LOOKUP" then left = r[2]     -- a name's lookup: see "Lookups" in oosockets.cpp
    else limit = r[2]                        -- the buffer is full: see "HALT" there
    r = self~nRawSend(data, host, left, limit)
  end
  if r[1] == "OK" then return
  if r[1] == "WRONG" then raise syntax 88.917 array("data", r[2])
  self~raiseError(r, host)
halted:
  raise propagate

-- receive, peek and available are UDPSocket's, on these.
::method nReceive private unguarded
  signal on halt name halted
  use arg timeout
  return self~nRawReceive(timeout, .false)
halted:
  raise propagate
::method nPeek private unguarded
  signal on halt name halted
  use arg timeout
  return self~nRawReceive(timeout, .true)
halted:
  raise propagate
::method nAvailable private unguarded
  signal on halt name halted
  return self~nRawAvailable
halted:
  raise propagate

/** headerIncluded: .true, the data that send takes begins with the IP
    header, the program's own; .false, the default, the system writes it.
    The header's length is filled in, and IPv4's checksum; its destination is
    the host's (zeros: filled in), and IPv4's source too, if it is 0.0.0.0.
    The rest goes out as it is written, or the send is a SYNTAX condition,
    48.3, that names what this system cannot send. What receive gives does
    not change. */
::attribute headerIncluded get unguarded
  signal on halt name halted
  use strict arg
  return self~nRawInfo[4] == 1
halted:
  raise propagate
::attribute headerIncluded set unguarded
  signal on halt name halted
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("headerIncluded", value)
  self~checkOpen
  r = self~nRawHeader(value)
  if r[1] \== "OK" then self~raiseError(r, "")
  return
halted:
  raise propagate

/** connect(host): from now on send(data) goes there, and only its packets
    are received. */
::method connect
  expose peer
  signal on halt name halted
  use strict arg host
  host = host~string
  if host == "" then
    raise syntax 88.908 array("host")
  self~checkOpen
  r = self~nRawConnect(host, .Network~lookupLeft)
  loop while r[1] == "LOOKUP"
    r = self~nRawConnect(host, r[2])
  end
  if r[1] \== "OK" then self~raiseError(r, host)
  peer = host
  return
halted:
  raise propagate

/** disconnect: undoes connect. Nothing to undo: nothing done. */
::method disconnect
  expose peer closed
  signal on halt name halted
  use strict arg
  if peer == .nil then return
  if \closed then do
    r = self~nRawDisconnect
    if r[1] \== "OK" then self~raiseError(r, "")
  end
  peer = .nil
  return
halted:
  raise propagate

::method connected unguarded
  expose peer
  use strict arg
  return peer \== .nil

::method close unguarded
  expose closed
  signal on halt name halted
  use strict arg
  closed = .true
  forward class (super)
halted:
  raise propagate

::method detach unguarded
  expose closed
  signal on halt name halted
  use strict arg
  h = self~detach:super
  closed = .true
  return h
halted:
  raise propagate

/** adopt(handle, protocol) (class method): a RawSocket of a raw socket that
    the program got from elsewhere (see UDPSocket~adopt), and its protocol,
    which not every system tells. */
::method adopt class
  signal on halt name halted
  use strict arg handle, protocol
  number = checkProtocol(protocol)
  handle = checkHandle(handle)
  r = self~nRawAdoptHandle(handle, number)
  call adoptFailed r, handle, "a raw socket of" protocolShown(number)
  return self~new(r[2])
halted:
  raise propagate

/** The connected peer's address, "" if there is none. */
::method remoteAddress unguarded
  signal on halt name halted
  use strict arg
  return self~nRawInfo[5]
halted:
  raise propagate

-- IP's own packets have no ports.
::method localPort unguarded
  use strict arg
  return 0
::method remotePort unguarded
  use strict arg
  return 0

::method string unguarded
  expose protocol family
  use strict arg
  return "a RawSocket for" protocolShown(protocol) "over" family

/** options (class method): as UDPSocket's. */
::method options class
  use strict arg
  all = self~options:super
  all["SO_TYPE"] = "RAW"
  return all

::method optionWhere private unguarded
  expose protocol family peer
  if peer \== .nil then return "(" || peer || "," protocolShown(protocol) || ")"
  return "(" || protocolShown(protocol) "over" family || ")"

::method checkOpen private unguarded
  expose closed
  signal on halt name halted
  if closed then
    raise syntax 48.3 additional (failureItems("the raw socket is closed" self~optionWhere, "EBADF", 0, "", "SOCKET"))
  return
halted:
  raise propagate

::method raiseError private unguarded
  expose protocol
  signal on halt name halted
  use arg r, host = ""
  self~checkOpen
  if host \== "" then where = "(" || host || "," protocolShown(protocol) || ")"
  else where = self~optionWhere
  if r[1] == "TIMEOUT" then
    raise syntax 48.3 additional (failureItems("timed out" where, "ETIMEDOUT", 0, "", "SOCKET"))
  raise syntax 48.3 additional (failureItems(r[2] where, r[3], r[4], r[5], r[6]))
halted:
  raise propagate

-- A protocol's number, from its name or number.
::routine checkProtocol
  use arg protocol
  if protocol~isA(.String) then do
    at = "ICMP IGMP TCP UDP ICMPV6"~caselessWordPos(protocol~strip)
    if at > 0, protocol~words == 1 then return "1 2 6 17 58"~word(at)
    if protocol~dataType("W"), protocol >= 1, protocol <= 254 then return protocol + 0
  end
  raise syntax 88.917 array("protocol", -
    'must be "ICMP", "ICMPV6", "IGMP", "TCP", "UDP" or a number from 1 to 254; found' protocol)

-- The family of a protocol's socket. ICMP and IGMP are IPv4's, ICMPV6 IPv6's.
::routine checkProtocolFamily
  use arg number, family
  own = ""
  if number == 1 | number == 2 then own = "IPv4"
  if number == 58 then own = "IPv6"
  if family == .nil then do
    if own == "" then return "IPv4"
    return own
  end
  select case family~string~upper
    when "IPV4" then given = "IPv4"
    when "IPV6" then given = "IPv6"
    otherwise raise syntax 88.916 array("family", '"IPv4", "IPv6"', family)
  end
  if own \== "", given \== own then
    raise syntax 88.917 array("family", "must be" own "for" protocolShown(number)"; found" family)
  return given

::routine protocolShown
  use arg number
  at = "1 2 6 17 58"~wordPos(number)
  if at == 0 then return "protocol" number
  return "ICMP IGMP TCP UDP ICMPV6"~word(at)


/*============================================================================*/
/* MulticastSocket: a UDPSocket that joins multicast groups                   */
/*============================================================================*/

/* new([port [, address]]): a UDPSocket whose port other sockets (other
   programs on the same machine) may take too, so that all of them
   receive the datagrams of the groups they join. A datagram sent to the
   port alone, not to a group, reaches only one of them.

   m = .MulticastSocket~new(5000)
   m~joinGroup("239.1.2.3")                 -- IPv4; or "ff15::1234", IPv6
   d = m~receive                            -- what anyone sends to the group
   m~send("hello", "239.1.2.3", 5000)       -- to every member

   Every error is a SYNTAX condition, 48.3, as for UDPSocket:
     "Socket error: not a multicast address (10.0.0.1, port 5000)".   */

::class MulticastSocket public subclass UDPSocket

::method viaProxy class
  raise syntax 88.938 array("viaProxy", "a MulticastSocket", "a UDPSocket")

::method nGroup  private unguarded external "LIBRARY oosockets mcast_group"
::method nGroupOption private unguarded external "LIBRARY oosockets mcast_option"

::method init
  expose timeToLive loopback networkInterface
  signal on halt name halted
  forward class (super) continue
  timeToLive = 1; loopback = .true; networkInterface = ""
  if arg(1, "E"), arg(1)~isA(.Pointer) then do  -- adopted (P13): as a new one
    self~groupOption("TTL", 1)
    self~groupOption("LOOP", 1)
  end
  return
halted:
  raise propagate

/** joinGroup(group [, interface]): receives, from now on, what is sent to
    group (an IPv4 address from 224.0.0.0 to 239.255.255.255, or an IPv6
    one starting with ff), arriving on interface (its name, its index, or
    one of its addresses; without it, the one the system chooses). */
::method joinGroup unguarded
  signal on halt name halted
  use strict arg group, interface = ""
  self~group(group, interface, .true, "MulticastSocket~joinGroup")
  return
halted:
  raise propagate

/** leaveGroup(group [, interface]): no longer receives what is sent to
    group. */
::method leaveGroup unguarded
  signal on halt name halted
  use strict arg group, interface = ""
  self~group(group, interface, .false, "MulticastSocket~leaveGroup")
  return
halted:
  raise propagate

/** How many routers a datagram sent to a group may cross: 1, the default,
    keeps it in the local network; 0, in this machine. (IPv6's hop limit.) */
::attribute timeToLive get unguarded
::attribute timeToLive set unguarded
  expose timeToLive
  signal on halt name halted
  use strict arg value
  if \isWhole(value) then
    raise syntax 88.903 array("timeToLive", value)
  if value < 0 | value > 255 then
    raise syntax 88.907 array("timeToLive", 0, 255, value)
  self~groupOption("TTL", value + 0)
  timeToLive = value + 0
  return
halted:
  raise propagate

/** .true, the default: a datagram this socket sends to a group reaches the
    members on this same machine too. On Windows it is the receiving socket
    that decides: .false there means this socket does not receive what is
    sent to its groups from this machine. */
::attribute loopback get unguarded
::attribute loopback set unguarded
  expose loopback
  signal on halt name halted
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("loopback", value)
  self~groupOption("LOOP", value + 0)            -- 1 or 0
  loopback = value
  return
halted:
  raise propagate

/** The interface datagrams to a group leave from (its name, its index or
    one of its addresses); "", the default: the one the system chooses. */
::attribute networkInterface get unguarded
::attribute networkInterface set unguarded
  expose networkInterface
  signal on halt name halted
  use strict arg value
  value = value~string
  self~groupOption("IF", value)
  networkInterface = value
  return
halted:
  raise propagate

::method string unguarded
  use strict arg
  return "a MulticastSocket on port" self~localPort

::method sharesPort private unguarded
  return .true

::method group private unguarded
  signal on halt name halted
  use arg group, interface, join, who
  group = group~string; interface = interface~string
  if group == "" then
    raise syntax 88.908 array("group")
  self~checkOpen
  r = self~nGroup(group, interface, join, .Network~lookupLeft)
  loop while r[1] == "LOOKUP"                -- a name's lookup: see "Lookups" in oosockets.cpp
    r = self~nGroup(group, interface, join, r[2])
  end
  if r[1] \== "OK" then self~raiseError(r, group, self~localPort)
  return
halted:
  raise propagate

::method groupOption private unguarded
  signal on halt name halted
  use arg name, value
  self~checkOpen
  r = self~nGroupOption(name, value)
  if r[1] \== "OK" then self~raiseError(r, "", "")
  return
halted:
  raise propagate


/*============================================================================*/
/* DTLSSocket: TLS over UDP                                                   */
/*============================================================================*/

/* new(host, port [, options [, connectTimeout]]): a UDP socket that
   sends to host and port only, and makes the DTLS handshake (DTLS 1.3 or 1.2).
   As for TLSSocket, the server's certificate must be good for host: the
   system decides, unless options (a TLSOptions) trust certificates
   explicitly. connectTimeout, in seconds, bounds the handshake (DTLS sends
   its messages again when they are lost: without a timeout, a server that
   never answers makes new wait for about a minute and then fail).

   s = .DTLSSocket~new("localhost", 4433)
   s~send("hello")                          -- one datagram, encrypted
   d = s~receive                            -- a .Datagram, decrypted
   s~close                                  -- tells the server (close_notify)

   Like a UDPSocket, not a stream: each send is one datagram (up to 16,384
   bytes, 16,383 with DTLS 1.3), which arrives whole or not at all, and in any order. Every error
   is a SYNTAX condition, 48.4: "TLS error: certificate has expired
   (localhost, port 4433)", "TLS error: the peer closed the connection
   (localhost, port 4433)" once the server has closed it.          */

::class DTLSSocket public inherit OptionsByName ReadGate

::method nConnect private external "LIBRARY oosockets dtls_connect"
::method nMore    private external "LIBRARY oosockets dtls_more"
::method nRevocationFetched private external "LIBRARY oosockets dtls_revocation_fetched"
::method nAdopt   private external "LIBRARY oosockets dtls_adopt"
::method nSend    private unguarded external "LIBRARY oosockets dtls_send"
::method nReceive private unguarded external "LIBRARY oosockets dtls_receive"
::method nPeek    private unguarded external "LIBRARY oosockets dtls_peek"
::method nInfo    private unguarded external "LIBRARY oosockets dtls_info"
::method nPeerCertificates private unguarded external "LIBRARY oosockets dtls_peer_certificates"
::method nSessionGood private unguarded external "LIBRARY oosockets dtls_session_good"
::method nResumed private unguarded external "LIBRARY oosockets dtls_resumed"
::method nStapled private unguarded external "LIBRARY oosockets dtls_stapled"
::method nAcceptedIssuers private unguarded external "LIBRARY oosockets dtls_accepted_issuers"
::method nHandshake private unguarded external "LIBRARY oosockets dtls_handshake"
::method nAddress private unguarded external "LIBRARY oosockets dtls_address"
::method nClose   private unguarded external "LIBRARY oosockets dtls_close"
::method nFree    private external "LIBRARY oosockets dtls_free"
::method nOption     private unguarded external "LIBRARY oosockets dtls_option"
::method nBufferSize private unguarded external "LIBRARY oosockets dtls_buffer_size"
::method nHandles    private unguarded external "LIBRARY oosockets dtls_handles"
::method optionWho   private unguarded
  return "DTLSSocket"

/** viaProxy(proxy, host, port [, options [, connectTimeout]]) (class method): a
    DTLSSocket to host and port through a SOCKS5 proxy, as UDPSocket's viaProxy;
    the handshake is made at once, with the host, whose name the certificate
    must have, as new makes it. connectTimeout is for it all. An error is 48.4.
    proxy .nil: new. */
::method viaProxy class unguarded
  signal on halt name halted
  use strict arg proxy, host, port, options = .nil, connectTimeout = .nil
  host = host~string
  call checkHostString host
  port = checkPort(port, "DTLSSocket~viaProxy")
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  timeout = checkTimeout(connectTimeout, "viaProxy", "connectTimeout")
  started = .DateTime~new
  use = proxiesWith(proxy, "UDP", 48.4)
  last = use~items
  if use[1] \== .nil | last > 1 then x = relayHost(host)   -- a proxy knows no more than these
  do i = 1 to last
    left = timeout
    if timeout \== .nil then left = max(0.001, timeout - (.DateTime~new - started)~totalSeconds)
    p = use[i]
    do
      if p == .nil then return self~new(host, port, options, left)
      return self~new(.ProxyRoute~new(p, host, port, left, 48.4, .nil, "UDP"), options)
    catch c = syntax
      goOn = i < last & anotherProxyMay(p, c)
      if timeout \== .nil, timeout - (.DateTime~new - started)~totalSeconds <= 0 then goOn = .false
      if \goOn then raise syntax (c~code) additional (c~additional)
    end
  end
halted:
  raise propagate

::method init
  expose host port closed receiveTimeout sendTimeout accepted peerDers peerChain
  signal on halt name halted
  closed = .false; receiveTimeout = .nil; sendTimeout = .nil; accepted = .false
  localAddress = ""; localPort = 0
  peerDers = .nil; peerChain = .nil
  if arg() == 1, arg(1)~isA(.Pointer) then do  -- from DTLSServerSocket~accept
    accepted = .true
    self~nAdopt(arg(1))
    host = self~remoteAddress; port = self~remotePort
    return
  end
  handle = ""; route = .nil
  if arg(1, "E"), arg(1)~isA(.ProxyRoute) then do   -- from viaProxy
    use strict arg route, options
    host = route~host; port = route~port
    connectTimeout = route~timeLeft
    if connectTimeout \== .nil then connectTimeout = max(0, connectTimeout)
  end
  else if arg(1, "E"), arg(1)~isA(.DTLSAdopted) then do  -- adopt (P13)
    use strict arg adopted, host, options, connectTimeout
    handle = adopted~handle
    if host == .nil then host = ""           -- the peer's address (the native's)
    host = host~string
    port = ""
  end
  else do
    use strict arg host, port, options = .nil, connectTimeout = .nil, localAddress = "", localPort = 0
    host = host~string
    call checkHostString host
    port = checkPort(port, "DTLSSocket~new")
    -- The client's own end, as TCPSocket~new's: "" (or .nil) any address,
    -- 0 (or .nil) a port of the system's choice (Rony's R2).
    localAddress = checkLocalAddress(localAddress)
    localPort = checkLocalPort(localPort)
  end
  if options \== .nil, \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  timeout = checkTimeout(connectTimeout, "DTLSSocket~new", "connectTimeout")
  if timeout == .nil then timeout = -1
  if options == .nil then options = .TLSOptions~new
  where = "(" || host || ", port" port")"
  if handle \== "" then where = "(handle" handle || ")"
  if route \== .nil then where = where~left(where~length - 1)", through" hostAndPort(route~proxy~host, route~proxy~port)")"
  call clientStaples options, where
  if handle == "" then settings = options~settings("DTLS" port)
  else settings = options~settings           -- adopted: its port is not known yet, so it resumes none
  -- The host's lookup, within the timeout, or, without one, within
  -- Network~lookupTimeout: see "Lookups" in oosockets.cpp
  if route \== .nil then do                   -- looked up by now, or the proxy's to look up
    do
      control = .TCPSocket~new(route)
      at = relayAt(control, route)
    catch c = syntax
      closed = .true
      if c~code~left(3) \== "48." then raise syntax (c~code) additional (c~additional)
      raise syntax 48.4 additional (c~additional)
    end
    if timeout >= 0 then timeout = max(0, route~timeLeft)
    r = self~nConnect(host, port, settings, timeout, -1, "", "", 0, -
                      control~nRelay(at, control~boundPort, .false, route~address, port))
  end
  else if timeout >= 0 then do
    r = self~nConnect(host, port, settings, timeout, -1, handle, localAddress, localPort, .nil)
    loop while r[1] == "LOOKUP"
      r = self~nConnect(host, port, settings, r[2], -1, handle, localAddress, localPort, .nil)
    end
  end
  else do
    r = self~nConnect(host, port, settings, -1, .Network~lookupLeft, handle, localAddress, localPort, .nil)
    loop while r[1] == "LOOKUP"
      r = self~nConnect(host, port, settings, -1, r[2], handle, localAddress, localPort, .nil)
    end
  end
  if r[1] == "WRONG" then do
    closed = .true
    raise syntax 88.917 array("handle", "must be a connected UDP socket; found" r[2] "(handle" handle")")
  end
  fetching = .nil                            -- see RevocationFetching
  loop while r[1] == "AGAIN" | r[1] == "REVOCATION"   -- see "HALT" in oosockets.cpp
    if r[1] == "AGAIN" then r = self~nMore(r[2])
    else do
      if fetching == .nil then fetching = .RevocationFetching~new(options~onlineRevocationTimeout)
      f = fetching~round(r[3], r[2])
      self~nRevocationFetched(f[1], f[2])
      r = self~nMore(f[3])
    end
  end
  if r[1] == "OK" then do
    if handle \== "" then do                -- adopted: known by its peer
      if host == "" then host = self~remoteAddress
      port = self~remotePort
    end
    -- TLSOptions~pin, as a TLSSocket's
    if options~pinned(self~nPeerCertificates) then do
      self~nSessionGood
      return
    end
    self~nClose; closed = .true
    raise syntax 48.4 additional (failureItems("certificate is not one of those pinned" where, "", 0, "", "TLS"))
  end
  self~nClose; closed = .true
  if r[1] == "TIMEOUT" then
    raise syntax 48.4 additional (failureItems("timed out" where, "ETIMEDOUT", 0, "", "TLS"))
  raise syntax 48.4 additional (withMore(failureItems(r[2] where, r[3], r[4], r[5], r[6]), r))
halted:
  raise propagate

::method uninit
  self~nFree

/** adopt(handle [, host [, options [, connectTimeout]]]) (class method): a
    DTLSSocket of a connected UDP socket that the program got from elsewhere
    (see UDPSocket~adopt), with the handshake made at once, as new makes it:
    host, the name the server's certificate must have (without it, the
    peer's address). From then on the DTLSSocket has the socket, and
    closes it. A handle that is no socket is a SYNTAX condition, 48.4; a
    socket of another kind, 88.917. */
::method adopt class
  signal on halt name halted
  use strict arg handle, host = .nil, options = .nil, connectTimeout = .nil
  if host \== .nil then do
    call checkHostString host~string
    call checkServerName host~string, "("host~string")"
  end
  return self~new(.DTLSAdopted~new(checkHandle(handle)), host, options, connectTimeout)
halted:
  raise propagate

/** handle: the system's socket, a whole number (a file descriptor; on
    Windows, a SOCKET); .nil once closed. Of a DTLSSocket a server
    accepted, its server's socket, which all its clients share. What is
    written to it directly goes past DTLS, in the clear. */
::method handle unguarded
  signal on halt name halted
  use strict arg
  h = self~nHandles
  if h~items == 0 then return .nil
  return h[1]
halted:
  raise propagate

/** handles: an Array of the system's sockets (see handle). */
::method handles unguarded
  signal on halt name halted
  use strict arg
  return self~nHandles
halted:
  raise propagate

/** send(data): data as one datagram, encrypted, to the peer. On a client
    a DTLSServerSocket accepted, the first send (or receive) waits for its
    handshake to end, at most receiveTimeout; a failed handshake is a
    SYNTAX condition, 48.4, there. */
::method send unguarded
  expose receiveTimeout sendTimeout
  signal on halt name halted
  use strict arg data
  self~checkOpen
  self~handshakeMade                         -- and the checks after it (see fetchRound)
  timeout = receiveTimeout
  if timeout == .nil then timeout = -1
  data = data~string
  limit = -1
  if sendTimeout \== .nil then limit = sendTimeout
  r = self~nSend(data, timeout, limit)
  loop while r[1] == "AGAIN" | r[1] == "FULL"  -- see "HALT" in oosockets.cpp
    if r[1] == "AGAIN" then timeout = r[2]   -- the handshake goes on
    else limit = r[2]                        -- the system's buffer is full
    r = self~nSend(data, timeout, limit)
  end
  if r[1] == "OK" then return
  if r[1] == "FULLTIMEOUT" then
    self~raiseError(.array~of("ERROR", "timed out", "ETIMEDOUT", 0, "", "SOCKET"))
  if r[1] == "TIMEOUT" then
    self~raiseError(.array~of("ERROR", "handshake failed: timed out", "ETIMEDOUT", 0, "", "TLS"))
  self~raiseError(r)
  return
halted:
  raise propagate

/** receive: waits for the next datagram and returns it as a .Datagram.
    With a receiveTimeout that expires, returns .nil. */
::method receive unguarded
  use strict arg
  signal on halt name halted
  return self~take(.false)
halted:
  raise propagate

/** peek: as receive, but the datagram stays: the next receive (or peek)
    returns it again. Waits as receive does; .nil when receiveTimeout
    expires. On a client a DTLSServerSocket accepted, the first peek makes
    the handshake, as the first receive does; once the peer has closed the
    connection, peek raises what receive raises. */
::method peek unguarded
  use strict arg
  signal on halt name halted
  return self~take(.true)
halted:
  raise propagate

-- receive and peek (peek .true): nReceive or nPeek, which wait in slices.
::method take private unguarded
  expose receiveTimeout
  signal on halt name halted
  use arg peek
  self~checkOpen
  self~handshakeMade                         -- and the checks after it (see fetchRound)
  timeout = receiveTimeout
  if timeout == .nil then timeout = -1
  self~enterRead(.context, .false)                     -- see ReadGate
  do
    if peek then r = self~nPeek(timeout)
    else r = self~nReceive(timeout)
    loop while r[1] == "AGAIN"               -- see "HALT" in oosockets.cpp
      if peek then r = self~nPeek(r[2])
      else r = self~nReceive(r[2])
    end
  finally
    self~leaveRead(.context)
  end
  select
    when r[1] == "OK" then return .Datagram~new(r[2], r[3], r[4], self~localAddress)
    when r[1] == "TIMEOUT" then return .nil
    otherwise self~raiseError(r)
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

/** close: tells the peer (close_notify) and closes. */
::method close unguarded
  expose closed
  signal on halt name halted
  use strict arg
  self~keepPeer                 -- peerCertificate still answers once closed
  closed = .true
  self~nClose
  return "READY:"
halted:                         -- closed all the same (nClose twice is harmless)
  closed = .true
  self~nClose
  raise propagate

/** Seconds receive may wait; .nil, the default: as long as it takes. */
::attribute receiveTimeout get unguarded
::attribute receiveTimeout set unguarded
  expose receiveTimeout
  use strict arg value
  receiveTimeout = checkTimeout(value, "DTLSSocket~receiveTimeout=", "value")

/** Seconds send may wait while the system's buffer for what is sent is
    full; .nil, the default: as long as it takes. When they are over, a
    SYNTAX condition, 48.4 "timed out", and the datagram is not sent (see
    UDPSocket~sendTimeout). */
::attribute sendTimeout get unguarded
::attribute sendTimeout set unguarded
  expose sendTimeout
  use strict arg value
  sendTimeout = checkTimeout(value, "DTLSSocket~sendTimeout=", "value")

/** The size in bytes of the system's buffer for the datagrams that arrive
    and are not received yet (SO_RCVBUF), and for what is sent (SO_SNDBUF):
    as UDPSocket's. Only on a DTLSSocket made with new: an accepted one
    shares its DTLSServerSocket's socket, and its sizes are set there (a
    SYNTAX condition, 88.938, says so). 0 on a closed DTLSSocket. */
::attribute receiveBufferSize get unguarded
  signal on halt name halted
  use strict arg
  self~optionsHere("receiveBufferSize")
  r = self~nBufferSize("R", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute receiveBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~optionsHere("receiveBufferSize=")
  bytes = checkBufferSize(value, "DTLSSocket~receiveBufferSize=")
  self~checkOpen
  r = self~nBufferSize("R", bytes)
  if r[1] \== "OK" then self~raiseError(r)
  return
halted:
  raise propagate

::attribute sendBufferSize get unguarded
  signal on halt name halted
  use strict arg
  self~optionsHere("sendBufferSize")
  r = self~nBufferSize("S", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute sendBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~optionsHere("sendBufferSize=")
  bytes = checkBufferSize(value, "DTLSSocket~sendBufferSize=")
  self~checkOpen
  r = self~nBufferSize("S", bytes)
  if r[1] \== "OK" then self~raiseError(r)
  return
halted:
  raise propagate

/** .true: a DTLSSocket is always secure. */
::method secure unguarded
  use strict arg
  return .true

/** resumed: .true if the handshake resumed an earlier session with the peer
    (TLSOptions~resumption), as a TCPSocket's. */
::method resumed unguarded
  use strict arg
  return self~nResumed

/** The protocol in use ("DTLSv1.3", "DTLSv1.2"). On a client a DTLSServerSocket
    accepted, waits for its handshake to end, as peerCertificate does (at
    most receiveTimeout; a failed handshake is a SYNTAX condition, 48.4). */
::method protocol unguarded
  use strict arg
  signal on halt name halted
  self~handshakeMade
  return self~nInfo[2]
halted:
  raise propagate

/** The cipher suite in use ("ECDHE-RSA-AES256-GCM-SHA384"); as protocol. */
::method cipher unguarded
  use strict arg
  signal on halt name halted
  self~handshakeMade
  return self~nInfo[3]
halted:
  raise propagate

/** The application protocol chosen in the handshake (ALPN,
    TLSOptions~protocols), as a TCPSocket's; "" when none was. As
    protocol. */
::method applicationProtocol unguarded
  use strict arg
  signal on halt name halted
  self~handshakeMade
  return self~nInfo[4]
halted:
  raise propagate

/** The name the client asked for in the handshake (SNI), as a TCPSocket's:
    on a client a DTLSServerSocket accepted, the one its certificate was
    chosen for; on a client's, the one it sent (none for an address). As
    protocol. */
::method serverName unguarded
  use strict arg
  signal on halt name halted
  self~handshakeMade
  return self~nInfo[5]
halted:
  raise propagate

/** acceptedIssuers: the authorities the server named when it asked this
    client for a certificate, an array of names in the form of
    Certificate's subject; as a TCPSocket's. Empty on a client a
    DTLSServerSocket accepted. */
::method acceptedIssuers unguarded
  signal on halt name halted
  use strict arg
  return issuerNames(self~nAcceptedIssuers)
halted:
  raise propagate

/** peerCertificate: the certificate the other end presented in the
    handshake, a Certificate: the server's, for a client; the client's, for
    a server that asked for one (TLSOptions~clientCertificate), .nil if it
    presented none. On a client a DTLSServerSocket accepted, waits for its
    handshake to end, as its first send would (at most receiveTimeout; a
    failed handshake is a SYNTAX condition, 48.4). Still there once the
    socket is closed. */
::method peerCertificate unguarded
  use strict arg
  signal on halt name halted
  chain = self~peerChain
  if chain~items == 0 then return .nil
  return chain[1]
halted:
  raise propagate

/** peerCertificates: an array of the certificates the other end presented,
    its own first; as a TCPSocket's. */
::method peerCertificates unguarded
  use strict arg
  signal on halt name halted
  return self~peerChain~copy
halted:
  raise propagate

/** stapledResponse, stapledResponses: as a TCPSocket's (a client that asked
    for stapling: TLSOptions~ocspStapling). */
::method stapledResponse unguarded
  use strict arg
  signal on halt name halted
  all = self~stapledAll
  if all~items == 0 then return .nil
  return all[1]
halted:
  raise propagate

::method stapledResponses unguarded
  use strict arg
  signal on halt name halted
  return self~stapledAll~copy
halted:
  raise propagate

::method stapledAll private unguarded
  expose stapledKept stapledDers stapledIssuers
  signal on halt name halted
  if symbol("stapledKept") == "VAR" then return stapledKept
  chain = self~peerChain
  self~keepPeer
  if symbol("stapledDers") \== "VAR" then return stapledList(self~nStapled, chain)
  stapledKept = stapledList(.array~of("OK", stapledDers, stapledIssuers), chain)
  return stapledKept
halted:
  raise propagate

::method peerChain private unguarded
  expose peerDers peerChain closed receiveTimeout
  signal on halt name halted
  if peerChain \== .nil then return peerChain
  if peerDers == .nil, \closed then do
    self~handshakeMade
    self~keepPeer
  end
  if peerDers == .nil then return .array~new
  peerChain = certificateChain(peerDers)
  return peerChain
halted:
  raise propagate

-- Waits for the handshake of a client a DTLSServerSocket accepted to end,
-- if it has not yet (for peerCertificate, protocol and cipher), at most
-- receiveTimeout; a failed handshake is a SYNTAX condition, as a send's.
::method handshakeMade private unguarded
  expose closed receiveTimeout made
  signal on halt name halted
  if closed then return
  if var("made") then return
  r = self~nPeerCertificates
  if r[1] \== "PENDING" then do
    if r[1] == "OK" then made = .true
    return
  end
  timeout = receiveTimeout
  if timeout == .nil then timeout = -1
  r = self~nHandshake(timeout)
  loop while r[1] == "AGAIN" | r[1] == "REVOCATION"   -- see "HALT" in oosockets.cpp
    if r[1] == "AGAIN" then r = self~nHandshake(r[2])
    else r = self~nHandshake(self~fetchRound(r))       -- see fetchRound
  end
  if r[1] == "TIMEOUT" then
    self~raiseError(.array~of("ERROR", "handshake failed: timed out", "ETIMEDOUT", 0, "", "TLS"))
  if r[1] \== "OK" then self~raiseError(r)
  made = .true
  return
halted:
  raise propagate

-- An accepted client's handshake that answers "REVOCATION" waits for the
-- checks after it (see "Checks after the handshake" in oosockets.cpp), as
-- TCPSocket~fetchRound says; the seconds left of its timeout are returned.
::method fetchRound private unguarded
  expose fetching fetchLimit
  signal on halt name halted
  use arg r
  if var("fetchLimit") == 0 then fetchLimit = 10
  if var("fetching") == 0 then fetching = .RevocationFetching~new(fetchLimit)
  else if fetching == .nil then fetching = .RevocationFetching~new(fetchLimit)
  f = fetching~round(r[3], r[2])
  self~nRevocationFetched(f[1], f[2])
  return f[3]
halted:
  raise propagate

-- DTLSServerSocket~accept: the server's TLSOptions~onlineRevocationTimeout.
::method "fetchLimit=" package unguarded
  expose fetchLimit
  use arg fetchLimit

::method keepPeer private unguarded
  expose peerDers stapledDers stapledIssuers closed
  signal on halt name halted
  if closed | peerDers \== .nil then return
  r = self~nPeerCertificates
  if r[1] == "OK" then do
    peerDers = r[2]
    st = self~nStapled
    stapledDers = st[2]
    stapledIssuers = st[3]
  end
  return
halted:
  raise propagate

::method localAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method localPort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** The peer's address and port. */
::method remoteAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method remotePort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("R")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** host:port, as given or as accepted ("[::1]:4433" for IPv6). */
::method string unguarded
  expose host port
  use strict arg
  return hostAndPort(host, port)

/** readable([timeout [, mode]]): .true when a datagram is waiting to be
    received (or the connection has ended), waiting up to timeout seconds
    (.nil, the default: as long as it takes; 0: no wait). See
    Network~select. */
::method readable unguarded
  signal on halt name halted
  use strict arg timeout = .nil, mode = "R"
  return .Network~selectFor(.array~of(self), timeout, mode, "DTLSSocket~readable")~items > 0
halted:
  raise propagate

-- SocketLoop: see TCPSocket's.
::method closedHere package unguarded
  expose closed
  signal on halt name halted
  return closed
halted:
  raise propagate
::method overNow package unguarded external "LIBRARY oosockets dtls_over"
::method loopReady package unguarded
  signal on halt name halted
  use arg mode
  return self~readyNow(mode)
halted:
  raise propagate

::method readyNow package unguarded
  expose closed
  return closed

::method checkOpen private unguarded
  expose closed host port
  signal on halt name halted
  if closed then
    raise syntax 48.4 additional (failureItems("the DTLS socket is closed (" || host || ", port" port")", "EBADF", 0, "", "SOCKET"))
  return
halted:
  raise propagate

-- 48.4 for a failure: "TLS error:", also when the socket failed (Rony,
-- 29/10/2026); additional[5] says which, "SOCKET" or "TLS".
::method raiseError private unguarded
  expose host port
  signal on halt name halted
  use arg r
  self~checkOpen
  where = "(" || host || ", port" port")"
  raise syntax 48.4 additional (withMore(failureItems(r[2] where, r[3], r[4], r[5], r[6]), r))
halted:
  raise propagate

-- An accepted DTLSSocket has no options of its own (Rony's R10).
::method optionsHere private unguarded
  expose accepted
  use arg how
  if accepted then
    raise syntax 88.938 array(how~strip("T", "="), "an accepted DTLSSocket", "its DTLSServerSocket, whose socket it shares")

/** options (class method): as TCPSocket's, with the values of a new
    DTLSSocket made with new. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("UDP", "IPv4")
  call optionsWithout all, datagramOutside()
  all["SO_ERROR"] = .nil
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = 0
  all["SO_REUSEPORT"] = 0
  all["SO_TYPE"] = "DGRAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

-- option's names that are this class's attributes (OptionsByName).
::method optionOfMine private unguarded
  expose receiveTimeout sendTimeout
  signal on halt name halted
  use arg name, set, value
  select case name
    when "SO_RCVTIMEO" then return optionMilliseconds("DTLSSocket", name, set, receiveTimeout, "receiveTimeout")
    when "SO_SNDTIMEO" then return optionMilliseconds("DTLSSocket", name, set, sendTimeout, "sendTimeout")
    when "SO_REUSEADDR", "SO_REUSEPORT" then return optionReuse("DTLSSocket", name, set, 0)
    when "SO_LINGER" then return optionNoLinger("DTLSSocket", set)
    when "SO_RCVBUF" then if set then do
      self~receiveBufferSize = value
      return self~receiveBufferSize
    end
    when "SO_SNDBUF" then if set then do
      self~sendBufferSize = value
      return self~sendBufferSize
    end
    otherwise nop
  end
  return .nil
halted:
  raise propagate

::method optionAttribute private unguarded
  use arg name
  if name == "SO_RCVBUF" then return "receiveBufferSize"
  if name == "SO_SNDBUF" then return "sendBufferSize"
  return ""

::method optionWhere private unguarded
  expose host port
  return "(" || host || ", port" port")"


/*============================================================================*/
/* DTLSServerSocket: a UDP port whose clients speak DTLS                      */
/*============================================================================*/

/* new(port, options [, address]): a DTLS server on a UDP port. options: a
   TLSOptions with the server's certificate (certificate(file
   [, password])). accept waits for a client and returns its DTLSSocket;
   one socket (one port) serves every client, each told apart by its
   address and port. A client is first sent a cookie it must send back, so
   that a forged address costs the server nothing; accept returns it then,
   and its handshake ends on its first receive or send, in the activity
   that serves it, as TLSServerSocket's (Rony, 29/10/2026). A client that
   fails the handshake (or never finishes it) makes that receive or send
   raise a SYNTAX condition, 48.4 ("TLS error: handshake failed: ...");
   the server goes on.

   srv = .DTLSServerSocket~new(4433, .TLSOptions~new~~certificate("server.p12", "secret"))
   c = srv~accept                           -- a .DTLSSocket
   d = c~receive
   c~send(d~data~upper)                     -- the answer, to that client */

::class DTLSServerSocket public inherit OptionsByName ReadGate

::method nListen  private external "LIBRARY oosockets dtls_listen"
::method nAccept  private unguarded external "LIBRARY oosockets dtls_accept"
::method nAddress private unguarded external "LIBRARY oosockets dtls_address"
::method nClose   private unguarded external "LIBRARY oosockets dtls_close"
::method nFree    private external "LIBRARY oosockets dtls_free"
::method nOption     private unguarded external "LIBRARY oosockets dtls_option"
::method nBufferSize private unguarded external "LIBRARY oosockets dtls_buffer_size"
::method nRenew      private external "LIBRARY oosockets dtls_server_renew"
::method nHandles    private unguarded external "LIBRARY oosockets dtls_handles"
::method optionWho   private unguarded
  return "DTLSServerSocket"

::method init
  expose port closed acceptTimeout options version
  signal on halt name halted
  handle = ""
  if arg(1, "E"), arg(1)~isA(.DTLSAdopted) then do  -- adopt (P13)
    use strict arg adopted, options
    handle = adopted~handle
    port = 0; address = ""
    settings = serverSettings(options, "DTLSServerSocket~adopt", "DTLS server")
  end
  else do
    use strict arg port, options, address = ""
    port = port~string; address = address~string
    if \port~dataType("W") then
      raise syntax 88.903 array("port", port)
    if port < 0 | port > 65535 then
      raise syntax 88.907 array("port", 0, 65535, port)
    settings = serverSettings(options, "DTLSServerSocket~new", "DTLS server")
    port = port + 0
  end
  closed = .false; acceptTimeout = .nil
  version = options~version
  r = self~nListen(port, address, settings, .Network~lookupLeft, handle)
  loop while r[1] == "LOOKUP"                -- a name's lookup: see "Lookups" in oosockets.cpp
    r = self~nListen(port, address, settings, r[2], handle)
  end
  if r[1] == "WRONG" then do
    closed = .true
    raise syntax 88.917 array("handle", "must be a UDP socket that is not connected; found" r[2] "(handle" handle")")
  end
  if r[1] \== "OK", handle \== "" then do
    closed = .true
    raise syntax 48.4 additional (failureItems(r[2] "(handle" handle")", r[3], r[4], r[5], r[6]))
  end
  if r[1] \== "OK" then do
    where = "port" port
    if address \== "" then where = address || "," where
    if r[1] == "TIMEOUT" then               -- Network~lookupTimeout
      raise syntax 48.4 additional (failureItems("timed out (" || where || ")", "ETIMEDOUT", 0, "", "SOCKET"))
    raise syntax 48.4 additional (failureItems(r[2] "(" || where || ")", r[3], r[4], r[5], r[6]))
  end
  if port == 0 then port = self~localPort
  return
halted:
  raise propagate

::method uninit
  self~nFree

/** adopt(handle, options) (class method): a DTLSServerSocket of a UDP
    socket that is not connected, that the program got from elsewhere
    (inetd, systemd's socket activation, another library): its handle, a
    whole number; options, a TLSOptions with the server's certificate, as
    for new. From then on the DTLSServerSocket has it, and closes it. A
    handle that is no socket is a SYNTAX condition, 48.4; a socket of
    another kind, 88.917. */
::method adopt class
  signal on halt name halted
  use strict arg handle, options
  return self~new(.DTLSAdopted~new(checkHandle(handle)), options)
halted:
  raise propagate

/** handle: the system's socket the server receives on, a whole number;
    .nil once closed. On a name with several addresses, or on every address
    on NetBSD, macOS, FreeBSD, DragonFly, Solaris and illumos, the first
    one's: see handles. */
::method handle unguarded
  signal on halt name halted
  use strict arg
  h = self~nHandles
  if h~items == 0 then return .nil
  return h[1]
halted:
  raise propagate

/** handles: an Array of the system's sockets the server receives on. */
::method handles unguarded
  signal on halt name halted
  use strict arg
  return self~nHandles
halted:
  raise propagate

/** accept: waits for a client (one that has sent the cookie back) and
    returns its .DTLSSocket; its handshake ends on its first receive or
    send. With an acceptTimeout that expires, returns .nil. While it
    waits, the responses it staples (TLSOptions~certificate's "fetch") are
    fetched again when they are due, for the clients from then on. */
::method accept unguarded
  expose port closed acceptTimeout options
  use strict arg
  signal on halt name halted
  if closed then
    raise syntax 48.4 additional (failureItems("the DTLS server socket is closed (port" port")", "EBADF", 0, "", "SOCKET"))
  options~stapleTick
  self~renew
  timeout = acceptTimeout
  if timeout == .nil then timeout = -1
  self~enterRead(.context)                             -- one accept at a time: see ReadGate
  do
    r = self~nAccept(timeout)
    loop while r[1] == "AGAIN"               -- see "HALT" in oosockets.cpp
      options~stapleTick                     -- as TLSServerSocket~acceptWaiting
      self~renew
      r = self~nAccept(r[2])
    end
  finally
    self~leaveRead(.context)
  end
  select
    when r[1] == "OK" then do
      c = .DTLSSocket~new(r[2])
      c~fetchLimit = options~onlineRevocationTimeout   -- see DTLSSocket~fetchRound
      return c
    end
    when r[1] == "TIMEOUT" then return .nil
    when closed then
      raise syntax 48.4 additional (failureItems("the DTLS server socket is closed (port" port")", "EBADF", 0, "", "SOCKET"))
    otherwise
      raise syntax 48.4 additional (failureItems(r[2] "(accepting on port" port")", r[3], r[4], r[5], r[6]))
  end
  return
halted:
  self~leaveRead(.context)
  raise propagate

-- The server's context made again when its TLSOptions' files have changed
-- (see TLSOptions), or a response to staple has been fetched, for the
-- clients from then on.
::method renew private
  expose options version closed
  signal on halt name halted
  if closed then return
  v = options~version
  if v == version then return
  r = self~nRenew(options~settings("DTLS server"))
  if r[1] == "OK" then version = v
  return
halted:
  raise propagate

/** close: stops the server; the connections it accepted end with it. */
::method close unguarded
  expose closed
  signal on halt name halted
  use strict arg
  closed = .true
  self~nClose
  return "READY:"
halted:                         -- closed all the same (nClose twice is harmless)
  closed = .true
  self~nClose
  raise propagate

/** readable([timeout]): .true when a client is waiting to be accepted,
    waiting for one up to timeout seconds (.nil, the default: as long as
    it takes; 0: no wait). See Network~select. */
::method readable unguarded
  signal on halt name halted
  use strict arg timeout = .nil, mode = "R"
  return .Network~selectFor(.array~of(self), timeout, mode, "DTLSServerSocket~readable")~items > 0
halted:
  raise propagate

-- SocketLoop: see TCPSocket's.
::method closedHere package unguarded
  expose closed
  signal on halt name halted
  return closed
halted:
  raise propagate
::method overNow package unguarded
  signal on halt name halted
  return .false
halted:
  raise propagate
::method loopReady package unguarded
  signal on halt name halted
  use arg mode
  return self~readyNow(mode)
halted:
  raise propagate

::method readyNow package unguarded
  expose closed
  return closed

::method localAddress unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[2]
  return ""
halted:
  raise propagate

::method localPort unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("L")
  if r[1] == "OK" then return r[3]
  return 0
halted:
  raise propagate

/** localAddresses: an Array of the addresses the server receives on,
    localAddress's first: one, unless the server was made with a name that
    has several ("localhost": ::1 and 127.0.0.1). Empty once closed. */
::method localAddresses unguarded
  signal on halt name halted
  use strict arg
  r = self~nAddress("A")
  if r[1] == "OK" then return r[2]
  return .array~new
halted:
  raise propagate

/** Seconds accept may wait; .nil, the default: as long as it takes. */
::attribute acceptTimeout get unguarded
::attribute acceptTimeout set unguarded
  expose acceptTimeout
  use strict arg value
  acceptTimeout = checkTimeout(value, "DTLSServerSocket~acceptTimeout=", "value")

/** The size in bytes of the system's buffers of the server's socket, for
    the datagrams that arrive and are not read yet (SO_RCVBUF), and for what
    is sent (SO_SNDBUF). One socket serves every client: the sizes, as
    option's settings, hold for all its connections. On a busy server the
    receiving buffer is what decides how many datagrams can wait before the
    system drops what comes. 0 on a closed server. */
::attribute receiveBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("R", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute receiveBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~bufferSize("R", checkBufferSize(value, "DTLSServerSocket~receiveBufferSize="))
  return
halted:
  raise propagate

::attribute sendBufferSize get unguarded
  signal on halt name halted
  use strict arg
  r = self~nBufferSize("S", -1)
  if r[1] == "OK" then return r[2]
  return 0
halted:
  raise propagate
::attribute sendBufferSize set unguarded
  signal on halt name halted
  use strict arg value
  self~bufferSize("S", checkBufferSize(value, "DTLSServerSocket~sendBufferSize="))
  return
halted:
  raise propagate

::method bufferSize private unguarded
  expose port closed
  signal on halt name halted
  use arg which, bytes
  if closed then
    raise syntax 48.4 additional (failureItems("the DTLS server socket is closed (port" port")", "EBADF", 0, "", "SOCKET"))
  r = self~nBufferSize(which, bytes)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems(r[2] "(port" port")", r[3], r[4], r[5], r[6]))
  return
halted:
  raise propagate

/** options (class method): as TCPSocket's, with the values of a new
    DTLSServerSocket made without an address. */
::method options class
  signal on halt name halted
  use strict arg
  all = self~nOptions("UDP", "IPv6")
  call optionsWithout all, datagramOutside()
  all["SO_ERROR"] = .nil
  all["SO_RCVTIMEO"] = 0
  all["SO_SNDTIMEO"] = 0
  all["SO_REUSEADDR"] = 0
  all["SO_REUSEPORT"] = 0
  all["SO_TYPE"] = "DGRAM"
  return all
halted:
  raise propagate

::method nOptions class private external "LIBRARY oosockets socket_options"

-- option's names that are this class's attributes (OptionsByName).
::method optionOfMine private unguarded
  expose acceptTimeout
  signal on halt name halted
  use arg name, set, value
  select case name
    when "SO_RCVTIMEO" then return optionMilliseconds("DTLSServerSocket", name, set, acceptTimeout, "acceptTimeout")
    when "SO_SNDTIMEO" then return optionMilliseconds("DTLSServerSocket", name, set, .nil, "")
    when "SO_REUSEADDR", "SO_REUSEPORT" then return optionReuse("DTLSServerSocket", name, set, 0)
    when "SO_LINGER" then return optionNoLinger("DTLSServerSocket", set)
    when "SO_RCVBUF" then if set then do
      self~receiveBufferSize = value
      return self~receiveBufferSize
    end
    when "SO_SNDBUF" then if set then do
      self~sendBufferSize = value
      return self~sendBufferSize
    end
    otherwise nop
  end
  return .nil
halted:
  raise propagate

::method optionAttribute private unguarded
  use arg name
  if name == "SO_RCVBUF" then return "receiveBufferSize"
  if name == "SO_SNDBUF" then return "sendBufferSize"
  return ""

::method optionWhere private unguarded
  expose port
  return "(port" port")"

::method string unguarded
  expose port
  use strict arg
  return "a DTLSServerSocket on port" port


/*============================================================================*/
/* Network: lookups, this machine's interfaces, and waiting on several        */
/* sockets of any of the classes                                              */
/*============================================================================*/

/* Only class methods. A failure is SYNTAX 48.3 ("Socket error: ...").
   All of them unguarded: a lookup, or a select, that waits in one activity
   must not make another activity wait (nor a socket's method, which asks
   for lookupTimeout).                                                      */
::class Network public

::method nResolve  class private unguarded external "LIBRARY oosockets socket_resolve"
::method nHostName class private unguarded external "LIBRARY oosockets socket_hostname"
::method nCanonicalName class private unguarded external "LIBRARY oosockets socket_canonname"
::method nSystemProxy class private unguarded external "LIBRARY oosockets network_system_proxy"
::method nToASCII   class package unguarded external "LIBRARY oosockets network_to_ascii"
::method nToUnicode class private unguarded external "LIBRARY oosockets network_to_unicode"
::method nInterfaces class private unguarded external "LIBRARY oosockets socket_interfaces"
::method nLocalAddresses class private unguarded external "LIBRARY oosockets socket_local_addresses"
::method nLocalHostName class private unguarded external "LIBRARY oosockets socket_local_host_name"

-- The class's own state: the limit of the lookups without a timeout of
-- their own, and the name servers lookup asks, .nil the system's.
::method activate class
  expose limit servers proxyDiscovery proxyBasic proxyLogon proxyService proxyProtection proxyComputedNames scripts idle slow
  limit = .nil; servers = .nil; proxyDiscovery = .true; proxyBasic = .true; proxyLogon = "KERBEROS"; proxyService = .nil
  proxyProtection = "NONE"; proxyComputedNames = .false
  scripts = .stringTable~new                 -- the proxy scripts fetched: see proxyScript
  idle = .queue~new                          -- ... read by pac.cls, and free: see scriptAnswer
  slow = .stringTable~new                    -- ... and what is known not to work: see scriptProxies

/** lookupTimeout (P21): the seconds a lookup of a name may take when it has
    no timeout of its own; .nil, the default: as long as the system's
    resolver takes. It is the limit of resolve, hostName, canonicalName and
    lookup called without a timeout, of the lookup of a TCPSocket's or a
    DTLSSocket's host made without a connectTimeout (with one, that covers
    the lookup), and of the names every other method takes: a server's or a
    UDP socket's address, UDPSocket's send and connect, a multicast group.
    When it runs out: 48.3 (48.4 from a TLS or DTLS class) "timed out". */
::attribute lookupTimeout get class unguarded
  expose limit
  use strict arg
  return limit

::attribute lookupTimeout set class unguarded
  expose limit
  use strict arg value
  limit = checkTimeout(value, "Network~lookupTimeout=", "value")

-- lookupTimeout for the native methods: the seconds, -1 for none.
::method lookupLeft class package unguarded
  expose limit
  if limit == .nil then return -1
  return limit

/** resolve(host [, timeout]): the addresses of a host, as strings, IPv6
    and IPv4. A name that does not resolve is a SYNTAX condition, 48.3.
    timeout (P21): the seconds the lookup may take (.nil, the default:
    lookupTimeout's, and without it as long as the system's resolver
    takes); when they run out, 48.3 "timed out". A HALT ends the wait at
    once, as any other of the package's. */
::method resolve class unguarded
  signal on halt name halted
  use strict arg host, timeout = .nil
  host = host~string
  if host == "" then raise syntax 88.908 array("host")
  left = lookupTimeout(timeout, "Network~resolve")
  r = self~nResolve(host, left)
  loop while r[1] == "LOOKUP"                -- see "Lookups" in oosockets.cpp
    r = self~nResolve(host, r[2])
  end
  if r[1] == "OK" then return r[2]
  self~raiseLookup(r, host)
halted:
  raise propagate

/** hostName(address [, timeout]) (P10): the name of an address, by a
    reverse lookup (8.8.8.8: dns.google); the address itself if it has
    none, as Java's getCanonicalHostName. Not an IP address: 88.917. A
    lookup that fails otherwise: 48.3, as resolve; timeout as resolve's. */
::method hostName class unguarded
  signal on halt name halted
  use strict arg address, timeout = .nil
  address = address~string
  if address == "" then raise syntax 88.908 array("address")
  left = lookupTimeout(timeout, "Network~hostName")
  r = self~nHostName(address, left)
  loop while r[1] == "LOOKUP"                -- see "Lookups" in oosockets.cpp
    r = self~nHostName(address, r[2])
  end
  if r[1] == "OK" then return r[2]
  if r[1] == "BADADDRESS" then
    raise syntax 88.917 array("address", "must be an IPv4 or IPv6 address; found" address)
  self~raiseLookup(r, address)
halted:
  raise propagate

/** canonicalName(host [, timeout]) (P10): the host's canonical name, as
    the system's resolver gives it (the name a CNAME points to; for a name
    in the hosts file, the first name of its line). A name that does not
    resolve: 48.3, as resolve; timeout as resolve's. */
::method canonicalName class unguarded
  signal on halt name halted
  use strict arg host, timeout = .nil
  host = host~string
  if host == "" then raise syntax 88.908 array("host")
  left = lookupTimeout(timeout, "Network~canonicalName")
  r = self~nCanonicalName(host, left)
  loop while r[1] == "LOOKUP"                -- see "Lookups" in oosockets.cpp
    r = self~nCanonicalName(host, r[2])
  end
  if r[1] == "OK" then return r[2]
  self~raiseLookup(r, host)
halted:
  raise propagate

/** isReachable(host [, timeout]) (P12; Rony, 18/12/2026): .true as soon as
    one of the host's addresses answers an ICMP echo, as ping's; .false when
    none has in timeout seconds (5 if it is not given, or .nil), the lookup
    included: no answer, which is not "switched off", since many firewalls
    drop echoes. All the addresses are asked at once, once a second. Where
    the program may not send an echo, the system's own ping does; where
    there is none that can, a TCP connection to port 7 is tried, and only its
    answer counts (connected or refused: .true), if nobody's address, asked
    too, stays silent; otherwise 48.3 "cannot send an echo here". An unknown
    host: 48.3, as resolve. */
::method isReachable class unguarded
  signal on halt name halted
  use strict arg host, timeout = 5
  if timeout == .nil then timeout = 5
  timeout = checkTimeAbove0(timeout, "timeout")
  numeric digits 20
  started = .DateTime~new~fullDate
  echoes = .Echoes~new
  addresses = self~resolve(host, timeout)
  left = timeout - (.DateTime~new~fullDate - started) / 1000000
  r = echoes~nStart(addresses, min(timeout, max(left, 0.001)))
  if r[1] \== "OK" then self~raiseLookup(r, host)
  do until r[1] \== "AGAIN"
    r = echoes~nWait
  end
  echoes~nEnd
  if r[1] == "ERROR" then self~raiseLookup(r, host)
  return r[1] == "YES"
halted:
  if var("echoes") then echoes~nEnd
  raise propagate

::method nDnsSetup class private unguarded external "LIBRARY oosockets network_dns_setup"

/** nameServers: an Array of the name servers lookup asks, in the order it
    asks them, each "address", or "address port" when the port is not 53:
    those set here or, when none are, the system's (Unix: /etc/resolv.conf;
    Windows: those of the interfaces that are up). Set to an Array (any
    collection) of such items, lookup asks those instead, as dig @server
    does: the server of a VPN, 1.1.1.1; set to .nil, the system's again.
    Only lookup uses them: resolve, hostName and canonicalName ask the
    system's resolver. */
::attribute nameServers get class unguarded
  expose servers
  signal on halt name halted
  use strict arg
  if servers \== .nil then return servers~copy
  return self~dnsSetup("the name servers")[1]
halted:
  raise propagate

::attribute nameServers set class unguarded
  expose servers
  signal on halt name halted
  use strict arg value
  if value == .nil then do
    servers = .nil
    return
  end
  if \value~isA(.Collection) then
    raise syntax 88.917 array("nameServers", "must be .nil or an Array of name servers; found" value)
  list = .array~new
  items = itemsOf(value)
  if items~items == 0 then
    raise syntax 88.917 array("nameServers", "must not be an empty collection")
  do i = 1 to items~items
    item = items[i]
    if \item~isA(.String) then
      raise syntax 88.917 array("nameServers", "item" i 'must be "address" or "address port"; found' item)
    parse var item address port rest
    good = rest == "" & (ipv4Bytes(address) \== .nil | ipv6Bytes(address) \== .nil)
    if good, port \== "" then do
      good = port~verify("0123456789") == 0 & port~length <= 5
      if good then good = port >= 1 & port <= 65535
    end
    if \good then
      raise syntax 88.917 array("nameServers", "item" i 'must be "address" or "address port"; found' item)
    if port == "" | port == 53 then list~append(address)
    else list~append(address (port + 0))
  end
  servers = list
  return
halted:
  raise propagate

/** nameServerTimeout: the seconds lookup waits for a name server's answer,
    each time it asks one: those set here (a number above 0) or, when none
    are, the system's (Unix: resolv.conf's timeout option, 1 to 30; 5
    without it). Set to .nil, the system's again. As resolv.conf's
    timeout, it applies to every server, in every round (see
    nameServerAttempts); a lookup's timeout, or lookupTimeout, still limits
    the whole lookup. */
::attribute nameServerTimeout get class unguarded
  signal on halt name halted
  use strict arg
  return self~dnsSetup("the name servers")[2]
halted:
  raise propagate

::attribute nameServerTimeout set class unguarded
  expose serverTimeout
  signal on halt name halted
  use strict arg value
  if value \== .nil then value = checkTimeAbove0(value, "nameServerTimeout")
  serverTimeout = value
  return
halted:
  raise propagate

/** nameServerAttempts: the rounds lookup makes of its name servers, each
    asked once a round, before it gives up: those set here (a whole number,
    1 or more) or, when none are, the system's (Unix: resolv.conf's
    attempts option, 1 to 5; 2 without it). Set to .nil, the system's
    again. */
::attribute nameServerAttempts get class unguarded
  signal on halt name halted
  use strict arg
  return self~dnsSetup("the name servers")[3]
halted:
  raise propagate

::attribute nameServerAttempts set class unguarded
  expose serverAttempts
  signal on halt name halted
  use strict arg value
  if value \== .nil then do
    if \value~isA(.String) | \value~dataType("W") then
      raise syntax 88.905 array("nameServerAttempts", value)
    if value < 1 | value > 100 then
      raise syntax 88.907 array("nameServerAttempts", 1, 100, value)
    value = value + 0
  end
  serverAttempts = value
  return
halted:
  raise propagate

-- Where lookup asks, and how: .array~of(servers, seconds for each try,
-- rounds, the question's id). The servers: nameServers', if set; else
-- Windows' (from the system); or resolv.conf's, with its options. (The
-- tests set nameServers: no switch of the environment, Rony's F1.)
::method dnsSetup class private unguarded
  expose servers serverTimeout serverAttempts
  signal on halt name halted
  use arg name
  r = self~nDnsSetup
  if r[1] \== "OK" then self~raiseLookup(r, name)
  id = r[2]~d2c(2)
  per = 5; rounds = 2
  found = .nil
  if r[3]~items > 0 then found = r[3]
  else do
    conf = resolvConf()
    found = conf[1]; per = conf[2]; rounds = conf[3]
  end
  if servers \== .nil then found = servers~copy
  if var("serverTimeout"), serverTimeout \== .nil then per = serverTimeout
  if var("serverAttempts"), serverAttempts \== .nil then rounds = serverAttempts
  return .array~of(found, per, rounds, id)
halted:
  raise propagate

/** lookup(name, type [, timeout]) (P21): the DNS records of name of a type,
    "A", "AAAA", "CNAME", "MX", "NS", "PTR", "SRV" or "TXT", as an Array of
    .DNSRecord in the order of the answer; empty when the name has none of
    that type. The type may also be its number, 1 to 65535 (not 41, 251,
    252 or 255, which are not records to ask for): one of the eight is as
    its name, and any other ("SOA" is 6, "CAA" 257) gives records whose
    type is "TYPE" and the number and whose data is RFC 3597's generic
    form, "\# 4 C0000201", with the bytes in rdata. For "PTR" the name may
    be an address (192.0.2.1 asks for 1.2.0.192.in-addr.arpa). A name with
    characters that are not ASCII is converted, as a host's (toASCII); to
    ask for the bytes themselves, write them as "\DDD". But what comes
    before a "_service._tcp" (or "._udp") pair is the name of an instance of
    the service (DNS service discovery, RFC 6763), and is asked for as it
    is, in UTF-8: "Büro Drucker._ipp._tcp.local". The name
    servers are nameServers', asked one after the other, over UDP (TCP when
    the answer does not fit), as often and for as long as
    nameServerAttempts and nameServerTimeout say (by default resolv.conf's
    options: 5 seconds and 2 rounds without them). A name that does not
    exist: 48.3 "name not found"; when every server fails, the last one's
    error; timeout as resolve's. */
::method lookup class unguarded
  signal on halt name halted
  use strict arg name, type, timeout = .nil
  name = name~string
  type = type~string~upper
  if name == "" then raise syntax 88.908 array("name")
  code = dnsTypes()[type]
  if code == .nil then do
    if type == "" | type~verify("0123456789") > 0 then
      raise syntax 88.916 array("type", '"A", "AAAA", "CNAME", "MX", "NS", "PTR", "SRV", "TXT" or the number of a type', type)
    if type~length > 5 then raise syntax 88.907 array("type", 1, 65535, type)
    if type < 1 | type > 65535 then raise syntax 88.907 array("type", 1, 65535, type)
    code = type + 0
    if code == 41 | code == 251 | code == 252 | code == 255 then
      raise syntax 88.917 array("type", "must not be 41 (OPT), 251 (IXFR), 252 (AXFR) or 255 (ANY); found" type)
    type = dnsTypeName(code)
  end
  left = lookupTimeout(timeout, "Network~lookup")
  qname = name
  if type == "PTR" then do
    reverse = reverseName(name)
    if reverse \== .nil then qname = reverse
  end
  -- "Büro Drucker._ipp._tcp.local": the instance's name is its UTF-8 bytes
  at = dnsServiceAt(qname)
  instance = qname~left(at - 1)
  if shownBytes(instance) \== instance then
    raise syntax 88.917 array("name", "must be a domain name: it is not in UTF-8; found" shownBytes(name))
  ascii = self~nToASCII(qname~substr(at))
  if ascii[1] \== "OK" then
    raise syntax 88.917 array("name", "must be a domain name:" ascii[2]"; found" shownBytes(name))
  encoded = dnsEncode(instance || ascii[2])
  if encoded == .nil then
    raise syntax 88.917 array("name", "must be a domain name; found" name)
  setup = self~dnsSetup(name)
  servers = setup[1]; per = setup[2]; rounds = setup[3]; id = setup[4]
  started = .DateTime~new
  last = .nil                                -- the last server's failure
  edns = .true
  do round = 1 to rounds
    do s = 1 to servers~items
      parse value servers[s] with host port .
      if port == "" then port = 53
      wait = per
      if left >= 0 then do
        rest = left - (.DateTime~new - started)~totalSeconds
        if rest <= 0 then leave round
        wait = min(per, rest)
      end
      a = dnsAsk(host, port, dnsQuery(id, encoded, code, edns), code, wait)
      if a[1] == "FORMERR", edns then do     -- a server that does not know EDNS
        edns = .false
        a = dnsAsk(host, port, dnsQuery(id, encoded, code, edns), code, wait)
      end
      select
        when a[1] == "OK" then return a[2]
        when a[1] == "NXDOMAIN" then
          raise syntax 48.3 additional (failureItems("name not found ("name")", "NXDOMAIN", 3, "", "DNS"))
        otherwise last = a
      end
    end
  end
  if left >= 0, (.DateTime~new - started)~totalSeconds >= left then last = .nil
  if last == .nil then last = .array~of("TIMEOUT")
  if last[1] == "TIMEOUT" then
    raise syntax 48.3 additional (failureItems("timed out ("name")", "ETIMEDOUT", 0, "", "SOCKET"))
  if last[1] == "ERROR" then                -- the socket's own, which says the server
    raise syntax 48.3 additional (failureItems(last[2], last[3], last[4], last[5], last[6]))
  raise syntax 48.3 additional (failureItems(dnsErrorText(last[1]) "("name")", last[1], last[2], "", "DNS"))
halted:
  raise propagate

/** toASCII(name) (R3): the form of a host name that the DNS, SNI and
    certificates have: a name with characters that are not ASCII, in
    UTF-8, converted by Unicode's UTS #46 to lowercase and "xn--" labels
    ("xn--mller-kva.example"); any other as it is, not checked. Every
    method that takes a host name converts it so; this is for a program
    that needs the name itself. A name that has no such form: 88.917,
    which says why. */
::method toASCII class unguarded
  signal on halt name halted
  use strict arg name
  name = name~string
  if name == "" then raise syntax 88.908 array("name")
  r = self~nToASCII(name)
  if r[1] == "OK" then return r[2]
  raise syntax 88.917 array("name", "must be a host name:" r[2]"; found" shownBytes(name))
halted:
  raise propagate

/** toUnicode(name) (R3): a host name to show to people: its "xn--" labels
    as the characters they stand for, in UTF-8. A name that has none, or
    that has one that is not valid, is returned as it is. */
::method toUnicode class unguarded
  signal on halt name halted
  use strict arg name
  return self~nToUnicode(name~string)
halted:
  raise propagate

/** localHostName (P11): this machine's name, as the system has it
    (gethostname). */
::method localHostName class unguarded
  signal on halt name halted
  use strict arg
  r = self~nLocalHostName
  if r[1] == "OK" then return r[2]
  self~raiseLookup(r, "this machine's name")
  return
halted:
  raise propagate

/** localAddresses (P11): an Array of the addresses of this machine's
    interfaces that are up, IPv4 and IPv6, those of loopback interfaces
    last; an IPv6 link-local address with its zone ("fe80::1%eth0"). */
::method localAddresses class unguarded
  signal on halt name halted
  use strict arg
  r = self~nLocalAddresses
  if r[1] == "OK" then return r[2]
  self~raiseLookup(r, "this machine's addresses")
  return
halted:
  raise propagate

/** proxyBasic (class attribute): .true (the default), viaProxy may give an
    http:// proxy that asks for it the password as Basic, in clear, when it
    offers no Digest; .false, never: it fails then (Rony, 22/12/2026; curl's
    --proxy-digest). An https:// proxy gets it over TLS, whatever this says.
    SOCKS5 has the password in clear only: .false, it is not offered. */
::attribute proxyBasic get class unguarded
::attribute proxyBasic set class unguarded
  expose proxyBasic
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("proxyBasic", value)
  proxyBasic = value

/** proxyLogon (class attribute): whether viaProxy may present the user who is
    logged on to a proxy that asks for one, when the proxy's URL names none:
    "KERBEROS" (the default), only by Kerberos, whose tickets are good for that
    proxy alone; "ALL", also by NTLM (Windows), as the browsers do: whoever
    receives NTLM's answer can try passwords against it, or pass it on to
    another server; "NONE", never. A user and a password in the URL need no
    permission. (Rony, 22/12/2026.) */
::attribute proxyLogon get class unguarded
::attribute proxyLogon set class unguarded
  expose proxyLogon
  use strict arg value
  v = value~string~upper
  if wordPos(v, "KERBEROS ALL NONE") == 0 | v~words \== 1 then
    raise syntax 88.916 array("proxyLogon", '"KERBEROS", "ALL", "NONE"', value)
  proxyLogon = v

/** proxyService (class attribute): the first part of the name that Kerberos
    has for the proxies ("HTTP" in "HTTP/proxy.example.com"): .nil (the
    default), "HTTP" for an HTTP proxy, and for a SOCKS5 one "rcmd" or, if
    Kerberos knows none, "socks"; or a name, for both. (Rony, 24/12/2026.) */
::attribute proxyService get class unguarded
::attribute proxyService set class unguarded
  expose proxyService
  use strict arg value
  if value \== .nil then do
    value = value~string
    if value == "" | value~length > 255 | value~verify(xrange("a", "z") || xrange("A", "Z") || "0123456789-_.") > 0 then
      raise syntax 88.917 array("proxyService", "must be .nil or a service's name, of letters, digits, -, _ and .; found" urlVisible(value))
  end
  proxyService = value

/** proxyProtection (class attribute): what viaProxy asks of the way to a
    proxy: "NONE" (the default), nothing; "SIGNED", that nobody on it can
    change what goes: SOCKS5 with Kerberos, or https://; "ENCIPHERED", that
    nobody can read it either: SOCKS5 with Kerberos enciphered, or https://.
    A proxy that gives less is not used, and nothing of the program's is sent
    to it. A direct connection (.nil) has no such way. (Rony, 26/12/2026.) */
::attribute proxyProtection get class unguarded
::attribute proxyProtection set class unguarded
  expose proxyProtection
  use strict arg value
  v = value~string~upper
  if wordPos(v, "NONE SIGNED ENCIPHERED") == 0 | v~words \== 1 then
    raise syntax 88.916 array("proxyProtection", '"NONE", "SIGNED", "ENCIPHERED"', value)
  proxyProtection = v

/** proxyDiscovery (class attribute): .true (the default), proxyFor lets the
    system ask the network which proxy to use, where the system's settings say
    so (WPAD); .false, never. */
::attribute proxyDiscovery get class unguarded
::attribute proxyDiscovery set class unguarded
  expose proxyDiscovery
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("proxyDiscovery", value)
  proxyDiscovery = value

/** proxyComputedNames (class attribute): the names that a proxy script that
    ooSockets runs itself (see proxyFor) may look up: .false (the default), the
    target's host and those written in the script; .true, those that it makes
    too ("dnsResolve(host + '.example')"), with which a script could tell
    somebody which hosts are asked for. (Tom Dyer's rule; Rony, 26/12/2026.) */
::attribute proxyComputedNames get class unguarded
::attribute proxyComputedNames set class unguarded
  expose proxyComputedNames
  use strict arg value
  if value \== .true & value \== .false then
    raise syntax 88.927 array("proxyComputedNames", value)
  proxyComputedNames = value

/** proxyFor(target [, timeout]) (P19, R11): the proxy that this machine's
    settings give for a connection to target, a host or a URL: a URL, for
    viaProxy, or .nil, none. The settings are, first, the environment variables
    that most programs know: http_proxy for a URL with the scheme http or ws,
    ftp_proxy for ftp and ftps, https_proxy for any other, for a host, and for
    FTP without its own; if it is not set, all_proxy; and
    no_proxy, the hosts to connect to directly. In lowercase or in capitals, in
    this order. If none of them gives a proxy, the system's own settings, on
    Windows and macOS, and the desktop's elsewhere: GNOME's and KDE's (what
    XDG_CURRENT_DESKTOP says). This machine itself has never a proxy. What is
    not a proxy's URL: 48.3.
    The system's settings may have a script to fetch: timeout, the seconds that
    it may take (.nil, the default: lookupTimeout's, or 10); if it cannot be
    fetched, it is as if there were none; 0 is refused. Windows and macOS fetch
    it and run it themselves; elsewhere ooSockets does, with pac.cls, and one that
    pac.cls refuses, that fails or that takes too long is an error, 48.3: not a
    direct connection in silence (Rony, 26/12/2026). A script may
    give several proxies: this is the first; proxiesFor gives them all. */
::method proxyFor class unguarded
  signal on halt name halted
  use strict arg target, timeout = .nil
  list = self~proxyList(target, timeout, "Network~proxyFor")
  return proxyMade(list[1])
halted:
  raise propagate

/** proxiesFor(target [, timeout]) (P19): as proxyFor, but every proxy that
    the settings give, in the order given: an Array, of URLs and of .nil, a
    direct connection; for viaProxy, which tries them in turn. Only a
    script gives more than one ("PROXY a:1; HTTPS b:2; DIRECT"). */
::method proxiesFor class unguarded
  signal on halt name halted
  use strict arg target, timeout = .nil
  list = self~proxyList(target, timeout, "Network~proxiesFor")
  out = .array~new
  do p over list
    out~append(proxyMade(p))
  end
  return out
halted:
  raise propagate

-- proxyFor's and proxiesFor's: an Array of the proxies' URLs, strings, ""
-- for a direct connection; never empty.
::method proxyList class private unguarded
  expose proxyDiscovery
  signal on halt name halted
  use arg target, timeout, who
  if timeout \== .nil then timeout = checkTimeAbove0(timeout, "timeout")
  if timeout == .nil then timeout = self~lookupTimeout
  if timeout == .nil then timeout = 10
  scheme = ""; port = .nil
  if target~isA(.URL) | target~string~pos("://") > 0 then do
    r = urlParts(target~string)
    if r[1] \== "OK" then
      raise syntax 88.917 array("target", "must be a host or a URL:" r[2]"; found" urlShown(target~string))
    scheme = r[2]; host = r[5]; port = r[6]
    if port == .nil then port = urlDefaultPort(scheme)
  end
  else do
    r = urlHost(target~string)
    if r[1] \== "OK" then
      raise syntax 88.917 array("target", "must be a host or a URL: it" r[2]"; found" urlVisible(target~string))
    host = r[2]
  end
  if thisMachine(host) then return .array~of("")
  kind = "https"
  if wordPos(scheme, "http ws") > 0 then kind = "http"
  else if wordPos(scheme, "ftp ftps") > 0 then kind = "ftp"
  names = "https_proxy HTTPS_PROXY"
  if kind == "ftp" then names = "ftp_proxy FTP_PROXY" names
  if kind == "http" then do
    -- In a CGI program, HTTP_PROXY is the client's: its header "Proxy:"
    -- (httpoxy, CVE-2016-5385 and others). Windows knows no lowercase apart.
    names = "http_proxy HTTP_PROXY"
    if value("REQUEST_METHOD", , "ENVIRONMENT") \== "" then do
      parse source system .
      if system~left(3)~upper == "WIN" then names = ""
      else names = "http_proxy"
    end
  end
  proxy = ""
  do name over (names "all_proxy ALL_PROXY")~space(1)~makeArray(" ") until proxy \== ""
    proxy = value(name, , "ENVIRONMENT")~strip
  end
  direct = value("no_proxy", , "ENVIRONMENT")
  if direct == "" then direct = value("NO_PROXY", , "ENVIRONMENT")
  if proxyLeftOut(direct, host, port) then return .array~of("")
  if proxy == "" then do
    -- the host and the port, and nothing else of the URL: a script needs no more
    asked = .URL~new(kind"://h/")
    asked~host = host
    if port \== .nil then asked~port = port
    started = .DateTime~new
    r = self~nSystemProxy(asked~string, trunc(min(timeout, 3600) * 1000), proxyDiscovery)
    loop while r[1] == "AGAIN"
      -- a script's time is looked at natively; this is for a desktop whose
      -- settings never come: as if there were none
      if (.DateTime~new - started)~totalSeconds > timeout + 2 then return .array~of("")
      r = self~nSystemProxy(asked~string, trunc(min(timeout, 3600) * 1000), proxyDiscovery)
    end
    if r[1] \== "OK" then self~raiseLookup(r, "the system's proxy settings")
    if wordPos(r[2][1], "SCRIPT DISCOVER") > 0 then
      list = self~scriptProxies(r[2], asked~string, host, timeout, started~fullDate)
    else list = systemProxiesFrom(r[2], kind, host, port)
    if list~items == 0 then return .array~of("")
    do proxy over list
      if proxy == "" then iterate
      r = urlParts(proxy)
      if r[1] \== "OK" then
        raise syntax 48.3 additional (failureItems("the system's settings have a proxy that is not one:" r[2] "(" || urlShown(proxy) || ")", "EINVAL", 0, "", "PROXY"))
    end
    return list
  end
  if proxy~pos("://") == 0 then proxy = "http://"proxy
  r = urlParts(proxy)
  if r[1] == "OK" then return .array~of(proxy)
  raise syntax 48.3 additional (failureItems("the environment variable" name "is not a proxy's URL:" r[2] "(" || urlShown(proxy) || ")", "EINVAL", 0, "", "PROXY"))
halted:
  raise propagate

-- What a script of the settings says for a URL (says: sysproxy.h's "SCRIPT" or
-- "DISCOVER"), in seconds from started, its fetching included: as
-- systemProxiesFrom. Empty if there is no such script. One that is refused or
-- fails: 48.3, with the reason. That it is refused is known at once the next
-- time, and for a minute that it took too long, for who would wait no longer:
-- each proxyFor would cost that time again.
::method scriptProxies class private unguarded
  expose slow
  signal on halt name halted
  use arg says, url, host, seconds, started
  -- The network is asked by name alone, with the domains that the system
  -- adds to a name (as Chromium): never those above, which may be another's.
  address = "http://wpad/wpad.dat"
  if says[1] == "SCRIPT" then address = says[2]
  text = self~proxyScript(address, seconds, started)
  if text == .nil then return .array~new
  numeric digits 20
  r = .nil
  was = slow[text]
  if was \== .nil then do
    age = (.DateTime~new~fullDate - was[1]) / 1000000
    if age >= 0, age < 60, was[2] == .nil | seconds <= was[2] then r = was[3]
  end
  if r == .nil then do
    r = self~scriptAnswer(text, url, host~strip("L", "[")~strip("T", "]"), seconds, started)
    if r[1] == "REFUSED" | r[1] == "SLOW" then do
      if slow~items > 20 then slow~empty
      waited = .nil
      if r[1] == "SLOW" then waited = seconds
      slow[text] = .array~of(.DateTime~new~fullDate, waited, r)
    end
  end
  list = .array~new
  if r[1] == "ANSWER" then do
    list = scriptProxiesFrom(r[2])
    if list~items == 0 then r = .array~of("FAILED", "nothing in its answer is a proxy:" urlVisible(r[2]~left(200)~strip))
  end
  where = "the proxy script" urlShown(address)
  select case r[1]
    when "ANSWER" then return list
    when "SLOW", "LATE" then
      raise syntax 48.3 additional (failureItems("timed out ("where")", "ETIMEDOUT", 0, "", "PROXY"))
    otherwise
      raise syntax 48.3 additional (failureItems(where "cannot be used:" r[2], "EINVAL", 0, "", "PROXY"))
  end
halted:
  raise propagate

-- Runs a script (text) with pac.cls, within seconds from started: an Array,
-- "ANSWER" and what it returns; "REFUSED" and why: pac.cls does not take it, for
-- any URL; "FAILED" and why; "SLOW", its time was over; "LATE", so was it, but
-- a name server had taken it. A script that has been read is kept (idle), each
-- for one activity at a time: findProxy is guarded, and who waited for another's
-- would not see a HALT.
::method scriptAnswer class private unguarded
  expose idle proxyComputedNames
  signal on halt name halted
  use arg text, url, host, seconds, started
  resolver = .ScriptResolver~new(seconds, started)
  pac = .nil; what = "REFUSED"; answer = .nil
  do
    -- (those of another script are of no more use)
    do until pac \== .nil
      kept = idle~pull
      if kept == .nil then leave
      if kept[1] == text then pac = kept[2]
    end
    if pac == .nil then pac = pacClass()~new(text, resolver, max(timeLeft(seconds, started), 0.001))
    what = "FAILED"
    pac~resolver = resolver
    pac~computedNames = proxyComputedNames
    pac~maxLookups = 11                        -- the host, and ten others (Rony, 25/12/2026)
    pac~maxSeconds = max(timeLeft(seconds, started), 0.001)
    answer = pac~findProxy(url, host)
    pac~resolver = .nil
    if idle~items < 4 then idle~queue(.array~of(text, pac))
  catch c = syntax
    -- a HALT inside pac.cls, whose methods have no label for it, is this
    if c~code == "4.1" then what = "HALT"
    else do
      why = c~message
      if why == .nil then why = c~errorText
      kind = ""
      if c~code == "48.7" then parse value c~additional[1] with kind ": " why    -- pac.cls's own
      else if why~right(1) == "." then why = why~left(why~length - 1)
      if kind == "PAC-LIMIT", why~pos("seconds") > 0 then do
        what = "SLOW"
        if resolver~late then what = "LATE"
      end
    end
  end
  if answer \== .nil then return .array~of("ANSWER", answer)
  if what == "HALT" then raise halt
  return .array~of(what, urlVisible(why))
halted:
  raise propagate

-- The script at address, a URL or a path; .nil, it cannot be had. One that was
-- fetched is kept five minutes; that it could not be, one, for who would wait
-- no longer than was waited then. Only the last address's: when the settings
-- name another script, what was kept is dropped at once (Rony, 22/12/2026).
::method proxyScript class private unguarded
  expose scripts
  signal on halt name halted
  use arg address, seconds, started
  numeric digits 20
  if \scripts~hasIndex(address) then scripts~empty
  path = scriptPath(address)
  if path \== .nil then return scriptFile(path, address)
  left = timeLeft(seconds, started)
  kept = scripts[address]
  if kept \== .nil then do
    age = (.DateTime~new~fullDate - kept[2]) / 1000000
    if kept[4] \== "" then do                    -- it is there, but of no use
      if age >= 0, age < 60 then call scriptUnusable address, kept[4]
    end
    else if kept[1] \== .nil then do
      if age >= 0, age < 300 then return kept[1]
    end
    else if age >= 0, age < 60, left <= kept[3] then return .nil
  end
  r = httpFetch(address, "", left, "PAC")
  text = .nil; why = ""
  if r[1] == "OK" then do
    text = scriptText(r[2])
    -- (a page of HTML, or an empty one, as a hotel's network gives for any
    -- address until one logs on, counts as not found; anything else that is
    -- there, but of no use, is an error: Rony, 29/12/2026)
    begin = text~strip("L", "EFBBBF090A0D20"x)
    if begin == "" | begin~startsWith("<") then text = .nil
  end
  else if r[2]~startsWith("the answer is larger than") then why = r[2]
  scripts[address] = .array~of(text, .DateTime~new~fullDate, seconds, why)
  if why \== "" then call scriptUnusable address, why
  return text
halted:
  raise propagate

/** interfaces (P11): an Array of this machine's network interfaces, in
    the system's order, each a .NetworkInterface. */
::method interfaces class unguarded
  signal on halt name halted
  use strict arg
  r = self~nInterfaces
  if r[1] \== "OK" then self~raiseLookup(r, "this machine's interfaces")
  list = .array~new
  do i over r[2]
    list~append(.NetworkInterface~new(i[1], i[2], i[6], i[3], i[4], i[5]))
  end
  return list
halted:
  raise propagate

-- A lookup's error, as resolve raises it; "TIMEOUT": its timeout ran out.
::method raiseLookup class private unguarded
  signal on halt name halted
  use arg r, what
  if r[1] == "TIMEOUT" then
    raise syntax 48.3 additional (failureItems("timed out ("what")", "ETIMEDOUT", 0, "", "SOCKET"))
  raise syntax 48.3 additional (failureItems(r[2] "("what")", r[3], r[4], r[5], r[6]))
halted:
  raise propagate

::method nPoll class private unguarded external "LIBRARY oosockets sockets_poll"

/** select(sockets [, timeout [, mode]]): waits until one of the sockets
    is ready, and returns a new array with those that are, in the order
    given; an empty one when the timeout (seconds; .nil, the default: as
    long as it takes; 0: no wait) expires. sockets is an array or another
    collection of sockets of any of the package's classes. mode:
      "R" (default)  it can be read without waiting: a TCPSocket has data, or
                     its connection has ended, failed or been closed; a
                     server socket has a client to accept; a UDP or DTLS
                     socket has a datagram to receive;
      "L"            as "R", but a TCPSocket needs a whole line (or its end);
      "W"            a connected socket takes more data without waiting;
      "U"            a TCPSocket has urgent data (readUrgent), or its
                     connection has ended, failed or been closed (P5).
    The collection itself is not changed. */
::method select class unguarded
  signal on halt name halted
  use strict arg sockets, timeout = .nil, mode = "R"
  return self~selectFor(sockets, timeout, mode, "Network~select")
halted:
  raise propagate

-- select, for who (select itself, or a socket's readable).
::method selectFor class package unguarded
  signal on halt name halted
  use arg sockets, timeout, mode, who
  if \sockets~isA(.Collection) then
    raise syntax 88.917 array("sockets", "must be an array or another collection; found" sockets)
  list = itemsOf(sockets)
  timeout = checkTimeout(timeout, who, "timeout")
  -- A word, of which the first letter counts, as in Rexx's own functions
  -- (Rony's R1, 18/12/2026).
  given = mode~string
  mode = given~left(1)~upper
  if \.array~of("R", "L", "W", "U")~hasItem(mode) then
    raise syntax 88.916 array("mode", '"Read", "Line", "Write", "Urgent"', given)
  kinds = ""
  do i = 1 to list~items
    kind = kindOf(list[i])
    if kind == "" then
      raise syntax 88.917 array("sockets", "item" i "must be a socket; found" list[i])
    kinds ||= kind
  end
  reading = mode == "R" | mode == "L"
  nativeMode = mode
  if mode == "L" then nativeMode = "R"
  left = timeout
  if left == .nil then left = -1
  -- A TCPSocket is ready by what its own buffer has. First, without
  -- waiting, what was kept to send goes out (it may be the request whose
  -- reply is waited for) and what has arrived comes in, TLS's too.
  -- A socket that a read in another activity is waiting on (an accept, a
  -- receive) is left to that read: it is not ready, and select does not
  -- wait for it (ReadGate).
  if reading then
    do o over list
      if o~isA(.TCPSocket) then if \o~readBusy then o~fillNow(.true)
      if o~isA(.TCPServerSocket) then o~hearNow
    end
  loop
    -- Those ready by what oosockets.cls itself knows, and then the
    -- system's word on all of them: without waiting if some are ready
    -- already, so that the answer has every socket that is ready now.
    some = .false
    do o over list while \some
      some = o~readyNow(mode)
    end
    wait = left
    if some then wait = 0
    -- (nor a server socket behind a proxy, but for reading: it is its
    -- connection to the proxy that is asked about)
    asked = .array~new; askedKinds = ""; at = .array~new
    do i = 1 to list~items
      o = list[i]
      if reading, o~readBusy then iterate
      if o~isA(.TCPServerSocket) then do
        w = o~waitedOn
        if w \== o, w == .nil | \reading then iterate
        o = w
      end
      asked~append(o); askedKinds ||= kinds~subchar(i); at~append(i)
    end
    r = self~nPoll(asked, askedKinds, nativeMode, wait)
    flagged = .array~new(list~items)
    select
      when r[1] == "TIMEOUT" then if \some then return .array~new
      when r[1] == "AGAIN" then left = r[2]
      when r[1] == "OK" then do
        if \some then left = r[3]
        -- Ready at the system. A TCPSocket that is read takes it in, and
        -- its buffer says whether that made it ready (a part of a line,
        -- or of a TLS record, does not); the others are ready.
        do i over r[2]
          o = list[at[i]]
          if reading, o~isA(.TCPSocket) then do
            if \o~readBusy then o~fillNow(.false)
          end
          else if o~isA(.TCPServerSocket), o~waitedOn \== o then o~hearNow
          else flagged[at[i]] = .true
        end
      end
      otherwise
        raise syntax 48.3 additional (failureItems(r[2] "(" || who || ")", r[3], r[4], r[5], r[6]))
    end
    ready = .array~new
    do i = 1 to list~items
      if flagged[i] == .true then ready~append(list[i])
      else if list[i]~readyNow(mode) then ready~append(list[i])
    end
    if ready~items > 0 then return ready
  end
  return
halted:
  raise propagate


-- SocketLoop's wait: as selectFor, but each socket has its own mode, and Rexx
-- looks only at the sockets that may have news without the system knowing
-- (turn~fresh: new ones, and those given to a handler) and at those that the
-- system reports: with a thousand silent clients, looking at them all took 29
-- ms (measured, 31/12/2026). Returns the places in the list of those ready;
-- an empty Array when the time is over, or the loop was woken.
::method waitForLoop class package unguarded
  signal on halt name halted
  use arg turn, timeout, loop
  list = turn~sockets; modes = turn~modes; watches = turn~watches
  left = timeout
  if left == .nil then left = -1
  ready = .array~new
  seen = .set~new
  -- A watch stays fresh until it has been looked at: what comes into a
  -- socket's own buffer the system does not report again (a HALT may come
  -- after any clause).
  busyNow = .array~new
  do i over turn~fresh
    o = list[i]
    mode = modes~subchar(i)
    if pos(mode, "RL") > 0, o~readBusy then do
      busyNow~append(i)                        -- another activity reads it: looked at again soon
      iterate
    end
    if o~isA(.TCPSocket), pos(mode, "RL") > 0 then isReady = o~fillNow(.true, mode)
    else isReady = o~loopReady(mode)
    if isReady == .nil then do                 -- another activity came first
      busyNow~append(i)
      iterate
    end
    if isReady then do
      ready~append(i); seen~put(i)
    end
    else watches[i]~fresh = .false
  end
  turn~fresh = ready
  if busyNow~items > 0 then do
    turn~fresh = busyNow~union(ready)
    if left < 0 | left > 0.05 then left = 0.05
  end
  -- Sockets that another activity reads are left to it: for one wait, the
  -- waker's other end, which never has anything to read, takes their place.
  busy = .array~new
  loop
    wait = left
    asked = list; kinds = turn~kinds
    if busy~items > 0 | turn~proxied~items > 0 then do
      asked = list~copy
      do i over busy
        asked[i] = turn~idle; kinds = kinds~overlay("S", i)
      end
      -- a server socket behind a proxy: its connection to the proxy is asked
      do i over turn~proxied
        list[i]~hearNow
        asked[i] = list[i]~waitedOn
        if asked[i] == .nil then asked[i] = turn~idle
        if \seen~hasIndex(i), list[i]~readyNow("R") then do
          ready~append(i); seen~put(i)
        end
      end
    end
    if ready~items > 0 then wait = 0
    r = self~nPoll(asked, kinds, turn~native, wait)
    busy~empty
    select
      when r[1] == "OK" then do
        left = r[3]
        do i over r[2]
          if seen~hasIndex(i) then iterate
          o = list[i]
          mode = modes~subchar(i)
          reading = pos(mode, "RL") > 0
          isReady = .true
          select
            when reading, o~readBusy then do
              busy~append(i); isReady = .false
            end
            when o~isA(.TCPServerSocket) then
              if o~waitedOn \== o then isReady = .false     -- hearNow's, above
            when reading, o~isA(.TCPSocket) then do
              watches[i]~fresh = .true
              isReady = o~fillNow(.false, mode)
              if isReady == .nil then do       -- another activity came first: as above
                isReady = .false
                busy~append(i)
                if busyNow~items == 0 then turn~fresh = ready~copy
                busyNow~append(i); turn~fresh~append(i)
                if left < 0 | left > 0.05 then left = 0.05
              end
              else if \isReady then watches[i]~fresh = .false
            end
            otherwise nop
          end
          if isReady then do
            watches[i]~fresh = .true
            ready~append(i); seen~put(i)
            if busyNow~items > 0, \turn~fresh~hasItem(i) then turn~fresh~append(i)
          end
        end
      end
      when r[1] == "AGAIN" then left = r[2]
      when r[1] == "TIMEOUT" then return ready
      otherwise
        raise syntax 48.3 additional (failureItems(r[2], r[3], r[4], r[5], r[6]))
    end
    if ready~items > 0 | loop~wakeNow then return ready
  end
halted:
  raise propagate


/*============================================================================*/
/* SocketLoop: many sockets in one activity (P23)                             */
/*============================================================================*/

/* Waits on many sockets at once, and sends a message to an object of the
   program (its handler) when one of them has something to do: a server for
   all its clients without an activity for each.

   loop = .SocketLoop~new
   loop~add(.TCPServerSocket~new(8888), .Echo~new, "accepted")
   loop~run

   ::class Echo
   ::method accepted
     use arg server, loop
     loop~add(server~accept, self, "lineArrived", "Line")
   ::method lineArrived
     use arg client, loop
     client~lineOut(client~lineIn~upper)

   How it works. A LoopWatch is one socket in one mode ("R", "L", "W", "U", as
   select's, and "S": send keeps text for it), kept in watches, in the order
   they came, and in watched, by socket. A turn (turn) sends the messages of
   the timers that are due, waits (Network~waitForLoop), and sends the messages
   of the sockets that are ready. What a turn waits on is made anew (a
   LoopTurn) only after a change. run holds no lock: add, remove, after, send,
   close and stop may come from any activity, and from the handlers. A change
   from another activity ends the wait at once: a byte goes through the waker,
   a pair of sockets of the loop's own that every wait has.

   run enters the loop's ReadGate, so that only one runs it.                */

::class SocketLoop public inherit ReadGate

::method nClock private unguarded external "LIBRARY oosockets loop_clock"

::method init
  expose watches watched alive changed turn timers touched stopping awake waiting waker wakerWatch
  signal on halt name halted
  use strict arg
  watches = .array~new; watched = .identityTable~new; alive = 0
  changed = .true; turn = .nil; timers = .array~new; touched = .identityTable~new
  stopping = .false; awake = .false; waiting = .false; waker = .nil; wakerWatch = .nil
  return
halted:
  raise propagate

/** add(socket, handler, message [, mode]): from now on, whenever socket is
    ready, message is sent to handler, with the socket and the loop as its
    arguments. socket: any of the package's. mode, as select's: "Read" (the
    default), "Line", "Write" or "Urgent". One handler for a socket and a mode:
    a second add for them takes the place of the first. */
::method add
  signal on halt name halted
  use strict arg socket, handler, message, mode = "Read"
  if kindOf(socket) == "" then
    raise syntax 88.917 array("socket", "must be a socket; found" socket)
  message = message~string
  if message == "" then
    raise syntax 88.908 array("message")
  self~watch(.LoopWatch~new(socket, loopMode(mode), handler, message))
  self~wake
  return
halted:
  raise propagate

-- A new watch, in the place of the one its socket had in that mode.
::method watch private
  expose watches watched alive changed
  signal on halt name halted
  use arg w
  if \watched~hasIndex(w~socket) then watched[w~socket] = .stringTable~new
  self~drop(watched[w~socket][w~mode])
  if \watched~hasIndex(w~socket) then watched[w~socket] = .stringTable~new
  watched[w~socket][w~mode] = w
  if w~socket~isA(.TCPSocket) then w~socket~loop = self
  watches~append(w)
  alive += 1
  changed = .true
  return
halted:
  raise propagate

-- A watch (or .nil) out of the loop.
::method drop private
  expose watched alive changed
  signal on halt name halted
  use arg w
  if w == .nil then return
  if \w~live then return
  w~live = .false
  alive -= 1
  changed = .true
  of = watched[w~socket]
  of~remove(w~mode)
  if of~isEmpty then do
    watched~remove(w~socket)
    if w~socket~isA(.TCPSocket) then if w~socket~loop == self then w~socket~loop = .nil
  end
  if w~pause \== .nil then self~cancel(w~pause)
  return
halted:
  raise propagate

-- A timer that is not to come (an Array's removeItem would leave a hole).
::method cancel private
  expose timers
  signal on halt name halted
  use arg t
  i = timers~index(t)
  if i \== .nil then timers~delete(i)
  return
halted:
  raise propagate

/** remove(socket [, mode]): the loop leaves the socket alone (in that mode),
    and does not close it. What send still keeps for it is sent.
    remove(timer): a timer that after returned does not come. What is not in
    the loop: nothing is done. */
::method remove
  expose watched
  signal on halt name halted
  use strict arg what, mode = .nil
  if what~isA(.LoopTimer) then do
    if mode \== .nil then
      raise syntax 88.938 array("mode", "a timer", "remove(timer)")
    self~cancel(what)
  end
  else do
    if kindOf(what) == "" then
      raise syntax 88.917 array("socket", "must be a socket, or a timer that after returned; found" what)
    if mode == .nil then modes = "RLWU"
    else modes = loopMode(mode)
    if watched~hasIndex(what) then do
      of = watched[what]
      do letter over modes~makeArray("")
        self~drop(of[letter])
      end
    end
  end
  self~wake
  return
halted:
  raise propagate

/** after(seconds, handler, message): once, when the seconds have passed,
    message is sent to handler, with the loop as its argument. Returns the
    timer, for remove. */
::method after
  signal on halt name halted
  use strict arg seconds, handler, message
  if seconds == .nil then
    raise syntax 88.917 array("seconds", "must be a number of seconds; found" seconds)
  seconds = checkTimeout(seconds, "SocketLoop~after", "seconds")
  message = message~string
  if message == "" then
    raise syntax 88.908 array("message")
  t = self~timer(seconds, handler, message, .nil)
  self~wake
  return t
halted:
  raise propagate

-- A new timer, in its place: the first to come is the first.
::method timer private
  expose timers
  signal on halt name halted
  use arg seconds, handler, message, watch
  numeric digits 20
  t = .LoopTimer~new(self~nClock + trunc(seconds * 1000000), handler, message, watch)
  do i = timers~items to 1 by -1 while timers[i]~at > t~at
  end
  if i == 0 then timers~insert(t, .nil)
  else timers~insert(t, i)
  return t
halted:
  raise propagate

/** send(socket, text): text to the socket (of a connection, a TCPSocket)
    without waiting: what does not go now, because the peer does not take it,
    the loop sends when the peer does. Returns how many bytes are still kept:
    a program may give up (abort) a client for whom they only grow. A
    connection that has ended or failed, or that the loop is closing, raises
    NOTREADY, as charOut does. */
::method send unguarded
  signal on halt name halted
  use strict arg socket, text
  if \socket~isA(.TCPSocket) then
    raise syntax 88.917 array("socket", "must be a TCPSocket; found" socket)
  text = text~string
  w = self~sending(socket)
  if w \== .nil, w~closing then
    raise notready description(socket~string) additional(socket) return (0)
  r = socket~pushNow(text, w \== .nil)
  if r[2] > 0 then self~keepSending(socket, .false)
  if r[1] then return r[2]
  self~lookAgain(socket)                       -- its handler is told of the end
  raise notready description(socket~string) additional(socket) return (0)
halted:
  raise propagate

/** close(socket): the loop leaves the socket alone and closes it once all
    that send keeps for it has gone, without waiting for that here. A socket
    of another kind is closed at once. */
::method close unguarded
  signal on halt name halted
  use strict arg socket
  if kindOf(socket) == "" then
    raise syntax 88.917 array("socket", "must be a socket; found" socket)
  self~remove(socket)
  if socket~isA(.TCPSocket), \socket~closedHere then do
    r = socket~pushNow(.nil)
    more = r == .nil                           -- another activity writes to it now
    if \more then more = r[2] > 0
    if more then do
      self~keepSending(socket, .true)
      return
    end
  end
  self~drop(self~sending(socket))
  socket~close
  return
halted:
  raise propagate

-- The watch of what send keeps for a socket; .nil, none.
::method sending private
  expose watched
  signal on halt name halted
  use arg socket
  if \watched~hasIndex(socket) then return .nil
  return watched[socket]["S"]
halted:
  raise propagate

-- The rest of what send keeps goes when the socket takes it; closing: and
-- then the socket is closed.
::method keepSending private
  signal on halt name halted
  use arg socket, closing
  w = self~sending(socket)
  if w == .nil then do
    w = .LoopWatch~new(socket, "S", .nil, "")
    self~watch(w)
  end
  if closing then w~closing = .true
  self~wake
  return
halted:
  raise propagate

-- Whether nothing is left of what send kept: then its watch goes. Guarded, and
-- asked of the socket again: another activity may have sent more meanwhile.
::method allSent private
  signal on halt name halted
  use arg w
  if w~socket~keepsSome then return .false
  self~drop(w)
  return .true
halted:
  raise propagate

-- A socket that failed as it was written to: looked at in the next turn.
::method lookAgain private
  expose watched changed
  signal on halt name halted
  use arg socket
  if \watched~hasIndex(socket) then return
  do w over watched[socket]~allItems
    w~fresh = .true
  end
  changed = .true
  self~wake
  return
halted:
  raise propagate

/** stop: run ends, after the message it is sending now, and returns .true.
    Before run: the next run ends at once. */
::method stop
  expose stopping
  signal on halt name halted
  use strict arg
  stopping = .true
  self~wake
  return
halted:
  raise propagate

-- Has stop come? Asked once for each stop.
::method stopped private
  expose stopping
  signal on halt name halted
  if \stopping then return .false
  stopping = .false
  return .true
halted:
  raise propagate

-- What the loop waits on has changed: ends the wait, if there is one.
::method wake private
  expose awake waiting waker
  signal on halt name halted
  if awake then return
  awake = .true
  if waiting then waker[2]~pushNow("x")
  return
halted:
  raise propagate

-- Data for a socket were read by who is not the loop (a handler, another
-- activity): what stays in the socket's own buffer, no wait would report, so
-- the next turn looks at it.
::method readElsewhere package
  expose touched waiting
  signal on halt name halted
  use arg socket
  touched[socket] = socket
  if waiting then self~wake
  return
halted:
  raise propagate

-- waitForLoop: is the wait to end?
::method wakeNow package unguarded
  expose awake
  signal on halt name halted
  return awake
halted:
  raise propagate

/** run([timeout]): waits, and sends the messages, until stop (returns .true),
    or until timeout seconds have passed or nothing is left to wait for: no
    socket and no timer (.false). A SYNTAX condition of a handler that has no
    method errorRaised comes out of run, which may be called again. */
::method run unguarded
  signal on halt name halted
  use strict arg timeout = .nil
  timeout = checkTimeout(timeout, "SocketLoop~run", "timeout")
  if \self~tryEnterRead(.context) then
    raise syntax 88.938 array("run", "a SocketLoop that is running already", "another SocketLoop")
  answer = .nil
  do
    numeric digits 20
    ends = .nil
    if timeout \== .nil then ends = self~nClock + trunc(timeout * 1000000)
    self~begin
    self~makeWaker
    do while answer == .nil
      answer = self~turn(ends)
    end
  finally
    self~leaveRead(.context)
  end
  return answer
halted:
  self~leaveRead(.context)
  raise propagate

-- run begins: everything is looked at again, since a HALT may have ended the last
-- run, or an add, anywhere (also after the timer that ends a watch's being left
-- alone was taken).
::method begin private
  expose watches changed timers alive
  signal on halt name halted
  alive = 0
  do w over watches
    if w~live then alive += 1
    w~fresh = .true
    if w~pause \== .nil then
      if timers~index(w~pause) == .nil then w~pause = .nil
  end
  changed = .true
  return
halted:
  raise propagate

-- One turn. .nil: go on; else run's answer. ends: when run's time is over.
::method turn private unguarded
  signal on halt name halted
  use arg ends
  numeric digits 20
  if self~stopped then return .true
  now = self~nClock
  loop
    t = self~dueTimer(now)
    if t == .nil then leave
    if t~watch \== .nil then self~goOn(t~watch)
    else self~tell(t~handler, t~message, .nil)
    if self~stopped then return .true
  end
  turn = self~next
  if turn == .nil then return .false
  wait = turn~due
  if ends \== .nil then
    if wait == .nil then wait = ends
    else wait = min(wait, ends)
  if wait \== .nil then wait = max(0, wait - self~nClock) / 1000000
  ready = .Network~waitForLoop(turn, wait, self)
  self~waited
  do i over ready
    w = turn~watches[i]
    if w~live then self~dispatch(w)
    if self~stopped then return .true
  end
  if ends \== .nil then if self~nClock >= ends then return .false
  return .nil
halted:
  raise propagate

-- The first timer, taken out, if it was due at now; .nil if not.
::method dueTimer private
  expose timers
  signal on halt name halted
  use arg now
  numeric digits 20
  if timers~isEmpty then return .nil
  if timers[1]~at > now then return .nil
  return timers~delete(1)
halted:
  raise propagate

-- What the next wait is on; .nil if nothing is left to wait for.
::method next private
  expose watches watched alive changed turn timers touched stopping awake waiting waker wakerWatch
  signal on halt name halted
  if alive == 0, timers~isEmpty then return .nil
  do s over touched~allItems
    if \watched~hasIndex(s) then iterate
    do w over watched[s]~allItems
      if w~fresh then iterate
      w~fresh = .true
      if \changed, w~pause == .nil then turn~fresh~append(w~place)
    end
  end
  touched~empty
  if changed then do
    old = watches
    watches = .array~new(old~items)
    do w over old
      if w~live then watches~append(w)
    end
    turn = .LoopTurn~new(watches, wakerWatch, waker[2])
    changed = .false
  end
  if stopping then turn~due = 0                -- since the turn asked: no wait
  else if timers~isEmpty then turn~due = .nil
  else turn~due = timers[1]~at
  awake = .false; waiting = .true
  return turn
halted:
  raise propagate

::method waited private
  expose waiting
  signal on halt name halted
  waiting = .false
  return
halted:
  raise propagate

-- The waker: two sockets connected to each other. What is written to the
-- second ends a wait on the first. Where the system has no Unix domain sockets
-- (Windows before 10), over 127.0.0.1.
::method makeWaker private
  expose waker wakerWatch
  signal on halt name halted
  if waker \== .nil then return
  do
    waker = .UnixSocket~pair
  catch syntax
    waker = .nil
  end
  if waker == .nil then do
    server = .TCPServerSocket~new(0, "127.0.0.1")
    do
      mine = .TCPSocket~new("127.0.0.1", server~localPort)
      do until other~remotePort == mine~localPort     -- nobody else's
        other = server~accept
      end
      mine~noDelay = .true
      waker = .array~of(other, mine)
    finally
      server~close
    end
  end
  wakerWatch = .LoopWatch~new(waker[1], "R", .nil, "")
  return
halted:
  raise propagate

-- A watch that is ready: its message, or what the loop does itself.
::method dispatch private unguarded
  signal on halt name halted
  use arg w
  s = w~socket
  select
    when w~handler == .nil then                -- the loop's own
      if w~mode == "S" then self~sendMore(w)
      else s~charIn(, max(1, s~available))     -- the waker
    when s~closedHere then self~remove(s)
    when s~overNow(w~mode) then do
      self~remove(s)
      if w~handler~hasMethod("connectionEnded") then self~tell(w~handler, "connectionEnded", w)
      else self~close(s)
    end
    -- read meanwhile by the handler of another socket, or another activity: its
    -- own would wait, and the loop with it
    when \self~stillReady(w) then nop
    otherwise
      self~tell(w~handler, w~message, w)
      -- a proxy gives a server socket one connection
      if s~isA(.TCPServerSocket) then if s~waitedOn == .nil then self~remove(s)
  end
  return
halted:
  raise propagate

-- Is there still something to read? (Who writes, or wants urgent data, does not
-- wait for it.)
::method stillReady private unguarded
  signal on halt name halted
  use arg w
  if pos(w~mode, "RL") == 0 then return .true
  if w~socket~isA(.TCPSocket) then return w~socket~loopReady(w~mode)
  return w~socket~readable(0)
halted:
  raise propagate

-- Sends a message to a handler: w, the watch it is about; .nil, a timer. Its
-- SYNTAX condition goes to its method errorRaised, if it has one.
::method tell private unguarded
  signal on halt name halted
  use arg handler, message, w
  socket = .nil
  arguments = .array~of(self)
  if w \== .nil then do
    socket = w~socket
    arguments = .array~of(socket, self)
  end
  if \handler~hasMethod("errorRaised") then do
    handler~sendWith(message, arguments)
    return
  end
  c = .nil
  do
    handler~sendWith(message, arguments)
  catch c = syntax
  end
  if c == .nil then return
  -- Too many open files: the client stays in the server socket's queue, and
  -- the socket ready, so it is left alone for a second (Rony, 31/12/2026).
  if w \== .nil, socket~isA(.TCPServerSocket), c~additional~isA(.Array) then
    if "EMFILE ENFILE ENOBUFS ENOMEM"~wordPos(c~additional[2]~string) > 0 then self~leaveAlone(w, 1)
  handler~errorRaised(socket, self, c)
  return
halted:
  raise propagate

-- The loop does not look at a watch for some seconds.
::method leaveAlone private
  expose changed
  signal on halt name halted
  use arg w, seconds
  if \w~live | w~pause \== .nil then return
  w~pause = self~timer(seconds, .nil, "", w)
  changed = .true
  return
halted:
  raise propagate

::method goOn private
  expose changed
  signal on halt name halted
  use arg w
  w~pause = .nil
  w~fresh = .true
  changed = .true
  return
halted:
  raise propagate

-- What send keeps, when the socket takes more.
::method sendMore private unguarded
  signal on halt name halted
  use arg w
  s = w~socket
  before = w~left
  r = s~pushNow(.nil)
  if r == .nil then do                         -- another activity writes to it now
    self~leaveAlone(w, 0.1)
    return
  end
  w~left = r[2]
  if r[2] > 0 then do
    -- writable, and yet nothing went: a TLS handshake not made yet
    if r[2] == before then self~leaveAlone(w, 0.02)
    return
  end
  if \r[1] then self~lookAgain(s)
  if \self~allSent(w) then return
  if w~closing then s~close
  return
halted:
  raise propagate

-- A mode's letter: a word, of which the first letter counts (as select's).
::routine loopMode
  use arg mode
  letter = mode~string~left(1)~upper
  if \.array~of("R", "L", "W", "U")~hasItem(letter) then
    raise syntax 88.916 array("mode", '"Read", "Line", "Write", "Urgent"', mode)
  return letter

-- One socket in one mode. fresh: to be looked at without the system's word;
-- place: where it is in the LoopTurn; pause: the timer that ends its being left alone; left, closing: "S"'s, the
-- bytes still kept, and whether the socket is closed when they have gone.
::class LoopWatch private
::method init
  expose socket mode handler message live fresh place pause left closing
  use strict arg socket, mode, handler, message
  live = .true; fresh = .true; place = 0; pause = .nil; left = -1; closing = .false
::attribute socket get unguarded
::attribute mode get unguarded
::attribute handler get unguarded
::attribute message get unguarded
::attribute live unguarded
::attribute fresh unguarded
::attribute place unguarded
::attribute pause unguarded
::attribute left unguarded
::attribute closing unguarded

-- What a wait is on: the watches that are not left alone, and the waker's, the
-- last one, as sockets_poll wants them. idle: a socket that never has anything
-- to read; proxied: the server sockets behind a proxy; due: the first timer's.
::class LoopTurn private
::method init
  expose watches sockets modes kinds native fresh proxied idle due
  signal on halt name halted
  use strict arg all, wakerWatch, idle
  watches = .array~new; sockets = .array~new; fresh = .array~new; proxied = .array~new
  modes = .mutableBuffer~new; kinds = .mutableBuffer~new
  due = .nil
  do w over all~copy~~append(wakerWatch)
    if w~pause \== .nil then iterate
    s = w~socket
    watches~append(w); sockets~append(s)
    modes~append(w~mode); kinds~append(kindOf(s))
    w~place = watches~items
    if w~fresh then fresh~append(w~place)
    if s~isA(.TCPServerSocket) then if s~waitedOn \== s then proxied~append(watches~items)
  end
  modes = modes~string; kinds = kinds~string
  native = modes~translate("RW", "LS")
  return
halted:
  raise propagate
::attribute watches get unguarded
::attribute sockets get unguarded
::attribute modes get unguarded
::attribute kinds get unguarded
::attribute native get unguarded
::attribute proxied get unguarded
::attribute idle get unguarded
::attribute fresh unguarded
::attribute due unguarded

-- A message to come: at, by nClock; watch, of one left alone (leaveAlone).
::class LoopTimer private
::method init
  expose at handler message watch
  use strict arg at, handler, message, watch
::attribute at get unguarded
::attribute handler get unguarded
::attribute message get unguarded
::attribute watch get unguarded


-- The echoes of one isReachable (see "Is a host reachable?" in
-- oosockets.cpp): their sockets, and the children that run ping.
::class Echoes private
::method nStart external "LIBRARY oosockets echo_start"
::method nWait  external "LIBRARY oosockets echo_wait"
::method nEnd   external "LIBRARY oosockets echo_end"
::method uninit
  self~nEnd

/*============================================================================*/
/* NetworkInterface: one of this machine's interfaces (Network~interfaces)    */
/*============================================================================*/

/* name (on Windows the friendly name, "Ethernet"), index, addresses (an
   Array of strings), up, loopback, multicast (.true or .false). The name,
   the index and each address are what MulticastSocket's joinGroup and
   networkInterface take; string is the name. Made by Network~interfaces. */
::class NetworkInterface public
::attribute name get
::attribute index get
::attribute addresses get
::attribute up get
::attribute loopback get
::attribute multicast get

::method init
  expose name index addresses up loopback multicast
  use strict arg name, index, addresses, up, loopback, multicast

::method string
  expose name
  use strict arg
  return name


/*============================================================================*/
/* Datagram: what UDPSocket~receive returns                                   */
/*============================================================================*/

::class Datagram public

/** new(data, address, port [, localAddress]) */
::method init
  expose data address port localAddress sender header hopLimit
  use strict arg data, address, port, localAddress = ""
  sender = .nil; header = ""; hopLimit = .nil

/** The bytes received. */
::attribute data get
/** Who sent them: an address (IPv4 as "127.0.0.1", IPv6 as "::1") and a port. */
::attribute address get
::attribute port get
/** Where they came to: one of the localAddresses of the socket that
    received them; of a socket on every address, the machine's address they
    were sent to, as the system says (P26: a group's, for a group's
    datagram), or where it does not say, "::" or "0.0.0.0", as its
    localAddress. "" for a Datagram a program made without it. */
::attribute localAddress get
/** Of a packet a RawSocket received: its IPv4 header, the bytes as they were
    on the wire ("" over IPv6, whose header no system gives), and the hop
    limit it came with (IPv4's time to live; .nil if the system did not say).
    Of any other datagram, "" and .nil. */
::attribute header get
::attribute hopLimit get
-- set by RawSocket's receive and peek
::method ipHeader package
  expose header hopLimit
  use arg header, hops
  if hops \== "" then hopLimit = hops

/** The data, so that say d shows it. */
::method string
  expose data
  use strict arg
  return data

/* ---- who sent it: a UnixDatagramSocket's datagram (P16's (b)) ------------ */

::method nUserName class package unguarded external "LIBRARY oosockets unix_user_name"

-- set by UnixDatagramSocket's receive and peek: the sender's process and
-- user id as the system told them ("": not told), and 0, or the error code
-- of a system that tells no datagram's sender
::method sender package
  expose sender
  use arg pid, uid, missing
  sender = .array~of(pid, uid, missing)

/** peerProcess: the id of the process that sent a datagram a
    UnixDatagramSocket received, as the system told it with the datagram
    (Linux, FreeBSD, NetBSD, DragonFly, Solaris, illumos). A system that tells no
    datagram's sender (macOS, OpenBSD): a SYNTAX condition, 48.3. A datagram
    of IP, or one a program made: 88.938. */
::method peerProcess unguarded
  signal on halt name halted
  use strict arg
  return self~senderValue("P", "peerProcess")
halted:
  raise propagate

/** peerUser: the name of its sender's user (where the system has no name
    for its id: the id). */
::method peerUser unguarded
  signal on halt name halted
  use strict arg
  return self~senderValue("U", "peerUser")
halted:
  raise propagate

/** peerUserId: the id of its sender's user, a whole number: the real user
    id on every system (a connection's peer: the effective one). */
::method peerUserId unguarded
  signal on halt name halted
  use strict arg
  return self~senderValue("I", "peerUserId")
halted:
  raise propagate

::method senderValue private unguarded
  expose sender
  signal on halt name halted
  use arg what, name
  if sender == .nil then
    raise syntax 88.938 array(name, "a Datagram that no UnixDatagramSocket received", "a Datagram a UnixDatagramSocket received")
  if sender[3] \= 0 then
    raise syntax 48.3 additional (failureItems("this system does not tell a datagram's sender", "EOPNOTSUPP", sender[3], "", "SOCKET"))
  if what == "P" then value = sender[1]
  else value = sender[2]
  if value == "" then do
    if what == "P" then thing = "process"
    else thing = "user"
    raise syntax 48.3 additional (failureItems("the sender's" thing "did not come with this datagram", "EOPNOTSUPP", 0, "", "SOCKET"))
  end
  if what == "U" then return .Datagram~nUserName(value)
  return value
halted:
  raise propagate

::method makeString
  expose data
  use strict arg
  return data


/*============================================================================*/
/* DNSRecord: one record of an answer of the DNS (Network~lookup)             */
/*============================================================================*/

/* name, type ("MX"), ttl (seconds), data (the record as a zone file writes
   it, "10 mail.example.com"), and the type's own values, .nil for the
   others: address (A, AAAA); host (CNAME, NS, PTR: the name; MX: the mail
   server; SRV: the target); preference (MX); priority, weight, port (SRV);
   strings (TXT: an Array of its strings) and text (TXT: those strings
   joined, as SPF and DKIM read them); rdata, the record's data, its bytes
   (a name in them in full, not compressed, whatever way it came).
   A type asked for by its number, not one of the eight: type is "TYPE" and
   the number ("TYPE257"), data RFC 3597's generic form ("\# 4 C0000201":
   the length and the bytes in hexadecimal), and the bytes are rdata.
   Names are written without the final dot; the root is "."; a dot or a
   backslash that is part of a label is written "\." and "\\", and a byte
   that is not a visible ASCII character as "\DDD", its decimal value (as
   zone files do; lookup takes a name written so). string is data. Made by
   Network~lookup. */
::class DNSRecord public

::method init
  expose name type ttl data address host preference priority weight port strings text rdata
  use strict arg name, type, ttl, data, values
  rdata = values~rdata
  address = values~address; host = values~host; preference = values~preference
  priority = values~priority; weight = values~weight; port = values~port
  strings = values~strings; text = values~text

::attribute name get
::attribute type get
::attribute ttl get
::attribute data get
::attribute address get
::attribute host get
::attribute preference get
::attribute priority get
::attribute weight get
::attribute port get
::attribute strings get
::attribute text get
::attribute rdata get

::method string
  expose data
  use strict arg
  return data

::method makeString
  expose data
  use strict arg
  return data


/*============================================================================*/
/* Proxies (P19): what TCPSocket~viaProxy and Network~proxyFor need           */
/*============================================================================*/

-- A connection to make through a proxy: the proxy (a URL), the host and the
-- port, checked; and how long all of it may take.
::class ProxyRoute private
::attribute proxy get
::attribute password get
::attribute host get
::attribute port get
::attribute address get                      -- the host as the proxy gets it
::attribute options get                      -- the TLSOptions for an https:// proxy, or .nil
::attribute protection get                   -- Network~proxyProtection, as it was when this began
::attribute command get                      -- "CONNECT"; "BIND": then host is the only one that may connect, "" anyone; or "UDP", host a DTLSSocket's

::method init
  expose proxy password host port address timeout started options command protection
  signal on halt name halted
  use arg proxy, host, port, timeout, code = 48.3, options = .nil, command = "CONNECT"
  started = .DateTime~new
  text = proxy~string
  r = urlParts(text)
  if r[1] \== "OK" then
    raise syntax 88.917 array("proxy", "must be .nil or a proxy's URL:" r[2]"; found" urlShown(text))
  proxy = .URL~new(text)
  if wordPos(proxy~scheme, "http https socks4 socks4a socks5 socks5h") == 0 then
    raise syntax 88.917 array("proxy", "must be the URL of an HTTP, HTTPS, SOCKS4, SOCKS4a, SOCKS5 or SOCKS5h proxy; found" urlShown(text))
  bind = command == "BIND"
  if bind, proxy~scheme~left(5) \== "socks" then
    raise syntax 88.917 array("proxy", "must be the URL of a SOCKS proxy, since no other can listen for a server socket; found" urlShown(text))
  if command == "UDP", proxy~scheme~left(6) \== "socks5" then
    raise syntax 88.917 array("proxy", "must be the URL of a SOCKS5 proxy, since no other passes datagrams on; found" urlShown(text))
  password = proxy~password
  if password == .nil then password = ""
  if proxy~user \== .nil then do
    if proxy~scheme~left(4) == "http" then do
      if proxy~user~pos(":") > 0 then
        raise syntax 88.917 array("proxy", 'must have a user without ":"; found' urlShown(text))
    end
    else if proxy~scheme~left(6) == "socks4" then do
      if proxy~password \== .nil then
        raise syntax 88.917 array("proxy", "must have no password, since SOCKS4 has none; found" urlShown(text))
      if proxy~user~length > 255 | proxy~user~pos("00"x) > 0 then
        raise syntax 88.917 array("proxy", "must have a user of at most 255 bytes, without NUL; found" urlShown(text))
    end
    else if proxy~user == "" | proxy~user~length > 255 | password == "" | password~length > 255 then
      raise syntax 88.917 array("proxy", "must have a user and a password of 1 to 255 bytes, or none; found" urlShown(text))
  end
  protection = .Network~proxyProtection
  who = "host"
  if bind then who = "peer"
  if command \== "CONNECT", host == .nil then do   -- anyone may connect; or a UDPSocket's
    host = ""; port = 0
    timeout = checkTimeout(timeout, "viaProxy", "connectTimeout")
    address = "0.0.0.0"
    self~protects(code)
    return
  end
  if host~isA(.Collection) then
    raise syntax 88.938 array("A collection of addresses", "a proxy", "one host")
  if host~string == "" then raise syntax 88.908 array(who)
  -- it is written into the request
  r = urlHost(host~string)
  if r[1] \== "OK" then
    raise syntax 88.917 array(who, "must be a host name or an address: it" r[2]"; found" urlVisible(host~string))
  host = r[2]
  if host~length > 255 then raise syntax 88.917 array(who, "must be a name of at most 255 bytes; found" host)
  if bind then port = 0                      -- from any port
  else do
    text = port~string
    r = urlPort(text)
    if r[1] \== "OK" | text == "" then raise syntax 88.917 array("port", "must be a whole number from 1 to 65535; found" urlVisible(text))
    port = r[2]
  end
  timeout = checkTimeout(timeout, "viaProxy", "connectTimeout")
  address = host
  if proxy~scheme~left(6) == "socks4", ipv6Bytes(host) \== .nil then
    raise syntax 88.917 array(who, "must be an IPv4 address or a name, since a SOCKS4 proxy knows no other; found" host)
  self~protects(code)                        -- before a name is looked up
  if proxy~scheme == "socks4", ipv4Bytes(host) == .nil then do
    -- the name is looked up here, and only IPv4 can be sent
    do
      addresses = .Network~resolve(host, timeout)
    catch c = syntax
      raise syntax (code) additional (c~additional)
    end
    address = .nil
    do a over addresses until address \== .nil
      if a~pos(":") == 0 then address = a
    end
    if address == .nil then
      raise syntax (code) additional (failureItems("the host has no IPv4 address, and a SOCKS4 proxy knows no other (" || -
        proxyWhere(host, port)", through" hostAndPort(proxy~host, proxy~port)")", "EAFNOSUPPORT", 0, "", "PROXY"))
  end
  if proxy~scheme == "socks5", ipv4Bytes(host) == .nil, ipv6Bytes(host) == .nil then do
    -- the name is looked up here; an IPv4 address, if it has one: many
    -- proxies have no IPv6
    do
      addresses = .Network~resolve(host, timeout)
    catch c = syntax
      raise syntax (code) additional (c~additional)
    end
    address = addresses[1]
    do a over addresses until address~pos(":") == 0
      address = a
    end
    if address~pos(":") > 0 then address = addresses[1]
  end
  return
halted:
  raise propagate

-- Raises code if it is known already, without connecting, that the proxy does
-- not give the protection asked for (Network~proxyProtection).
::method protects private
  expose proxy protection
  signal on halt name halted
  use arg code
  if protection == "NONE" then return
  select
    when proxy~scheme == "http" | proxy~scheme~left(6) == "socks4" then why = proxy~scheme":// has none"
    when proxy~scheme~left(6) == "socks5", proxy~user == .nil, .Network~proxyLogon == "NONE" then
      why = 'without a user, and with Network~proxyLogon "NONE", SOCKS5 has none'
    otherwise return
  end
  raise syntax (code) additional (failureItems(tooOpen(protection, why) "(" || hostAndPort(proxy~host, proxy~port)")", "EACCES", 0, "", "PROXY"))
halted:
  raise propagate

-- BIND: whether who connected is the one asked for, as far as can be told: the
-- proxy sees to it, and here only an address that was sent to it is compared.
::method mayConnect
  expose host address
  signal on halt name halted
  use arg who
  if host == "" then return .true
  asked = ipv4Bytes(address)
  if asked == .nil then asked = ipv6Bytes(address)
  if asked == .nil then return .true
  came = ipv4Bytes(who)
  if came == .nil then came = ipv6Bytes(who)
  if came == .nil then return .true
  if came == "00000000"x | came == ("00"x)~copies(16) then return .true
  return came == asked | came == "00000000000000000000FFFF"x || asked
halted:
  raise propagate

-- The seconds left; .nil, no limit.
::method timeLeft
  expose timeout started
  signal on halt name halted
  if timeout == .nil then return .nil
  return timeout - (.DateTime~new - started)~totalSeconds
halted:
  raise propagate

-- Why a proxy cannot be used with Network~proxyProtection's protection, and
-- whether that is what a condition says.
::routine tooOpen
  signal on halt name halted
  use arg protection, why
  return "the way to the proxy is not protected as asked (Network~proxyProtection" protection"):" why
halted:
  raise propagate

::routine notProtected
  signal on halt name halted
  use arg c
  if c~code~left(3) \== "48." then return .false
  return c~additional[1]~startsWith("the way to the proxy is not protected as asked")
halted:
  raise propagate

::routine socksVersion
  signal on halt name halted
  use arg route
  if route~proxy~scheme~left(6) == "socks4" then return 4
  return 5
halted:
  raise propagate

-- viaProxy's proxies that can have the command ("BIND", "UDP"), in order, an
-- Array: .nil, none, and URLs. Those of an Array that cannot are left out. What
-- is wrong in any of them is said before connecting to the first.
::routine proxiesWith
  signal on halt name halted
  use arg proxy, command, code
  if command == "BIND" then do
    others = "http https"
    none = "must have a SOCKS proxy, since no other can listen for a server socket"
  end
  else do
    others = "http https socks4 socks4a"
    none = "must have a SOCKS5 proxy, since no other passes datagrams on"
  end
  many = proxy~isA(.Array)
  if many then list = proxy
  else list = .array~of(proxy)
  if many, list~items == 0 then raise syntax 88.917 array("proxy", "must be .nil, a proxy's URL or an Array of them; found an empty Array")
  use = .array~new; open = .nil
  do i = 1 to list~last
    p = list[i]
    if p == .nil then do
      use~append(.nil)
      iterate
    end
    if many, urlParts(p~string)[1] == "OK", wordPos(.URL~new(p~string)~scheme, others) > 0 then iterate
    do
      x = .ProxyRoute~new(p, .nil, 0, .nil, code, .nil, command)
    catch c = syntax
      if many, notProtected(c) then do       -- passed over
        open = c
        iterate
      end
      if many, c~code == 88.917, c~additional[1] == "proxy" then
        raise syntax 88.917 array("proxy", "item" i c~additional[2])
      raise syntax (c~code) additional (c~additional)
    end
    use~append(p)
  end
  if use~items == 0, open \== .nil then raise syntax (code) additional (open~additional)
  if use~items == 0 then raise syntax 88.917 array("proxy", none)
  return use
halted:
  raise propagate

-- Whether the next proxy of an Array may do, after p failed with c: this one was
-- not reached, or does not have the command.
::routine anotherProxyMay
  signal on halt name halted
  use arg p, c
  if p == .nil then return .false
  if c~code~left(3) \== "48." then return .false
  if c~additional[1]~startsWith("no connection to the proxy:") then return .true
  if notProtected(c) then return .true
  return c~additional[2] == "EOPNOTSUPP" & c~additional[5] == "PROXY"
halted:
  raise propagate

-- The address where a proxy takes the datagrams of an association, as it said
-- on control: a name is looked up.
::routine relayAt
  signal on halt name halted
  use arg control, route
  control~keepAlive = .true                  -- nothing goes on it any more, and what is in between may forget it
  address = control~boundAddress
  if ipv4Bytes(address) == .nil, address~pos(":") == 0 then do
    left = route~timeLeft
    if left \== .nil then left = max(0.001, left)
    address = .Network~resolve(address, left)[1]
  end
  return outsideAddress(address, control)
halted:
  raise propagate

-- The address a proxy has named, for its own end: a proxy in a cloud may know
-- only its private address, and name that. From outside it is of no use, and
-- may be somebody else's in our own network. The address we reached the proxy
-- at is taken then, for the port it named (Rony, 26/12/2026). control is the
-- connection to the proxy.
::routine outsideAddress
  signal on halt name halted
  use arg address, control
  if privateAddress(address), \privateAddress(control~remoteAddress) then return control~remoteAddress
  return address
halted:
  raise propagate

-- Whether an address is of use only inside a network, or a machine: RFC 1918's,
-- 100.64.0.0/10 (the providers' NAT), loopback, link-local, fc00::/7.
::routine privateAddress
  signal on halt name halted
  use arg text
  parse var text text "%" .                  -- without its zone
  b = addressBytes(text)
  if b == .nil then return .false
  one = b~subchar(1)~c2d; two = b~subchar(2)~c2d
  if b~length == 4 then select
    when one == 10 | one == 127 then return .true
    when one == 172 then return two >= 16 & two <= 31
    when one == 192 then return two == 168
    when one == 169 then return two == 254
    when one == 100 then return two >= 64 & two <= 127
    otherwise return .false
  end
  if one == 252 | one == 253 then return .true
  if one == 254 then return two >= 128 & two <= 191
  return b == "00000000000000000000000000000001"x
halted:
  raise propagate

-- A host to send to, as a SOCKS5 proxy gets it.
::routine relayHost
  signal on halt name halted
  use arg host
  r = urlHost(host)
  if r[1] == "OK", host~pos("%") > 0 then r = .array~of("ERROR", "has a zone, which is this machine's own, and the proxy does not know it")
  if r[1] == "OK", r[2]~length > 255 then r = .array~of("ERROR", "is longer than 255 bytes")
  if r[1] \== "OK" then
    raise syntax 88.917 array("host", "must be a host name or an address: it" r[2]"; found" urlVisible(host))
  return r[2]
halted:
  raise propagate

-- viaProxy's peer (TCPServerSocket).
::routine checkBindPeer
  signal on halt name halted
  use arg peer
  if peer~isA(.Collection) then
    raise syntax 88.938 array("A collection of addresses", "viaProxy's peer", "one host")
  if peer~string == "" then raise syntax 88.908 array("peer")
  r = urlHost(peer~string)
  if r[1] \== "OK" then
    raise syntax 88.917 array("peer", "must be a host name or an address: it" r[2]"; found" urlVisible(peer~string))
  return
halted:
  raise propagate

::routine proxyWhere
  signal on halt name halted
  use arg host, port
  if port == 0 then return host              -- BIND's
  return host || ", port" port
halted:
  raise propagate

-- How many bytes more a SOCKS proxy's answer needs: 0, it is whole, or it is
-- none of SOCKS (socksReply says so).
::routine socksReplyNeeds
  signal on halt name halted
  use arg reply, version
  have = reply~length
  if version == 4 then return max(0, 8 - have)
  if have == 0 then return 4
  if reply~left(1) \== "05"x then return 0
  if have < 4 then return 4 - have
  if reply~subchar(2) \== "00"x then return 0  -- refused: some send no address
  select case reply~subchar(4)
    when "01"x then return 10 - have
    when "04"x then return 22 - have
    when "03"x then do
      if have == 4 then return 1
      return 7 + reply~subchar(5)~c2d - have
    end
    otherwise return 0
  end
  return
halted:
  raise propagate

-- What a whole answer says: .nil, the address and the port; or why not, the
-- error's name and the number.
::routine socksReply
  signal on halt name halted
  use arg reply, version, command
  select case command
    when "BIND" then could = "the proxy could not listen:"
    when "UDP" then could = "the proxy could not pass datagrams on:"
    otherwise could = "the proxy could not connect:"
  end
  other = .array~of("the proxy did not answer as a SOCKS" || version "proxy", "EPROTO", 0)
  code = reply~subchar(2)~c2d
  if version == 4 then do
    if reply~left(1) \== "00"x | code < 90 | code > 93 then return other
    select case code
      when 90 then return .array~of(.nil, addressText(reply~substr(5, 4)), reply~substr(3, 2)~c2d)
      when 91 then return .array~of(could "it refused or failed", "SOCKS", code)
      when 92 then return .array~of(could "it cannot reach this machine's identd", "SOCKS", code)
      otherwise return .array~of(could "this machine's identd gave another user", "EACCES", code)
    end
  end
  if reply~left(1) \== "05"x then return other
  if code \= 0 then do
    texts = .array~of("it failed", "its rules do not allow it", "the network cannot be reached", "the host cannot be reached", -
      "connection refused", "it took too many hops", "it does not make connections", "it does not take this kind of address")
    if command == "BIND" then texts[7] = "it does not listen for others"
    if command == "UDP" then texts[7] = "it has no such command"
    names = "SOCKS EACCES ENETUNREACH EHOSTUNREACH ECONNREFUSED EHOSTUNREACH EOPNOTSUPP EAFNOSUPPORT"
    if code > 8 then return .array~of(could "error" code, "SOCKS", code)
    return .array~of(could texts[code], names~word(code), code)
  end
  port = reply~right(2)~c2d
  select case reply~subchar(4)
    when "01"x then return .array~of(.nil, addressText(reply~substr(5, 4)), port)
    when "04"x then return .array~of(.nil, addressText(reply~substr(5, 16)), port)
    when "03"x then return .array~of(.nil, reply~substr(6, reply~subchar(5)~c2d), port)
    otherwise return other
  end
  return
halted:
  raise propagate

-- What nRecv has given (TCPSocket~peerStep): "OK" and the bytes, or the first
-- answer that ends it ("EOF", "ERROR"...).
::routine answeredSoFar
  signal on halt name halted
  use arg answered
  bytes = ""
  do r over answered
    select case r[1]
      when "OK" then bytes ||= r[2]
      when "AGAIN", "TIMEOUT" then nop
      otherwise return r
    end
  end
  return .array~of("OK", bytes)
halted:
  raise propagate

-- viaProxy's proxyOptions: .nil or a TLSOptions that a client can use.
::routine checkProxyOptions
  signal on halt name halted
  use arg options
  if options == .nil then return
  if \options~isA(.TLSOptions) then raise syntax 88.914 array("proxyOptions", "TLSOptions")
  call clientStaples options, "(proxyOptions)"
  return
halted:
  raise propagate

-- A Proxy-Authenticate header's challenges (RFC 9110, 11.6.1; several may
-- be in one header, between commas): an Array of Arrays, the scheme and a
-- Directory of its parameters by lowercase name, unquoted; what is no
-- parameter but a token (Negotiate's and NTLM's) is under " token".
::routine proxyChallenges
  use arg text
  out = .array~new
  tchar = xrange("a", "z") || xrange("A", "Z") || "0123456789!#$%&'*+-.^_`|~"
  i = 1; n = text~length
  loop while i <= n
    -- the scheme
    i = skipBlanks(text, i, .true)
    if i > n then leave
    e = text~verify(tchar, "N", i); if e == 0 then e = n + 1
    if e == i then do; i += 1; iterate; end   -- not a token: passed over
    params = .directory~new
    out~append(.array~of(text~substr(i, e - i), params))
    i = e
    -- its parameters, or a token68
    loop
      j = skipBlanks(text, i, .false)
      if j > n then do; i = j; leave; end
      if text~subchar(j) == "," then do
        k = skipBlanks(text, j + 1, .true)
        e = text~verify(tchar, "N", k); if e == 0 then e = n + 1
        if e == k | text~subchar(skipBlanks(text, e, .false)) \== "=" then do; i = j + 1; leave; end   -- the next challenge
        j = k
      end
      e = text~verify(tchar, "N", j); if e == 0 then e = n + 1
      name = text~substr(j, e - j)
      k = skipBlanks(text, e, .false)
      v = skipBlanks(text, k + 1, .false)      -- a token68 may end in "="; a parameter has a value
      if name == "" | text~subchar(k) \== "=" | text~subchar(k + 1) == "=" | v > n | text~subchar(v) == "," then do   -- a token68
        e = text~verify(tchar || "/", "N", j); if e == 0 then e = n + 1
        e = text~verify("=", "N", e); if e == 0 then e = n + 1
        if params[" token"] == .nil then params[" token"] = text~substr(j, e - j)
        i = max(e, j + 1); iterate
      end
      k = skipBlanks(text, k + 1, .false)
      if text~subchar(k) == '"' then do
        value = .mutableBuffer~new
        k += 1
        loop while k <= n, text~subchar(k) \== '"'
          if text~subchar(k) == "\" then k += 1
          value~append(text~subchar(k)); k += 1
        end
        value = value~string; k += 1
      end
      else do
        e = text~verify(tchar, "N", k); if e == 0 then e = n + 1
        value = text~substr(k, e - k); k = e
      end
      if params[name~lower] == .nil then params[name~lower] = value
      i = k
    end
  end
  return out

-- The bytes of a scheme's token in some challenges; "" if there is none.
::routine proxyToken
  use arg challenges, scheme
  do c over challenges
    if c[1]~lower \== scheme~lower then iterate
    token = c[2][" token"]
    if token == .nil then iterate
    do
      return token~decodeBase64
    catch syntax
      return "?"                               -- none of ours: what reads it will say so
    end
  end
  return ""

-- A token in base64, in one line.
::routine encoded
  use arg token
  return token~encodeBase64~translate("", "0d0a"x)~space(0)

-- The parameters of the first Digest whose algorithm is known, or .nil.
::routine digestChallenge
  use arg challenges
  do c over challenges
    if c[1]~lower == "digest", digestAlgorithm(c[2]) \== .nil then return c[2]
  end
  return .nil

::routine offered
  use arg challenges, scheme
  do c over challenges
    if c[1]~lower == scheme then return .true
  end
  return .false

-- Whether one of the challenges is of a kind that is known here, though it
-- may need a user or a permission.
::routine knownChallenge
  use arg challenges
  if digestChallenge(challenges) \== .nil then return .true
  return offered(challenges, "negotiate") | offered(challenges, "ntlm") | offered(challenges, "basic")

-- What can answer a proxy's challenges, in the order to be tried: an Array of
-- Arrays: "NEGOTIATE" (Kerberos), "DIGEST", "NTLM" or "BASIC"; the scheme
-- as it is sent; and Digest's parameters. The user who is logged on, as
-- Network~proxyLogon says. NTLM goes as Negotiate to a proxy that offers it
-- under no other name, as Windows itself does.
::routine proxyMethods
  use arg route, challenges
  user = route~proxy~user; logon = .Network~proxyLogon
  out = .array~new
  negotiate = offered(challenges, "negotiate"); ntlm = offered(challenges, "ntlm")
  if negotiate, user \== .nil | logon \== "NONE" then out~append(.array~of("NEGOTIATE", "Negotiate", .nil))
  digest = digestChallenge(challenges)
  if digest \== .nil, user \== .nil then out~append(.array~of("DIGEST", "Digest", digest))
  if ntlm | negotiate, user \== .nil | logon == "ALL" then do
    if ntlm then out~append(.array~of("NTLM", "NTLM", .nil))
    else out~append(.array~of("NTLM", "Negotiate", .nil))
  end
  -- a proxy that does not say what it wants: Basic
  if user \== .nil, offered(challenges, "basic") | challenges~items == 0 then out~append(.array~of("BASIC", "Basic", .nil))
  return out

-- The first character at or after i that is not a blank (nor a comma, if
-- commas too): n + 1 if none.
::routine skipBlanks
  use arg text, i, commas
  set = " " || "09"x
  if commas then set ||= ","
  p = text~verify(set, "N", i)
  if p == 0 then return text~length + 1
  return p

-- A Digest challenge's algorithm, as written in the answer, if known here:
-- MD5 (if none is named), SHA-256, SHA-512-256, and their -sess forms; .nil,
-- another.
::routine digestAlgorithm
  use arg p
  a = p["algorithm"]
  if a == .nil then return "MD5"
  known = "MD5 MD5-sess SHA-256 SHA-256-sess SHA-512-256 SHA-512-256-sess"
  w = wordPos(a~upper, known~upper)
  if w == 0 then return .nil
  return known~word(w)

-- A text inside a quoted string: '"' and "\" escaped.
::routine quotedText
  use arg text
  return text~changeStr("\", "\\")~changeStr('"', '\"')

-- RFC 8187's encoding of a UTF-8 text (for username*).
::routine digestEncoded
  use arg text
  out = .mutableBuffer~new
  keep = xrange("a", "z") || xrange("A", "Z") || "0123456789!#$&+-.^_`|~"
  do i = 1 to text~length
    c = text~subchar(i)
    if keep~pos(c) > 0 then out~append(c)
    else out~append("%" || c~c2x)
  end
  return out~string

-- An address's bytes, 4 or 16 (an IPv4 one written as IPv6: 4), or .nil.
::routine addressBytes
  use arg text
  if text~left(1) == "[", text~right(1) == "]" then text = text~substr(2, text~length - 2)
  b = ipv4Bytes(text)
  if b == .nil then b = ipv6Bytes(text)
  if b == .nil then return .nil
  if b~length == 16, b~left(12) == "00000000000000000000FFFF"x then return b~substr(13)
  return b

-- Whether host is this machine: localhost, its name, or one of its addresses.
::routine thisMachine
  signal on halt name halted
  use arg host
  b = addressBytes(host)
  if b == .nil then do
    name = host~strip("T", ".")
    if name == "localhost" | name~endsWith(".localhost") then return .true
    do
      return name == .Network~localHostName~lower
    catch c = syntax
      if c~code == 4.1 then raise halt
      return .false
    end
  end
  if b~length == 4, b~left(1) == "7F"x then return .true
  if b == "00000000000000000000000000000001"x then return .true
  do
    do a over .Network~localAddresses
      if addressBytes(a) == b then return .true
    end
  catch c = syntax
    if c~code == 4.1 then raise halt
  end
  return .false
halted:
  raise propagate

-- A proxy's URL as proxyFor gives it: a URL; "", .nil.
::routine proxyMade
  signal on halt name halted
  use arg text
  if text == "" then return .nil
  return .URL~new(text)
halted:
  raise propagate

-- What the system's settings say (sysproxy.h: an Array) for a URL of this kind
-- ("http", "https", or "ftp", which without a proxy of its own has https's): an
-- Array of the proxies' URLs, strings, in order, "" for a direct connection; empty, none. A script's "SOCKS" is SOCKS4, as the
-- browsers take it (Chromium's proxy_string_util.cc: "Default to v4 for
-- compatibility"); so is Windows' "socks=" (Chromium's proxy_config.cc);
-- macOS's own SOCKS proxy is SOCKS5 (Chromium's proxy_chain_util_apple.cc).
::routine systemProxiesFrom
  signal on halt name halted
  use arg says, kind, host, port
  list = .array~new
  select case says[1]
    when "LIST" then do
      do entry over says~section(2)
        parse var entry what name number
        if what == "direct" then do
          list~append("")
          iterate
        end
        if name~pos(":") > 0, name~left(1) \== "[" then name = "["name"]"
        if number > 0 then name ||= ":"number
        select case what
          when "http" then list~append("http://"name)
          when "socks" then list~append("socks5h://"name)
          when "socks4" then list~append("socks4://"name)
          otherwise list~append("https://"name)
        end
      end
    end
    when "SETTINGS" then do
      -- "a:1", for all; or "http=a:1;https=b:2;ftp=c:3;socks=d:4"
      if windowsLeftOut(says[3], kind, host, port) then return list
      all = ""; mine = ""; https = ""; socks = ""
      do item over says[2]~translate("  ", ";" || "09"x)~space(1)~makeArray(" ")
        parse var item what "=" name
        what = what~lower
        select
          when item~pos("=") == 0 then if all == "" then all = item
          when what == kind then mine = name
          when what == "https" then https = name
          when what == "socks" then socks = name
          otherwise nop                        -- another scheme's
        end
      end
      if mine == "", kind == "ftp" then mine = https
      if mine == "" then mine = all
      if mine \== "" then do
        if mine~pos("://") > 0 then list~append(mine)
        else list~append("http://"mine)
      end
      else if socks \== "" then do
        parse var socks "://" name
        if name == "" then name = socks
        list~append("socks4://"name)
      end
    end
    when "DESKTOP" then do
      out = desktopLeftOut(says[6], host, port)
      if says[7] == "1" then out = \out         -- KDE's: only those have the proxy
      if out then return list
      select case kind
        when "http" then mine = says[2]
        when "ftp" then if says[4] \== "" then mine = says[4]; else mine = says[3]
        otherwise mine = says[3]
      end
      if mine \== "" then do
        user = ""; password = ""
        if kind == "http", says~items > 7 then do
          user = says[8]; password = says[9]
        end
        list~append(desktopProxy(mine, "http", user, password))
      end
      -- for what has none of its own (Chromium's fallback); SOCKS5, unless it
      -- is written "socks4://"
      else if says[5] \== "" then list~append(desktopProxy(says[5], "socks5h", "", ""))
    end
    otherwise nop
  end
  return list
halted:
  raise propagate

-- pac.cls's class PacScript. pac.cls (Tom Dyer's) is next to this file; it is
-- read when the first script is to be run, as few programs need it, and by its
-- path: "pac.cls" alone could be another's, in the program's directory.
::routine pacClass
  signal on halt name halted
  class = .local["OOSOCKETS.PACSCRIPT"]
  if class \== .nil then return class
  me = .context~package~name
  file = .File~new("pac.cls", .File~new(me)~absoluteFile~parent)~absolutePath
  if \.File~new(file)~exists then
    raise syntax 48.3 additional (failureItems("pac.cls, which runs proxy scripts, is not next to oosockets.cls ("file")", "ENOENT", 0, "", "PROXY"))
  class = .Package~new(file)~findPublicClass("PACSCRIPT")
  .local["OOSOCKETS.PACSCRIPT"] = class
  return class
halted:
  raise propagate

-- What a script may ask of the network (pac.cls's resolver).
::class ScriptResolver private
::attribute late get                           -- a lookup's time was over
::method init
  expose seconds started late
  use strict arg seconds, started
  late = .false
-- A host's addresses, IPv4 and IPv6; none, an empty Array.
::method dnsResolveEx unguarded
  expose seconds started late
  signal on halt name halted
  use strict arg name
  out = .array~new
  if name == "" then return out
  left = timeLeft(seconds, started)
  if left <= 0 then return out
  do
    do a over .Network~resolve(name, left)
      if a~pos("%") == 0 then out~append(a)    -- a link's, of no use to a script
    end
  catch c = syntax
    if c~code == 4.1 then raise halt
    if timeLeft(seconds, started) <= 0 then late = .true
  end
  return out
halted:
  raise propagate
-- This machine's address, as Chromium gives it; and all of them.
::method myIpAddress unguarded
  signal on halt name halted
  list = outsideAddresses()
  if list~items == 0 then return "127.0.0.1"
  return list[1]
halted:
  raise propagate
::method myIpAddressEx unguarded
  signal on halt name halted
  return outsideAddresses()
halted:
  raise propagate

-- The path of a script that is a file's: "/a/b" or "file:///a/b"; "", a file of
-- another machine's; .nil, it is no file.
::routine scriptPath
  signal on halt name halted
  use arg address
  if address~left(1) == "/" then return address
  if address~left(7)~lower \== "file://" then return .nil
  parse value address~substr(8) with host "/" path
  if host \== "", host~lower \== "localhost" then return ""
  parse var path path "#"
  path = urlDecoded(path)
  if path == .nil then return ""
  return "/"path
halted:
  raise propagate

-- A file's script; .nil, there is none. One that is there, but cannot be read
-- or is too large, is an error. Not what is no file: a pipe would wait for ever.
::routine scriptFile
  signal on halt name halted
  use arg path, address
  if path == "" | path~pos("00"x) > 0 then return .nil
  f = .File~new(path)
  if \f~exists then return .nil
  if \f~isFile then call scriptUnusable address, "it is no file"
  size = f~length
  if size > 1048576 then call scriptUnusable address, "it is larger than 1048576 bytes"
  if size == 0 then return ""
  text = .nil
  s = .Stream~new(path)
  do
    if s~open("READ SHARED") == "READY:" then text = s~charIn(1, size)
  catch c = syntax
    if c~code == 4.1 then raise halt           -- (a HALT inside a Stream's method)
    text = .nil
  catch notready
    text = .nil
  finally
    s~close
  end
  if text == .nil then call scriptUnusable address, "it cannot be read"
  return scriptText(text)
halted:
  raise propagate

-- A script that is there, but cannot be used: 48.3 with the reason.
::routine scriptUnusable
  signal on halt name halted
  use arg address, why
  raise syntax 48.3 additional (failureItems("the proxy script" urlShown(address) "cannot be used:" why, "EINVAL", 0, "", "PROXY"))
halted:
  raise propagate

-- A script's text: one in UTF-16 (its first two bytes, the byte order mark,
-- say so) in UTF-8, as Chromium reads it; any other as it is.
::routine scriptText
  signal on halt name halted
  use arg data
  if wordPos(data~left(2)~c2x, "FFFE FEFF") == 0 then return data
  low = 0; high = 1                            -- the least significant byte first
  if data~left(2) == "FEFF"x then do; low = 1; high = 0; end
  out = .mutableBuffer~new(, data~length)
  first = 0                                    -- of a pair of surrogates
  do i = 3 to data~length - 1 by 2
    if data~subchar(i + high) == "00"x, data~subchar(i + low) < "80"x then do
      out~append(data~subchar(i + low))
      iterate
    end
    u = (data~subchar(i + high) || data~subchar(i + low))~c2d
    if u >= 55296, u < 56320 then do; first = u; iterate; end
    if u >= 56320, u < 57344, first > 0 then u = 65536 + (first - 55296) * 1024 + u - 56320
    first = 0
    select
      when u < 2048 then out~append(d2c(192 + u % 64), d2c(128 + u // 64))
      when u < 65536 then out~append(d2c(224 + u % 4096), d2c(128 + u % 64 // 64), d2c(128 + u // 64))
      otherwise out~append(d2c(240 + u % 262144), d2c(128 + u % 4096 // 64), d2c(128 + u % 64 // 64), d2c(128 + u // 64))
    end
  end
  return out~string
halted:
  raise propagate

-- This machine's addresses towards the outside, IPv4 first: those that a
-- datagram to a far address would leave from (none is sent: connect only
-- chooses the way), or, without a way out, those that it has.
::routine outsideAddresses
  signal on halt name halted
  out = .array~new
  do to over .array~of("8.8.8.8", "2001:4860:4860::8888")
    s = .nil
    do
      s = .UDPSocket~new
      s~connect(to, 53)
      a = s~localAddress
      if a~pos("%") == 0, \outsideNone(a) then out~append(a)
    catch c = syntax
      if c~code == 4.1 then raise halt
      nop                                      -- no way there
    finally
      if s \== .nil then s~close
    end
  end
  if out~items > 0 then return out
  do
    all = .Network~localAddresses
  catch c = syntax
    if c~code == 4.1 then raise halt
    return out
  end
  do six over .array~of(.false, .true)
    do a over all
      if a~pos(":") > 0 == six, a~pos("%") == 0, \outsideNone(a) then out~append(a)
    end
  end
  return out
halted:
  raise propagate

::routine outsideNone
  signal on halt name halted
  use arg a
  return a == "" | a == "0.0.0.0" | a == "::" | a == "::1" | a~left(4) == "127."
halted:
  raise propagate

-- What a script returned, "PROXY a:1; SOCKS b:2; DIRECT": as systemProxiesFrom.
-- What is none of these, or no address, is passed over, as the browsers do.
::routine scriptProxiesFrom
  signal on halt name halted
  use arg text
  list = .array~new
  do entry over text~translate(" ", "09"x)~makeArray(";")
    parse var entry what name rest
    if rest \= "" then iterate
    select case what~upper
      when "DIRECT" then do
        if name == "" then list~append("")
        iterate
      end
      when "PROXY", "HTTP" then scheme = "http"
      when "HTTPS" then scheme = "https"
      when "SOCKS", "SOCKS4" then scheme = "socks4"   -- see systemProxiesFrom
      when "SOCKS5" then scheme = "socks5h"
      otherwise iterate
    end
    if name == "" | name~verify("/?#@", "M") > 0 then iterate
    if urlParts(scheme"://"name)[1] == "OK" then list~append(scheme"://"name)
  end
  return list
halted:
  raise propagate

-- A desktop's proxy, "[SCHEME://][USER@]HOST[:PORT]" or with a blank before the
-- port (KDE), as a URL, a string: only checked later. scheme is the one it has
-- if none of those that say more is written ("http://" in KDE's is no more
-- than how it writes a host). user, password: if they are apart (GNOME).
::routine desktopProxy
  use arg text, scheme, user, password
  p = text~pos("://")
  if p > 0 then do
    given = text~left(p - 1)~lower
    text = text~substr(p + 3)
    select case given
      when "socks4", "socks4a", "socks5" then scheme = given
      when "socks", "socks5h" then scheme = "socks5h"
      otherwise nop
    end
  end
  parse var text text number .
  text = text~strip("T", "/")
  at = text~lastPos("@")
  host = text~substr(at + 1)
  if host~left(1) \== "[", host~countStr(":") > 1 then text = text~left(at)"["host"]"
  if number~dataType("W"), number > 0 then text ||= ":"number
  if user \== "", at == 0 then do
    who = urlEncoded(user, "")
    if password \== "" then who ||= ":" || urlEncoded(password, "")
    text = who"@"text
  end
  return scheme"://"text

-- Whether a desktop's list has the host: no_proxy's forms, which are those of
-- GLib too, and KDE's "<local>", any name without a dot. A URL counts as its
-- host.
::routine desktopLeftOut
  signal on halt name halted
  use arg list, host, port
  items = .array~new
  do item over list~translate("  ", "," || "09"x)~space(1)~makeArray(" ")
    if item~lower == "<local>" then do
      if host~pos(".") == 0, host~pos(":") == 0 then return .true
      iterate
    end
    p = item~pos("://")
    if p > 0 then parse value item~substr(p + 3) with item "/"
    items~append(item)
  end
  return proxyLeftOut(items~makeString("L", ","), host, port)
halted:
  raise propagate

-- Whether Windows' list of what goes without a proxy has the host: items
-- between ";" or blanks: "[scheme://]host[:port]", where "*" is any
-- characters, and "<local>", any name without a dot.
::routine windowsLeftOut
  use arg list, kind, host, port
  host = host~lower
  if host~pos(":") > 0 then host = "["host"]"
  do item over list~lower~translate("   ", ";," || "09"x)~space(1)~makeArray(" ")
    if item == "<local>" then do
      if host~pos(".") == 0, host~pos(":") == 0 then return .true
      iterate
    end
    p = item~pos("://")
    if p > 0 then do
      if item~left(p - 1) \== kind then iterate
      item = item~substr(p + 3)
    end
    p = item~lastPos(":")
    if p > item~lastPos("]"), p > 0 then do
      if item~substr(p + 1) \== port then iterate
      item = item~left(p - 1)
    end
    if item \== "", wildcardFits(item, host) then return .true
  end
  return .false

-- Whether text is what pattern says, where "*" is any characters.
::routine wildcardFits
  use arg pattern, text
  p = pattern~pos("*")
  if p == 0 then return pattern == text
  if text~left(p - 1) \== pattern~left(p - 1) then return .false
  text = text~substr(p)
  rest = pattern~substr(p + 1)
  do forever
    p = rest~pos("*")
    if p == 0 then return text~length >= rest~length & text~right(rest~length) == rest
    piece = rest~left(p - 1)
    at = 1
    if piece \== "" then at = text~pos(piece)
    if at == 0 then return .false
    text = text~substr(at + piece~length)
    rest = rest~substr(p + 1)
  end

-- Whether no_proxy's list has host (and port; .nil, not known). There is no
-- standard, and the programs differ; this takes what any of them writes:
-- items between commas or blanks; "*", all; a name, that host and those under
-- it, "example.com", ".example.com" or "*.example.com"; an address, or a
-- network, "10.0.0.0/8"; and after any, ":port", for that port alone.
::routine proxyLeftOut
  signal on halt name halted
  use arg list, host, port
  b = addressBytes(host)
  host = host~strip("T", ".")
  do item over list~translate("  ", "," || "09"x)~space(1)~makeArray(" ")
    if item == "" then iterate
    if item == "*" then return .true
    p = item~lastPos(":")
    if p > 0, item~countStr(":") == 1 | item~subchar(max(1, p - 1)) == "]" then do
      if item~substr(p + 1) \== port then iterate
      item = item~left(p - 1)
    end
    parse var item address "/" bits
    a = addressBytes(address)
    if a \== .nil | b \== .nil then do       -- an address is only compared with another
      if a == .nil | b == .nil then iterate
      if item~pos("/") == 0 then bits = 8 * a~length
      else if bits == "" | bits~length > 3 | bits~verify("0123456789") > 0 then iterate
      if a~length == b~length, a~c2x~x2b~left(bits) == b~c2x~x2b~left(bits) then return .true
      iterate
    end
    if item~left(2) == "*." then item = item~substr(3)
    r = .Network~nToASCII(item~strip("L", ".")~strip("T", "."))
    if r[1] \== "OK" then iterate
    name = r[2]~lower
    if name \== "", host == name | host~endsWith("."name) then return .true
  end
  return .false
halted:
  raise propagate


/*============================================================================*/
/* URL (R10): a URL and its parts                                             */
/*============================================================================*/

/* u = .URL~new("https://ana:p%40ss@example.com:8443/a%20b?q=1#end")

   scheme "https"; user "ana" and password "p@ss", decoded; host
   "example.com"; port 8443; path "/a%20b", query "q=1" and fragment "end",
   as the URL writes them, since decoded a "%2F" could not be told from a
   "/" (decode does it, once the program has taken them apart). What is not
   there is .nil, but the port, the scheme's own where it has one, and the
   path, "/" for HTTP and WebSocket and "" for the others. Each can be set.

   Only URLs with a host, "scheme://host...". RFC 3986, and strictly: what
   programs are known to read each in its own way (a backslash, two "@", a
   blank, an IPv4 address such as 127.1 or 0x7f.1) is refused, 88.917, never
   guessed, since the program that checks a URL and the one that follows it
   must see the same host. Two things more than RFC 3986: characters that
   are not ASCII, in UTF-8, are converted (the host as Network~toASCII does,
   the others to their "%XX"), and "[" and "]" are taken as they are after
   the host, where they are common and nobody disagrees.                     */
::class URL public

/** encode(text [, keep]): text with every byte but the letters, digits,
    "-", ".", "_" and "~" of ASCII, and those of keep, as "%XX". */
::method encode class unguarded
  use strict arg text, keep = ""
  return urlEncoded(text~string, keep~string)

/** decode(text): text with each "%XX" as the byte it stands for. A "+" is
    a "+". */
::method decode class unguarded
  use strict arg text
  text = text~string
  out = urlDecoded(text)
  if out == .nil then
    raise syntax 88.917 array("text", 'must have two hexadecimal digits after each "%"; found' urlVisible(text))
  return out

/** new(url) */
::method init
  signal on halt name halted
  use strict arg url
  url = url~string
  r = urlParts(url)
  if r[1] \== "OK" then
    raise syntax 88.917 array("url", "must be a URL:" r[2]"; found" urlShown(url))
  self~setParts(r)
  return
halted:
  raise propagate

-- What urlParts returned.
::method setParts private
  expose scheme user password host port path query fragment
  use arg r
  scheme = r[2]; user = r[3]; password = r[4]; host = r[5]; port = r[6]
  path = r[7]; query = r[8]; fragment = r[9]

/** The scheme, in lowercase. */
::attribute scheme get
::method "scheme="
  expose scheme
  use strict arg value
  value = value~string
  if \urlScheme(value) then
    raise syntax 88.917 array("scheme", 'must be a letter, and letters, digits, "+", "-" or "."; found' urlVisible(value))
  scheme = value~lower

/** Who, decoded; .nil if the URL has none. Without a user there is no
    password: setting .nil takes both away. */
::attribute user get
::method "user="
  expose user password
  use strict arg value
  if value == .nil then password = .nil
  else value = value~string
  user = value

::attribute password get
::method "password="
  expose user password
  use strict arg value
  if value \== .nil then do
    value = value~string
    if user == .nil then user = ""
  end
  password = value

/** A host name in its ASCII form, in lowercase, or an address, an IPv6 one
    without brackets: what the sockets' new takes. */
::attribute host get
::method "host="
  expose host
  signal on halt name halted
  use strict arg value
  value = value~string
  r = urlHost(value)
  if r[1] \== "OK" then
    raise syntax 88.917 array("host", "must be a host name or an address: it" r[2]"; found" urlVisible(value))
  host = r[2]
  return
halted:
  raise propagate

/** The port; the scheme's own if the URL gives none, .nil if the scheme
    has none here. Setting .nil goes back to the scheme's. */
::method port
  expose scheme port
  use strict arg
  if port \== .nil then return port
  return urlDefaultPort(scheme)
::method "port="
  expose port
  use strict arg value
  if value \== .nil then do
    r = urlPort(value~string)
    if r[1] \== "OK" | value~string == "" then
      raise syntax 88.917 array("port", "must be .nil or a whole number from 1 to 65535; found" urlVisible(value~string))
    value = r[2]
  end
  port = value

::method path
  expose scheme path
  use strict arg
  if path == "", wordPos(scheme, "http https ws wss") > 0 then return "/"
  return path
::method "path="
  expose path
  use strict arg value
  value = value~string
  if value \== "", value~left(1) \== "/" then
    raise syntax 88.917 array("path", 'must be "" or begin with "/"; found' urlVisible(value))
  path = self~checkPart("path", value)

::attribute query get
::method "query="
  expose query
  use strict arg value
  if value \== .nil then value = self~checkPart("query", value~string)
  query = value

::attribute fragment get
::method "fragment="
  expose fragment
  use strict arg value
  if value \== .nil then value = self~checkPart("fragment", value~string)
  fragment = value

::method checkPart private
  use arg what, value
  r = urlPart(value, what)
  if r[1] == "OK" then return r[2]
  raise syntax 88.917 array(what, "must be written as in a URL: it has" r[2]"; found" urlVisible(value))

/** resolve(reference): the URL that reference, one in a page or in a
    redirection of this URL, stands for: a new URL (RFC 3986, 5.2). */
::method resolve
  expose scheme user password host port query
  signal on halt name halted
  use strict arg reference
  reference = reference~string
  first = reference~verify(":/?#", "M")
  if first > 0, reference~subchar(first) == ":" then r = urlParts(reference)
  else if reference~left(2) == "//" then r = urlParts(scheme":"reference)
  else do
    r = urlTail(reference)
    if r[1] == "OK" then do
      p = r[2]; q = r[3]
      select
        when p == "" then do
          p = self~path
          if q == .nil then q = query
        end
        when p~left(1) == "/" then p = urlWithoutDots(p)
        otherwise
          base = self~path
          if base == "" then base = "/"
          p = urlWithoutDots(base~left(base~lastPos("/")) || p)
      end
      r = .array~of("OK", scheme, user, password, host, port, p, q, r[4])
    end
  end
  if r[1] \== "OK" then
    raise syntax 88.917 array("reference", "must be a URL or a relative one:" r[2]"; found" urlShown(reference))
  if first > 0 then r[7] = urlWithoutDots(r[7])
  new = self~copy
  new~setParts(r)
  return new
halted:
  raise propagate

/** The URL, its password too, so that new makes the same one of it; the
    port only if it is not the scheme's own. */
::method string
  expose scheme user password path query fragment
  use strict arg
  s = scheme"://"
  if user \== .nil then do
    s ||= urlEncoded(user, "!$&'()*+,;=")
    if password \== .nil then s ||= ":" || urlEncoded(password, "!$&'()*+,;=:")
    s ||= "@"
  end
  s ||= self~authority || self~path
  if query \== .nil then s ||= "?" || query
  if fragment \== .nil then s ||= "#" || fragment
  return s

::method makeString
  use strict arg
  return self~string

-- host[:port], as HTTP's Host header has them
::method authority package
  expose scheme host port
  s = host
  if s~pos(":") > 0 then do
    parse var s address "%" zone
    s = "["address
    if zone \== "" then s ||= "%25" || urlEncoded(zone, "")
    s ||= "]"
  end
  if port \== .nil, port \== urlDefaultPort(scheme) then s ||= ":"port
  return s

-- What an HTTP request asks for: the path and the query.
::method target package
  expose query
  if query == .nil then return self~path
  return self~path"?"query

-- A URL's parts: "OK" and scheme, user, password, host, port, path, query
-- and fragment (.nil for what it does not have), or "ERROR" and what is
-- wrong with it, which never shows the password.
::routine urlParts
  signal on halt name halted
  use arg url
  if url == "" then return .array~of("ERROR", "it is empty")
  p = url~pos(":")
  if p == 0 then return .array~of("ERROR", 'it has no scheme, such as "https://"')
  scheme = url~left(p - 1)
  if \urlScheme(scheme) then return .array~of("ERROR", 'it does not begin with a scheme, such as "https://"')
  if url~substr(p + 1, 2) \== "//" then return .array~of("ERROR", 'it has no "//" and host after its scheme')
  rest = url~substr(p + 3)
  p = rest~verify("/?#", "M")
  if p == 0 then p = rest~length + 1
  authority = rest~left(p - 1)
  tail = urlTail(rest~substr(p))
  user = .nil; password = .nil
  if authority~countStr("@") > 1 then
    return .array~of("ERROR", 'it has more than one "@" before its path (in a user or a password, "@" is written %40)')
  p = authority~pos("@")
  if p > 0 then do
    who = authority~left(p - 1)
    authority = authority~substr(p + 1)
    p = who~pos(":")
    if p > 0 then do
      r = urlPart(who~substr(p + 1), "password")
      -- not which character it is: it is the password's
      if r[1] \== "OK" then return .array~of("ERROR", 'its password has a character that has to be written %XX, or a "%" that is not one')
      password = urlDecoded(r[2])
      who = who~left(p - 1)
    end
    r = urlPart(who, "user")
    if r[1] \== "OK" then return .array~of("ERROR", "its user has" r[2])
    user = urlDecoded(r[2])
  end
  if authority~left(1) == "[" then do
    p = authority~pos("]")
    if p == 0 then return .array~of("ERROR", 'its host has no "]"')
    host = authority~substr(2, p - 2)
    after = authority~substr(p + 1)
    if after \== "", after~left(1) \== ":" then return .array~of("ERROR", 'it has something between "]" and its port or path')
    portText = after~substr(2)
    if host~pos(":") == 0 then return .array~of("ERROR", "its host has brackets, which are only for an IPv6 address")
    p = host~pos("%")
    if p > 0 then do                         -- RFC 6874: [fe80::1%25eth0]
      zone = host~substr(p + 3)
      if host~substr(p, 3) \== "%25" | zone == "" | zone~verify(urlUnreserved() || "%") > 0 then zone = .nil
      else zone = urlDecoded(zone)
      if zone == .nil then return .array~of("ERROR", "its host has a zone that is not %25 and its name")
      host = host~left(p) || zone
    end
  end
  else do
    if authority~countStr(":") > 1 then
      return .array~of("ERROR", 'it has more than one ":" in its host and port (an IPv6 address is written in brackets)')
    p = authority~pos(":")
    if p == 0 then p = authority~length + 1
    host = authority~left(p - 1)
    portText = authority~substr(p + 1)
  end
  h = urlHost(host)
  if h[1] \== "OK" then return .array~of("ERROR", "its host" h[2])
  port = urlPort(portText)
  if port[1] \== "OK" then return .array~of("ERROR", "its port" port[2])
  if tail[1] \== "OK" then return tail
  return .array~of("OK", scheme~lower, user, password, h[2], port[2], tail[2], tail[3], tail[4])
halted:
  raise propagate

-- path[?query][#fragment]: "OK" and the three, or "ERROR" and why not.
::routine urlTail
  use arg text
  fragment = .nil; query = .nil
  p = text~pos("#")
  if p > 0 then do
    r = urlPart(text~substr(p + 1), "fragment")
    if r[1] \== "OK" then return .array~of("ERROR", "its fragment has" r[2])
    fragment = r[2]
    text = text~left(p - 1)
  end
  p = text~pos("?")
  if p > 0 then do
    r = urlPart(text~substr(p + 1), "query")
    if r[1] \== "OK" then return .array~of("ERROR", "its query has" r[2])
    query = r[2]
    text = text~left(p - 1)
  end
  r = urlPart(text, "path")
  if r[1] \== "OK" then return .array~of("ERROR", "its path has" r[2])
  return .array~of("OK", r[2], query, fragment)

::routine urlScheme
  use arg text
  letters = "abcdefghijklmnopqrstuvwxyz"
  text = text~lower
  if text == "" then return .false
  return letters~pos(text~left(1)) > 0 & text~verify(letters"0123456789+-.") == 0

-- The port of a URL that gives none (IANA's; 1080 for the proxies').
::routine urlDefaultPort
  use arg scheme
  ports = "http 80 https 443 ws 80 wss 443 ftp 21 ftps 990 socks 1080 socks4 1080 socks4a 1080 socks5 1080 socks5h 1080" -
          "smtp 25 smtps 465 imap 143 imaps 993 pop3 110 pop3s 995 ldap 389 ldaps 636 ssh 22 sftp 22 telnet 23"
  p = wordPos(scheme, ports)
  if p == 0 then return .nil
  return ports~word(p + 1)

-- "OK" and the port (.nil for ""), or "ERROR" and what it is not.
::routine urlPort
  use arg text
  if text == "" then return .array~of("OK", .nil)
  bad = .array~of("ERROR", "is not a whole number from 1 to 65535")
  if text~verify("0123456789") > 0 then return bad
  text = text~strip("L", "0")
  if text == "" | text~length > 5 then return bad
  if text > 65535 then return bad
  return .array~of("OK", text)

-- A host, an IPv6 address without its brackets: "OK" and how the sockets
-- take it, or "ERROR" and what is wrong with it.
::routine urlHost
  signal on halt name halted
  use arg host
  if host == "" then return .array~of("ERROR", "is empty")
  if host~verify(xrange("00"x, "1F"x) || "7F"x, "M") > 0 then return .array~of("ERROR", "has a control character")
  if host~pos(":") > 0 then do
    parse var host address "%" zone
    address = address~lower
    if address~verify("0123456789abcdef:.") > 0 | ipv6Bytes(address) == .nil | (host~pos("%") > 0 & zone == "") then
      return .array~of("ERROR", "is not an IPv6 address")
    if zone~verify(xrange("21"x, "7E"x)) > 0 then
      return .array~of("ERROR", "has a zone that is not a name")
    if zone \== "" then address ||= "%" || zone
    return .array~of("OK", address)
  end
  if host~verify(xrange("00"x, "7F"x)) > 0 then do
    r = .Network~nToASCII(host)
    if r[1] \== "OK" then return .array~of("ERROR", "is not a host name:" r[2])
    host = r[2]
  end
  host = host~lower
  p = host~verify("abcdefghijklmnopqrstuvwxyz0123456789-_.")
  if p > 0 then
    return .array~of("ERROR", "has" urlCharacter(host~subchar(p))', and only letters, digits, "-", "_" and "." may be in a name')
  name = host
  if name~right(1) == "." then name = name~left(name~length - 1)
  if name == "" | ("."name".")~pos("..") > 0 then return .array~of("ERROR", "has an empty label")
  -- What ends in a number is an address, and must be one that every program
  -- reads alike: not 127.1, 0x7f.1, 2130706433 or 010.0.0.1.
  last = name~substr(name~lastPos(".") + 1)
  if last~verify("0123456789") == 0 | (last~left(2) == "0x" & last~substr(3)~verify("0123456789abcdef") == 0) then do
    v4 = ipv4Bytes(host)
    if v4 \== .nil then
      if v4~subchar(1)~c2d"."v4~subchar(2)~c2d"."v4~subchar(3)~c2d"."v4~subchar(4)~c2d \== host then v4 = .nil
    if v4 == .nil then
      return .array~of("ERROR", "ends in a number and is not an IPv4 address: four numbers from 0 to 255, without leading zeros")
  end
  return .array~of("OK", host)
halted:
  raise propagate

-- A part as a URL writes it: "OK" and the part, what is not ASCII in it
-- encoded, or "ERROR" and what it has that cannot be there.
::routine urlPart
  use arg text, what
  allowed = urlUnreserved()"!$&'()*+,;="
  select case what
    when "user"     then nop
    when "password" then allowed ||= ":"
    when "path"     then allowed ||= ":@/[]"
    otherwise            allowed ||= ":@/[]?"
  end
  if text~verify(allowed) == 0 then return .array~of("OK", text)
  out = .mutableBuffer~new
  i = 1
  do while i <= text~length
    p = text~verify(allowed, "N", i)
    if p == 0 then p = text~length + 1
    out~append(text~substr(i, p - i))
    i = p
    if i > text~length then leave
    ch = text~subchar(i)
    select
      when ch == "%" then do
        if \urlEscape(text, i) then
          return .array~of("ERROR", 'a "%" without two hexadecimal digits after it (the character itself is written %25)')
        out~append(text~substr(i, 3))
        i += 3
      end
      when ch >>= "80"x then do
        n = utf8Size(text, i)
        if n == 0 then return .array~of("ERROR", "something that is not in UTF-8 (the byte is written %"ch~c2x")")
        out~append(urlEncoded(text~substr(i, n), ""))
        i += n
      end
      otherwise return .array~of("ERROR", urlCharacter(ch)", which has to be written %"ch~c2x)
    end
  end
  return .array~of("OK", out~string)

-- A character that is not where it can be, for an error's text.
::routine urlCharacter
  use arg ch
  if ch == " " then return "a blank"
  if ch << " " | ch == "7F"x then return "a control character"
  if ch == '"' then return "a quote"
  return 'a "'ch'"'

-- Whether there is a "%XX" at i.
::routine urlEscape
  use arg text, i
  if i + 2 > text~length then return .false
  return text~substr(i + 1, 2)~verify("0123456789ABCDEFabcdef") == 0

::routine urlUnreserved
  return "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~"

::routine urlEncoded
  use arg text, keep
  keep ||= urlUnreserved()
  if text~verify(keep) == 0 then return text
  out = .mutableBuffer~new
  do i = 1 to text~length
    ch = text~subchar(i)
    if keep~pos(ch) > 0 then out~append(ch)
    else out~append("%", ch~c2x)
  end
  return out~string

-- .nil if a "%" is not followed by two hexadecimal digits.
::routine urlDecoded
  use arg text
  p = text~pos("%")
  if p == 0 then return text
  out = .mutableBuffer~new
  begin = 1
  do while p > 0
    if \urlEscape(text, p) then return .nil
    out~append(text~substr(begin, p - begin), text~substr(p + 1, 2)~x2c)
    begin = p + 3
    p = text~pos("%", begin)
  end
  return out~append(text~substr(begin))~string

-- A path without its "." and ".." segments (RFC 3986, 5.2.4); "%2E" is a
-- "." too.
::routine urlWithoutDots
  use arg path
  if path == "" then return ""
  segments = .array~new
  begin = 2
  do until last
    p = path~pos("/", begin)
    last = p == 0
    if last then p = path~length + 1
    segment = path~substr(begin, p - begin)
    begin = p + 1
    select case segment~caselessChangeStr("%2E", ".")
      when "." then if last then segments~append("")
      when ".." then do
        if segments~items > 0 then segments~delete(segments~last)
        if last then segments~append("")
      end
      otherwise segments~append(segment)
    end
  end
  return "/" || segments~makeString("L", "/")

-- A URL for an error's text, without its password. Whatever is wrong with
-- the URL, and wherever it seems to end: all from the first ":" after the
-- scheme to the last "@".
::routine urlShown
  use arg url
  begin = 1
  p = url~pos("://")
  if p > 0, p == url~pos(":") then begin = p + 3
  at = url~lastPos("@")
  colon = url~pos(":", begin)
  if colon > 0, at > colon then url = url~left(colon) || "***" || url~substr(at)
  return urlVisible(url)

-- A text for an error's: its control characters as %XX, and what is not
-- UTF-8 as Rexx writes it.
::routine urlVisible
  use arg text
  controls = xrange("00"x, "1F"x) || "7F"x
  if text~verify(controls, "M") > 0 then do
    out = .mutableBuffer~new
    do i = 1 to text~length
      ch = text~subchar(i)
      if controls~pos(ch) > 0 then out~append("%", ch~c2x)
      else out~append(ch)
    end
    text = out~string
  end
  return shownBytes(text)


/*============================================================================*/
/* DNS (Network~lookup): the question, the exchange, the answer               */
/*============================================================================*/

-- The types lookup asks for, and their numbers.
::routine dnsTypes
  t = .stringTable~new
  t["A"] = 1; t["NS"] = 2; t["CNAME"] = 5; t["PTR"] = 12
  t["MX"] = 15; t["TXT"] = 16; t["AAAA"] = 28; t["SRV"] = 33
  return t

-- The name of a type number: dnsTypes', or RFC 3597's "TYPE" and the number.
::routine dnsTypeName
  use arg code
  t = dnsTypes()
  name = t~index(code)
  if name == .nil then return "TYPE"code
  return name

-- What a name server's answer code means.
::routine dnsErrorText
  use arg code
  select case code
    when "FORMERR" then return "the name server did not understand the question"
    when "SERVFAIL" then return "the name server failed"
    when "NOTIMP" then return "the name server does not answer this question"
    when "REFUSED" then return "the name server refused the question"
    when "BADANSWER" then return "the name server's answer could not be read"
    otherwise return "the name server answered with error" code
  end

-- A name as the DNS writes it: each label after its length, then a zero
-- byte. .nil if it cannot be one (an empty label, a label of more than 63
-- bytes, more than 255 in all). "." is the root, and a name may end with
-- the root's dot. In a label, "\." is a dot, "\\" a backslash and "\DDD" the
-- byte of that decimal value, as zone files write them (and dnsName).
::routine dnsEncode
  use arg name
  out = ""
  if name \== "." then do
    label = ""
    ended = .false                       -- by the root's dot
    i = 1
    n = name~length
    loop while i <= n
      c = name~subchar(i)
      select
        when c == "." then do
          if label == "" | label~length > 63 then return .nil
          out ||= label~length~d2c || label
          label = ""
          ended = i == n
        end
        when c == "\" then do
          d = name~substr(i + 1, 3)
          if d~length == 3, d~verify("0123456789") == 0 then do
            if d > 255 then return .nil
            label ||= d~d2c
            i += 3
          end
          else do
            if i == n then return .nil
            -- a digit begins "\DDD", three of them (RFC 1035, 5.1)
            if d~left(1)~verify("0123456789") == 0 then return .nil
            label ||= name~subchar(i + 1)
            i += 1
          end
        end
        otherwise label ||= c
      end
      i += 1
    end
    if \ended then do
      if label == "" | label~length > 63 then return .nil
      out ||= label~length~d2c || label
    end
  end
  out ||= "00"x
  if out~length > 255 then return .nil
  return out

-- Where in a name (text) the "_service._tcp" or "._udp" pair begins that
-- has the name of an instance before it (RFC 6763, 4.3); 1 if there is none.
::routine dnsServiceAt
  use arg name
  starts = .array~of(1)
  i = 1
  do while i <= name~length
    c = name~subchar(i)
    if c == "\" then i += 1                    -- "\.": part of a label
    else if c == "." then starts~append(i + 1)
    i += 1
  end
  starts~append(name~length + 2)
  do k = starts~items - 2 to 2 by -1
    if dnsServicePair(name~substr(starts[k], starts[k + 1] - starts[k] - 1), -
                      name~substr(starts[k + 1], starts[k + 2] - starts[k + 1] - 1)) then return starts[k]
  end
  return 1

::routine dnsServicePair
  use arg service, proto
  if service~left(1) \== "_" | service~length < 2 then return .false
  proto = proto~lower
  return proto == "_tcp" | proto == "_udp"

-- The label of a service's instance as text: UTF-8 as it is, and as "\DDD"
-- only the bytes that are not, control characters, and the characters that
-- are not seen (format characters, as U+202E, which could disguise a name).
::routine dnsInstance
  use arg label
  out = ""
  i = 1
  do while i <= label~length
    c = label~subchar(i)
    n = utf8Size(label, i)
    select
      when n == 0 then show = .false
      when n == 1 then show = c >>= " " & c \== "7F"x
      otherwise show = \unseen(label~substr(i, n))
    end
    n = max(n, 1)
    select
      when c == "." | c == "\" then out ||= "\"c
      when show then out ||= label~substr(i, n)
      otherwise
        do k = i for n
          out ||= "\"label~subchar(k)~c2d~right(3, "0")
        end
    end
    i += n
  end
  return out

-- Is a character (in UTF-8, not ASCII) a control or format character
-- (Unicode's Cc and Cf), or a line or paragraph separator?
::routine unseen
  use arg c
  b = c~c2x~x2b
  select case c~length
    when 2 then n = (b~substr(4, 5) || b~substr(11, 6))~b2x~x2d
    when 3 then n = (b~substr(5, 4) || b~substr(11, 6) || b~substr(19, 6))~b2x~x2d
    otherwise n = (b~substr(6, 3) || b~substr(11, 6) || b~substr(19, 6) || b~substr(27, 6))~b2x~x2d
  end
  ranges = .array~of((128, 159), (173, 173), (1536, 1541), (1564, 1564), (1757, 1757), (1807, 1807), -
                     (2192, 2193), (2274, 2274), (6158, 6158), (8203, 8207), (8232, 8238), (8288, 8303), -
                     (65279, 65279), (65529, 65531), (69821, 69821), (69837, 69837), (78896, 78911), -
                     (113824, 113827), (119155, 119162), (917504, 917631))
  do x over ranges
    if n < x[1] then return .false
    if n <= x[2] then return .true
  end
  return .false

-- A label as text: see dnsEncode.
::routine dnsLabel
  use arg label
  if label~verify("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == 0 then return label
  out = ""
  do i = 1 to label~length
    c = label~subchar(i)
    select
      when c == "." | c == "\" then out ||= "\"c
      when c <<= " " | c >>= "7f"x then out ||= "\"c~c2d~right(3, "0")
      otherwise out ||= c
    end
  end
  return out

-- The question: a header (id, recursion desired, one question, and one
-- additional record if edns), the name, the type, class IN; with edns an
-- OPT record that says answers of up to 1232 bytes fit (the size DNS Flag
-- Day 2020 agreed on).
::routine dnsQuery
  use arg id, encoded, code, edns
  q = id || "0100"x || "0001"x || "0000"x || "0000"x
  if edns then q ||= "0001"x
  else q ||= "0000"x
  q ||= encoded || code~d2c(2) || "0001"x
  if edns then q ||= "00"x || "0029"x || "04D0"x || "00000000"x || "0000"x
  return q

-- Asks one server: "OK" and the records; "NXDOMAIN"; "TIMEOUT"; "ERROR"
-- and a socket's 48.3 additional (5 items); or an answer code's name
-- ("SERVFAIL"...) and its number; "BADANSWER" for an answer that is not one.
::routine dnsAsk
  signal on halt name halted          -- to the caller: see "Lookups" in oosockets.cpp
  use arg host, port, query, code, wait
  reply = dnsUdp(host, port, query, wait)
  if reply~isA(.array) then return reply
  if reply~subchar(3)~bitAnd("02"x) == "02"x then do   -- truncated: by TCP
    reply = dnsTcp(host, port, query, wait)
    if reply~isA(.array) then return reply
    if \dnsMatches(reply, query) then return .array~of("BADANSWER", 0)
  end
  rcode = reply~subchar(4)~c2d // 16
  select
    when rcode == 0 then do
      records = dnsRecords(reply, code)
      if records == .nil then return .array~of("BADANSWER", 0)
      return .array~of("OK", records)
    end
    when rcode == 3 then return .array~of("NXDOMAIN")
    otherwise
      names = .array~of("FORMERR", "SERVFAIL", "NXDOMAIN", "NOTIMP", "REFUSED", -
                        "YXDOMAIN", "YXRRSET", "NXRRSET", "NOTAUTH", "NOTZONE", "DSOTYPENI")
      if rcode <= names~items then return .array~of(names[rcode], rcode)
      return .array~of("RCODE" rcode, rcode)
  end
halted:
  raise propagate

-- Is reply the answer to query? The same id, an answer (QR), and the same
-- question (names compared without regard to case).
::routine dnsMatches
  use arg reply, query
  if reply~length < 12 then return .false
  if reply~left(2) \== query~left(2) then return .false
  if reply~subchar(3)~bitAnd("80"x) \== "80"x then return .false
  if reply~substr(5, 2) \== "0001"x then return .false
  qlen = dnsEncodedLength(query, 13) + 4
  if reply~length < 12 + qlen then return .false
  return reply~substr(13, qlen)~caselessEquals(query~substr(13, qlen))

-- The length of an uncompressed name at pos (the question's own).
::routine dnsEncodedLength
  use arg msg, pos
  start = pos
  loop while pos <= msg~length
    n = msg~subchar(pos)~c2d
    if n == 0 then return pos - start + 1
    pos += n + 1
  end
  return 0

-- One exchange over UDP: the answer, .nil when wait runs out first, or
-- .array~of("ERROR", ...) when the socket fails (connection refused: no
-- server there; no IPv6 on this machine). A socket on the server's own
-- family, connected to it, so that only its datagrams are received;
-- datagrams that are not the answer are dropped.
::routine dnsUdp
  signal on halt name halted          -- to the caller: see "Lookups" in oosockets.cpp
  use arg host, port, query, wait
  u = .nil
  do
    if host~pos(":") > 0 then u = .UDPSocket~new(0, "::")
    else u = .UDPSocket~new(0, "0.0.0.0")
    u~connect(host, port)
    u~send(query)
    started = .DateTime~new
    loop
      rest = wait - (.DateTime~new - started)~totalSeconds
      if rest <= 0 then return .array~of("TIMEOUT")
      u~receiveTimeout = rest
      d = u~receive
      if d == .nil then return .array~of("TIMEOUT")
      if dnsMatches(d~data, query) then return d~data
    end
  catch c = syntax
    if c~code \== 48.3 then raise propagate
    a = .array~of("ERROR"); a~appendAll(c~additional)
    return a
  finally
    if u \== .nil then u~close
  end
halted:
  raise propagate

-- The same over TCP (RFC 1035 4.2.2: each message after its length, two
-- bytes), for an answer that did not fit in a datagram.
::routine dnsTcp
  signal on halt name halted          -- to the caller: see "Lookups" in oosockets.cpp
  use arg host, port, query, wait
  s = .nil
  do
    s = .TCPSocket~new(host, port, wait)
    s~readTimeout = wait; s~writeTimeout = wait
    s~charOut(query~length~d2c(2) || query)
    n = s~charIn(, 2)
    if n~length < 2 then return .array~of("TIMEOUT")
    reply = s~charIn(, n~c2d)
    if reply~length < n~c2d then return .array~of("TIMEOUT")
    return reply
  catch c = syntax
    if c~code \== 48.3 then raise propagate
    if c~additional[2] == "ETIMEDOUT" then return .array~of("TIMEOUT")
    a = .array~of("ERROR"); a~appendAll(c~additional)
    return a
  finally
    if s \== .nil then s~close
  end
halted:
  raise propagate

-- A name at pos of msg, following pointers (compression): .array~of(name,
-- where what follows it begins), or .nil if it is not one.
::routine dnsName
  use arg msg, pos
  labels = .array~new
  next = 0; jumps = 0; size = 0
  loop
    if pos > msg~length then return .nil
    n = msg~subchar(pos)~c2d
    select
      when n == 0 then do
        if next == 0 then next = pos + 1
        leave
      end
      when n >= 192 then do
        if pos + 1 > msg~length then return .nil
        if next == 0 then next = pos + 2
        jumps += 1
        if jumps > 127 then return .nil
        pos = msg~substr(pos, 2)~c2d - 49152 + 1
      end
      when n >= 64 then return .nil
      otherwise
        if pos + n > msg~length then return .nil
        labels~append(msg~substr(pos + 1, n))
        size += n + 1
        if size > 255 then return .nil
        pos += n + 1
    end
  end
  if labels~items == 0 then return .array~of(".", next)
  instances = 0                              -- how many labels come before a "_service._tcp" pair
  do k = labels~items - 1 to 2 by -1 while instances == 0
    if dnsServicePair(labels[k], labels[k + 1]) then instances = k - 1
  end
  do k = 1 to labels~items
    if k <= instances then labels[k] = dnsInstance(labels[k])
    else labels[k] = dnsLabel(labels[k])
  end
  return .array~of(labels~makeString("L", "."), next)

-- The records of the answer of type code (class IN), as .DNSRecord; .nil
-- if the answer cannot be read.
::routine dnsRecords
  use arg msg, code
  numeric digits 12                          -- a TTL has 32 bits
  if msg~length < 12 then return .nil
  questions = msg~substr(5, 2)~c2d
  answers = msg~substr(7, 2)~c2d
  pos = 13
  do questions
    n = dnsName(msg, pos)
    if n == .nil then return .nil
    pos = n[2] + 4
  end
  records = .array~new
  do answers
    n = dnsName(msg, pos)
    if n == .nil then return .nil
    pos = n[2]
    if pos + 9 > msg~length then return .nil
    type = msg~substr(pos, 2)~c2d
    class = msg~substr(pos + 2, 2)~c2d
    ttl = msg~substr(pos + 4, 4)~c2d
    size = msg~substr(pos + 8, 2)~c2d
    at = pos + 10
    if at + size - 1 > msg~length then return .nil
    if type == code, class == 1 then do
      record = dnsRecord(n[1], type, ttl, msg, at, size)
      if record == .nil then return .nil
      records~append(record)
    end
    pos = at + size
  end
  return records

-- One record's data (at, size bytes of msg), as a .DNSRecord; .nil if it
-- is not one of its type. rdata is the record's own bytes: a name in them
-- is written out in full, whatever way the server compressed it (a pointer
-- means nothing outside its answer; RFC 3597, 4; Rony, 8/12/2026).
::routine dnsRecord
  use arg name, code, ttl, msg, at, size
  v = .directory~new
  rdata = msg~substr(at, size)
  v~rdata = rdata
  type = dnsTypeName(code)
  select case type
    when "A" then do
      if size \== 4 then return .nil
      v~address = rdata~subchar(1)~c2d"."rdata~subchar(2)~c2d"."rdata~subchar(3)~c2d"."rdata~subchar(4)~c2d
      data = v~address
    end
    when "AAAA" then do
      if size \== 16 then return .nil
      v~address = ipv6Text(rdata)
      data = v~address
    end
    when "CNAME", "NS", "PTR" then do
      n = dnsName(msg, at)
      if n == .nil then return .nil
      if n[2] > at + size then return .nil
      v~host = n[1]
      data = v~host
      v~rdata = dnsEncode(v~host)
      if v~rdata == .nil then return .nil
    end
    when "MX" then do
      if size < 3 then return .nil
      v~preference = rdata~left(2)~c2d
      n = dnsName(msg, at + 2)
      if n == .nil then return .nil
      if n[2] > at + size then return .nil
      v~host = n[1]
      data = v~preference v~host
      full = dnsEncode(v~host)
      if full == .nil then return .nil
      v~rdata = rdata~left(2) || full
    end
    when "SRV" then do
      if size < 7 then return .nil
      v~priority = rdata~substr(1, 2)~c2d
      v~weight = rdata~substr(3, 2)~c2d
      v~port = rdata~substr(5, 2)~c2d
      n = dnsName(msg, at + 6)
      if n == .nil then return .nil
      if n[2] > at + size then return .nil
      v~host = n[1]
      data = v~priority v~weight v~port v~host
      full = dnsEncode(v~host)
      if full == .nil then return .nil
      v~rdata = rdata~left(6) || full
    end
    when "TXT" then do
      v~strings = .array~new
      v~text = ""
      data = ""
      p = 1
      loop while p <= size
        n = rdata~subchar(p)~c2d
        if p + n > size then return .nil
        piece = rdata~substr(p + 1, n)
        v~strings~append(piece)
        v~text ||= piece
        data ||= " "'"'piece~changeStr("\", "\\")~changeStr('"', '\"')'"'
        p += n + 1
      end
      data = data~strip("L")
    end
    otherwise                                -- RFC 3597, 5: the generic form
      full = dnsUncompressed(code, msg, at, size)
      if full == .nil then return .nil
      v~rdata = full
      data = "\#" full~length
      if full~length > 0 then data = data full~c2x
  end
  return .DNSRecord~new(name, type, ttl, data, v)

-- The data of a record (at, size bytes of msg) of a type asked for by its
-- number, with the names in it in full. Those that a server may have
-- compressed: RFC 1035's types, and the others that RFC 3597, 4 lists. Any
-- other type's data is returned as it is; .nil for data that cannot be read.
::routine dnsUncompressed
  use arg code, msg, at, size
  -- how many bytes come before the names, how many strings after those
  -- (each with its length), and how many names; what follows stays as it is
  select case code
    when 3, 4, 7, 8, 9 then parse value "0 0 1" with skip strings names     -- MD, MF, MB, MG, MR
    when 6, 14, 17 then parse value "0 0 2" with skip strings names         -- SOA, MINFO, RP
    when 18, 21 then parse value "2 0 1" with skip strings names            -- AFSDB, RT
    when 24 then parse value "18 0 1" with skip strings names               -- SIG
    when 26 then parse value "2 0 2" with skip strings names                -- PX
    when 30 then parse value "0 0 1" with skip strings names                -- NXT
    when 35 then parse value "4 3 1" with skip strings names                -- NAPTR
    otherwise return msg~substr(at, size)
  end
  stop = at + size
  pos = at + skip
  do strings
    if pos >= stop then return .nil
    pos += msg~subchar(pos)~c2d + 1
  end
  if pos >= stop then return .nil
  out = msg~substr(at, pos - at)
  do names
    if pos >= stop then return .nil
    n = dnsName(msg, pos)
    if n == .nil then return .nil
    if n[2] > stop then return .nil
    full = dnsEncode(n[1])
    if full == .nil then return .nil
    out ||= full
    pos = n[2]
  end
  return out || msg~substr(pos, stop - pos)

-- 16 bytes of an IPv6 address as text (RFC 5952: lower case, no leading
-- zeros, the longest run of two or more zero groups as "::").
::routine ipv6Text
  use arg bytes
  -- an IPv4-mapped address, its end as IPv4 writes it (RFC 5952, 5)
  if bytes~left(12) == "00000000000000000000FFFF"x then
    return "::ffff:" || bytes~subchar(13)~c2d"."bytes~subchar(14)~c2d"."bytes~subchar(15)~c2d"."bytes~subchar(16)~c2d
  groups = .array~new
  do i = 1 to 15 by 2
    groups~append(bytes~substr(i, 2)~c2x~strip("L", "0")~lower)
  end
  best = 0; bestLen = 0; i = 1
  loop while i <= 8
    if groups[i] == "" then do
      j = i
      loop while j <= 8
        if groups[j] \== "" then leave
        j += 1
      end
      if j - i > bestLen then do
        best = i; bestLen = j - i
      end
      i = j
    end
    else i += 1
  end
  do i = 1 to 8
    if groups[i] == "" then groups[i] = "0"
  end
  if bestLen < 2 then return groups~makeString("L", ":")
  head = ""; tail = ""
  do i = 1 to best - 1
    head ||= groups[i]":"
  end
  do i = best + bestLen to 8
    tail ||= ":"groups[i]
  end
  return head~strip("T", ":") || "::" || tail~strip("L", ":")

-- The name a reverse lookup asks for: 192.0.2.1 is 1.2.0.192.in-addr.arpa,
-- an IPv6 address its 32 nibbles backwards in ip6.arpa; .nil for what is
-- not an address.
::routine reverseName
  use arg text
  v4 = ipv4Bytes(text)
  if v4 \== .nil then
    return v4~subchar(4)~c2d"."v4~subchar(3)~c2d"."v4~subchar(2)~c2d"."v4~subchar(1)~c2d".in-addr.arpa"
  v6 = ipv6Bytes(text)
  if v6 == .nil then return .nil
  hex = v6~c2x~lower~reverse
  out = ""
  do i = 1 to 32
    out ||= hex~subchar(i)"."
  end
  return out"ip6.arpa"

-- An IPv4 address's 4 bytes, or .nil.
::routine ipv4Bytes
  use arg text
  if text~countStr(".") \== 3 then return .nil
  out = ""
  rest = text
  do 4
    parse var rest part "." rest
    if part == "" | part~length > 3 | part~verify("0123456789") > 0 then return .nil
    if part > 255 then return .nil
    out ||= part~d2c
  end
  return out

-- An IPv6 address's 16 bytes, or .nil; a zone ("%eth0") is dropped, and
-- the last 32 bits may be written as IPv4 ("::ffff:192.0.2.1").
::routine ipv6Bytes
  use arg text
  if text~pos(":") == 0 then return .nil
  if text~pos("%") > 0 then text = text~left(text~pos("%") - 1)
  if text~countStr("::") > 1 then return .nil
  tail4 = ""
  last = text~substr(text~lastPos(":") + 1)
  if last~pos(".") > 0 then do
    tail4 = ipv4Bytes(last)
    if tail4 == .nil then return .nil
    text = text~left(text~lastPos(":"))
    if text~right(2) \== "::" then text = text~left(text~length - 1)   -- "a:b:1.2.3.4": the colon before it
  end
  want = 8 - tail4~length / 2
  if text~pos("::") > 0 then do
    parse var text front "::" back
    f = hexGroups(front); b = hexGroups(back)
    if f == .nil | b == .nil then return .nil
    if f~items + b~items > want - 1 then return .nil
    groups = f
    do want - f~items - b~items
      groups~append("0")
    end
    groups~appendAll(b)
  end
  else do
    groups = hexGroups(text)
    if groups == .nil then return .nil
    if groups~items \== want then return .nil
  end
  out = ""
  do g over groups
    out ||= g~x2c~right(2, "00"x)
  end
  return out || tail4

-- "a:b:c" as an Array of its groups (1 to 4 hexadecimal digits each); an
-- empty string is none; .nil if any is not a group.
::routine hexGroups
  use arg text
  groups = .array~new
  if text == "" then return groups
  rest = text || ":"
  loop while rest \== ""
    parse var rest g ":" rest
    if g == "" | g~length > 4 | \g~dataType("X") then return .nil
    groups~append(g)
  end
  return groups

-- resolv.conf's name servers, timeout and attempts (5 and 2 if not said);
-- without any name server, this machine (127.0.0.1 and ::1), as the C
-- library does.
::routine resolvConf
  signal on halt name halted
  servers = .array~new; per = 5; rounds = 2
  f = .stream~new("/etc/resolv.conf")
  if f~open("READ SHARED") == "READY:" then do
    do while f~lines > 0
      line = f~lineIn~translate(" ", "09"x)
      parse var line word rest
      select
        when word == "nameserver" then if rest~word(1) \== "" then servers~append(rest~word(1))
        when word == "options" then do i = 1 to rest~words
          parse value rest~word(i) with option ":" n
          if \n~dataType("W") then iterate
          if option == "timeout", n >= 1 then per = min(n, 30)
          if option == "attempts", n >= 1 then rounds = min(n, 5)
        end
        otherwise nop
      end
    end
    f~close
  end
  if servers~items == 0 then servers = .array~of("127.0.0.1", "::1")
  return .array~of(servers, per, rounds)
halted:
  raise propagate


/*============================================================================*/
/* Helpers                                                                    */
/*============================================================================*/

-- The names a certificate is for that a client can ask for (SNI: DNS
-- names, not addresses), from Certificate's names, lowercase.
::routine dnsNames
  use arg all
  names = .array~new
  do n over all
    n = n~string
    if n~pos("@") > 0 | n~pos(":") > 0 | n~pos("/") > 0 then iterate
    if n~verify("0123456789.") == 0 then iterate    -- an IPv4 address
    names~append(n~lower)
  end
  return names

-- certificate's names: a string or an array of them, each a DNS name,
-- "*." and a name for any one label before it; in its ASCII form (R3),
-- lowercase, without a dot at the end.
::routine sniNames
  signal on halt name halted
  use arg value, what
  if value~isA(.Array) then items = value~allItems
  else items = .array~of(value)
  names = .array~new
  do item over items
    n = item~string~lower~strip("T", ".")
    any = ""
    if n~left(2) == "*." then parse var n any +2 n
    r = .Network~nToASCII(n)
    if r[1] == "OK" then n = any || r[2]
    else n = ""
    ok = n \== "" & n~length <= 253
    if ok then do
      rest = n
      if rest~left(2) == "*." then rest = rest~substr(3)
      ok = rest \== "" & rest~verify("abcdefghijklmnopqrstuvwxyz0123456789-.") == 0 & rest~pos("..") == 0 & rest~left(1) \== "."
    end
    if \ok then
      raise syntax 88.917 array(what, "must be DNS names (a leading ""*."" for any one label); found" '"'shownBytes(item~string)'"')
    names~append(n)
  end
  if names~items == 0 then
    raise syntax 88.917 array(what, "must have at least one name")
  return names
halted:
  raise propagate

-- What a server's options, a TLSOptions that must have its certificate,
-- say (TLSOptions~settings). A server cannot pin: said, not ignored.
-- A whole number's bytes (an INTEGER of DER) in hexadecimal, as a
-- certificate's serial is written (the sign's byte "00" left out).
::routine hexNumber
  use arg v
  h = v~c2x
  if h~length > 2, h~left(2) == "00" then h = h~substr(3)
  return h

-- A list's issuing distribution point (RFC 5280, 5.2.5), as
-- RevocationList's scope.
::routine listScope
  signal on halt name halted
  use arg der, v
  d = .directory~new
  d~names = .array~new
  d~onlyUserCerts = .false; d~onlyCACerts = .false; d~onlyAttributeCerts = .false
  d~indirect = .false; d~reasons = .nil
  fields = derItems(der, v~start, v~length)
  if fields == .nil then return d
  do f over fields
    select case f~tag
      when "A0" then do                         -- distributionPoint: fullName [0]
        name = derItem(der, f~start)
        if name \== .nil, name~tag == "A0" then do
          entries = derItems(der, name~start, name~length)
          if entries \== .nil then
            do n over entries
              d~names~append(generalNameText(der, n))
            end
        end
      end
      when "81" then d~onlyUserCerts = f~value(der) \== "00"x
      when "82" then d~onlyCACerts = f~value(der) \== "00"x
      when "83" then d~reasons = reasonNames(f~value(der))
      when "84" then d~indirect = f~value(der) \== "00"x
      when "85" then d~onlyAttributeCerts = f~value(der) \== "00"x
      otherwise nop
    end
  end
  return d
halted:
  raise propagate

-- A GeneralName as text: a URI, DNS name or mail address as it is, a
-- directory name as a distinguished name, an address as text; else "#" and
-- its DER in hexadecimal.
::routine generalNameText
  signal on halt name halted
  use arg der, n
  select case n~tag
    when "86", "82", "81" then return n~value(der)
    when "87" then return addressText(n~value(der))
    when "A4" then do
      inner = derItem(der, n~start)
      if inner \== .nil then do
        t = distinguishedName(der, inner)
        if t \== .nil then return t
      end
    end
    otherwise nop
  end
  return "#" || der~substr(n~at, n~next - n~at)~c2x
halted:
  raise propagate

-- ReasonFlags (a BIT STRING's value) as an Array of the reasons' names.
::routine reasonNames
  signal on halt name halted
  use arg v
  names = .array~of("unused", "keyCompromise", "cACompromise", "affiliationChanged", "superseded", -
                    "cessationOfOperation", "certificateHold", "privilegeWithdrawn", "aACompromise")
  bits = v~substr(2)~c2x~x2b
  out = .array~new
  do i = 1 to min(bits~length, names~items)
    if bits~subchar(i) == "1", i > 1 then out~append(names[i])
  end
  return out
halted:
  raise propagate

-- A .DateTime in UTC as "2026-12-10 12:00:00 UTC".
::routine utcText
  signal on halt name halted
  use arg d
  return d~toTimeZone(0)~isoDate~left(19)~changeStr("T", " ") "UTC"
halted:
  raise propagate

-- The blocks of PEM in data, each an Array of its label ("CERTIFICATE",
-- "X509 CRL") and its bytes; those that are not base64 are left out.
::routine pemBlocks
  signal on halt name halted
  use arg data
  blocks = .array~new
  p = 1
  loop forever
    b = data~pos("-----BEGIN ", p)
    if b == 0 then leave
    q = data~pos("-----", b + 11)
    if q == 0 then leave
    label = data~substr(b + 11, q - b - 11)
    endMark = "-----END" label"-----"
    e = data~pos(endMark, q + 5)
    if e == 0 then leave
    b64 = data~substr(q + 5, e - q - 5)~translate("", "0d0a09"x)~space(0)
    bytes = .nil
    do
      bytes = b64~decodeBase64
    catch syntax
      nop
    end
    if bytes \== .nil then blocks~append(.array~of(label, bytes))
    p = e + endMark~length
  end
  return blocks
halted:
  raise propagate

-- A file's bytes: an Array of "OK" and them, or "ERROR" and why not.
::routine fileBytes
  signal on halt name halted
  use arg name
  f = .File~new(name)
  if \f~exists then return .array~of("ERROR", "no such file or directory")
  if \f~isFile then return .array~of("ERROR", "not a file")
  s = .Stream~new(name)
  if s~open("read") \== "READY:" then return .array~of("ERROR", "the file cannot be read")
  data = s~charIn(1, f~length)
  s~close
  return .array~of("OK", data)
halted:
  raise propagate

-- The revocation lists (and certificates) in e's file, into e: "" if it
-- can be used, else why not (e unchanged). A list that has expired cannot
-- be used, unless e~any; nor, when trusted (the certificates trusted, DER
-- strings) is given, one whose issuer's certificate is there, in trusted
-- or in the file, and does not verify its signature (Rony, 13/12/2026).
::routine listsRead
  signal on halt name halted
  use arg e, trusted = .nil
  bytes = fileBytes(e~file)
  if bytes[1] \== "OK" then return bytes[2]
  data = bytes[2]
  found = .array~new; certs = .array~new
  blocks = pemBlocks(data)
  if blocks~items == 0 then blocks = .array~of(.array~of("X509 CRL", data))
  do b over blocks
    select case b[1]
      when "X509 CRL" then do
        l = .nil
        do
          l = .RevocationList~new(b[2])
        catch syntax
          nop
        end
        if l == .nil then return "not a revocation list"
        if \e~hasIndex("ANY"), l~expired then
          return "the revocation list of" l~issuer "expired on" utcText(l~nextUpdate)
        found~append(l)
      end
      when "CERTIFICATE" then certs~append(b[2])
      otherwise nop
    end
  end
  if found~items == 0 then return "no revocation list in the file"
  if trusted \== .nil then do
    pool = certs~copy
    do c over trusted
      pool~append(c)
    end
    do l over found
      why = l~signerProblem(pool)
      if why \== "" then return "the revocation list of" l~issuer "is not valid:" why
    end
  end
  e~lists = found; e~certificates = certs
  call fileRead e
  return ""
halted:
  raise propagate

-- A TLSOptions' file has been read well: its size and time, when (UTC).
::routine fileRead
  signal on halt name halted
  use arg e
  f = .File~new(e~file)
  e~size = f~length
  m = f~lastModified
  if m == .nil then e~modified = 0
  else e~modified = m~fullDate
  e~readAt = utcText(.DateTime~new)
  e~problem = ""
  e~removed = .false
  return
halted:
  raise propagate

-- Whether a TLSOptions' file is to be read again: it has changed, and has
-- been left alone for a second (now, a fullDate). A removed file is a
-- problem (the last good one stays); one put back as it was is not.
::routine fileChanged
  signal on halt name halted
  use arg e, now
  numeric digits 20                          -- microseconds since the year 1
  f = .File~new(e~file)
  if \f~isFile then do
    if \e~removed then do
      e~removed = .true
      e~problem = "cannot use" e~file": the file has been removed (still using the one read" e~readAt")"
    end
    return .false
  end
  m = f~lastModified
  if m == .nil then return .false
  m = m~fullDate
  if f~length == e~size, m == e~modified then do
    if e~removed then do
      e~removed = .false
      e~problem = ""
    end
    return .false
  end
  if now - m < 1000000 then return .false   -- perhaps still being written
  return .true
halted:
  raise propagate

-- A TLSOptions' file changed and could not be used: the last good one
-- stays; not read again until it changes again.
::routine fileRefused
  signal on halt name halted
  use arg e, why
  f = .File~new(e~file)
  e~size = f~length
  m = f~lastModified
  if m \== .nil then e~modified = m~fullDate
  e~removed = .false
  e~problem = "cannot use" e~file":" why "(still using the one read" e~readAt")"
  return
halted:
  raise propagate

-- A response to staple, in st's file, read into st: "" if it can be used
-- for its certificate (for: the certificate and its issuer, see
-- stapleProblem), else why not (st unchanged).
::routine stapleRead
  signal on halt name halted
  use arg st, for, maxAge
  bytes = fileBytes(st~file)
  if bytes[1] \== "OK" then return bytes[2]
  r = .nil
  do
    r = .OCSPResponse~new(bytes[2])
  catch syntax
    return "not an OCSP response"
  end
  why = stapleProblem(r, for, maxAge)
  if why \== "" then return why
  st~response = r
  call fileRead st
  return ""
halted:
  raise propagate

-- Why the response r cannot be stapled for a certificate (for: it and its
-- issuer, Certificates, either .nil where unknown); "" if it can:
-- successful, for it (its serial and its issuer field's hash; the
-- issuer's key hash too where the issuer is known: Rony's (d),
-- 13/12/2026), not expired.
::routine stapleProblem
  signal on halt name halted
  use arg r, for, maxAge
  if stapleTestUnchecked() then return ""      -- the tests' (test builds only)
  if r~status \== "successful" then return "its status is" r~status
  c = for[1]
  if c \== .nil then do
    if r~statusOf(c, for[2]) == .nil then return "it is not for" c~subject", serial" c~serial
    why = fieldHashProblem(r, c)
    if why \== "" then return why
  end
  if r~expired(maxAge) then return "it has expired"
  return ""
halted:
  raise propagate

-- Why a server of ours cannot staple r for c, though r is for c: OpenSSL
-- 3.6 and later (ossl_get_ocsp_response) staple only a response whose
-- CertID's name hash is over the certificate's issuer field, which one
-- hashed over the issuer's subject is not when the two are encoded
-- otherwise (measured, 14/12/2026). Refused where it would never reach a
-- client, as another certificate's response (Rony, 15/12/2026). "" if it
-- can be stapled.
::routine fieldHashProblem
  signal on halt name halted
  use arg r, c
  if r~statusOf(c) \== .nil then return ""   -- hashed over the field
  if \opensslStaplesByField() then return ""
  return "OpenSSL 3.6 and later staple no response whose name hash is over the issuer's subject when the" -
         "certificate's issuer field is encoded otherwise; use one hashed over the field"
halted:
  raise propagate

-- Whether ooSockets' OpenSSL is 3.6 or later (see fieldHashProblem).
::routine opensslStaplesByField
  v = .TLSOptions~openSSLVersion
  if v == .nil then return .false
  parse var v . major "." minor "." .
  if \major~dataType("W") | \minor~dataType("W") then return .false
  return major > 3 | (major == 3 & minor >= 6)

-- The responses r (a result of nStapled: DER, "" for none) as an Array of
-- count items, OCSPResponse objects or .nil.
::routine stapledList
  signal on halt name halted
  use arg r, chain
  out = .array~new
  do i = 1 to chain~items
    d = ""
    if r[1] == "OK", i <= r[2]~items then d = r[2][i]
    if d == "" then out[i] = .nil
    else do
      x = .nil
      do
        x = .OCSPResponse~new(d)
        -- the issuer it was checked with in the handshake, for statusOf
        -- without one (Rony's (k), 14/12/2026)
        if r~hasIndex(3), r[3] \== .nil, i <= r[3]~items, r[3][i] \== "" then
          x~checkedWith(chain[i], .Certificate~new(r[3][i]))
      catch syntax
        nop
      end
      out[i] = x
    end
  end
  return out
halted:
  raise propagate

-- A response to staple, as problems names it.
::routine stapleName
  signal on halt name halted
  use arg st
  if st~hasIndex("FETCH") then return st~name
  if st~file \== .nil then return st~file
  return "the OCSP response given"
halted:
  raise propagate

-- A result's items after the sixth (a revoked certificate's: subject,
-- serial, reason, date, place in the chain), added to an additional array.
-- The additional items of a 48.3 or a 48.4: the five given (the text, the
-- error's name, its number, the system's text, the layer), and the kind of
-- failure (Rony's R7, 18/12/2026), one of a few words, the same on every
-- system, for a program that tries again after some failures and not after
-- others. An alert of the other end's about our certificate: see alertOf.
-- Else from the error's name and, for a certificate, also our own text
-- (a pin has no name, a server's handshake always the name "TLS").
::routine failureItems
  signal on halt name halted
  use arg text, name, number, system, layer
  if text~pos("it is not in UTF-8") > 0 then text = shownBytes(text)
  if "X509_V_ERR_HOSTNAME_MISMATCH ERRSECHOSTNAMEMISMATCH CERT_E_CN_NO_MATCH"~wordPos(name~string~upper) > 0 then
    text = withASCII(text)
  alert = alertOf(name~string, number)
  if alert \== "" then do                     -- the other end did not take our certificate
    if alert \== "SCHANNEL" then name = alert
    if alert == "TLS_ALERT_CERTIFICATE_REVOKED" | number == 2148081680 then kind = "REVOKED"
    else kind = "CERTIFICATE"
  end
  else kind = failureKind(text~string, name~string~upper, layer)
  return .array~of(text, name, number, system, layer, kind)
halted:
  raise propagate

-- The alert about this end's certificate that an error of TLS's stands for
-- (Rony, 18/12/2026), or "". OpenSSL's number is 1000 and the alert's;
-- Windows has a status for several alerts ("SCHANNEL": no name of its own).
::routine alertOf
  use arg name, number
  numeric digits 12
  if name == "SSL_ERROR_SSL" | name == "TLS" then
    select case number
      when 1042 then return "TLS_ALERT_BAD_CERTIFICATE"
      when 1043 then return "TLS_ALERT_UNSUPPORTED_CERTIFICATE"
      when 1044 then return "TLS_ALERT_CERTIFICATE_REVOKED"
      when 1045 then return "TLS_ALERT_CERTIFICATE_EXPIRED"
      when 1046 then return "TLS_ALERT_CERTIFICATE_UNKNOWN"
      when 1048 then return "TLS_ALERT_UNKNOWN_CA"
      when 1116 then return "TLS_ALERT_CERTIFICATE_REQUIRED"
      otherwise nop
    end
  if name == "TLS" | name~startsWith("SEC_E_") | name == "SECURITY_STATUS" then
    select case number
      when 2148074277 then return "SCHANNEL"       -- SEC_E_UNTRUSTED_ROOT: unknown_ca
      when 2148074279 then return "SCHANNEL"       -- SEC_E_CERT_UNKNOWN: bad, unsupported, unknown
      when 2148074280 then return "SCHANNEL"       -- SEC_E_CERT_EXPIRED: expired
      when 2148081680 then return "SCHANNEL"       -- CRYPT_E_REVOKED: revoked
      otherwise nop
    end
  return ""

-- "... (möller.example, port 443)", the certificate is not for that name:
-- with the form that was compared, "(möller.example = xn--mller-jua.example,
-- port 443)".
::routine withASCII
  signal on halt name halted
  use arg text
  at = text~lastPos(", port ")
  if at == 0 then return text
  begin = text~lastPos("(", at)
  if begin == 0 then return text
  host = text~substr(begin + 1, at - begin - 1)
  r = .Network~nToASCII(host)
  if r[1] \== "OK" then return text
  if r[2] == host then return text
  return text~left(at - 1) "=" r[2] || text~substr(at)
halted:
  raise propagate

-- A text with the bytes that are not UTF-8 as Rexx writes them: m'FC'xller.
::routine shownBytes
  use arg text
  if text~verify(xrange("00"x, "7F"x)) == 0 then return text
  out = ""
  i = 1
  do while i <= text~length
    n = utf8Size(text, i)
    if n == 0 then do
      out ||= "'"text~subchar(i)~c2x"'x"
      i += 1
    end
    else do
      out ||= text~substr(i, n)
      i += n
    end
  end
  return out

-- How many bytes the UTF-8 character at i of text has; 0 if there is none.
::routine utf8Size
  use arg text, i
  c = text~subchar(i)
  select
    when c <<= "7F"x then return 1
    when c << "C2"x then return 0
    when c <<= "DF"x then n = 2
    when c <<= "EF"x then n = 3
    when c <<= "F4"x then n = 4
    otherwise return 0
  end
  rest = text~substr(i + 1, n - 1, "00"x)
  if rest~verify(xrange("80"x, "BF"x)) \== 0 then return 0
  second = rest~left(1)
  select case c                                -- overlong, a surrogate, above U+10FFFF
    when "E0"x then if second << "A0"x then return 0
    when "ED"x then if second >>= "A0"x then return 0
    when "F0"x then if second << "90"x then return 0
    when "F4"x then if second >>= "90"x then return 0
    otherwise nop
  end
  return n

-- A stream's description after a failure, r a result of the native layer's: for
-- TLS's the same on every system; the error's own name is in failure.
::routine errorDescription
  use arg r
  if r[6] == "TLS" then return "ERROR:TLS" r[2]
  return ("ERROR:" || r[3] r[2])~strip

-- The kind of a failure (Rony's R7), a word the same on every system.
::routine failureKind
  use arg text, name, layer
  select
    when name == "ETIMEDOUT" then return "TIMEOUT"
    when name == "ECONNREFUSED" then return "REFUSED"
    when name == "EHOSTUNREACH" | name == "ENETUNREACH" then return "UNREACHABLE"
    when layer == "DNS" | name~startsWith("EAI_") then return "NAME"
    when name == "EACCES" | name == "EPERM" then return "PERMISSION"
    when "EPIPE ECONNRESET ECONNABORTED ENOTCONN EBADF ENOTSOCK EOF"~wordPos(name) > 0 then return "CLOSED"
    when text~startsWith("cannot use") then return "OTHER"    -- a file of the program's
    when text~pos("certificate has been revoked") > 0 then return "REVOKED"
    when text~pos("certificate is ") > 0 | text~pos("certificate has expired") > 0 | text~pos("certificate does not match") > 0 -
       | text~pos("sent no certificate") > 0 | text~pos("sent no OCSP response") > 0 then return "CERTIFICATE"
    when name~startsWith("X509_V_ERR") | name~startsWith("CERT_") | name~startsWith("ERRSEC") -
       | name == "CRL" | name~startsWith("OCSP") | name == "REVOCATION_UNKNOWN" then return "CERTIFICATE"
    otherwise return "OTHER"
  end

::routine withMore
  use arg a, r
  do i = 7 to r~items
    a~append(r[i])
  end
  return a

::routine serverSettings
  signal on halt name halted
  use arg options, who, where = ""          -- where: as TLSOptions~settings takes it
  if \options~isA(.TLSOptions) then
    raise syntax 88.914 array("options", "TLSOptions")
  if options~identity == .nil then
    raise syntax 88.917 array("options", "must have the server's certificate (TLSOptions~certificate)")
  if options~pins~items > 0 then
    raise syntax 88.938 array("TLSOptions~pin", who, "TLSOptions~trust with the clients' certificates")
  -- A server that asks its clients for a certificate says whose it takes:
  -- the system's trusted certificates are another set on every system, and
  -- the public authorities' (Rony, 7/12/2026).
  if options~clientCertificate \== "none", options~trusted~items == 0 then
    raise syntax 88.938 array('TLSOptions~clientCertificate "'options~clientCertificate'"', "the system's trusted certificates", "TLSOptions~trust with the clients' certificates or their CA")
  options~fetchStaples                       -- certificate's "fetch": what is due, now
  return options~settings(where)
halted:
  raise propagate

::routine clientStaples
  signal on halt name halted
  use arg options, where
  if options == .nil then return
  if \options~staples then return
  raise syntax 48.4 additional (failureItems("a client cannot staple an OCSP response: OpenSSL and Schannel send none for a client's certificate" where, "", 0, "", "TLS"))
halted:
  raise propagate

-- OOSOCKETS_TEST_STAPLE_REFRESH: the seconds until a response to staple is
-- fetched again (the tests); .nil if not set, and in a build without the
-- tests' switches (Rony's F1: it reads nothing then).
::routine stapleTestRefresh external "LIBRARY oosockets oosockets_test_staple_refresh"

-- OOSOCKETS_TEST_STAPLE_UNCHECKED: a response given to staple is taken
-- unchecked, so that a test can staple one that is not successful (Rony's
-- (g), 14/12/2026); .false in a build without the tests' switches.
::routine stapleTestUnchecked external "LIBRARY oosockets oosockets_test_staple_unchecked"

-- The names a server sent with its request for a client's certificate (r:
-- "OK" and an array of names, each as DER), as Certificate's subject is
-- written; what is not a name is left out.
::routine issuerNames
  use arg r
  names = .array~new
  if r[1] \== "OK" then return names
  do d over r[2]
    item = derItem(d, 1)
    if item == .nil then iterate
    if item~next \== d~length + 1 then iterate
    text = distinguishedName(d, item)
    if text \== .nil then names~append(text)
  end
  return names

-- The certificates of ders (an array of DER strings, the peer's own first)
-- as Certificates, in the order of the chain: each followed by the one
-- that issued it, as far as they go; what is left, as it came.
::routine certificateChain
  signal on halt name halted
  use arg ders
  chain = .array~new
  rest = .array~new
  do der over ders
    rest~append(.Certificate~new(der))
  end
  if rest~items == 0 then return chain
  chain~append(rest~delete(1))
  loop while rest~items > 0
    last = chain~lastItem
    next = 0
    do i = 1 to rest~items while next == 0
      if rest[i]~subject == last~issuer then next = i
    end
    if next == 0 then leave
    chain~append(rest~delete(next))
  end
  do c over rest
    chain~append(c)
  end
  return chain
halted:
  raise propagate

/*============================================================================*/
/* Online checking and missing intermediates: the fetching                    */
/*============================================================================*/

/* A handshake that answers "REVOCATION" (see "Online checking and
   missing intermediates" in oosockets.cpp) waits for what it names to be
   fetched: OCSP responses, revocation lists, intermediate certificates.
   They are fetched here, over plain HTTP with a TCPSocket, the same on
   every system: http:// only, up to three redirects to http://, OCSP with
   GET when the request is short (RFC 6960 A.1: under 255 bytes in base64),
   else POST, and with POST too when GET gets an HTTP error. A server's
   checks after its handshake answer "REVOCATION" in the same way (see
   TCPSocket~fetchRound). One RevocationFetching per handshake keeps the time:
   TLSOptions~onlineRevocationTimeout for all of its fetching, and the
   handshake's own timeout. */

::class RevocationFetching private

::method init
  expose limit started
  signal on halt name halted
  use arg limit                              -- seconds, or .nil
  numeric digits 20
  started = .DateTime~new~fullDate
  return
halted:
  raise propagate

/* round(jobs, left): fetches jobs (each an Array: kind, URL, OCSP request,
   key) with left seconds of the handshake's (-1, none). An Array: the
   results for the native layer (each kind, key, the data or .nil, why
   not, and .false for a job the time did not allow to try), whether the
   time is up, and the seconds left of the handshake's (-1, none). */
::method round
  expose limit started
  signal on halt name halted
  use arg jobs, left
  numeric digits 20
  roundStart = .DateTime~new~fullDate
  results = .array~new
  timeUp = .false
  do job over jobs
    now = .DateTime~new~fullDate
    avail = .nil
    if limit \== .nil then avail = limit - (now - started) / 1000000
    if left >= 0 then do
      h = left - (now - roundStart) / 1000000
      if avail == .nil then avail = h
      else avail = min(avail, h)
    end
    if avail \== .nil, avail <= 0 then do
      timeUp = .true
      results~append(.array~of(job[1], job[4], .nil, "timed out", .false))   -- not tried
      iterate
    end
    r = httpFetch(job[2], job[3], avail, job[1])
    if r[1] == "OK" then results~append(.array~of(job[1], job[4], r[2], ""))
    else results~append(.array~of(job[1], job[4], .nil, r[2]))
  end
  now = .DateTime~new~fullDate
  if limit \== .nil, now - started >= limit * 1000000 then timeUp = .true
  if left >= 0 then do
    left = max(0, left - (now - roundStart) / 1000000)
    if left == 0 then timeUp = .true
  end
  return .array~of(results, timeUp, left)
halted:
  raise propagate

-- The bytes at url (http://), within seconds (.nil: no limit): an Array,
-- "OK" and the data, or "ERROR" and why not. kind: "OCSP" (body, the
-- request), "CRL" (up to 64 MB), "CERT"; "PAC", a proxy script, for which
-- https:// is good too.
::routine httpFetch
  use arg url, body, seconds, kind
  signal on halt name halted
  numeric digits 20
  started = .DateTime~new~fullDate
  limit = 1048576
  if kind == "CRL" then limit = 67108864
  method = "GET"
  responder = url
  if kind == "OCSP" then do
    b64 = body~encodeBase64
    if b64~length < 255 then do
      if url~right(1) \== "/" then url = url || "/"
      url = url || b64~changeStr("+", "%2B")~changeStr("/", "%2F")~changeStr("=", "%3D")
    end
    else method = "POST"
  end
  r = httpFollow(url, method, body, kind, limit, seconds, started)
  -- A responder that answers GET with an HTTP error is asked with POST
  -- (Rony's (g), 13/12/2026: some take only POST; RFC 6960 A.1 has both).
  if kind == "OCSP", method == "GET", r[1] == "ERROR", r~items > 2 then
    r = httpFollow(responder, "POST", body, kind, limit, seconds, started)
  return r
halted:
  raise propagate

-- httpOnce, following up to three redirects to http:// (a proxy script's: to
-- https:// too, and from there not back to http://).
::routine httpFollow
  use arg url, method, body, kind, limit, seconds, started
  signal on halt name halted
  numeric digits 20
  -- only what RFC 3986 allows: CR LF in a certificate's address would
  -- write a request of its own (Rony's F2, 13/12/2026)
  if \uriClean(url) then return .array~of("ERROR", "not a valid address:" uriShown(url))
  if url~left(7)~lower \== "http://", kind \== "PAC" | url~left(8)~lower \== "https://" then
    return .array~of("ERROR", "not an http:// address")
  u = httpResolve(.nil, url)
  if u == .nil then return .array~of("ERROR", "not a valid address:" uriShown(url))
  do redirects = 0 to 3
    r = httpOnce(u, method, body, kind, limit, seconds, started)
    if r[1] \== "REDIRECT" then return r
    location = r[2]
    from = u~scheme
    if uriClean(location) then u = httpResolve(u, location)
    else u = .nil
    if u == .nil then return .array~of("ERROR", "redirected to" uriShown(location)", not a valid address")
    if u~scheme \== "http" | from == "https", kind \== "PAC" | u~scheme \== "https" then
      return .array~of("ERROR", "redirected to" location", not an http:// address")
  end
  return .array~of("ERROR", "more than three redirects")
halted:
  raise propagate

-- The URL that address is, from base (.nil: none); .nil if it is none.
::routine httpResolve
  signal on halt name halted
  use arg base, address
  u = .nil
  do
    if base == .nil then u = .URL~new(address)
    else u = base~resolve(address)
  catch syntax
    u = .nil
  end
  return u
halted:
  raise propagate

-- Whether u has only what RFC 3986 allows in a URI (unreserved and reserved
-- characters, '%'): no control characters, spaces, non-ASCII.
::routine uriClean
  use arg u
  return u \== "" & u~verify(uriAllowed()) == 0

-- u as error texts show it: what RFC 3986 does not allow, percent-encoded.
::routine uriShown
  signal on halt name halted
  use arg u
  out = .mutableBuffer~new
  ok = uriAllowed()
  do i = 1 to u~length
    ch = u~subchar(i)
    if ok~pos(ch) > 0 then out~append(ch)
    else out~append("%" || ch~c2x)
  end
  return out~string
halted:
  raise propagate

::routine uriAllowed
  return "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~:/?#[]@!$&'()*+,;=%"

-- One request: "OK" and the data, "REDIRECT" and where, or "ERROR" and why.
::routine httpOnce
  use arg u, method, body, kind, limit, seconds, started
  signal on halt name halted
  numeric digits 20
  crlf = "0d0a"x
  s = .nil; c = .nil; r = .nil
  do
    left = timeLeft(seconds, started)
    if left \== .nil, left <= 0 then return .array~of("ERROR", "timed out")
    if u~scheme == "https" then s = .TLSSocket~new(u~host, u~port, , left)
    else s = .TCPSocket~new(u~host, u~port, left)
    request = method u~target "HTTP/1.1" || crlf || "Host:" u~authority || crlf || "User-Agent: ooSockets" || crlf -
              || "Connection: close" || crlf
    -- (without it a server may send any coding: RFC 9110, 12.5.3)
    if kind == "PAC" then request = request || "Accept-Encoding: identity" || crlf
    if method == "POST" then
      request = request || "Content-Type: application/ocsp-request" || crlf || "Content-Length:" body~length || crlf
    request = request || crlf
    if method == "POST" then request = request || body
    left = timeLeft(seconds, started)
    if left \== .nil then s~writeTimeout = max(left, 0)
    s~charOut(request)
    conn = .directory~new                    -- the socket, and what was read beyond a line
    conn~s = s; conn~rest = ""
    room = .directory~new                    -- what the headers may still take
    room~bytes = 65536
    l = httpLine(conn, seconds, started, room, "no answer")
    if l[1] \== "OK" then return l
    line = l[2]
    parse var line version code reason
    if version~left(5) \== "HTTP/" | \code~dataType("W") then
      return .array~of("ERROR", "not an HTTP answer")
    headers = .directory~new
    loop
      l = httpLine(conn, seconds, started, room, "an incomplete answer")
      if l[1] \== "OK" then return l
      line = l[2]
      if line == "" then leave
      parse var line name ":" value
      headers[name~strip~upper] = value~strip
    end
    if code >= 300, code < 400, code \== 304, headers~hasIndex("LOCATION") then
      return .array~of("REDIRECT", headers["LOCATION"])
    if code \== 200 then return .array~of("ERROR", ("HTTP" code reason~strip)~strip, "HTTP")
    if headers~hasIndex("TRANSFER-ENCODING"), headers["TRANSFER-ENCODING"]~lower~pos("chunked") > 0 then do
      data = .mutableBuffer~new
      loop
        l = httpLine(conn, seconds, started, .nil, "an incomplete answer")
        if l[1] \== "OK" then return l
        size = l[2]~strip~translate(" ", ";")~word(1)
        if size == "" | \size~dataType("X") then return .array~of("ERROR", "not an HTTP answer (a chunk's size)")
        size = size~x2d
        if size == 0 then leave
        if data~length + size > limit then
          return .array~of("ERROR", "the answer is larger than" limit "bytes")
        r = httpBody(conn, size, limit, seconds, started)
        if r[1] \== "OK" then return r
        data~append(r[2])
        l = httpLine(conn, seconds, started, .nil, "an incomplete answer")   -- the chunk's CR LF
        if l[1] \== "OK" then return l
      end
      r = .array~of("OK", data~string)
    end
    else do
      n = .nil
      if headers~hasIndex("CONTENT-LENGTH") then do
        n = headers["CONTENT-LENGTH"]
        if \n~dataType("W") then return .array~of("ERROR", "not an HTTP answer (its length)")
        if n > limit then return .array~of("ERROR", "the answer is larger than" limit "bytes")
      end
      r = httpBody(conn, n, limit, seconds, started)
    end
  catch c = syntax
    nop
  finally
    if s \== .nil then s~close
  end
  if c \== .nil then do
    if c~code == 4.1 then raise halt           -- (it is no fault of the server's)
    if c~code == 48.3 then return .array~of("ERROR", c~additional[1])
    return .array~of("ERROR", c~message)
  end
  return r
halted:
  raise propagate

-- What a read that ended (s's description) says: "timed out", or what.
::routine httpEnded
  use arg s, what
  if s~description~pos("TIMEOUT") > 0 then return "timed out"
  return what "(the connection closed)"

-- A line of the answer, without its CR LF: "OK" and it; else "ERROR" and
-- why (what: what is missing then, if the connection closed). conn: the
-- socket (s) and what was read beyond the last line (rest). At most 8 KB a
-- line, and room~bytes for all the headers (room: .nil, no such limit);
-- the time left looked at on every read, so that bytes that trickle in
-- do not stretch it (Rony's F3, 13/12/2026).
::routine httpLine
  use arg conn, seconds, started, room, what
  signal on halt name halted
  loop
    p = conn~rest~pos("0a"x)
    if p > 0 then do
      text = conn~rest~left(p - 1)
      conn~rest = conn~rest~substr(p + 1)
      if text~length > 8192 then return .array~of("ERROR", "an answer's line is longer than 8192 bytes")
      if room \== .nil then do
        room~bytes -= p
        if room~bytes < 0 then return .array~of("ERROR", "an answer's headers are longer than 65536 bytes")
      end
      if text~right(1) == "0d"x then text = text~left(text~length - 1)
      return .array~of("OK", text)
    end
    if conn~rest~length > 8192 then return .array~of("ERROR", "an answer's line is longer than 8192 bytes")
    if room \== .nil, conn~rest~length > room~bytes then
      return .array~of("ERROR", "an answer's headers are longer than 65536 bytes")
    r = httpRead(conn, 8192, seconds, started)
    if r[1] == "ENDED" then return .array~of("ERROR", httpEnded(conn~s, what))
    if r[1] \== "OK" then return r
  end
halted:
  raise propagate

-- Up to n more bytes into conn~rest, within the time left: "OK", "ENDED"
-- (the connection closed, or the time ran out: httpEnded tells), or
-- "ERROR" and "timed out".
::routine httpRead
  use arg conn, n, seconds, started
  signal on halt name halted
  left = timeLeft(seconds, started)
  if left \== .nil then do
    if left <= 0 then return .array~of("ERROR", "timed out")
    conn~s~readTimeout = left
  end
  got = ""
  do
    got = conn~s~read(n)
  catch notready
    return .array~of("ENDED")
  end
  conn~rest = conn~rest || got
  return .array~of("OK")
halted:
  raise propagate

-- n bytes of the answer (.nil: to the end of the connection), what conn
-- already has (rest) first: "OK" and them, or "ERROR" and why not.
::routine httpBody
  use arg conn, n, limit, seconds, started
  signal on halt name halted
  data = .mutableBuffer~new
  loop while n == .nil | data~length + conn~rest~length < n
    if data~length + conn~rest~length > limit then
      return .array~of("ERROR", "the answer is larger than" limit "bytes")
    data~append(conn~rest)
    conn~rest = ""
    want = 65536
    if n \== .nil then want = min(want, n - data~length)
    r = httpRead(conn, want, seconds, started)
    if r[1] == "ENDED" then do
      if conn~s~description~pos("TIMEOUT") > 0 then return .array~of("ERROR", "timed out")
      if n == .nil then leave
      return .array~of("ERROR", "an incomplete answer (the connection closed)")
    end
    if r[1] \== "OK" then return r
  end
  if n == .nil then do
    data~append(conn~rest)
    conn~rest = ""
  end
  else do
    k = n - data~length
    data~append(conn~rest~left(k))
    conn~rest = conn~rest~substr(k + 1)
  end
  if data~length > limit then return .array~of("ERROR", "the answer is larger than" limit "bytes")
  return .array~of("OK", data~string)
halted:
  raise propagate

-- The seconds left of seconds counted from started (fullDate); .nil if
-- there is no limit.
::routine timeLeft
  signal on halt name halted
  use arg seconds, started
  if seconds == .nil then return .nil
  numeric digits 20
  return seconds - (.DateTime~new~fullDate - started) / 1000000
halted:
  raise propagate

-- A port: a whole number 0..65535, or a service name ("domain").
::routine checkPort
  use arg port, who
  port = port~string
  if port == "" then raise syntax 88.908 array("port")
  if \port~dataType("W") then return port
  if port < 0 | port > 65535 then
    raise syntax 88.907 array("port", 0, 65535, port)
  return port + 0

-- A lookup's timeout for the native methods: the seconds, -1 for none.
-- value: .nil, or a non-negative number of seconds; .nil is
-- Network~lookupTimeout's, the limit of the lookups without one of their own.
::routine lookupTimeout
  use arg value, who
  value = checkTimeout(value, who, "timeout")
  if value == .nil then return .Network~lookupLeft
  return value

-- The names of option that are TCP's and IP's, not a Unix domain socket's
-- (P16).

-- The host of a client with TLS or DTLS. The native layer takes an empty name
-- (a NUL ends one) as no name to check: any certificate that is trusted
-- would do.
::routine checkHostString
  use arg host
  if host == "" then raise syntax 88.908 array("host")
  if host~pos("00"x) > 0 then
    raise syntax 88.917 array("host", "must not have a NUL character")

-- The name a server's certificate must have, where nothing is looked up
-- (startTLS, adopt): one that is no host name is refused as a lookup would.
::routine checkServerName
  signal on halt name halted
  use arg host, where
  r = .Network~nToASCII(host)
  if r[1] \== "OK" then
    raise syntax 48.4 additional (failureItems("not a host name:" r[2] where, "EAI_NONAME", 0, "", "TLS"))
  return
halted:
  raise propagate

-- A client's own end (P7): "" for .nil, 0 for .nil.
::routine checkLocalAddress
  use arg localAddress
  if localAddress == .nil then return ""
  return localAddress~string

::routine checkLocalPort
  use arg localPort
  if localPort == .nil then return 0
  localPort = localPort~string
  if \localPort~dataType("W") then
    raise syntax 88.903 array("localPort", localPort)
  if localPort < 0 | localPort > 65535 then
    raise syntax 88.907 array("localPort", 0, 65535, localPort)
  return localPort + 0

-- The names of option that a datagram socket has nothing of: TCP's, and
-- those of a stream's connection.
::routine datagramOutside
  return "TCP_NODELAY TCP_KEEPIDLE TCP_KEEPINTVL TCP_KEEPCNT SO_KEEPALIVE SO_OOBINLINE SO_LINGER"

-- Takes names (blank-delimited) out of a table of options.
::routine optionsWithout
  use arg all, names
  do name over names~makeArray(" ")
    all~remove(name)
  end
  return

::routine unixOutside
  return "TCP_NODELAY TCP_KEEPIDLE TCP_KEEPINTVL TCP_KEEPCNT SO_KEEPALIVE SO_OOBINLINE" -
         "IP_TOS IP_TTL IPV6_TCLASS IPV6_UNICAST_HOPS IPV6_V6ONLY SO_BROADCAST SO_DONTROUTE SO_USELOOPBACK"

-- A Unix domain socket's path (P16): a string, not empty.
::routine checkPath
  use arg path
  if \path~isA(.String) then raise syntax 88.914 array("path", "String")
  if path == "" then raise syntax 88.908 array("path")
  -- a NUL first: Linux's abstract name (P16's rest)
  if path~pos("00"x, 2) > 0 then
    raise syntax 88.917 array("path", "must not contain a null byte except as its first character (an abstract name)")
  if path == "00"x then raise syntax 88.917 array("path", "must have a name after its null byte")
  return path

-- A path's name for the native layer: an abstract name without its NUL.
::routine unixName
  use arg path
  if path~left(1) == "00"x then return path~substr(2)
  return path

-- Whether a path is an abstract name (Linux), a NUL first.
::routine unixAbstract
  use arg path
  return path~left(1) == "00"x

-- A path as messages show it: an abstract name with "@" for its NUL, as
-- Linux's tools (ss, netstat) show it.
::routine unixShown
  use arg path
  if path~left(1) == "00"x then return "@" || path~substr(2)
  return path

::routine checkTimeout
  use arg value, who, what
  if value == .nil then return .nil
  ok = value~isA(.String)
  if ok then ok = value~dataType("N")
  if \ok then
    raise syntax 88.917 array(argumentName(who, what), "must be .nil or a number of seconds; found" value)
  if value < 0 then
    raise syntax 88.925 array(argumentName(who, what), value)
  return value

-- The name of a socket's class as the documentation writes it (a class's id
-- is in capitals); of a program's own subclass, the one it comes from.
::routine classShown
  use arg socket
  names = "TCPSocket TLSSocket UnixSocket TCPServerSocket TLSServerSocket UnixServerSocket UDPSocket" -
          "UnixDatagramSocket RawSocket MulticastSocket DTLSSocket DTLSServerSocket"
  class = socket~class
  loop while class \== .nil
    do name over names~makeArray(" ")
      if class == .context~package~findClass(name) then return name
    end
    class = class~superClass
  end
  return socket~class~id

-- A time that cannot be 0 either: one rule for all that is not a number
-- above 0 (Rony, 10 and 20/12/2026).
::routine checkTimeAbove0
  use arg value, what
  ok = value~isA(.String)
  if ok then ok = value~dataType("N")
  if ok then ok = value > 0
  if \ok then
    raise syntax 88.917 array(what, "must be .nil or a number of seconds above 0; found" value)
  return value

-- The name of the argument a check is about, for 88.9xx: what, or, when
-- what is "value", the attribute who sets ("TCPSocket~readTimeout=":
-- readTimeout).
::routine argumentName
  use arg who, what
  if what \== "value" then return what
  return who~substr(who~pos("~") + 1)~strip("T", "=")

-- An Array's Directories, copied.
::routine ownEntries
  use arg entries
  own = .array~new
  do e over entries
    own~append(e~copy)
  end
  return own

-- Is value a whole number? (.nil, an array, have no dataType method.)
::routine isWhole
  use arg value
  if \value~isA(.String) then return .false
  return value~dataType("W")

-- How the native layer holds a socket ("S", or "D", of DTLS); "" for what is
-- no socket.
::routine kindOf
  use arg o
  if o~isA(.TCPSocket) | o~isA(.TCPServerSocket) | o~isA(.UDPSocket) then return "S"
  if o~isA(.DTLSSocket) | o~isA(.DTLSServerSocket) then return "D"
  return ""

-- The items of a collection, in its order: those of a Directory, a Stem or
-- any other with indexes of its own are its items, not its indexes.
::routine itemsOf
  use arg collection
  if collection~isA(.OrderedCollection) then return collection~makeArray
  return collection~allItems

-- A buffer size: a positive whole number of bytes.
::routine checkBufferSize
  use arg value, who
  if value~isA(.String), value~dataType("W"), value > 0, value <= 2147483647 then return value + 0
  raise syntax 88.905 array(argumentName(who, "value"), value)

-- "host:port", "[::1]:port" for IPv6.
::routine hostAndPort
  use arg host, port
  if host~pos(":") > 0 then return "[" || host || "]:" || port
  return host":"port

-- The SYNTAX condition of a failure of this object: every error a TLS
-- class raises is 48.4, "TLS error: ...", also when the socket underneath
-- failed; the plain classes 48.3, "Socket error: ..." (Rony, 29/10/2026;
-- ooRexx's own messages, not 48.900: bug #2203). additional[5] says where
-- it failed, "SOCKET" or "TLS".
-- A handle for adopt (P13): a whole number, 0 or more.
::routine checkHandle
  use arg handle
  if \handle~isA(.String) then
    raise syntax 88.917 array("handle", "must be a socket's handle, a whole number; found" handle)
  handle = handle~string
  if handle == "" | handle~verify("0123456789") > 0 | handle~length > 20 then
    raise syntax 88.917 array("handle", "must be a socket's handle, a whole number; found" handle)
  handle = handle~strip("L", "0")
  if handle == "" then handle = 0
  return handle

-- What adopt's native answered: "OK"; else the SYNTAX condition.
::routine adoptFailed
  signal on halt name halted
  use arg r, handle, wanted
  if r[1] == "OK" then return
  if r[1] == "WRONG" then
    raise syntax 88.917 array("handle", "must be" wanted"; found" r[2] "(handle" handle")")
  raise syntax 48.3 additional (failureItems(r[2] "(handle" handle")", r[3], r[4], r[5], r[6]))
halted:
  raise propagate

::routine errorCode
  use arg o
  if o~isA(.TLSSocket) | o~isA(.TLSServerSocket) then return 48.4
  if o~isA(.DTLSSocket) | o~isA(.DTLSServerSocket) then return 48.4
  return 48.3

-- A handle for DTLSSocket's and DTLSServerSocket's init, from adopt (P13).
::class DTLSAdopted private
::attribute handle get
::method init
  expose handle
  use strict arg handle
