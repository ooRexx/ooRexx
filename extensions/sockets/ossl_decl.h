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
 * The declarations of OpenSSL 3 that oosockets needs: the functions it
 * calls (through the table of ossl.h), the types they take, which it only
 * handles as pointers, and the constants it passes or compares. With them
 * the library builds without OpenSSL's headers, so that building it
 * depends on nothing but ooRexx (the user, 1/12/2026: ooRexx's own build
 * must not need OpenSSL). They are OpenSSL 3's public interface, the same
 * in every 3.x (its ABI: a library built against 3.0 runs with any 3.x);
 * the library accepts no other OpenSSL at run time (ossl.h).
 *
 * scripts/check-ossl-decl.sh checks every line here against OpenSSL's own
 * headers, where they are installed (the CI runs it on Linux, 64 and 32
 * bit): each function declared again next to OpenSSL's declaration, each
 * constant compared with OpenSSL's value. OOSOCKETS_OSSL_CHECK is that
 * check's: OpenSSL's headers have been included, and their macros stand.
 */

#ifndef OOSOCKETS_OSSL_DECL_H
#define OOSOCKETS_OSSL_DECL_H

#include <cstddef>
#include <cstdint>
#include <ctime>

extern "C" {

// The types: all opaque.
typedef struct bio_st BIO;
typedef struct bio_method_st BIO_METHOD;
typedef union bio_addr_st BIO_ADDR;
typedef struct crypto_ex_data_st CRYPTO_EX_DATA;
typedef struct engine_st ENGINE;
typedef struct evp_md_st EVP_MD;
typedef struct evp_pkey_st EVP_PKEY;
typedef struct evp_md_ctx_st EVP_MD_CTX;
typedef struct stack_st OPENSSL_STACK;
typedef struct PKCS12_st PKCS12;
typedef struct ssl_st SSL;
typedef struct ssl_session_st SSL_SESSION;
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_cipher_st SSL_CIPHER;
typedef struct ssl_method_st SSL_METHOD;
typedef struct x509_st X509;
typedef struct x509_store_st X509_STORE;
typedef struct x509_store_ctx_st X509_STORE_CTX;
typedef struct X509_VERIFY_PARAM_st X509_VERIFY_PARAM;
struct stack_st_X509;                           // STACK_OF(X509)
typedef struct ocsp_basic_response_st OCSP_BASICRESP;
typedef int pem_password_cb(char *buf, int size, int rwflag, void *userdata);
typedef int (*SSL_verify_cb)(int preverify_ok, X509_STORE_CTX *x509_ctx);
typedef void CRYPTO_EX_new(void *parent, void *ptr, CRYPTO_EX_DATA *ad, int idx, long argl, void *argp);
typedef void CRYPTO_EX_free(void *parent, void *ptr, CRYPTO_EX_DATA *ad, int idx, long argl, void *argp);
typedef int CRYPTO_EX_dup(CRYPTO_EX_DATA *to, const CRYPTO_EX_DATA *from, void **from_d, int idx, long argl,
                          void *argp);
typedef int (*SSL_CTX_alpn_select_cb_func)(SSL *ssl, const unsigned char **out, unsigned char *outlen,
                                           const unsigned char *in, unsigned int inlen, void *arg);

// The functions: the names of OSSL_FUNCTIONS in ossl.h, one for one.
void BIO_ADDR_free(BIO_ADDR *);
BIO_ADDR *BIO_ADDR_new(void);
int BIO_ADDR_rawmake(BIO_ADDR *ap, int family, const void *where, size_t wherelen, unsigned short port);
void BIO_clear_flags(BIO *b, int flags);
int BIO_free(BIO *a);
void *BIO_get_data(BIO *a);
int BIO_get_new_index(void);
BIO_METHOD *BIO_meth_new(int type, const char *name);
int BIO_meth_set_create(BIO_METHOD *biom, int (*create)(BIO *));
int BIO_meth_set_ctrl(BIO_METHOD *biom, long (*ctrl)(BIO *, int, long, void *));
int BIO_meth_set_read(BIO_METHOD *biom, int (*read)(BIO *, char *, int));
int BIO_meth_set_write(BIO_METHOD *biom, int (*write)(BIO *, const char *, int));
BIO *BIO_new(const BIO_METHOD *type);
BIO *BIO_new_mem_buf(const void *buf, int len);
void BIO_set_data(BIO *a, void *ptr);
void BIO_set_flags(BIO *b, int flags);
void BIO_set_init(BIO *a, int init);
int BIO_test_flags(const BIO *b, int flags);
void CRYPTO_free(void *ptr, const char *file, int line);
void *CRYPTO_malloc(size_t num, const char *file, int line);
int CRYPTO_get_ex_new_index(int class_index, long argl, void *argp, CRYPTO_EX_new *new_func,
                            CRYPTO_EX_dup *dup_func, CRYPTO_EX_free *free_func);
int CRYPTO_memcmp(const void *in_a, const void *in_b, size_t len);
const SSL_METHOD *DTLS_client_method(void);
const SSL_METHOD *DTLS_server_method(void);
int DTLSv1_listen(SSL *s, BIO_ADDR *client);
void ERR_clear_error(void);
void ERR_error_string_n(unsigned long e, char *buf, size_t len);
unsigned long ERR_get_error(void);
unsigned long ERR_peek_last_error(void);
const char *ERR_reason_error_string(unsigned long e);
int EVP_Digest(const void *data, size_t count, unsigned char *md, unsigned int *size, const EVP_MD *type,
               ENGINE *impl);
void EVP_PKEY_free(EVP_PKEY *pkey);
EVP_PKEY *EVP_PKEY_Q_keygen(struct ossl_lib_ctx_st *libctx, const char *propq, const char *type, ...);
int i2d_PrivateKey(const EVP_PKEY *a, unsigned char **pp);
int i2d_PUBKEY(const EVP_PKEY *a, unsigned char **pp);
EVP_PKEY *d2i_AutoPrivateKey(EVP_PKEY **a, const unsigned char **pp, long length);
EVP_MD_CTX *EVP_MD_CTX_new(void);
void EVP_MD_CTX_free(EVP_MD_CTX *ctx);
int EVP_DigestSignInit(EVP_MD_CTX *ctx, struct evp_pkey_ctx_st **pctx, const EVP_MD *type, struct engine_st *e, EVP_PKEY *pkey);
int EVP_DigestSign(EVP_MD_CTX *ctx, unsigned char *sigret, size_t *siglen, const unsigned char *tbs, size_t tbslen);
const EVP_MD *EVP_sha256(void);
unsigned char *HMAC(const EVP_MD *evp_md, const void *key, int key_len, const unsigned char *data,
                    size_t data_len, unsigned char *md, unsigned int *md_len);
void OPENSSL_sk_free(OPENSSL_STACK *);
int OPENSSL_sk_num(const OPENSSL_STACK *);
void *OPENSSL_sk_shift(OPENSSL_STACK *st);
void *OPENSSL_sk_value(const OPENSSL_STACK *, int);
const char *OpenSSL_version(int type);
unsigned long OpenSSL_version_num(void);
EVP_PKEY *PEM_read_bio_PrivateKey(BIO *out, EVP_PKEY **x, pem_password_cb *cb, void *u);
X509 *PEM_read_bio_X509(BIO *out, X509 **x, pem_password_cb *cb, void *u);
void PKCS12_free(PKCS12 *a);
int PKCS12_parse(PKCS12 *p12, const char *pass, EVP_PKEY **pkey, X509 **cert, struct stack_st_X509 **ca);
int RAND_bytes(unsigned char *buf, int num);
const char *SSL_CIPHER_get_name(const SSL_CIPHER *c);
long SSL_CTX_callback_ctrl(SSL_CTX *, int, void (*)(void));
int SSL_CTX_check_private_key(const SSL_CTX *ctx);
long SSL_CTX_ctrl(SSL_CTX *ctx, int cmd, long larg, void *parg);
void SSL_CTX_free(SSL_CTX *);
X509_STORE *SSL_CTX_get_cert_store(const SSL_CTX *);
void *SSL_CTX_get_ex_data(const SSL_CTX *ssl, int idx);
SSL_CTX *SSL_CTX_new(const SSL_METHOD *meth);
int SSL_CTX_set_alpn_protos(SSL_CTX *ctx, const unsigned char *protos, unsigned int protos_len);
void SSL_CTX_set_alpn_select_cb(SSL_CTX *ctx, SSL_CTX_alpn_select_cb_func cb, void *arg);
void SSL_CTX_set_cert_verify_callback(SSL_CTX *ctx, int (*cb)(X509_STORE_CTX *, void *), void *arg);
void SSL_CTX_set_cookie_generate_cb(SSL_CTX *ctx,
         int (*app_gen_cookie_cb)(SSL *ssl, unsigned char *cookie, unsigned int *cookie_len));
void SSL_CTX_set_cookie_verify_cb(SSL_CTX *ctx,
         int (*app_verify_cookie_cb)(SSL *ssl, const unsigned char *cookie, unsigned int cookie_len));
void SSL_CTX_set_cert_cb(SSL_CTX *c, int (*cb)(SSL *ssl, void *arg), void *arg);
int SSL_CTX_set_default_verify_paths(SSL_CTX *ctx);
int SSL_CTX_set_ex_data(SSL_CTX *ssl, int idx, void *data);
int SSL_CTX_set_num_tickets(SSL_CTX *ctx, size_t num_tickets);
uint64_t SSL_CTX_set_options(SSL_CTX *ctx, uint64_t op);
int SSL_CTX_set_session_id_context(SSL_CTX *ctx, const unsigned char *sid_ctx, unsigned int sid_ctx_len);
int SSL_CTX_add_client_CA(SSL_CTX *ctx, X509 *cacert);
void SSL_CTX_set_verify(SSL_CTX *ctx, int mode, SSL_verify_cb callback);
int SSL_CTX_up_ref(SSL_CTX *ctx);
int SSL_CTX_use_PrivateKey(SSL_CTX *ctx, EVP_PKEY *pkey);
int SSL_CTX_use_certificate(SSL_CTX *ctx, X509 *x);
long SSL_ctrl(SSL *ssl, int cmd, long larg, void *parg);
int SSL_do_handshake(SSL *s);
void SSL_free(SSL *ssl);
X509_VERIFY_PARAM *SSL_get0_param(SSL *ssl);
void SSL_get0_alpn_selected(const SSL *ssl, const unsigned char **data, unsigned int *len);
X509 *SSL_get1_peer_certificate(const SSL *s);
struct stack_st_X509 *SSL_get_peer_cert_chain(const SSL *s);
struct stack_st_X509_NAME *SSL_get_client_CA_list(const SSL *s);
const SSL_CIPHER *SSL_get_current_cipher(const SSL *s);
int SSL_get_error(const SSL *s, int ret_code);
void *SSL_get_ex_data(const SSL *ssl, int idx);
int SSL_get_ex_data_X509_STORE_CTX_idx(void);
long SSL_get_verify_result(const SSL *ssl);
int SSL_session_reused(const SSL *s);
int SSL_set_session(SSL *to, SSL_SESSION *session);
void SSL_CTX_sess_set_new_cb(SSL_CTX *ctx, int (*new_session_cb)(SSL *ssl, SSL_SESSION *sess));
SSL_SESSION *SSL_SESSION_dup(const SSL_SESSION *src);
void SSL_CTX_sess_set_get_cb(SSL_CTX *ctx, SSL_SESSION *(*get_session_cb)(SSL *ssl, const unsigned char *data, int len, int *copy));
const unsigned char *SSL_SESSION_get_id(const SSL_SESSION *s, unsigned int *len);
int SSL_new_session_ticket(SSL *s);
SSL_CTX *SSL_get_SSL_CTX(const SSL *ssl);
void SSL_CTX_set_client_hello_cb(SSL_CTX *c, int (*cb)(SSL *s, int *al, void *arg), void *arg);
int SSL_client_hello_get0_ext(SSL *s, unsigned int type, const unsigned char **out, size_t *outlen);
void SSL_SESSION_free(SSL_SESSION *ses);
int SSL_SESSION_get_protocol_version(const SSL_SESSION *s);
long SSL_SESSION_get_timeout(const SSL_SESSION *s);
unsigned long SSL_SESSION_get_ticket_lifetime_hint(const SSL_SESSION *s);
int SSL_SESSION_is_resumable(const SSL_SESSION *s);
const char *SSL_get_servername(const SSL *s, const int type);
const char *SSL_get_version(const SSL *s);
int SSL_is_init_finished(const SSL *s);
SSL *SSL_new(SSL_CTX *ctx);
int SSL_pending(const SSL *s);
int SSL_peek_ex(SSL *ssl, void *buf, size_t num, size_t *readbytes);
int SSL_read_ex(SSL *ssl, void *buf, size_t num, size_t *readbytes);
int SSL_set1_host(SSL *s, const char *hostname);
SSL_CTX *SSL_set_SSL_CTX(SSL *ssl, SSL_CTX *ctx);
int SSL_use_PrivateKey(SSL *ssl, EVP_PKEY *pkey);
int SSL_use_certificate(SSL *ssl, X509 *x);
void SSL_set_accept_state(SSL *s);
void SSL_set_bio(SSL *s, BIO *rbio, BIO *wbio);
void SSL_set_connect_state(SSL *s);
int SSL_set_ex_data(SSL *ssl, int idx, void *data);
int SSL_shutdown(SSL *s);
int SSL_write_ex(SSL *s, const void *buf, size_t num, size_t *written);
const SSL_METHOD *TLS_client_method(void);
const SSL_METHOD *TLS_server_method(void);
X509 *X509_STORE_CTX_get0_cert(const X509_STORE_CTX *ctx);
struct stack_st_X509 *X509_STORE_CTX_get0_untrusted(const X509_STORE_CTX *ctx);
void *X509_STORE_CTX_get_ex_data(const X509_STORE_CTX *ctx, int idx);
void X509_STORE_CTX_set_error(X509_STORE_CTX *ctx, int s);
int X509_STORE_add_cert(X509_STORE *ctx, X509 *x);
int X509_STORE_set_flags(X509_STORE *ctx, unsigned long flags);
int X509_VERIFY_PARAM_set1_ip_asc(X509_VERIFY_PARAM *param, const char *ipasc);
int X509_cmp(const X509 *a, const X509 *b);
void X509_free(X509 *a);
struct X509_name_st *X509_get_issuer_name(const X509 *a);
struct X509_name_st *X509_get_subject_name(const X509 *a);
const char *X509_verify_cert_error_string(long n);
PKCS12 *d2i_PKCS12(PKCS12 **a, const unsigned char **in, long len);
X509 *d2i_X509(X509 **a, const unsigned char **in, long len);
int i2d_X509(const X509 *a, unsigned char **out);
// (X509_NAME is struct X509_name_st; said so, since Windows' wincrypt.h has
// a macro of that name)
int i2d_X509_NAME(const struct X509_name_st *a, unsigned char **out);
// Revocation lists (revocation, step 1). (X509_CRL is struct X509_crl_st.)
struct stack_st_X509 *X509_STORE_CTX_get0_chain(const X509_STORE_CTX *ctx);
int X509_verify_cert(X509_STORE_CTX *ctx);
int X509_verify(X509 *a, EVP_PKEY *r);
EVP_PKEY *X509_get0_pubkey(const X509 *x);
struct X509_crl_st *d2i_X509_CRL(struct X509_crl_st **a, const unsigned char **in, long len);
void X509_CRL_free(struct X509_crl_st *a);
int X509_CRL_verify(struct X509_crl_st *a, EVP_PKEY *r);
// OCSP responses (revocation, step 2: stapling).
const EVP_MD *EVP_sha1(void);
const EVP_MD *EVP_sha384(void);
const EVP_MD *EVP_sha512(void);
OPENSSL_STACK *OPENSSL_sk_new_null(void);
int OPENSSL_sk_push(OPENSSL_STACK *st, const void *data);
void OPENSSL_sk_pop_free(OPENSSL_STACK *st, void (*func)(void *));
OCSP_BASICRESP *d2i_OCSP_BASICRESP(OCSP_BASICRESP **a, const unsigned char **in, long len);
void OCSP_BASICRESP_free(OCSP_BASICRESP *a);
// Missing intermediates fetched (revocation, step 3).
void X509_STORE_CTX_set0_untrusted(X509_STORE_CTX *ctx, struct stack_st_X509 *sk);
int X509_STORE_CTX_get_error(const X509_STORE_CTX *ctx);
X509 *X509_STORE_CTX_get_current_cert(const X509_STORE_CTX *ctx);
// The tests' OOSOCKETS_TEST_VERIFY_TIME.
void X509_VERIFY_PARAM_set_time(X509_VERIFY_PARAM *param, time_t t);
// A chain verified again after the handshake, with what was fetched (see
// "Checks after the handshake" in oosockets.cpp).
X509_STORE_CTX *X509_STORE_CTX_new(void);
void X509_STORE_CTX_free(X509_STORE_CTX *ctx);
int X509_STORE_CTX_init(X509_STORE_CTX *ctx, X509_STORE *trust_store, X509 *target, struct stack_st_X509 *untrusted);
int X509_STORE_CTX_set_default(X509_STORE_CTX *ctx, const char *name);
X509_VERIFY_PARAM *X509_STORE_CTX_get0_param(const X509_STORE_CTX *ctx);
int X509_VERIFY_PARAM_set1(X509_VERIFY_PARAM *to, const X509_VERIFY_PARAM *from);
int OCSP_basic_verify(OCSP_BASICRESP *bs, struct stack_st_X509 *certs, X509_STORE *st, unsigned long flags);
// (OCSP_RESPONSE is struct ocsp_response_st; said so, since Windows' wincrypt.h
// has a macro of that name)
struct ocsp_response_st *d2i_OCSP_RESPONSE(struct ocsp_response_st **a, const unsigned char **in, long len);
int i2d_OCSP_RESPONSE(const struct ocsp_response_st *a, unsigned char **out);
void OCSP_RESPONSE_free(struct ocsp_response_st *a);

} // extern "C"

