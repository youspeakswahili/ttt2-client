#!/usr/bin/env python3
# Makes the "game kit": everything the client needs to build ttt2.exe on a player's PC from their own disc,
# with no game code in it: SDK headers and libraries, our own code ready-built, and the build recipe.
import os, re, shlex, shutil, subprocess, sys, concurrent.futures as cf
TC = '/home/claude/tc/llvm-mingw-20260908-ucrt-ubuntu-22.04-x86_64/bin/x86_64-w64-mingw32-clang++'
AR = '/home/claude/tc/llvm-mingw-20260908-ucrt-ubuntu-22.04-x86_64/bin/llvm-ar'
WB = '/home/claude/wb'; T = WB + '/ttt2'; OUT = T + '/out'
KIT = sys.argv[1] if len(sys.argv) > 1 else '/home/claude/gamekit/kit'
shutil.rmtree(KIT, ignore_errors=True)
os.makedirs(KIT + '/lib'); os.makedirs(KIT + '/obj')
cmds = subprocess.run(['ninja', '-t', 'commands', 'ttt2.exe'], cwd=OUT, capture_output=True, text=True).stdout.splitlines()
own = [c for c in cmds if re.search(r'-o CMakeFiles/(ttt2|ttt2_common)\.dir/', c)]
print(len(own), 'own sources')
def build(c):
    a = shlex.split(c)
    src = a[a.index('-c') + 1]
    obj = KIT + '/obj/' + os.path.basename(src) + '.o'
    a[0] = TC
    # drop dependency-file flags and the output; keep everything else
    out = []; skip = 0
    for x in a:
        if skip: skip -= 1; continue
        if x in ('-MF', '-MT', '-o'): skip = 1; continue
        if x == '-MD': continue
        out.append(x)
    out += ['-o', obj]
    r = subprocess.run(out, cwd=OUT, capture_output=True, text=True)
    return src, r.returncode, r.stderr[-2000:], obj
with cf.ThreadPoolExecutor(4) as ex:
    res = list(ex.map(build, own))
bad = [r for r in res if r[1]]
for r in bad: print('FAIL', r[0], r[2])
if bad: sys.exit(1)
subprocess.run([AR, 'rcs', KIT + '/lib/libttt2own.a'] + [r[3] for r in res], check=True)
shutil.rmtree(KIT + '/obj')
# headers
inc = KIT + '/include'
for name, path in [('sdk', WB + '/sdk/include'), ('rexsdk', OUT + '/rexglue-sdk/include'), ('imgui', WB + '/sdk/thirdparty/imgui'),
                   ('simde', WB + '/sdk/thirdparty/simde'), ('compat', T + '/sdk/compat/mingw')]:
    shutil.copytree(path, inc + '/' + name, ignore=shutil.ignore_patterns('*.cpp', '*.c', '*.txt', '*.md', 'test*', 'examples', 'docs', 'backends', 'misc', '.git*'))
# libraries: SDK static and import libraries, opus
SO = WB + '/sdk/out/win-amd64'
for f in ['librexxenos.a', 'libxxhash.a', 'librexxam.dll.a', 'librexxbdm.dll.a', 'librexapp.dll.a', 'librexkernel.dll.a', 'librexppc.dll.a', 'librexbase.dll.a']:
    shutil.copy(SO + '/' + f, KIT + '/lib/')
shutil.copy(WB + '/opus/build/libopus.a', KIT + '/lib/')
open(KIT + '/ttt2_manifest.toml', 'w').write('''# TTT2: the game on the player's disc (..\\game, with Title Update 3's default.xexp beside default.xex), as C++
[project]
name = "ttt2"
sdk_version = "0.11.0"
game_root = "../game"

[entrypoint]
file_path = "../game/default.xex"
out_directory_path = "generated"
includes = []
''')
import hashlib
G = T + '/generated/default'
fs = sorted(f for f in os.listdir(G) if f.startswith('ttt2_funcs') and f.endswith('.h'))
fp = hashlib.sha256(b''.join(f.encode() + b'\n' + open(G + '/' + f, 'rb').read().replace(b'\r', b'') for f in fs)).hexdigest()
open(KIT + '/kit.ini', 'w').write(f'''; The game kit: what the client builds the game with on the player's PC. No game code is in it.
[toolchain]
folder = llvm-mingw-20260908-ucrt-x86_64
url = https://github.com/mstorsjo/llvm-mingw/releases/download/20260908/llvm-mingw-20260908-ucrt-x86_64.zip
sha256 = 1bcf74d06b724aeecaa6412ca85f5b26fb1da770e7cdcefa9263c9c5c3ad34b6

[game]
; SHA-256 of the generated function declarations our own code (lib/libttt2own.a) was built against
funcs_sha256 = {fp}
''')
print('kit at', KIT)
