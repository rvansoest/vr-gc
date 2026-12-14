#!/usr/bin/env python3
"""Draai vrbench-test.dol zonder venster in Dolphin en lees bench_result via de GDB-stub.
Draait op een onzichtbaar scherm (gamescope).
Gebruik: python3 -I tools/dolphin.py WERKMAP [max-seconden]
Eigen profiel en poort 2160, zodat een andere Dolphin-sessie er geen last van heeft.
De tijden uit Dolphin zeggen niets; het gaat om de controlesom."""
import os, pathlib, socket, struct, subprocess, sys, time

root = pathlib.Path(__file__).resolve().parent.parent
name = os.environ.get('DOL', 'vrbench-test')   # DOL=vrbench-test-pack voor de extra banen
work = pathlib.Path(sys.argv[1]).resolve()
limit = float(sys.argv[2]) if len(sys.argv) > 2 else 600
user = work / 'user'
(user / 'Config').mkdir(parents=True, exist_ok=True)
(user / 'Config/Dolphin.ini').write_text(
    '[General]\nGDBPort = 2160\n[Core]\nSkipIPL = True\nGFXBackend = Software Renderer\n'
    '[Interface]\nConfirmStop = False\nUsePanicHandlers = False\n[DSP]\nBackend = No Audio Output\n'
    '[Analytics]\nPermissionAsked = True\nEnabled = False\n')
# het beeld (EFB-kopie) moet echt in het emulatorgeheugen komen
(user / 'Config/GFX.ini').write_text('[Hacks]\nEFBToTextureEnable = False\nXFBToTextureEnable = True\n')
# wat het programma meldt (SYS_Report) en geheugenfouten in het log
(user / 'Config/Logger.ini').write_text('[Options]\nVerbosity = 4\nWriteToConsole = True\nWriteToFile = False\n'
    '[Logs]\nOSREPORT = True\nOSREPORT_HLE = True\nMASTER = True\nMI = True\n')
(work / 'vrbench-test.dol').write_bytes((root / f'{name}.dol').read_bytes())
nm = subprocess.run(['podman', 'run', '--rm', '-v', f'{root}:/src:Z', 'docker.io/devkitpro/devkitppc:latest', 'sh', '-c',
                     f'$DEVKITPPC/bin/powerpc-eabi-nm /src/{name}.elf'], capture_output=True, text=True, check=True).stdout
sym = {l.split()[-1]: int(l.split()[0], 16) for l in nm.splitlines() if l.endswith((' bench_result', ' logbuf'))}
addr = sym['bench_result']

emu = subprocess.Popen(['gamescope', '--backend', 'headless', '--', 'flatpak', 'run', '--die-with-parent', f'--filesystem={work}',
                        'org.DolphinEmu.dolphin-emu', '-u', str(user), '-b', '-e', str(work / 'vrbench-test.dol')],
                       stdout=(work / 'dolphin.log').open('w'), stderr=subprocess.STDOUT)

def send(s, data):
    s.sendall(b'$' + data.encode() + b'#%02x' % (sum(data.encode()) & 255))

def reply(s):
    buf = b''
    while True:
        a = buf.find(b'$'); b = buf.find(b'#', a + 1)
        if a >= 0 and b >= 0 and len(buf) >= b + 3:
            s.sendall(b'+')
            return buf[a + 1:b]
        d = s.recv(65536)
        if not d:
            sys.exit('stub closed')
        buf += d

def read(s, addr, n):
    out = b''
    while len(out) < n:
        send(s, f'm{addr + len(out):x},{min(n - len(out), 2048):x}')
        r = reply(s)
        while r[:1] in (b'T', b'S'):
            r = reply(s)
        out += bytes.fromhex(r.decode())
    return out

def save_shot(path, data, w, h):
    # RGB565 in blokken van 4x4
    px = bytearray(w * h * 3)
    for i, (v,) in enumerate(struct.iter_unpack('>H', data)):
        tile, k = divmod(i, 16)
        x = (tile % (w // 4)) * 4 + k % 4
        y = (tile // (w // 4)) * 4 + k // 4
        px[(y * w + x) * 3:(y * w + x) * 3 + 3] = bytes(((v >> 8 & 0xf8) | v >> 13, (v >> 3 & 0xfc) | (v >> 9 & 3), (v << 3 & 0xf8) | (v >> 2 & 7)))
    path.write_bytes(b'P6\n%d %d\n255\n' % (w, h) + px)

try:
    for _ in range(300):
        try:
            s = socket.create_connection(('127.0.0.1', 2160), timeout=10)
            break
        except OSError:
            time.sleep(0.2)
    else:
        sys.exit('geen GDB-stub')
    send(s, 'c')
    t0 = time.time()
    seen = ''
    while time.time() - t0 < limit:
        time.sleep(float(os.environ.get('POLL', 15)))
        s.sendall(b'\x03')
        s.settimeout(3)   # de stopmelding(en) helemaal wegslikken voor de volgende vraag
        try:
            while d := s.recv(4096):
                s.sendall(b'+' * d.count(b'#'))
        except TimeoutError:
            pass
        s.settimeout(20)
        text = read(s, sym['logbuf'], 4096).split(b'\0')[0].decode(errors='replace')
        if text != seen:
            print(text[len(seen):] if text.startswith(seen) else text, flush=True)
            seen = text
        v = struct.unpack('>12I', read(s, addr, 48))
        if v[0] == 0x56524743:
            print(f'frames {v[1]}  controlesom {v[4]:08X}  V60/frame {v[5]}  TGP/frame {v[6]}  (tijden in Dolphin: gem {v[2]} us, max {v[3]} us)')
            if v[8]:
                save_shot(work / 'shot.ppm', read(s, v[8], v[9] * v[10] * 2), v[9], v[10])
            break
        print(f'... {time.time() - t0:.0f} s', flush=True)
        send(s, 'c')
    else:
        sys.exit('niet klaar binnen de tijd')
finally:
    emu.kill()
    subprocess.run(['pkill', '-KILL', '-f', str(user)])