#ifndef OOSOCKETS_OSSL_CHECK

// The constants (scripts/check-ossl-decl.sh compares each with OpenSSL's).
#define BIO_CTRL_EOF                                 2
#define BIO_CTRL_FLUSH                               11
#define BIO_CTRL_DGRAM_SET_CONNECTED                 32
#define BIO_CTRL_DGRAM_QUERY_MTU                     40
#define BIO_CTRL_DGRAM_SET_MTU                       42
#define BIO_CTRL_DGRAM_MTU_EXCEEDED                  43
#define BIO_CTRL_DGRAM_SET_PEER                      44
#define BIO_CTRL_DGRAM_GET_PEER                      46
#define BIO_CTRL_DGRAM_GET_FALLBACK_MTU              47
#define BIO_CTRL_DGRAM_GET_MTU_OVERHEAD              49
#define BIO_FLAGS_READ                               1
#define BIO_FLAGS_WRITE                              2
#define BIO_FLAGS_IO_SPECIAL                         4
#define BIO_FLAGS_RWS                                7
#define BIO_FLAGS_SHOULD_RETRY                       8
#define BIO_FLAGS_IN_EOF                             0x800
#define BIO_TYPE_SOURCE_SINK                         0x400

#define TLS1_2_VERSION                               0x303
#define TLS1_3_VERSION                               0x304
#define DTLS1_2_VERSION                              0xfefd
// DTLS1_3_VERSION: not here, since OpenSSL 3's headers, which this file is
// checked against, have none; OpenSSL 4.1 has DTLS 1.3, and oosockets.cpp
// asks the OpenSSL taken at run time (dtls13Here).

