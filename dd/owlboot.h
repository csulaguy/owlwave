/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlboot.h - DSP bring-up entry points.
   The Mwave board is only powered/decoding late in boot (IBM's board layer
   enables it after device-init), so we cannot boot the DSP at driver INIT.
   Instead INIT only *stages* the firmware in RAM (file I/O is init-legal);
   the actual boot (pure port I/O) is resident and runs on first OPEN. */
#ifndef OWLBOOT_H
#define OWLBOOT_H

int owl_stage_fw( void );   /* INIT only: read \OWLWAVE\OWLMW.IMG into RAM; 0=ok */
int owl_boot_dsp( void );   /* resident: reset+load+boot the DSP; 0=ok else step code */
void owl_dsp_stop( void );  /* resident: unlink playback task (DSP stays booted) */
void owl_dsp_start( void ); /* resident: re-link playback task; instant restart */
int  owl_dsp_alive( void ); /* resident: 1 if the DSP OS is still up (0 after resume) */

extern int    owl_fw_ok;    /* firmware staged ok (set by owl_stage_fw) */
extern USHORT owl_fw_words; /* DSP words loaded by the last owl_boot_dsp() */

/* owl_boot_dsp() step codes (also surfaced via the STATUS ioctl) */
#define OWLB_OK         0
#define OWLB_NOFW       1
#define OWLB_BADIMG     2
#define OWLB_NOSTART   10
#define OWLB_BOARDINIT 11
#define OWLB_FMBUSY    12
#define OWLB_FMACK     13
#define OWLB_FMHEALTH  14
#define OWLB_AICACK    15
#define OWLB_MEIOLINK  16
#define OWLB_CDSTATE   17
#define OWLB_MEIOCMD   18
#define OWLB_TASKLINK  19

#endif
