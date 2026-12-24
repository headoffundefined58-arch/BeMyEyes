import sys, struct, pefile
sys.path.insert(0, r'D:/dev/BeMyEyes/tools')
from versionlib import load
import capstone
EXE = r'E:/Skyrim Special Edition/SkyrimSE.exe'
m = load(r'E:/MO2（2.5.2）/AE-mods/插件地址库合集/SKSE/Plugins/versionlib-1-6-1170-0.bin')
pe = pefile.PE(EXE, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
def rva2off(rva):
    for s in pe.sections:
        if s.VirtualAddress <= rva < s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData):
            return s.PointerToRawData + (rva - s.VirtualAddress)
    return None
def rdq(rva):
    o = rva2off(rva); return struct.unpack_from('<Q', pe.__data__, o)[0]
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
names = {'TESCameraState':188657, 'FirstPersonState':214855, 'FirstPersonState2':214857, 'PlayerCamera':214859, 'TESCamera':205197}
for n, i in names.items():
    vt = m[i]
    print(f'== {n} id={i} vtable_rva={vt:#x}')
    for k in range(14):
        fn = rdq(vt + k*8)
        if fn < base or fn > base + 0x4000000:
            print(f'  [{k}] {fn:#x} (non-code)'); continue
        frva = fn - base; fo = rva2off(frva)
        ins = list(md.disasm(pe.__data__[fo:fo+24], fn))[:4]
        txt = '; '.join(f'{x.mnemonic} {x.op_str}' for x in ins)
        print(f'  [{k}] rva={frva:#x} {txt}')
