"""Formal release stages called by publish.ps1. Verification precedes admission to the Discord outbox."""
import argparse
import base64
import json
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import sys
import time
import urllib.error
import urllib.request
import uuid
from github_release import GitHub, WEB
from sbom import build_inventory, sha

HERE=Path(__file__).resolve().parent
ROOT=HERE.parent
STORE=ROOT/'updates'
THREAD='1576397437533429761'
SEMVER=re.compile(r'(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)',re.ASCII)
USAGE=[
    'SoundDivider.exe를 실행하고 **가상 오디오 설치**를 누르세요. 새로 설치할 때는 Windows 관리자 승인을 하고, 재부팅 후 앱을 다시 여세요.',
    '게임의 출력 장치를 **virtual audio(game)**, Discord의 설정 → 음성 및 비디오 → 출력 장치를 **virtual audio(chat)**으로 선택하세요.',
    'Sound Divider의 **출력 장치**에서 실제 이어폰이나 스피커를 선택하세요. 첨부 화면의 출력 장치는 테스트용입니다. **출력 테스트음**을 확인하고 **믹싱 시작**을 누르세요.',
    '재부팅 후에도 자동으로 들으려면 **Windows 로그인 시 자동 실행**과 **앱 실행 시 자동 믹싱 시작**을 모두 켜세요. 완전히 종료하려면 트레이 아이콘을 우클릭해 **종료**를 선택하세요.',
]


def checked_version(value):
    if not SEMVER.fullmatch(value): raise ValueError('Invalid release version')
    return value


def encode(obj):
    return (json.dumps(obj,ensure_ascii=False,indent=2)+'\n').encode()


def immutable(path,data):
    if path.exists():
        if path.read_bytes()!=data: raise ValueError(f'이미 배포한 파일이 달라졌습니다: {path.name}')
        return
    path.parent.mkdir(parents=True,exist_ok=True)
    temp=path.with_suffix('.'+uuid.uuid4().hex+'.tmp')
    try:
        temp.write_bytes(data)
        os.replace(temp,path)
    finally:
        temp.unlink(missing_ok=True)


def parse_notes(body):
    notes=[line.strip()[2:].strip() for line in body.splitlines() if line.strip().startswith(('- ','* ','• '))]
    if not notes or any(not re.search('[가-힣]',note) for note in notes):
        raise ValueError('릴리스 노트에는 사용자 변경 사항을 한국어 글머리표(- 항목)로 작성하세요.')
    return notes


def stage(store,exe,version,digest,notesfile,github,buildinfo=None):
    checked_version(version)
    binary=exe.read_bytes()
    if sha(binary)!=digest: raise ValueError('배포 실행 파일 해시 불일치')
    release=github.release(version)
    if notesfile.is_file():
        body=notesfile.read_text(encoding='utf-8-sig').strip()
    elif release:
        body=(release.get('body') or '').strip()
    else:
        raise ValueError(f'버전별 정식 릴리스 노트가 필요합니다: {notesfile}')
    notes=parse_notes(body)
    link=f'{WEB}/releases/download/v{version}/SoundDivider.exe'
    bom_link=f'{WEB}/releases/download/v{version}/SoundDivider-{version}.cdx.json'
    illustrated=tuple(map(int,version.split('.')))>=(0,3,2)
    guide=['**사용 방법**',*[f'{i}. {s}' for i,s in enumerate(USAGE,1)],''] if illustrated else []
    formatted='\n'.join([f'**Sound Divider {version} 업데이트**','',*['• '+n for n in notes],'',*guide,
                          f'[구성 명세(SBOM)]({bom_link})',f'[Windows 다운로드]({link})'])
    if len(formatted.encode('utf-16-le'))//2>2000: raise ValueError('공지 본문이 2,000자를 초과합니다.')
    folder=store/'releases'/version
    bom_path=folder/'sbom.cdx.json'
    bom=encode(build_inventory(exe,version,buildinfo))
    # A verified existing BOM belongs to this immutable binary, even if the local build metadata has moved on.
    if bom_path.exists():
        bom=bom_path.read_bytes()
        component=json.loads(bom)['metadata']['component']
        if component['version']!=version or {'alg':'SHA-256','content':digest} not in component['hashes']:
            raise ValueError('Stored SBOM does not match the executable')
    item={'name':'Sound Divider','version':version,'notes':notes,'download':link,
          'sha256':digest,'sbomSha256':sha(bom),'sbom':bom_link}
    if illustrated:
        image=(ROOT/'docs'/'mixer.png').read_bytes()
        if not image.startswith(b'\x89PNG\r\n\x1a\n') or len(image)>8*1024*1024:
            raise ValueError('공지에 첨부할 프로그램 화면 PNG를 확인하세요.')
        immutable(folder/'mixer.png',image)
        item.update(usage=USAGE,imageSha256=sha(image))
    signed=(store/(digest+'.manifest')).read_bytes()
    github.publish(version,body,{'SoundDivider.exe':binary,f'SoundDivider-{version}.cdx.json':bom,
                                 'manifest':signed},release)
    immutable(bom_path,bom)
    immutable(folder/'release.json',encode(item))
    return item


def live_get(path):
    with urllib.request.urlopen(WEB+'/releases/'+path,timeout=45) as r: return r.read()


