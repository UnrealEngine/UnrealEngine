/* tls.h
** strophe XMPP client library -- TLS abstraction header
**
** Copyright (C) 2005-2009 Collecta, Inc. 
**
**  This software is provided AS-IS with no warranty, either express
**  or implied.
**
**  This program is dual licensed under the MIT and GPLv3 licenses.
*/

/** @file
 *  TLS abstraction API.
 */

#ifndef __LIBSTROPHE_TLS_H__
#define __LIBSTROPHE_TLS_H__

#include "common.h"
#include "sock.h"

typedef struct _tls tls_t;

void tls_initialize(void);
void tls_shutdown(void);

tls_t *tls_new(xmpp_conn_t *conn);
/* UE: renamed from tls_free. OpenSSL 3's libssl exports an internal record-layer
 * function of that name (ssl/record/methods/tls_common.c), so the two collide at
 * link time when both static libraries are pulled into the same binary. OpenSSL
 * 1.1.1 had no such symbol. This API is private to libstrophe - tls.h is not in
 * the published include set and nothing outside the library calls it - so the
 * rename is purely internal.
 */
void strophe_tls_free(tls_t *tls);

int tls_set_credentials(tls_t *tls, const char *cafilename);
#if defined(USE_UNREAL_SSL)
int tls_set_hostname(tls_t *tls, const char *hostname);
#endif

int tls_start(tls_t *tls);
int tls_stop(tls_t *tls);

int tls_error(tls_t *tls);

int tls_pending(tls_t *tls);
int tls_read(tls_t *tls, void * const buff, const size_t len);
int tls_write(tls_t *tls, const void * const buff, const size_t len);

int tls_clear_pending_write(tls_t *tls);
int tls_is_recoverable(int error);

#endif /* __LIBSTROPHE_TLS_H__ */