#define EVP_MAX_MD_SIZE                              64
#define PKCS12_R_MAC_VERIFY_FAILURE                  113
#define X509_R_KEY_VALUES_MISMATCH                   116

#define OPENSSL_VERSION                              0
#define SSL_ERROR_SSL                                1
#define SSL_ERROR_WANT_READ                          2
#define SSL_ERROR_WANT_WRITE                         3
#define SSL_ERROR_SYSCALL                            5
#define SSL_ERROR_ZERO_RETURN                        6
#define SSL_ERROR_WANT_RETRY_VERIFY                  12
#define SSL_CTRL_SET_RETRY_VERIFY                    136
#define SSL_MODE_ENABLE_PARTIAL_WRITE                1
#define SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER          2
#define SSL_VERIFY_PEER                              1
#define SSL_VERIFY_FAIL_IF_NO_PEER_CERT              2
#define SSL_R_NO_APPLICATION_PROTOCOL                235
#define SSL_R_PEER_DID_NOT_RETURN_A_CERTIFICATE      199
#define SSL_AD_REASON_OFFSET                         1000
#define TLS1_AD_NO_APPLICATION_PROTOCOL              120
#define DTLS_CTRL_GET_TIMEOUT                        73
#define DTLS_CTRL_HANDLE_TIMEOUT                     74
#define SSL_CTRL_CHAIN_CERT                          89
#define SSL_CTRL_MODE                                33
#define SSL_CTRL_SET_SESS_CACHE_MODE                 44
#define SSL_CTRL_SET_TLSEXT_SERVERNAME_CB            53
#define SSL_CTRL_SET_TLSEXT_SERVERNAME_ARG           54
#define SSL_CTRL_SET_TLSEXT_HOSTNAME                 55
#define SSL_CTRL_SET_MIN_PROTO_VERSION               123
#define SSL_CTRL_SET_MAX_PROTO_VERSION               124
#define TLSEXT_TYPE_server_name                      0
#define SSL_CLIENT_HELLO_SUCCESS                     1
#define TLSEXT_NAMETYPE_host_name                    0
#define SSL_TLSEXT_ERR_OK                            0
#define SSL_TLSEXT_ERR_ALERT_FATAL                   2
#define SSL_TLSEXT_ERR_NOACK                         3
#define CRYPTO_EX_INDEX_SSL_CTX                      1
// The options are 64 bits wide (SSL_CTX_set_options).
#define SSL_OP_IGNORE_UNEXPECTED_EOF                 ((uint64_t)1 << 7)
#define SSL_OP_COOKIE_EXCHANGE                       ((uint64_t)1 << 13)
#define SSL_OP_NO_TICKET                             ((uint64_t)1 << 14)
#define SSL_OP_NO_RENEGOTIATION                      ((uint64_t)1 << 30)
#define SSL_SESS_CACHE_OFF                           0x0000
#define SSL_SESS_CACHE_CLIENT                        0x0001
#define SSL_SESS_CACHE_SERVER                        0x0002
#define SSL_SESS_CACHE_NO_INTERNAL                   0x0300
#define SSL_CTRL_GET_EXTMS_SUPPORT                   122

