/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* mciplay.c - probe MMPM/2 device opens + play a WAV, to exercise the full
 * MCI -> MCD -> VSD -> OWLMW$ path from the command line. Test/diagnostic tool.
 *   mciplay            : run the open-form probes, then play test.wav
 *   mciplay <wavfile>  : probes, then play that file */

#define INCL_DOS
#define INCL_WIN
#define INCL_MCIOS2
#define INCL_MMIOOS2
#include <os2.h>
#include <os2me.h>
#include <stdio.h>

static ULONG mci( char *cmd )
{
    char ret[256]; ULONG rc; ret[0] = 0;
    rc = mciSendString( (PSZ)cmd, (PSZ)ret, sizeof ret, 0, 0 );
    printf( "> %s\n  rc=%lu  ret=[%s]", cmd, rc, ret );
    if( rc ) {
        char er[256]; er[0] = 0;
        mciGetErrorString( rc, (PSZ)er, sizeof er );
        printf( "  err=[%s]", er );
    }
    printf( "\n" );
    return rc;
}

int main( int argc, char **argv )
{
    char cmd[320];
    char *f = ( argc > 1 ) ? argv[1] : "c:\\owlwave\\test.wav";
    HAB hab; HMQ hmq;

    /* MDM's MCI layer wants a PM message queue; a detached (RUN=) session has
       none. Morph this VIO process to PM so mciSendString has proper context. */
    hab = WinInitialize( 0 );
    hmq = WinCreateMsgQueue( hab, 0 );
    printf( "PM: hab=%lx hmq=%lx (0 hmq => no PM queue in this session)\n",
            (ULONG)hab, (ULONG)hmq );

    /* Non-Mwave MCI devices (never touch our VSD): if these ALSO give
       MCIERR_INI_FILE, MDM is broken system-wide, not because of us. */
    puts( "--- probe: open cdaudio (IBM, non-Mwave) ---" );
    if( !mci( "open cdaudio alias c shareable wait" ) ) mci( "close c wait" );

    puts( "--- probe: open digitalvideo (IBM, non-Mwave) ---" );
    if( !mci( "open digitalvideo alias dv shareable wait" ) ) mci( "close dv wait" );

    puts( "--- probe: open amp-mixer by type ---" );
    if( !mci( "open ampmix alias m shareable wait" ) ) mci( "close m wait" );

    puts( "--- probe: open waveaudio by type (no file) ---" );
    if( !mci( "open waveaudio alias w1 shareable wait" ) ) mci( "close w1 wait" );

    puts( "--- probe: open waveaudio by device name ---" );
    if( !mci( "open MwaveWaveAudio01 alias w3 shareable wait" ) ) mci( "close w3 wait" );

    puts( "--- play: open file as waveaudio, play ---" );
    sprintf( cmd, "open \"%s\" alias w type waveaudio shareable wait", f );
    if( !mci( cmd ) ) {
        mci( "play w wait" );
        mci( "status w position" );
        mci( "close w wait" );
    }
    return 0;
}
