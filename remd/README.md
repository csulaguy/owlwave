# remd

Remote commands and FTP for OS/2 Warp 3 and later (IBM TCP/IP 3.0 or later), in one small program.

> ## ⚠️ Security: intentionally none — this is a test tool
>
> **remd ships here with no authentication of any kind, on purpose.** It is bundled with OwlWave
> purely as a development convenience: so the driver, the VSD, the sample set and test programs can
> be pushed to and pulled from the test ThinkPad over FTP and a telnet-style command port — by Paul
> **or by Claude** — without login friction while iterating on a trusted, isolated LAN.
>
> Anyone who can reach the machine on these ports can read, write and run **anything**, and reboot
> it. That is the whole point: zero-friction file dumps and remote builds during testing. It is
> acceptable **only** on an isolated lab network.
>
> - **Do not** run remd on a machine exposed to any untrusted network.
> - **Do not** add `RUN=...REMD.EXE` to a production/shipping install.
> - remd is **not part of the OwlWave driver** — it is only here for testing and never needs to be
>   installed to use OwlWave. The optional `/P:password` below is the only knob, and it is off by
>   default on purpose.

LAN use only. Anyone who can reach it can run anything; there is no password unless you set one.

```
remd [/PORT:n] [/FTP:n] [/P:password]
```

- **Commands** on port 2323 (`/PORT:`), driven by `rem.py` from another machine.
- **FTP** on port 21 (`/FTP:`, `/FTP:0` turns it off). Any user name; the password is `/P:` if set,
  otherwise anything. Passive and active mode. Paths look like `/C:/DIR/FILE`, `C:\DIR\FILE` works too,
  and `/` lists the drives. If IBM's ftpd already has port 21, remd keeps retrying every 5 seconds;
  use `/FTP:2121` to run both.

Start it from any OS/2 window (`start remd` or `detach remd`). No reboot, no configuration. To start it at boot, add
`RUN=C:\REMD\REMD.EXE` to CONFIG.SYS: remd waits for TCP/IP to come up by itself.

## rem.py (client, Python 3)

```
export REMD_HOST=192.168.x.y
rem.py run 'dir c:\'               # exit code = the command's
rem.py -t 30 run 'some.exe'        # killed after 30 s (exit 255)
rem.py put local.file 'C:\X\Y.EXE'
rem.py get 'C:\CONFIG.SYS' config.sys
rem.py reboot                      # flushes the disks and restarts OS/2
```

Commands run as `CMD /C ...` with stdin from NUL (so nothing can sit waiting for a key) and stdout
and stderr sent back. A program started with `detach` or `start` must have its output redirected
(`detach x.exe >nul 2>&1`), or the command waits for it to finish.

## Building

Open Watcom 2 on Linux: `sh build.sh` gives `out/remd.exe`. The TCP/IP import library is made from
the function names, so no IBM toolkit is needed.

BSD 3-clause. Copyright (c) 2026 csulaguy.
