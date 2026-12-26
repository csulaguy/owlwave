/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (C) 2026 Paul Khoury */
/* owlvsd.h - the MMPM/2 audio VSD (Vendor Specific Driver) interface, the
 * subset OwlWave's owlvsd.dll implements.  These are interface facts (command
 * numbers, struct layouts) of IBM's MMPM/2 audio VSD contract, transcribed so
 * the DLL binary-matches what the amp-mixer MCD / Sync-Stream Manager pass us;
 * the IBM toolkit headers (vsdcmds.h, shdd.h, os2medef.h in the OS/2 Toolkit
 * 4.5) are reference only and are not shipped here. See docs/MMPM.md. */

#ifndef OWLVSD_H
#define OWLVSD_H

/* os2.h (with INCL_DOS/INCL_DOSDEVICES) supplies ULONG/PVOID/CHAR/BOOL/APIENTRY
 * /PFN/PCHAR/HFILE etc.  Include it before this header. */

/* ---- scalar types the VSD contract uses ---- */
typedef PVOID  HVSD;        /* VSD instance handle            */
typedef ULONG  HSTREAM;     /* SSM stream handle              */
typedef ULONG  HEVENT;      /* event handle                   */
typedef ULONG  HID;         /* stream-handler id              */
typedef ULONG  MMTIME;      /* 1/3000 s units                 */
typedef PVOID  PSHDFN;      /* ring-0 SH entry point (unused at ring 3) */

#define OWLVSD_MAX_DEVICE_NAME  20
#define OWLVSD_MAX_SPI_NAME      9
#define OWLVSD_DC_MAX_DEVCAP    64

typedef struct _OWL_SPCBKEY {       /* stream data-type key */
    ULONG ulDataType;
    ULONG ulDataSubType;
    ULONG ulIntKey;
} OWL_SPCBKEY;

#pragma pack(4)
typedef struct _OWL_E_DCB {         /* extended device control block (packed) */
    ULONG ulDCBLen;
    CHAR  szDevName[OWLVSD_MAX_SPI_NAME];
    ULONG ulSysFileNum;
} OWL_E_DCB;
#pragma pack()

/* ---- VSDEntry command codes (ulFunc), from the VSD contract ---- */
#define VSD_DEVUNITS            1
#define VSD_QUERYPRODINFO       2
#define VSD_OPEN                3
#define VSD_CLOSE               4
#define VSD_RESOURCE            5
#define VSD_SAVE                7
#define VSD_RESTORE             8
#define VSD_INSERTSETTINGSPAGE  9
#define VSD_GETDEVCAPS         10
#define VSD_ESCAPE             11
#define VSD_PLAY               12
#define VSD_RECORD             13
#define VSD_READ               14
#define VSD_LOAD               19
#define VSD_SET                26
#define VSD_QUERY              27
#define VSD_DDCMD              31
#define VSD_STOP               40
#define VSD_QUERYMIXSTATE      54
#define VSD_QUERYMIXCONNECTIONS 55
#define VSD_QUERYMIXCONTROL    56
#define VSD_QUERYMIXLINE       57
#define VSD_USER             1000

/* ---- device category (VSD_OPEN_PARMS.ulCategory = MCI_DEVTYPE_*) ---- */
#define VSD_DEVTYPE_WAVEAUDIO   7
#define VSD_DEVTYPE_SEQUENCER   8
#define VSD_DEVTYPE_AMPMIX      9

/* ---- VSD_SET / VSD_QUERY sub-functions (ulFlags) ---- */
#define VSD_SETVOLUME           2
#define VSD_SETDATATYPE         9
#define VSD_SETCONNECTOR       17
#define VSD_SETAUDIOATTRIBUTES 27
#define VSD_SETMIXSTATE        28
#define VSD_SETMIXCONNECTIONS  29
#define VSD_SETMIXCONTROL      30
/* VSD_QUERY uses the same sub-function numbers as VSD_SET. */

/* ---- VSD_SETVOLUME ulFlags bits ---- */
#define VSD_VOLUME         0x00000001
#define VSD_MASTERVOLUME   0x00000002
#define VSD_MUTE           0x00000004

/* ---- ulOperation ---- */
#define VSD_CONSUME             1      /* playback */
#define VSD_PRODUCE             2      /* record   */

