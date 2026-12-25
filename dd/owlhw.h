/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlhw.h - resident DSP port primitives (bodies in strategy.c), shared with
   the boot code (owlboot.c).  Include after devdefs.h (for USHORT/ULONG/FAR). */
#ifndef OWLHW_H
#define OWLHW_H

extern USHORT mw_base;

USHORT hw_ctrl( void );
void   hw_reset_halted( void );
void   hw_start( void );
void   hw_dwrite( USHORT waddr, USHORT __far *buf, USHORT n );   /* word addr */
void   hw_dread ( USHORT waddr, USHORT __far *buf, USHORT n );
void   hw_iwrite( USHORT waddr, ULONG  __far *buf, USHORT n );
USHORT hw_cfg_read( USHORT idx );
USHORT hw_drd( USHORT byteaddr );            /* one D word at byteaddr/2 */
void   hw_dwr( USHORT byteaddr, USHORT v );

#endif
