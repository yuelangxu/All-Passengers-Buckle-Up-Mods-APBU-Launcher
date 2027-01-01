"""Create the Win32 warning resources from the same archive as UE4SS."""
from pathlib import Path
import io,hashlib,sys,re
from zipfile import ZipFile
root=Path(__file__).resolve().parent
def archive():
    data=(root/'APBU-Dependencies.bundle').read_bytes()
    if hashlib.sha256(data).hexdigest()!='3fad5192d95057e526e0fb23f1a6f590b78e537f3e2ad3d59139a776e85083db':
        raise ValueError('APBU dependency archive changed')
    return ZipFile(io.BytesIO(data))

def runtime():
    with archive() as bundle:
        return ZipFile(io.BytesIO(bundle.read('third_party/UE4SS_v4.0.0.zip')))

if __name__=='__main__':
    output=Path('build')
    output.mkdir(exist_ok=True)
    names=re.findall(r'"([a-z_]+\.wav)"',(root/'src/airbus_audio.hpp').read_text(encoding='utf8'))
    assert len(names)==len(set(names))==11
    lines=[]
    with archive() as bundle:
        for i,name in enumerate(names):
            f=output/('clip%02d.bin'%i)
            f.write_bytes(bundle.read('sounds/'+name))
            lines.append(f'{401+i} RCDATA "{f.name}"')
    (output/'warnings.rc').write_text('\n'.join(lines)+'\n',encoding='ascii')