/* ---- VSDERR_* return codes ---- */
#define VSDERR_SUCCESS                    0
#define VSDERR_REQUEST_BUF_TOO_SMALL      1
#define VSDERR_UNSUPPORTED_COMMAND        2
#define VSDERR_INVALID_HVSD               3
#define VSDERR_INVALID_DATATYPE           4
#define VSDERR_INSUFFICIENT_MEMORY        8
#define VSDERR_NO_DEVICE_DRIVER           9
#define VSDERR_HARDWARE                  10
#define VSDERR_UNSUPPORTED_DATA_TYPE     25
#define VSDERR_VOL_OUT_OF_RANGE          22
#define VSDERR_MISSING_PARAMETER         31
#define VSDERR_INSTANCE_INACTIVE         32
#define VSDERR_CANNOT_CLOSE              34

/* ---- VSD_OPEN parameter block ---- */
typedef struct {
    ULONG ulLength;
    ULONG ulCategory;
    CHAR  szInstallName[OWLVSD_MAX_DEVICE_NAME];
    CHAR  szPDDName[OWLVSD_MAX_DEVICE_NAME];
    HVSD  hvsd;                 /* OUT: our instance handle */
    PFN   pfEvent;
    PVOID pDevInfo;             /* -> VSD_AUDIOOPEN_PARMS for audio */
    ULONG ulDDStream;
} VSD_OPEN_PARMS, *PVSD_OPEN_PARMS;

typedef struct {
    ULONG ulLength;
    ULONG ulFlags;
    ULONG ulSamplingRate;
    ULONG ulBitsPerSample;
    ULONG ulChannels;
    ULONG ulBlockAlignment;
    ULONG ulAverageBytesPerSec;
    ULONG ulDataType;
    ULONG ulDataSubType;
    ULONG hidSource;
    ULONG hidTarget;
    ULONG ulOperation;
    ULONG ulReserved1;
    ULONG ulDeviceID;
    PVOID pHeader;
    PCHAR pParmString;          /* device parm string from MMPM2.INI */
    PVOID pDevInfo;
    ULONG ulReserved2;
    PCHAR pResourceDLL;
    ULONG ulResourceId;
    PVOID pVhnd;
} VSD_AUDIOOPEN_PARMS, *PVSD_AUDIOOPEN_PARMS;

/* ---- VSD_GETDEVCAPS parameter block ---- */
typedef struct {
    ULONG ulLength;
    ULONG ulMax_Caps;
    ULONG ulNum_Caps;
    ULONG ulResv01, ulResv02, ulResv03, ulResv04;
    BOOL  bSupports[OWLVSD_DC_MAX_DEVCAP];
} VSD_GETDEVCAPS_PARMS, *PVSD_GETDEVCAPS_PARMS;

/* ---- VSD_RESOURCE parameter block (VSD fills ulResUnits + ulClass) ---- */
typedef struct {
    ULONG ulLength;
    CHAR  szPDDName[OWLVSD_MAX_DEVICE_NAME];
    ULONG ulDevType;            /* IN  */
    ULONG ulDataType;           /* IN  (caller fills) */
    ULONG ulResUnits;           /* OUT units this consumes */
    ULONG ulClass;              /* OUT resource class */
} VSD_RESOURCE_PARMS, *PVSD_RESOURCE_PARMS;

/* ---- VSD_SETVOLUME parameter block ---- */
typedef struct {
    ULONG ulLength;
    ULONG ulFlags;
    ULONG ulRequest;
    ULONG ulVectoredVol;
    ULONG ulMasterAudio;
    ULONG ulVolume;             /* 0..100 */
    ULONG hConn;
    BOOL  fMute;
} VSD_VOLUME_PARMS, *PVSD_VOLUME_PARMS;

/* ---- VSD_SETDATATYPE / VSD_QUERYDATATYPE parameter block ---- */
typedef struct {
    ULONG ulLength;
    ULONG ulFlags;
    ULONG ulSamplingRate;
    ULONG ulBitsPerSample;
    ULONG ulChannels;
    ULONG ulBlockAlignment;
    ULONG ulAverageBytesPerSec;
    ULONG ulDataType;
    ULONG ulDataSubType;
    ULONG ulReserved1;
    ULONG ulOperation;
    ULONG ulDeviceID;
    PVOID pDevInfo;
} VSD_AUDIODATATYPE_PARMS, *PVSD_AUDIODATATYPE_PARMS;

/* ================= VSD_DDCMD data path (ulFlags = a DDCMD_* code) ========= */
#define DDCMD_SETUP         0L
#define DDCMD_READ          1L
#define DDCMD_WRITE         2L
#define DDCMD_STATUS        3L
#define DDCMD_CONTROL       4L
#define DDCMD_REG_STREAM    5L
#define DDCMD_DEREG_STREAM  6L

/* DDCMD_CONTROL ulCmd codes */
#define DDCMD_START         1
#define DDCMD_STOP          2
#define DDCMD_PAUSE         3
#define DDCMD_RESUME        4
#define DDCMD_ENABLE_EVENT  5
#define DDCMD_DISABLE_EVENT 6
#define DDCMD_PAUSE_TIME    7
#define DDCMD_RESUME_TIME   8

