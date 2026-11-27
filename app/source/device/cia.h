#ifndef CIA_H
#define CIA_H
#include <stddef.h>
#include <stdint.h>
int cia_install(const uint8_t *buf, size_t len, char *err, size_t errsz);   /* 0 = installed on the SD card */
#endif
