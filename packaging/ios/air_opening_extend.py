"""Restore a route-qualified local opening archive without changing its original members."""
import hashlib
import json
from pathlib import Path
import shutil
import sys
from types import SimpleNamespace
import zlib
import compact as c
from part import block_index
from air_opening_route_manifest import derive

def extend(base,source,trace,scene,out,touchnx):
    sys.path.insert(0,str(touchnx))
    from tools import dmromfs, resource_files
    base,source,out=map(Path,(base,source,out))
    if base.samefile(source): raise ValueError("Opening and source images must be distinct")
    for target in (out,Path(str(out)+".part")):
        if target.exists() or target.is_symlink(): raise FileExistsError(target)
    keep=resource_files.dm_entries(base);stock=resource_files.dm_entries(source)
    old,index=block_index(keep)
    if not old:raise ValueError("need original compact opening table")
    keep.pop(c.TABLE)
    identity=lambda p:(p.stat().st_dev,p.stat().st_ino,p.stat().st_size,p.stat().st_mtime_ns,p.stat().st_ctime_ns)
    before=(identity(base),identity(source))
    sizes={k.removeprefix("romfs/"):s.size for k,s in stock.items()}
    plan=derive(trace,sizes,[k.removeprefix("romfs/") for k in keep],scene)
    additions={f"romfs/{k}":stock[f"romfs/{k}"] for k in plan}
    if not additions:raise ValueError("no new confirmed assets")
    if any(c.optional(k) for k in additions):raise ValueError("refusing optional bonus members")
    logical={k:SimpleNamespace(size=old.get(s.offset,(s.size,))[0]) for k,s in keep.items()}
    logical.update({k:SimpleNamespace(size=s.size) for k,s in additions.items()})
    added=sum(s.size for s in additions.values())
    if added>2_000_000_000 or shutil.disk_usage(out.parent).free<base.stat().st_size+added+(4<<30):
        raise ValueError("bounded external storage budget exceeded")
    packed={k for k,x in logical.items() if c.compressible(k,x.size)}
    chunks=sum((logical[k].size+c.BLOCK-1)//c.BLOCK for k in packed)
    nindex=c.HEADER.size+c.FILE.size*len(packed)+chunks*c.CHUNK.size
    files=bytearray();blocks=bytearray()
    codec=c.Codec(); digest={}; table_at=None
    def read(f,at,size):
        f.seek(at); data=f.read(size)
        if len(data)!=size:raise ValueError("short original asset read")
        return data
    with base.open('rb') as keep_file,source.open('rb') as stock_file:
        def copy(key,f):
            nonlocal table_at
            at=f.tell()
            if key==c.TABLE:
                table_at=at;return f.write(bytes(nindex))
            size=logical[key].size; h=hashlib.sha256()
            if key in packed:
                count=(size+c.BLOCK-1)//c.BLOCK
                files.extend(c.FILE.pack(at,size,len(blocks)//c.CHUNK.size,count))
            for i in range(0,size,c.BLOCK):
                n=min(c.BLOCK,size-i)
                if key in keep:
                    original=keep[key];encoded=None
                    if original.offset in old:
                        _,table_pos,_=old[original.offset]
                        rel,p,crc=c.CHUNK.unpack_from(index,table_pos+(i//c.BLOCK)*c.CHUNK.size)
                        encoded=read(keep_file,original.offset+rel,p);raw=codec.unpack(encoded,n,crc)
                    else:
                        raw=read(keep_file,original.offset+i,n)
                else:
                    encoded=None;raw=read(stock_file,additions[key].offset+i,n)
                h.update(raw)
                if key in packed:
                    if encoded is None:encoded=codec.block(raw)
                    blocks.extend(c.CHUNK.pack(f.tell()-at,len(encoded),zlib.crc32(raw)))
                    f.write(encoded)
                else:
                    f.write(raw)
            digest[key]=h.hexdigest()
            return f.tell()-at
        written=Path(dmromfs.write(c.rows([*logical,c.TABLE]),str(out),copy))
    table=c.HEADER.pack(c.MAGIC,c.BLOCK,len(packed),chunks,sum(logical[k].size for k in packed))+files+blocks
    if table_at is None or len(table)!=nindex:raise ValueError("table shape mismatch")
    with written.open('r+b') as f:f.seek(table_at);f.write(table);f.flush()
    actual=resource_files.dm_entries(written)
    new,newtable=block_index(actual)
    if newtable!=table or set(actual)!=(set(keep)|set(additions)|{c.TABLE}):
        raise ValueError("new logical inventory mismatch")
    with written.open('rb') as f:
        for key in logical:
            item=actual[key];h=hashlib.sha256()
            for i in range(0,logical[key].size,c.BLOCK):
                n=min(c.BLOCK,logical[key].size-i)
                if item.offset in new:
                    _,t,_=new[item.offset]
                    off,sz,crc=c.CHUNK.unpack_from(table,t+i//c.BLOCK*c.CHUNK.size)
                    h.update(codec.unpack(read(f,item.offset+off,sz),n,crc))
                else:h.update(read(f,item.offset+i,n))
            if h.hexdigest()!=digest[key]:raise ValueError("member recovery fails digest")
    if before!=(identity(base),identity(source)):raise ValueError("source changed during pack")
    written.rename(out)
    return {"retained":len(keep),"additions":len(additions),"member_digests":digest,"play_tested":False}

if __name__=='__main__':
    import argparse
    a=argparse.ArgumentParser(description=__doc__)
    for k in ('base','source','trace','scene','out','touchnx'):
        a.add_argument('--'+k,type=Path,required=True)
    v=a.parse_args()
    result=extend(v.base,v.source,v.trace.read_text(),json.loads(v.scene.read_text()),v.out,v.touchnx)
    print(json.dumps(result,indent=2))
