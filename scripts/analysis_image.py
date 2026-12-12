#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Wrap unchanged ARM section bytes in a NON-FLASHABLE ELF for REA/Ghidra.
The virtual base is the shipped section header, not a guessed load address.
"""
import hashlib
import json
import pathlib
import struct
import sys

def wrap(data, base):
    ident = b'\x7fELF\x01\x01\x01'+b'\0'*9
    names = b'\0.text\0.shstrtab\0'
    off=0x1000
    shoff=(off+len(data)+len(names)+3)&~3
    h=ident+struct.pack('<HHIIIIIHHHHHH',2,40,1,base,52,shoff,0x05000000,52,32,1,40,3,2)
    ph=struct.pack('<8I',1,off,base,base,len(data),len(data),7,0x1000)
    sh=bytes(40)+struct.pack('<10I',1,1,7,base,off,len(data),0,0,4,0)+struct.pack('<10I',7,3,0,0,off+len(data),len(names),0,0,1,0)
    return (h+ph).ljust(off,b'\0')+data+names+b'\0'*(shoff-off-len(data)-len(names))+sh

if __name__=='__main__':
    src,base,dst=pathlib.Path(sys.argv[1]),int(sys.argv[2],0),pathlib.Path(sys.argv[3])
    data=src.read_bytes(); elf=wrap(data,base); dst.write_bytes(elf)
    dst.with_suffix('.json').write_text(json.dumps({'role':'analysis-only, never flash','source':str(src),'source_sha256':hashlib.sha256(data).hexdigest(),'elf_sha256':hashlib.sha256(elf).hexdigest(),'virtual_base':hex(base),'payload_offset':4096,'payload_size':len(data)},indent=2)+'\n')
