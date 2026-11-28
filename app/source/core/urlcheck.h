/* Which URLs the app may fetch: https anywhere, plus plain http to a private network address (10/8, 172.16/12, 192.168/16)
   for a local store the user added by hand. Everything downloaded is checked by size and SHA-256 anyway. */
#ifndef URLCHECK_H
#define URLCHECK_H

#include <stddef.h>

int url_is_lan_http(const char *url);                       /* "http://A.B.C.D[:port]/..." with a private A.B.C.D */
int url_allowed(const char *url, int lan_ok);               /* https://..., or a LAN http url when lan_ok */
int url_host(const char *url, char *out, size_t n);         /* copies the host part (no port); 0 on success */

#endif
