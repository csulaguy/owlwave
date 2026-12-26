/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* OWLMW$ device-driver header - must be first in the data segment. */
#include "devdefs.h"
#include "devhdr.h"
#pragma data_seg ( "_HEADER", "DATA" ) ;
extern VOID Strategy();
DEVHEADER MwaveDD = {
      FENCE,
      /* Level 3 + CAP_SHUTDOWN so the kernel sends RP_SHUTDOWN at system shutdown;
         the strategy routine silences the DSP there (otherwise the WPS shutdown
         sound can leave the ring clocking a drone until power-off).  Level 3 just
         means "read the Capabilities field"; this is still a plain character PDD. */
      DAW_CHARACTER | DAW_OPENCLOSE | DAW_LEVEL3,
      Strategy,
      0,
      "OWLMW$  ",       /* Name[8] - note the COMMA: without it this and the next
                           literal concatenate into one Name initializer and
                           Capabilities silently defaults to 0 (shutdown never fires) */
      "",               /* Reserved[8], zero-filled */
      CAP_SHUTDOWN      /* Capabilities */
};
