#!/usr/bin/env python3
"""Checks BetterCamera's byte patterns and exports against an nwmain.exe (offline, read-only).

usage: python3 -I tools/check_patterns.py path/to/nwmain.exe [src/patterns.h]

Exit status 0 when every pattern resolves the way the mod expects (same logic as src/scan.cpp),
so a new game build can be checked before anyone starts the game with the mod.
"""
import re
import struct
import sys


def load_pe(path):
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    osz = struct.unpack_from('<H', d, pe + 20)[0]
    opt = pe + 24
    base = struct.unpack_from('<Q', d, opt + 24)[0]
    exp_rva = struct.unpack_from('<I', d, opt + 112)[0]
    secs = []
    for i in range(nsec):
        name, vs, va, rs, rp = struct.unpack_from('<8sIIII', d, opt + osz + i * 40)
        secs.append((name.rstrip(b'\0').decode(), vs, va, rs, rp))
    # map the image like the loader does (only what we need: section contents at their RVAs)
    size = max(va + max(vs, rs) for _, vs, va, rs, _ in secs)
    img = bytearray(size)
    for _, vs, va, rs, rp in secs:
        img[va:va + rs] = d[rp:rp + rs]
    exports = {}
    o = exp_rva
    nf, nn, af, anames, aords = struct.unpack_from('<IIIII', img, o + 20)
    for i in range(nn):
        nr = struct.unpack_from('<I', img, anames + 4 * i)[0]
        ordi = struct.unpack_from('<H', img, aords + 2 * i)[0]
        fr = struct.unpack_from('<I', img, af + 4 * ordi)[0]
        name = bytes(img[nr:img.index(b'\0', nr)]).decode()
        exports[name] = fr
    text = next(s for s in secs if s[0] == '.text')
    return bytes(img), base, exports, (text[2], text[2] + text[1])


def compile_pat(s):
    parts = s.split()
    rx = b''.join(b'.' if p == '??' else re.escape(bytes([int(p, 16)])) for p in parts)
    return re.compile(rx, re.S), len(parts)


def find(img, pat, lo, hi):
    rx, _ = compile_pat(pat)
    return [m.start() for m in rx.finditer(img, lo, hi)]


def rel32(img, at):
    return at + 5 + struct.unpack_from('<i', img, at + 1)[0]


