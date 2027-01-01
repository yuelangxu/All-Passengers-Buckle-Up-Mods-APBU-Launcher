"""Generate the native installer resources from an explicit release allowlist."""
import ctypes as ct
from pathlib import Path
from zipfile import ZipFile
import hashlib,json,re

root=Path(__file__).resolve().parent
out=root/'build'
out.mkdir(exist_ok=True)
base=root.parent
full=base/'APBU-AirbusChaosMod'
sources={}
def add(key,raw):
    if key in sources or not raw:
        raise ValueError("Missing or duplicate release entry: "+key)
    sources[key]=raw

win='TrashJet/Binaries/Win64/'
import sys
sys.path.insert(0,str(full))
from embedded import runtime
with runtime() as z:
    for key in ['dwmapi.dll','ue4ss/UE4SS.dll','ue4ss/LICENSE','ue4ss/UE4SS-settings.ini','ue4ss/Mods/shared/UEHelpers/UEHelpers.lua']:
        data=z.read(key)
        if key.endswith('.ini'):
            data=data.replace(b'GraphicsAPI = opengl',b'GraphicsAPI = dx11')
        add(win+key,data)
add('APBUModLauncher.exe',(out/'APBUModLauncher.exe').read_bytes())
for project,folder,dll in [('TabLite','APBUTabLite','TabLite'),('ClassicSeatsMod','AirbusClassicMod','ClassicCore'),('AirbusChaosMod','AirbusChaosMod','AirbusCore')]:
    source=base/('APBU-'+project)
    prefix=win+'ue4ss/Mods/'+folder+'/'
    dll='APBU_'+dll+'.dll'
    add(prefix+dll,(source/'build'/dll).read_bytes())
    files=['Scripts/main.lua']
    files+=['Scripts/cabin.lua','Scripts/seating.lua'] if project=='TabLite' else ['Scripts/crew_recovery.lua','config.ini']
    for file in files:add(prefix+file,(source/'lua'/file).read_bytes())
    if project=='TabLite':
        for module in ('layout.lua','equipment.lua','cargo.lua','galley.lua','pantry.lua','roof_exit.lua'):
            file=source/'lua/Scripts'/module
            add(prefix+'Scripts/'+module,file.read_bytes())
api=ct.WinDLL('cabinet',use_last_error=True)
def pack(data):
    handle=ct.c_void_p()
    if not api.CreateCompressor(5,None,ct.byref(handle)):raise ct.WinError(ct.get_last_error())
    try:
        size=ct.c_size_t()
        api.Compress(handle,data,len(data),None,0,ct.byref(size))
        buf=ct.create_string_buffer(size.value)
        if not api.Compress(handle,data,len(data),buf,len(buf),ct.byref(size)):raise ct.WinError(ct.get_last_error())
        return buf.raw[:size.value]
    finally:api.CloseCompressor(handle)
manifest={}
rc=[]
header=['static const Part parts[] = {']
for i,(key,data) in enumerate(sources.items(),200):
    packed=pack(data)
    res='part'+str(i)+'.lz'
    (out/res).write_bytes(packed)
    rc.append(f'{i} RCDATA "{res}"')
    header.append('    { %d, L"%s", %d },'%(i,key,len(data)))
    manifest[key]=dict(bytes=len(data),compressed=len(packed),sha256=hashlib.sha256(data).hexdigest())
(out/'setup.rc').write_text('\n'.join(rc)+'\n',encoding='ascii')
(out/'parts.hpp').write_text('\n'.join(header+['};'])+'\n',encoding='ascii')
print('Allowlisted files:',len(manifest),'compressed:',sum(x['compressed'] for x in manifest.values()))

# MSI installs a self-contained, offline copy of the payload beside the launcher.
payload=out/'msi-payload'
payload.mkdir(exist_ok=True)
if payload.resolve()!=payload:
    raise ValueError("The MSI staging folder must not be a link")
rows=['static const Part parts[] = {']
bundle=hashlib.sha256()
for key,data in sources.items():
    if key=='APBUModLauncher.exe': continue
    if key.startswith(win+'ue4ss/Mods/'):
        path=key[len(win+'ue4ss/'):]
    else:
        path='Runtime/'+key[len(win):]
    dest=payload/path
    if dest.resolve()!=dest or not dest.resolve().is_relative_to(payload):
        raise ValueError("Invalid package path: "+path)
    manifest[key]['msiPath']=path
    dest.parent.mkdir(parents=True,exist_ok=True)
    dest.write_bytes(data)
    digest=hashlib.sha256(data).hexdigest()
    bundle.update((key+digest).encode('ascii'))
    rows.append(f'    {{L"{key}",L"{path}",{len(data)},"{digest}"}},')
rows+=['};','constexpr wchar_t payloadVersion[]=L"'+bundle.hexdigest()+'";']
(out/'package_parts.hpp').write_text('\n'.join(rows)+'\n',encoding='ascii')
(out/'manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf8')
