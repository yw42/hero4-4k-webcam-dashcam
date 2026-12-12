#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Offline linkage check against shipped kernel exports and shipped userland.
Does not prove struct ABI, USB interoperability or any real camera behavior.
"""
import hashlib
import json
import pathlib
import re
import struct
from elftools.elf.elffile import ELFFile
from assemble_card import MODULES

ROOT=pathlib.Path('firmware/v05.00.00/rootfs-safe/634535477/linux')
BASE=0x40008000  # CONFIG_PAGE_OFFSET=0x40000000 plus ARM Image entry offset.

def kernel_exports(data):
    found=set();run=[];runs=[]
    for pos in range(0,len(data)-8,4):
        value,ptr=struct.unpack_from('<II',data,pos)
        valid=False
        if BASE<=value<BASE+0x1000000 and BASE<=ptr<BASE+len(data):
            off=ptr-BASE; end=data.find(b'\0',off,off+128)
            if end>=0:
                name=data[off:end]
                if re.fullmatch(rb'[A-Za-z_][A-Za-z_0-9]*',name):valid=True
        if valid:
            if run and pos!=run[-1][0]+8:
                if len(run)>=16:runs.append(run)
                run=[]
            run.append((pos,name.decode()))
        elif run and pos>=run[-1][0]+8:
            if len(run)>=16:runs.append(run)
            run=[]
    if len(run)>=16:runs.append(run)
    for run in runs:found.update(n for _,n in run)
    if 'printk' not in found or len(found)<1000:
        raise ValueError('could not identify shipped kernel export tables')
    return found,[{'offset':r[0][0],'entries':len(r)} for r in runs]

def elf_symbols(path,section):
    with path.open('rb') as f:
        e=ELFFile(f);s=e.get_section_by_name(section)
        return [(x.name,x['st_shndx'],x['st_info']['bind']) for x in s.iter_symbols()] if s else []

def main():
    exports,tables=kernel_exports(pathlib.Path('firmware/v05.00.00/sections/section_3').read_bytes())
    paths=[pathlib.Path('build/modules')/(m+'.ko') for m in MODULES]
    providers={name:'stock-kernel' for name in exports}
    for p in paths:
        for name,idx,bind in elf_symbols(p,'.symtab'):
            if name.startswith('__ksymtab_') and idx!='SHN_UNDEF':providers[name[10:]]=p.stem
    missing={};bad={};deps={};artifact={}
    for p in paths:
        symbols=elf_symbols(p,'.symtab')
        absent=sorted(n for n,idx,bind in symbols if idx=='SHN_UNDEF' and bind!='STB_WEAK' and n and n not in providers)
        if absent:missing[p.name]=absent
        with p.open('rb') as f:
            e=ELFFile(f);info=e.get_section_by_name('.modinfo').data().split(b'\0')
        vermagic=next(x[9:].decode() for x in info if x.startswith(b'vermagic='))
        if vermagic.strip()!='3.8.0 preempt mod_unload ARMv7':bad[p.name]=vermagic
        deps[p.name]={n:providers[n] for n,idx,bind in symbols if idx=='SHN_UNDEF' and n in providers}
        artifact[str(p)]=hashlib.sha256(p.read_bytes()).hexdigest()
    user_exports=set();stock_versions=set()
    for folder in ('lib','usr/lib'):
        for p in (ROOT/folder).glob('*.so*'):
            if not p.is_file():continue
            try:
                user_exports.update(n for n,idx,bind in elf_symbols(p,'.dynsym') if idx!='SHN_UNDEF' and bind!='STB_LOCAL')
                with p.open('rb') as f:
                    e=ELFFile(f);v=e.get_section_by_name('.gnu.version_d')
                    if v:
                        for version,aux in v.iter_versions(): stock_versions.update(a.name for a in aux)
            except Exception as exc:
                raise ValueError(f'invalid shipped ELF library {p}: {exc}') from exc
    unresolved={};versions={}
    for p in pathlib.Path('build/tools').iterdir():
        absent=sorted(n for n,idx,bind in elf_symbols(p,'.dynsym') if idx=='SHN_UNDEF' and bind!='STB_WEAK' and n and n not in user_exports)
        with p.open('rb') as f:
            e=ELFFile(f);v=e.get_section_by_name('.gnu.version_r');needed=[]
            if v:
                for version,aux in v.iter_versions():needed.extend(a.name for a in aux)
        bad_versions=sorted(set(needed)-stock_versions)
        if absent or bad_versions:unresolved[p.name]={'symbols':absent,'versions':bad_versions}
        versions[p.name]=needed
        artifact[str(p)]=hashlib.sha256(p.read_bytes()).hexdigest()
    report={'kernel_export_count':len(exports),'kernel_export_tables':tables,
            'missing_symbols':missing,'wrong_vermagic':bad,'module_dependencies':deps,
            'unresolved_user_symbols':unresolved,'user_versions':versions,'artifacts':artifact,
            'limitations':['struct ABI not proven','no camera execution','no Windows/Linux USB host test']}
    pathlib.Path('build/module-check.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({k:v for k,v in report.items() if k not in ('module_dependencies','artifacts')},indent=2))
    if missing or bad or unresolved:raise SystemExit(1)

if __name__=='__main__':main()