#define X509_V_OK                                    0
#define X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT         2
#define X509_V_ERR_CERT_NOT_YET_VALID                9
#define X509_V_ERR_CERT_HAS_EXPIRED                  10
#define X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT       18
#define X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN         19
#define X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY 20
#define X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE   21
#define X509_V_ERR_CERT_REVOKED                      23
#define X509_V_ERR_INVALID_PURPOSE                   26
#define X509_V_ERR_CERT_UNTRUSTED                    27
#define X509_V_ERR_CERT_REJECTED                     28
#define X509_V_ERR_SUBJECT_ISSUER_MISMATCH           29
#define X509_V_ERR_AKID_SKID_MISMATCH                30
#define X509_V_ERR_AKID_ISSUER_SERIAL_MISMATCH       31
#define X509_V_ERR_KEYUSAGE_NO_CERTSIGN              32
#define X509_V_ERR_APPLICATION_VERIFICATION          50
#define X509_V_ERR_HOSTNAME_MISMATCH                 62
#define X509_V_ERR_IP_ADDRESS_MISMATCH               64
#define X509_V_FLAG_PARTIAL_CHAIN                    0x80000
#define OCSP_NOINTERN                                0x2
#define OCSP_NOVERIFY                                0x10
#define TLSEXT_STATUSTYPE_ocsp                       1
#define SSL_CTRL_SET_TLSEXT_STATUS_REQ_CB            63
#define SSL_CTRL_SET_TLSEXT_STATUS_REQ_CB_ARG        64
#define SSL_CTRL_SET_TLSEXT_STATUS_REQ_TYPE          65
#define SSL_CTRL_GET_TLSEXT_STATUS_REQ_OCSP_RESP     70
#define SSL_CTRL_SET_TLSEXT_STATUS_REQ_OCSP_RESP     71
#define SSL_CTRL_GET_TLSEXT_STATUS_REQ_TYPE          127
// OpenSSL 3.6's, for TLS 1.3's responses for the chain ("multi-stapling"):
// not in older headers, so not checked (asked for at run time; an older
// OpenSSL answers 0 to a control it does not know)
#define OOSOCKETS_SSL_CTRL_GET_TLSEXT_STATUS_REQ_OCSP_RESP_EX 142
#define OOSOCKETS_SSL_CTRL_SET_TLSEXT_STATUS_REQ_OCSP_RESP_EX 143