def main():
    exe = sys.argv[1]
    hdr = sys.argv[2] if len(sys.argv) > 2 else __file__.rsplit('/', 2)[0] + '/src/patterns.h'
    defs = dict(re.findall(r'#define\s+(\w+)\s+("?[^"\n]*"?)', open(hdr).read()))
    P = {k: (v.strip('"') if v.startswith('"') else int(v.split()[0], 0)) for k, v in defs.items()}
    img, base, exports, (tlo, thi) = load_pe(exe)
    ok = True

    def report(cond, what):
        nonlocal ok
        print(('ok   ' if cond else 'FAIL ') + what)
        ok &= bool(cond)

    for name in ['SDL_PollEvent', 'SDL_SetRelativeMouseMode', 'SDL_WarpMouseInWindow', 'SDL_GetWindowFromID',
                 '?Control@CAurBehaviorCameraFollow@@UEAAHM@Z',
                 '?HandleLMouseDown@CGuiMan@@QEAAHH@Z', '?HandleRMouseDown@CGuiMan@@QEAAHXZ',
                 '?GetEvents@CExoInput@@QEAAPEAUCExoInputEvent@@AEAHHH@Z',
                 '?g_pExoBase@@3PEAVCExoBase@@EA', '?g_pTlkTable@@3PEAVCTlkTable@@EA', '??0CExoString@@QEAA@PEBD@Z',
                 '??$Get@_J@CExoConfig@@QEAA_JAEBV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@_N@Z',
                 '?SetOverride@CTlkTable@@QEAAXIAEBVCExoString@@@Z', '?OpenFile@CTlkTable@@QEAAHVCExoString@@@Z',
                 '?Reload@CTlkTable@@QEAAHXZ', '?ClearOverrides@CTlkTable@@QEAAXXZ',
                 '?g_pAppManager@@3PEAVCAppManager@@EA', '?Yaw@@YAMAEBVVector@@@Z', '?Render@Gob@@UEAAX_N@Z',
                 '?RenderScene@Camera@@UEAAXXZ', '?HitCheck@Camera@@UEAAHHHPEAVVector@@PEAVCHitInfo@@@Z',
                 '?DoFog@Scene@@UEAAXXZ', '?GetPartPosition@Gob@@UEAAHPEBDPEAVVector@@PEAVQuaternion@@@Z',
                 '?SetSubtreeEnabled@Gob@@UEAA_NPEBDH@Z', '?GetPart@Gob@@UEAAPEAVCAurPart@@PEBD@Z',
                 '?GetBehavior@Camera@@UEAAPEAVCAurBehavior@@H@Z']:
        report(name in exports, 'export %s %s' % (name, hex(base + exports[name]) if name in exports else ''))
    # SDL dynapi stub: rex.W jmp [rip+rel32]
    st = exports.get('SDL_PollEvent', 0)
    report(img[st:st + 3] == b'\x48\xff\x25', 'SDL_PollEvent is a dynapi jump stub')

    m = find(img, P['PAT_DRIVE_ANCHOR'], tlo, thi)
    report(len(m) == 1, 'UpdateDriveMode anchor unique (%d matches)' % len(m))
    if len(m) == 1:
        a = m[0]
        gp = rel32(img, a + P['PAT_DRIVE_ANCHOR_CALL'])
        print('     GetPlayerCreature = %s' % hex(base + gp))
        report(find(img, P['PAT_APP_GETPLAYER'], gp, gp + 5) == [gp], 'GetPlayerCreature reads the internal at +8')
        hi = a + P['DRIVE_SEARCH_RANGE']
        report(find(img, P['PAT_DRIVE_DIRTY'], a, hi), 'drive dirty flag 0x1b0')
        report(find(img, P['PAT_DRIVE_KEYS'], a, hi), 'drive key states 0x1b4..0x1bc')
        report(find(img, P['PAT_DRIVE_STRAFE'], a, hi), 'drive strafe keys 0x1c8 / 0x1cc')
        report(find(img, P['PAT_DRIVE_ORIENT'], a, hi), 'creature orientation 0x44')
        report(find(img, P['PAT_DRIVE_TURN'], a, hi), 'drive turn keys 0x1c0 / 0x1c4')
        report(find(img, P['PAT_DRIVE_POS'], a, hi), 'creature position 0x38')
        f = find(img, P['PAT_DRIVE_FACING'], a, hi)
        report(f, 'facing call site')
        if f:
            fn = rel32(img, f[0] + P['PAT_DRIVE_FACING_CALL'])
            print('     SendFacing = %s' % hex(base + fn))
            report(find(img, P['PAT_FACING_BODY'], fn, fn + 0x40), 'facing message body (type 8)')
            report(find(img, P['PAT_FACING_SEND'], fn, fn + 0xc0), 'facing message sent as 6/0x1c')
        s = find(img, P['PAT_DRIVE_SETORIENT'], a, hi)
        report(s, 'SetOrientation call')
        if s:
            print('     SetOrientation slot = %s' % hex(struct.unpack_from('<I', img, s[0] + P['PAT_DRIVE_SETORIENT_SLOT'])[0]))

    report(find(img, P['PAT_EVENT_LOOP'], tlo, thi), 'input event size 0x28')
    m = find(img, P['PAT_DLG_CALL'], tlo, thi)
    report(len(m) == 1, 'dialogue camera call unique (%d matches)' % len(m))
    if len(m) == 1:
        fn = rel32(img, m[0])
        print('     UpdateDialogCamera = %s' % hex(base + fn))
        report(find(img, P['PAT_DLG_BODY'], fn, fn + 0x80), 'dialogue camera state 0x258 / 0x280 / 0x284')
        report(find(img, P['PAT_DLG_SAVED'], fn, fn + P['DLG_SEARCH_RANGE']), 'dialogue camera saved distance 0x24c')
        z = find(img, P['PAT_DLG_ZOOM'], fn, fn + P['DLG_SEARCH_RANGE'])
        report(z, 'dialogue zoom step')
        if z:
            zt = rel32(img, z[0] + P['PAT_DLG_ZOOM_CALL'])
            o = find(img, P['PAT_DLG_MODE'], zt, zt + 0xC0)
            report(o, 'dialogue zoom checks the camera mode (options 0x1d)')
            if o:
                go = rel32(img, o[0])
                report(find(img, P['PAT_APP_OPTIONS'], go, go + 8) == [go], 'client options at internal +0')

    c = exports.get('?Control@CAurBehaviorCameraFollow@@UEAAHM@Z')
    if c:
        hi = c + P['CAM_SEARCH_RANGE']
        for k in ['PAT_CAM_YAW_ADD', 'PAT_CAM_PITCH_ADD', 'PAT_CAM_YAW_ST', 'PAT_CAM_PITCH_ST', 'PAT_CAM_GETPOS',
                  'PAT_CAM_TARGET', 'PAT_CAM_YAWVEL', 'PAT_CAM_PITCH_LIM', 'PAT_CAM_DIST_LIM', 'PAT_CAM_DIST_MIN',
                  'PAT_CAM_ZOOM', 'PAT_CAM_DIST_ZOOM', 'PAT_CAM_FOCUS_Z', 'PAT_CAM_FOCUS_X',
                  'PAT_CAM_FOCUS_Y', 'PAT_CAM_FOLLOW']:
            report(find(img, P[k], c, hi), 'camera %s' % k)
    for name, rng, pats in [('?RenderScene@Camera@@UEAAXXZ', 'RS_SEARCH_RANGE', ['PAT_RS_SCENE', 'PAT_RS_NEAR', 'PAT_RS_FAR']),
                            ('?HitCheck@Camera@@UEAAHHHPEAVVector@@PEAVCHitInfo@@@Z', 'HC_SEARCH_RANGE', ['PAT_HC_SCENE', 'PAT_RS_FAR']),
                            ('?DoFog@Scene@@UEAAXXZ', 'FOG_SEARCH_RANGE', ['PAT_FOG_START', 'PAT_FOG_END']),
                            ('?SetSubtreeEnabled@Gob@@UEAA_NPEBDH@Z', 'PART_SEARCH_RANGE', ['PAT_PART_ENABLED'])]:
        e = exports.get(name)
        for k in pats if e else []:
            report(find(img, P[k], e, e + P[rng]), 'view %s in %s' % (k, name.split('@')[0][1:]))
    print('ALL OK' if ok else 'SOME CHECKS FAILED')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
