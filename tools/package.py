"""Replace only bin/estimate; retain original compressed asset records verbatim."""
import argparse, copy, hashlib, io, json, shutil, struct, zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def central(blob):
    entries={};pos=0
    while blob[pos:pos+4]==b'PK\x01\x02':
        n,x,c=struct.unpack_from('<HHH',blob,pos+28);end=pos+46+n+x+c
        flags=struct.unpack_from('<H',blob,pos+8)[0]
        name=blob[pos+46:pos+46+n].decode('utf-8' if flags&2048 else 'cp437')
        entries[name]=bytearray(blob[pos:end]);pos=end
    return entries

def package(output,binary=None):
    index=ROOT/'dist/current-best.json'
    if index.is_file():
        current=json.loads(index.read_text(encoding='utf8'))
        name=Path(current['package']['path'].replace('\\','/')).name
        template=ROOT/'dist/platform-trial'/name
        if sha(template)!=current['package']['sha256']:raise ValueError('Indexed package identity changed')
    else:
        # Explicit isolated research templates (builder.ROOT override).
        template=ROOT/'dist/ring-corner12stream.zip'
    output=Path(output).resolve()
    if output.exists():raise ValueError('Refusing to overwrite '+str(output))
    output.parent.mkdir(parents=True,exist_ok=True)
    if binary is None:shutil.copyfile(template,output)
    else:
        binary=Path(binary).resolve();name='bin/estimate'
        with zipfile.ZipFile(template) as z,template.open('rb') as src:
            info=copy.copy(z.getinfo(name));info.external_attr=(0o100755<<16);info.flag_bits=0
            replacement=io.BytesIO()
            with zipfile.ZipFile(replacement,'w') as one:one.writestr(info,binary.read_bytes())
            one_bytes=replacement.getvalue()
            with zipfile.ZipFile(io.BytesIO(one_bytes)) as one:one_start=one.start_dir
            replacement_central=central(one_bytes[one_start:])[name]
            src.seek(z.start_dir);directory=central(src.read())
            order=sorted(z.infolist(),key=lambda x:x.header_offset)
            offsets={}
            with output.open('xb') as out:
                for i,entry in enumerate(order):
                    offsets[entry.filename]=out.tell()
                    if entry.filename==name:out.write(one_bytes[:one_start]);continue
                    end=order[i+1].header_offset if i+1<len(order) else z.start_dir
                    src.seek(entry.header_offset);remaining=end-entry.header_offset
                    while remaining:
                        block=src.read(min(8<<20,remaining));assert block;out.write(block);remaining-=len(block)
                start=out.tell()
                for entry in z.infolist():
                    record=replacement_central if entry.filename==name else directory[entry.filename]
                    struct.pack_into('<I',record,42,offsets[entry.filename]);out.write(record)
                size=out.tell()-start;count=len(order)
                out.write(struct.pack('<4s4H2IH',b'PK\x05\x06',0,0,count,count,size,start,0))
    with zipfile.ZipFile(template) as original,zipfile.ZipFile(output) as result:
        assert len(result.namelist())==len(set(result.namelist()))
        assert original.namelist()==result.namelist()
        assert result.testzip() is None
        for name in original.namelist():
            expected=Path(binary).read_bytes() if binary is not None and name=='bin/estimate' else original.read(name)
            assert result.read(name)==expected,name
    result=dict(path=str(output),bytes=output.stat().st_size,sha256=sha(output),zip_limit_pass=output.stat().st_size<=104857600,all_payload_bytes_and_crc_verified=True,assets_compressed_records_preserved=binary is not None,binary_sha256=sha(Path(binary)) if binary else None,scope='Packaging verification; does not establish runtime memory, accuracy or speed')
    output.with_suffix('.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(result));return result
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--output',type=Path,required=True);p.add_argument('--binary',type=Path);a=p.parse_args();package(a.output,a.binary)
