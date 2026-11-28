#!/usr/bin/env python3
# The build recipe the client follows on a player's PC (run here with the Linux-hosted toolchain of the same release).
import glob, os, subprocess, sys, concurrent.futures as cf
K, G, O, CXX = sys.argv[1:5]
os.makedirs(O, exist_ok=True)
common = ['-DIMGUI_USER_CONFIG="rex/ui/imgui_config.h"', '-DNOMINMAX', '-DREX_PHYSICAL_OFFSET_IN_CODE=0', '-DWIN32_LEAN_AND_MEAN',
          '-I' + G, '-I' + K + '/include/sdk', '-I' + K + '/include/rexsdk', '-I' + K + '/include/imgui', '-I' + K + '/include/simde',
          '-I' + K + '/include/simde/simde', '-isystem', K + '/include/compat', '-Wno-error=align-mismatch', '-Wno-unknown-attributes',
          '-w', '-O3', '-DNDEBUG', '-std=gnu++23', '-msse4.1', '-g0']
open(O + '/pch.hxx', 'w').write('#include "ttt2_pch.h"\n')
subprocess.run([CXX] + common + ['-fpch-instantiate-templates', '-Xclang', '-emit-pch', '-x', 'c++-header', '-o', O + '/pch.pch', '-c', O + '/pch.hxx'], check=True)
srcs = sorted(glob.glob(G + '/ttt2_*.cpp'))
def cc(s):
    o = O + '/' + os.path.basename(s) + '.o'
    r = subprocess.run([CXX] + common + ['-Xclang', '-include-pch', '-Xclang', O + '/pch.pch', '-o', o, '-c', s], capture_output=True, text=True)
    return s, r.returncode, r.stderr[-800:], o
with cf.ThreadPoolExecutor(os.cpu_count()) as ex:
    res = list(ex.map(cc, srcs))
bad = [r for r in res if r[1]]
for r in bad[:3]: print('FAIL', r[0], r[2])
if bad: sys.exit(1)
L = K + '/lib/'
link = [CXX, '-O3', '-static', '-mwindows'] + [r[3] for r in res] + ['-Wl,--whole-archive', L + 'libttt2own.a', '-Wl,--no-whole-archive',
        '-lws2_32', L + 'libopus.a', '-lwinmm', L + 'librexxenos.a', L + 'libxxhash.a', L + 'librexxam.dll.a', L + 'librexxbdm.dll.a',
        L + 'librexapp.dll.a', L + 'librexkernel.dll.a', L + 'librexppc.dll.a', L + 'librexbase.dll.a',
        '-lkernel32', '-luser32', '-lgdi32', '-lwinspool', '-lshell32', '-lole32', '-loleaut32', '-luuid', '-lcomdlg32', '-ladvapi32', '-o', O + '/ttt2.exe']
open(O + '/link.rsp', 'w').write('\n'.join('"' + a + '"' for a in link[1:]))
r = subprocess.run([CXX, '@' + O + '/link.rsp'], capture_output=True, text=True)
print(r.returncode, r.stderr[-3000:])
