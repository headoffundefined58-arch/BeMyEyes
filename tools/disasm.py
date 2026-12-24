import sys, struct, pefile, capstone
EXE = r'E:/Skyrim Special Edition/SkyrimSE.exe'
pe = pefile.PE(EXE, fast_load=True)
base = pe.OPTIONAL_HEADER.ImageBase
def rva2off(rva):
    for s in pe.sections:
        if s.VirtualAddress <= rva < s.VirtualAddress + max(s.Misc_VirtualSize, s.SizeOfRawData):
            return s.PointerToRawData + (rva - s.VirtualAddress)
    return None
def dump(rva, maxbytes=0x800, maxins=None, stop_ret=False):
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = True
    o = rva2off(rva); code = pe.__data__[o:o+maxbytes]
    n = 0
    for ins in md.disasm(code, base + rva):
        note = ''
        for op in ins.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                tgt = ins.address + ins.size + op.mem.disp
                note = f'  ; -> {tgt-base:#x}'
                if op.mem.disp == 0: pass
        print(f'{ins.address-base:#08x}: {ins.mnemonic:8} {ins.op_str}{note}')
        n += 1
        if stop_ret and ins.mnemonic == 'ret': break
        if maxins and n >= maxins: break
if __name__ == '__main__':
    dump(int(sys.argv[1], 16), int(sys.argv[2], 0) if len(sys.argv)>2 else 0x800, int(sys.argv[3]) if len(sys.argv)>3 else None)
