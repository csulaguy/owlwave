/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* OWLMW$ device-driver header - must be first in the data segment. */
#include "devdefs.h"
#include "devhdr.h"
#pragma data_seg ( "_HEADER", "DATA" ) ;
extern VOID Strategy();
DEVHEADER MwaveDD = {
      FENCE,
      DAW_CHARACTER | DAW_OPENCLOSE | DAW_LEVEL1,
      Strategy,
      0,
      "OWLMW$  "        /* 8 chars; adjacent literal below zero-fills Reserved[8] */
      "",
      CAP_NULL
};
