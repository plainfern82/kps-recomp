# tests/disasm.py APPDIR SEG START [BYTES] - disassemble a stretch of a program's code
import sys, capstone, json
import os; T = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../tools/macrecomp/tools/traps.json')))['traps']
d = open('%s/code/CODE_%s.bin' % (sys.argv[1], sys.argv[2]), 'rb').read()[4:]
at = int(sys.argv[3], 0); n = int(sys.argv[4], 0) if len(sys.argv) > 4 else 120
md = capstone.Cs(capstone.CS_ARCH_M68K, capstone.CS_MODE_M68K_000); md.skipdata = True
out = []
for i in md.disasm(d[at:at+n], at):
    w = int.from_bytes(i.bytes[:2], 'big')
    out.append('%x %s' % (i.address, T.get('0x%04X' % w, '_%04x' % w) if w >> 12 == 0xA else (i.mnemonic + ' ' + i.op_str)))
print('; '.join(out))