def verify_live(store,version,get):
    folder=store/'releases'/version
    item=json.loads((folder/'release.json').read_bytes())
    manifest=get('latest/download/manifest')
    lines=manifest.decode('ascii').splitlines()
    if (manifest!=(store/'manifest').read_bytes() or len(lines)!=4 or
            lines[:3]!=['SoundDivider/windows-x64/stable',version,item['sha256']]):
        raise RuntimeError('GitHub 최신 릴리스의 공개 업데이트 목록이 일치하지 않습니다.')
    for name,hash_value in [('SoundDivider.exe',item['sha256']),
                            (f'SoundDivider-{version}.cdx.json',item['sbomSha256'])]:
        if sha(get(f'download/v{version}/{name}'))!=hash_value: raise RuntimeError('운영 다운로드 검증 실패: '+name)
    return item


def wait_for_public_release(store,version,get=live_get):
    # GitHub can briefly serve the previous latest redirect after publishing.
    for delay in (0,2,5,10,20):
        if delay:
            time.sleep(delay)
        try:
            return verify_live(store,version,get)
        except urllib.error.HTTPError as error:
            if error.code not in (404,408,429) and error.code<500:
                raise
            failure=error
        except (urllib.error.URLError,TimeoutError,ConnectionError,RuntimeError) as error:
            failure=error
    raise RuntimeError(f'공개 파일 확인 실패 · {failure} · 확인만 재시도하려면 '
                       f'python distribution/release.py complete {version}') from failure


def db(store):
    conn=sqlite3.connect(store/'release-notices.sqlite3',timeout=120,isolation_level=None)
    conn.execute('CREATE TABLE IF NOT EXISTS notices(version TEXT PRIMARY KEY, payload TEXT NOT NULL, '
                 'status TEXT NOT NULL, message_id TEXT, error TEXT, updated INTEGER NOT NULL)')
    return conn


def enqueue_verified(store,item):
    conn=db(store)
    try:
        payload=encode(item).decode()
        conn.execute("INSERT OR IGNORE INTO notices VALUES(?,?,'pending',NULL,NULL,?)",(item['version'],payload,int(time.time())))
        if conn.execute('SELECT payload FROM notices WHERE version=?',(item['version'],)).fetchone()[0]!=payload:
            raise RuntimeError('기록된 공지와 사용 가능한 배포 정보가 다릅니다.')
    finally: conn.close()


def send_discord(item):
    if 'imageSha256' in item:
        image=(STORE/'releases'/checked_version(item['version'])/'mixer.png').read_bytes()
        if sha(image)!=item['imageSha256']: raise ValueError('저장된 공지 이미지 해시 불일치')
        item={**item,'imageBase64':base64.b64encode(image).decode('ascii')}
    run=subprocess.run(['node',str(HERE/'discord-notice.cjs'),'--deliver'],input=encode(item),
                       capture_output=True,timeout=150)
    if run.returncode:
        raise RuntimeError(run.stderr.decode('utf-8','replace').strip()[:800] or 'Discord worker failed')
    message=run.stdout.decode().strip()
    if not re.fullmatch(r'[0-9]{17,20}',message): raise ValueError('Discord 메시지 ID 검증 실패')
    return message


def retry(store,version,send=send_discord):
    # Serializes independent publishers and notice-only retries. After a process crash the remote
    # thread history and enforced version nonce reconcile any delivery before the local commit.
    conn=db(store)
    try:
        conn.execute('BEGIN IMMEDIATE')
        row=conn.execute('SELECT payload,status,message_id FROM notices WHERE version=?',(version,)).fetchone()
        if not row: raise ValueError('배포 성공이 확인된 공지 기록이 없습니다: '+version)
        if row[1]=='sent':
            conn.commit()
            return row[2]
        try:
            message=send(json.loads(row[0]))
        except Exception as error:
            reason=str(error)[:800]
            conn.execute("UPDATE notices SET status='failed',error=?,updated=? WHERE version=?",
                         (reason,int(time.time()),version))
            conn.commit()
            raise RuntimeError(f'배포 성공 / Discord 공지 실패 · {reason}\n공지 전용 재시도: .\\distribution\\publish.ps1 -RetryNotice {version}') from None
        conn.execute("UPDATE notices SET status='sent',message_id=?,error=NULL,updated=? WHERE version=?",
                     (message,int(time.time()),version))
        conn.commit()
        return message
    finally: conn.close()


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('action',choices=['stage','complete','retry'])
    parser.add_argument('version',type=checked_version)
    parser.add_argument('--hash')
    parser.add_argument('--notes',type=Path)
    parser.add_argument('--buildinfo',type=Path)
    args=parser.parse_args()
    if args.action=='stage':
        if not re.fullmatch('[0-9a-f]{64}',args.hash or ''): raise ValueError('Invalid SHA-256')
        stage(STORE,STORE/(args.hash+'.exe'),args.version,args.hash,
              args.notes or ROOT/'release-notes'/(args.version+'.md'),GitHub(),args.buildinfo)
    else:
        if args.action=='complete':
            item=wait_for_public_release(STORE,args.version)
            # The already-shipped 0.3.0 only gets an SBOM backfill. Do not announce it retroactively.
            if tuple(map(int,args.version.split('.')))<=(0,3,0):
                print('기존 배포 파일과 SBOM 검증 완료'); return
            enqueue_verified(STORE,item)
        message=retry(STORE,args.version,send_discord)
        print(f'Sound Divider {args.version} Discord https://discord.com/channels/1115527621619503174/{THREAD}/{message}')


if __name__=='__main__':
    try: main()
    except Exception as exc:
        print(str(exc),file=sys.stderr); sys.exit(1)
