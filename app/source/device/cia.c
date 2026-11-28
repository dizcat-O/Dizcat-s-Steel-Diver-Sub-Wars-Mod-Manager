/* Installs a CIA with the AM service (used to update this app in place). */
#include <3ds.h>
#include <stdio.h>
#include "cia.h"

int cia_install(const uint8_t *buf, size_t len, char *err, size_t errsz) {
    Result rc = amInit();
    if (R_FAILED(rc)) { snprintf(err, errsz, "AM service unavailable (%08lX)", (unsigned long)rc); return -1; }
    if (R_FAILED(AM_QueryAvailableExternalTitleDatabase(NULL))) AM_InitializeExternalTitleDatabase(false);   /* what FBI does first */
    Handle h = 0;
    u64 off = 0;
    int ret = -1;
    rc = AM_StartCiaInstall(MEDIATYPE_SD, &h);
    if (R_FAILED(rc)) { snprintf(err, errsz, "cannot start the install (%08lX)", (unsigned long)rc); goto done; }
    while (off < len) {
        u32 n = (len - off) > 0x20000 ? 0x20000 : (u32)(len - off), w = 0;
        rc = FSFILE_Write(h, &w, off, buf + off, n, 0);
        if (R_FAILED(rc) || w != n) {
            if ((unsigned long)rc == 0xC8E083FCUL) snprintf(err, errsz, "this version is already installed (C8E083FC): close the app and open it again from HOME");
            else if ((unsigned long)rc == 0xD8E08027UL) snprintf(err, errsz, "an equal or newer version is installed (D8E08027)");
            else snprintf(err, errsz, "write failed (%08lX)", (unsigned long)rc);
            AM_CancelCIAInstall(h);
            goto done;
        }
        off += n;
    }
    rc = AM_FinishCiaInstall(h);
    if (R_FAILED(rc)) { snprintf(err, errsz, "install refused (%08lX)", (unsigned long)rc); goto done; }
    ret = 0;
done:
    amExit();
    return ret;
}
