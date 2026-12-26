/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* OWLMW$ device-driver header - must be first in the data segment. */
#include "devdefs.h"
#include "devhdr.h"
#pragma data_seg ( "_HEADER", "DATA" ) ;
extern VOID Strategy();
/* OWL_SHUTDOWN (build flag): 0 (default, shipped) = a plain LEVEL1 character PDD, the
   way this driver has always loaded.  1 (SHUTDOWN=1 ./build.sh) = LEVEL3 + CAP_SHUTDOWN
   so the kernel sends RP_SHUTDOWN at shutdown and the strategy routine can silence the
   DSP (otherwise the WPS shutdown sound can leave the ring clocking a drone until
   power-off).  Level 3 only means "read the Capabilities field" - still a plain char
   PDD - but it changes HOW the driver loads, so it ships off until it has booted on
   real hardware. */
#ifndef OWL_SHUTDOWN
#define OWL_SHUTDOWN 0
#endif

DEVHEADER MwaveDD = {
      FENCE,
#if OWL_SHUTDOWN
      DAW_CHARACTER | DAW_OPENCLOSE | DAW_LEVEL3,
#else
      DAW_CHARACTER | DAW_OPENCLOSE | DAW_LEVEL1,
#endif
      Strategy,
      0,
      "OWLMW$  ",       /* Name[8] - note the COMMA: without it this and the next
                           literal concatenate into one Name initializer and
                           Capabilities silently defaults to 0 (shutdown never fires) */
      "",               /* Reserved[8], zero-filled */
#if OWL_SHUTDOWN
      CAP_SHUTDOWN      /* Capabilities */
#else
      CAP_NULL
#endif
};
