/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlreset.c - open OWLMW$ and issue MWDD_RESET to halt the DSP (silence a
 * stuck playback tone). Tiny console tool, run over remd. */
#define INCL_DOSFILEMGR
#define INCL_DOSDEVICES
#define INCL_DOSDEVIOCTL
#include <os2.h>
#include <stdio.h>

#define MWDD_CAT    0x90
#define MWDD_RESET  0x04
typedef struct { USHORT base; USHORT addr; USHORT count; } MWDD_XFER;

int main( void )
{
    HFILE h; ULONG action, rc;
    MWDD_XFER x; ULONG plen = sizeof x, dlen = 0;

    rc = DosOpen( (PSZ)"OWLMW$", &h, &action, 0L, FILE_NORMAL,
                  OPEN_ACTION_OPEN_IF_EXISTS,
                  OPEN_ACCESS_READWRITE | OPEN_SHARE_DENYNONE, 0L );
    if( rc ) { printf( "open OWLMW$ rc=%lu\n", rc ); return 1; }
    x.base = 0; x.addr = 0; x.count = 0;
    rc = DosDevIOCtl( h, MWDD_CAT, MWDD_RESET, &x, sizeof x, &plen,
                      0L, 0L, &dlen );
    printf( "MWDD_RESET rc=%lu\n", rc );
    DosClose( h );
    return 0;
}
