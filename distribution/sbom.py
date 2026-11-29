"""CycloneDX 1.6 inventory for the native Windows x64 release."""
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import uuid


def sha(data):
    return hashlib.sha256(data).hexdigest()


def imports(data):
    pe, = struct.unpack_from('<I', data, 60)
    if data[pe:pe+4] != b'PE\0\0' or struct.unpack_from('<H', data, pe+4)[0] != 0x8664:
        raise ValueError('Expected a Windows x64 executable')
    count, = struct.unpack_from('<H', data, pe+6)
    size, = struct.unpack_from('<H', data, pe+20)
    opt = pe+24
    if struct.unpack_from('<H', data, opt)[0] != 0x20b:
        raise ValueError('Expected PE32+')
    sections = [struct.unpack_from('<III', data, opt+size+40*i+12) for i in range(count)]

    def offset(rva):
        for start, length, raw in sections:
            if start <= rva < start+length:
                return raw+rva-start
        raise ValueError('Invalid PE section offset')

    names = set()
    # Normal and delay-loaded DLL import tables.
    for directory, width, name_offset in [(1,20,12),(13,32,4)]:
        rva, length = struct.unpack_from('<II', data, opt+112+8*directory)
        if not rva:
            continue
        start = offset(rva)
        for p in range(start,start+length,width):
            if not any(data[p:p+width]):
                break
            name = offset(struct.unpack_from('<I',data,p+name_offset)[0])
            names.add(data[name:data.index(b'\0',name)].decode('ascii').upper())
    return sorted(names)


def build_inventory(executable, version, buildinfo=None):
    data = executable.read_bytes()
    digest = sha(data)
    components = [{'type':'library','bom-ref':'dll:'+n,'name':n,
                   'description':'Dynamically linked system import; supplied by the Windows host.'}
                  for n in imports(data)]
    runtime = {'type':'library','bom-ref':'msvc-static','name':'Microsoft Visual C++ static runtime',
               'description':'Statically linked into SoundDivider.exe (/MT).'}
    if buildinfo and buildinfo.exists():
        info = json.loads(buildinfo.read_bytes())
        if info['sha256'] == digest and info.get('toolset'):
            runtime['version'] = info['toolset']
    components.append(runtime)
    dependencies = [c['bom-ref'] for c in components]
    # Optional driver is downloaded independently. Only describe the known installer if its pin is in this executable.
    pin = '87c6056cb1078fbbe2eee19fb3fe545cdfc7f2da2b967bdc77122733abed9ec8'
    if pin.encode() in data:
        components.append({'type':'application','bom-ref':'optional-driver','scope':'optional',
            'name':'VB-Audio Voicemeeter Banana installer','version':'2.1.3.0',
            'description':'Separate opt-in download from VB-Audio.',
            'hashes':[{'alg':'SHA-256','content':pin}]})
    return {'bomFormat':'CycloneDX','specVersion':'1.6','version':1,
        'serialNumber':'urn:uuid:'+str(uuid.uuid5(uuid.NAMESPACE_URL,'SoundDivider:'+digest)),
        'metadata':{'component':{'type':'application','bom-ref':'client','name':'Sound Divider',
                                'version':version,'hashes':[{'alg':'SHA-256','content':digest}]}},
        'components':components,'dependencies':[{'ref':'client','dependsOn':dependencies}]}


if __name__=='__main__':
    exe=Path(sys.argv[1])
    exe.with_suffix('.build.json').write_text(json.dumps({
        'sha256':sha(exe.read_bytes()),'toolset':os.environ.get('VCToolsVersion','').strip()
    }),encoding='utf-8')