// An error code: the system's errors have the top bit, and their errno
// below it; OpenSSL's, a reason in the low 23 bits.
#define ERR_SYSTEM_FLAG                              0x80000000
#define ERR_SYSTEM_MASK                              0x7fffffff
#define ERR_REASON_MASK                              0x7fffff

// What OpenSSL's headers have as macros over the functions above
// (scripts/check-ossl-decl.sh compares what each does with OpenSSL's own).
#define ERR_GET_REASON(e) \
    ((int)((((unsigned long)(e)) & ERR_SYSTEM_FLAG) != 0 ? ((unsigned long)(e)) & ERR_SYSTEM_MASK \
                                                         : ((unsigned long)(e)) & ERR_REASON_MASK))
#define OPENSSL_free(p)            CRYPTO_free((p), __FILE__, __LINE__)
#define OPENSSL_malloc(n)          CRYPTO_malloc((n), __FILE__, __LINE__)
#define BIO_clear_retry_flags(b)   BIO_clear_flags((b), BIO_FLAGS_RWS | BIO_FLAGS_SHOULD_RETRY)
#define BIO_set_retry_read(b)      BIO_set_flags((b), BIO_FLAGS_READ | BIO_FLAGS_SHOULD_RETRY)
#define BIO_set_retry_write(b)     BIO_set_flags((b), BIO_FLAGS_WRITE | BIO_FLAGS_SHOULD_RETRY)
#define SSL_CTX_set_session_cache_mode(ctx, m) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_SESS_CACHE_MODE, (m), NULL)
#define SSL_CTX_set_mode(ctx, op)  SSL_CTX_ctrl((ctx), SSL_CTRL_MODE, (op), NULL)
#define SSL_CTX_set_min_proto_version(ctx, version) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_MIN_PROTO_VERSION, (version), NULL)
#define SSL_CTX_set_max_proto_version(ctx, version) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_MAX_PROTO_VERSION, (version), NULL)
#define SSL_CTX_add0_chain_cert(ctx, x509) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_CHAIN_CERT, 0, (char *)(x509))
#define SSL_add1_chain_cert(s, x509) \
    SSL_ctrl((s), SSL_CTRL_CHAIN_CERT, 1, (char *)(x509))
