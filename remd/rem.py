#!/usr/bin/env python3
"""rem.py - client for remd (OS/2 remote-command server).

  rem.py [-H host] [-p port] [-P password] [-t secs] run 'dir c:\\'
  rem.py ... put LOCAL 'C:\\path\\FILE'
  rem.py ... get 'C:\\path\\FILE' LOCAL
  rem.py ... reboot

Host/port/password also from REMD_HOST, REMD_PORT, REMD_PW. 'run' exits with the command's return
code (255 if remd killed it at the timeout). SPDX-License-Identifier: BSD-3-Clause  (c) 2026 csulaguy
"""
import argparse, os, socket, sys


class Remd:
    def __init__(self, host, port, pw=None, timeout=30):
        self.s = socket.create_connection((host, port), timeout=timeout)
        self.f = self.s.makefile('rb')
        hello = self.line()
        if not hello.startswith('REMD'):
            raise SystemExit('not a remd server: %r' % hello)
        if hello.endswith('PASS'):
            if pw is None:
                raise SystemExit('remd wants a password (-P or REMD_PW)')
            self.cmd('PASS ' + pw)
            r = self.line()
            if r != 'OK':
                raise SystemExit(r)

    def line(self):
        b = self.f.readline()
        if not b:
            raise SystemExit('remd closed the connection')
        return b.decode('latin-1').rstrip('\r\n')

    def cmd(self, c):
        self.s.sendall(c.encode('latin-1') + b'\n')

    def run(self, cmdline, secs=0, out=None):
        self.s.settimeout(None)
        self.cmd('RUN %d %s' % (secs, cmdline))
        out = out or sys.stdout.buffer
        while True:
            l = self.line()
            if l.startswith('O '):
                data = self.f.read(int(l[2:]))
                out.write(data.replace(b'\r\n', b'\n'))
                out.flush()
            elif l.startswith('X '):
                return int(l[2:])
            else:
                raise SystemExit('protocol error: %r' % l)

    def put(self, local, remote):
        data = open(local, 'rb').read()
        self.cmd('PUT %d %s' % (len(data), remote))
        self.s.sendall(data)
        r = self.line()
        if r != 'OK':
            raise SystemExit(r)
        return len(data)

    def get(self, remote, local):
        self.cmd('GET ' + remote)
        r = self.line()
        if not r.startswith('OK '):
            raise SystemExit(r)
        n = int(r[3:])
        data = self.f.read(n)
        open(local, 'wb').write(data)
        return n

    def reboot(self):
        self.cmd('REBOOT')
        return self.line()


def main():
    a = argparse.ArgumentParser(description='remd client')
    a.add_argument('-H', '--host', default=os.environ.get('REMD_HOST'))
    a.add_argument('-p', '--port', type=int, default=int(os.environ.get('REMD_PORT', 2323)))
    a.add_argument('-P', '--password', default=os.environ.get('REMD_PW'))
    a.add_argument('-t', '--timeout', type=int, default=0, help='kill the command after this many seconds')
    a.add_argument('op', choices=['run', 'put', 'get', 'reboot'])
    a.add_argument('args', nargs='*')
    o = a.parse_args()
    if not o.host:
        a.error('no host (-H or REMD_HOST)')
    r = Remd(o.host, o.port, o.password)
    if o.op == 'run':
        sys.exit(r.run(' '.join(o.args), o.timeout) & 255)
    if o.op == 'put':
        print('%d bytes' % r.put(o.args[0], o.args[1]))
    elif o.op == 'get':
        print('%d bytes' % r.get(o.args[0], o.args[1]))
    else:
        print(r.reboot())
    r.cmd('QUIT')


if __name__ == '__main__':
    main()