/* ulStreamOperation */
#define STREAM_OPERATION_CONSUME  0x8000      /* playback */
#define STREAM_OPERATION_PRODUCE  0xC000      /* record   */

/* ulAddressType */
#define ADDRESS_TYPE_VIRTUAL    0L
#define ADDRESS_TYPE_PHYSICAL   1L
#define ADDRESS_TYPE_LINEAR     2L

#pragma pack(4)
typedef struct {
    ULONG   ulFunction;         /* a DDCMD_* code */
    HSTREAM hStream;
} DDCMDCOMMON, *PDDCMDCOMMON;

typedef struct {
    ULONG   ulFunction;
    HSTREAM hStream;
    PVOID   pSetupParm;         /* -> SETUP_PARM */
    ULONG   ulSetupParmSize;
} DDCMDSETUP, *PDDCMDSETUP;

typedef struct {
    ULONG   ulStreamTime;
    ULONG   ulFlags;
} SETUP_PARM, *PSETUP_PARM;

typedef struct {
    ULONG   ulFunction;
    HSTREAM hStream;
    PVOID   pBuffer;            /* the PCM buffer (addr type from register) */
    ULONG   ulBufferSize;
    PVOID   pProcessLin;        /* ring-3 linear alias */
    BOOL    fEOS;
    ULONG   ulParm1;
    ULONG   ulParm2;
    ULONG   ulLength;
} DDCMDREADWRITE, *PDDCMDREADWRITE;

typedef struct {
    ULONG   ulFunction;
    HSTREAM hStream;
    PVOID   pStatus;            /* -> STATUS_PARM */
    ULONG   ulStatusSize;
} DDCMDSTATUS, *PDDCMDSTATUS;

typedef struct {
    ULONG   ulTime;
} STATUS_PARM, *PSTATUS_PARM;

typedef struct {
    ULONG   ulFunction;
    HSTREAM hStream;
    HEVENT  hEvent;
    ULONG   ulCmd;              /* a DDCMD_START/STOP/... code */
    PVOID   pParm;
    ULONG   ulParmSize;
} DDCMDCONTROL, *PDDCMDCONTROL;

typedef struct {
    LONG    lSRate;
    LONG    lBitsPerSRate;
    SHORT   sChannels;
} AUDIOMODE;

typedef struct {
    ULONG       ulFunction;
    HSTREAM     hStream;
    ULONG       ulSysFileNum;
    PSHDFN      pSHDEntryPoint;
    ULONG       ulStreamOperation;
    OWL_SPCBKEY spcbkey;
    ULONG       ulBufSize;      /* OUT (optional) */
    ULONG       ulNumBufs;      /* OUT (optional) */
    ULONG       ulAddressType;  /* OUT (required) */
    ULONG       ulBytesPerUnit; /* OUT (required) */
    MMTIME      mmtimePerUnit;  /* OUT (required) */
    OWL_E_DCB   dcbAudio;
    HID         hid;
    AUDIOMODE   AudioMode;
} DDCMDREGISTER, *PDDCMDREGISTER;

typedef struct {
    ULONG   ulFunction;
    HSTREAM hStream;
} DDCMDDEREGISTER, *PDDCMDDEREGISTER;

/* ---- reporting completion back to the SSM (ring-3: SpiSendMsg) ---- */
#define SHC_REPORT_INT      0x80000000L
#define SHC_REPORT_EVENT    0x80000001L

/* SHD_REPORTINT.ulFlag bits */
#define SHDFLAG_ERROR            0x80L
#define SHDFLAG_STREAM_STOP_NOW  0x40L
#define SHDFLAG_READ_COMPLETE    0x01L
#define SHDFLAG_WRITE_COMPLETE   0x02L

typedef struct {
    ULONG ulMsgLen;
    PVOID pBuffer;              /* the buffer we are returning */
    ULONG ulFlag;
    ULONG ulStatus;            /* bytes written, or rc */
    ULONG ulStreamTime;
} MSG_REPORTINT, *PMSG_REPORTINT;
#pragma pack()

/* ---- our exported entry point ---- */
ULONG APIENTRY VSDEntry( HVSD hvsd, ULONG ulFunc, ULONG ulFlags, PVOID pRequest );

/* ---- SSM API we call to report completion (resolved from mmpm2.lib) ---- */
ULONG APIENTRY SpiSendMsg( HSTREAM hstream, HID hid, ULONG ulMsgType, PVOID pMsg );

#endif /* OWLVSD_H */