#define SSL_set_tlsext_host_name(s, name) \
    SSL_ctrl((s), SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name, (void *)(name))
#define SSL_CTX_set_tlsext_servername_callback(ctx, cb) \
    SSL_CTX_callback_ctrl((ctx), SSL_CTRL_SET_TLSEXT_SERVERNAME_CB, (void (*)(void))(cb))
#define SSL_CTX_set_tlsext_servername_arg(ctx, arg) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_TLSEXT_SERVERNAME_ARG, 0, (arg))
#define DTLSv1_get_timeout(ssl, arg) SSL_ctrl((ssl), DTLS_CTRL_GET_TIMEOUT, 0, (void *)(arg))
#define DTLSv1_handle_timeout(ssl)   SSL_ctrl((ssl), DTLS_CTRL_HANDLE_TIMEOUT, 0, NULL)
#define SSL_set_app_data(s, arg)   SSL_set_ex_data((s), 0, (char *)(arg))
#define SSL_get_app_data(s)        SSL_get_ex_data((s), 0)
#define SSL_get_cipher_name(s)     SSL_CIPHER_get_name(SSL_get_current_cipher(s))
#define sk_X509_num(sk)            OPENSSL_sk_num((const OPENSSL_STACK *)(sk))
#define sk_X509_value(sk, idx)     ((X509 *)OPENSSL_sk_value((const OPENSSL_STACK *)(sk), (idx)))
#define sk_X509_shift(sk)          ((X509 *)OPENSSL_sk_shift((OPENSSL_STACK *)(sk)))
#define sk_X509_free(sk)           OPENSSL_sk_free((OPENSSL_STACK *)(sk))
#define SSL_CTX_set_tlsext_status_type(ctx, type) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_TLSEXT_STATUS_REQ_TYPE, (type), NULL)
#define SSL_get_tlsext_status_type(s) \
    SSL_ctrl((s), SSL_CTRL_GET_TLSEXT_STATUS_REQ_TYPE, 0, NULL)
#define SSL_set_retry_verify(ssl) \
    (SSL_ctrl(ssl, SSL_CTRL_SET_RETRY_VERIFY, 0, NULL) > 0)
#define SSL_get_tlsext_status_ocsp_resp(s, arg) \
    SSL_ctrl((s), SSL_CTRL_GET_TLSEXT_STATUS_REQ_OCSP_RESP, 0, (arg))
#define SSL_set_tlsext_status_ocsp_resp(s, arg, arglen) \
    SSL_ctrl((s), SSL_CTRL_SET_TLSEXT_STATUS_REQ_OCSP_RESP, (arglen), (arg))
#define SSL_CTX_set_tlsext_status_cb(ctx, cb) \
    SSL_CTX_callback_ctrl((ctx), SSL_CTRL_SET_TLSEXT_STATUS_REQ_CB, (void (*)(void))(cb))
#define SSL_CTX_set_tlsext_status_arg(ctx, arg) \
    SSL_CTX_ctrl((ctx), SSL_CTRL_SET_TLSEXT_STATUS_REQ_CB_ARG, 0, (arg))
#define STACK_OF(type)             struct stack_st_##type

#endif // OOSOCKETS_OSSL_CHECK

#endif // OOSOCKETS_OSSL_DECL_H
