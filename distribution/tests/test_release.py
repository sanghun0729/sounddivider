"""Release integration using a local HTTP feed, temporary database and in-memory external services."""
import contextlib
import base64
import json
from pathlib import Path
import shutil
import tempfile
import threading
import unittest
from unittest.mock import patch
import urllib.request
from http.server import ThreadingHTTPServer
import sys

DIST=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(DIST))
import release
import server
from sbom import sha


class GithubFixture:
    def __init__(self):
        self.live=None
        self.fail=False
        self.assets={}

    def release(self,version): return self.live

    def publish(self,version,body,assets,old):
        if self.fail: raise RuntimeError('asset upload failed')
        self.assets.update(assets)
        self.live={'tag_name':'v'+version,'body':body}


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.store=Path(self.tmp.name)
        self.v='1.2.3'
        self.exe=DIST.parent/'build'/'SoundDivider.exe'
        self.hash=sha(self.exe.read_bytes())
        shutil.copyfile(self.exe,self.store/(self.hash+'.exe'))
        self.signed=f'SoundDivider/windows-x64/stable\n{self.v}\n{self.hash}\nfixture-signature\n'.encode('ascii')
        (self.store/(self.hash+'.manifest')).write_bytes(self.signed)
        self.notes=self.store/'notes.md'
        self.notes.write_text('- 게임 볼륨을 따로 조절할 수 있습니다.',encoding='utf-8')
        self.gh=GithubFixture()
        self.sent=[]
        server.STORE=self.store
        self.http=ThreadingHTTPServer(('127.0.0.1',0),server.Handler)
        threading.Thread(target=self.http.serve_forever,daemon=True).start()
        self.addCleanup(self.http.server_close)
        self.addCleanup(self.http.shutdown)

    def get(self,path):
        with urllib.request.urlopen('http://127.0.0.1:'+str(self.http.server_port)+path) as r: return r.read()

    def stage(self):
        return release.stage(self.store,self.exe,self.v,self.hash,self.notes,self.gh)

    def activate(self):
        (self.store/'manifest').write_bytes(self.signed)
        def public_get(path):
            if path=='latest/download/manifest': return self.gh.assets['manifest']
            prefix=f'download/v{self.v}/'
            self.assertTrue(path.startswith(prefix))
            return self.gh.assets[path[len(prefix):]]
        item=release.verify_live(self.store,self.v,public_get)
        release.enqueue_verified(self.store,item)

    def send(self,item):
        self.sent.append(item); return '123456789012345678'

    def test_success_then_republish(self):
        for _ in range(2):
            self.stage(); self.activate()
            release.retry(self.store,self.v,self.send)
        self.assertEqual(len(self.sent),1)
        self.assertEqual(self.sent[0]['notes'],['게임 볼륨을 따로 조절할 수 있습니다.'])
        sbom=json.loads(self.gh.assets['SoundDivider-1.2.3.cdx.json'])
        self.assertEqual(sbom['metadata']['component']['hashes'][0]['content'],self.hash)
        self.assertEqual(self.gh.assets['SoundDivider-1.2.3.cdx.json'],self.get('/releases/1.2.3/sbom.cdx.json'))
        self.assertEqual(self.get('/stable/manifest'),self.gh.assets['manifest'])
        self.assertEqual(self.get('/stable/'+self.hash+'.exe'),self.gh.assets['SoundDivider.exe'])

    def test_notice_image_and_guide_survive_retry(self):
        self.stage(); self.activate()
        with patch.object(release,'STORE',self.store), patch.object(release.subprocess,'run') as worker:
            worker.return_value.returncode=0
            worker.return_value.stdout=b'1579000000000000000'
            release.retry(self.store,self.v,release.send_discord)
            payload=json.loads(worker.call_args.kwargs['input'])
            image=(self.store/'releases'/self.v/'mixer.png').read_bytes()
            self.assertEqual(base64.b64decode(payload['imageBase64']),image)
            self.assertEqual(sha(image),payload['imageSha256'])
            self.assertTrue(any('virtual audio(chat)' in s for s in payload['usage']))

    def test_notice_only_retry(self):
        self.stage(); self.activate()
        def forbidden(_): raise PermissionError('SendMessagesInThreads denied')
        with self.assertRaisesRegex(RuntimeError,'배포 성공 / Discord 공지 실패'):
            release.retry(self.store,self.v,forbidden)
        with contextlib.closing(release.db(self.store)) as db:
            state,reason=db.execute('SELECT status,error FROM notices').fetchone()
            self.assertEqual(state,'failed')
            self.assertIn('SendMessagesInThreads',reason)
        # Even when a later version is now active, this retries the pinned original release.
        (self.store/'manifest').write_text('a newer version')
        self.notes.unlink()
        self.gh.fail=True
        release.retry(self.store,self.v,self.send)
        self.assertEqual(len(self.sent),1)

    def test_failed_deploy_and_unavailable_artifact(self):
        self.gh.fail=True
        with self.assertRaises(RuntimeError): self.stage()
        self.gh.fail=False; self.stage()
        self.gh.assets['SoundDivider-1.2.3.cdx.json']=b'corrupted'
        with self.assertRaisesRegex(RuntimeError,'다운로드 검증 실패'): self.activate()
        with self.assertRaisesRegex(ValueError,'배포 성공'): release.retry(self.store,self.v,self.send)
        self.assertFalse(self.sent)

    def test_public_check_retries_stale_redirect_and_still_verifies_assets(self):
        self.stage()
        (self.store/'manifest').write_bytes(self.signed)
        attempts=[]
        def get(path):
            attempts.append(path)
            if len(attempts)==1: return b'old manifest'
            return self.gh.assets[path.split('/')[-1]]
        with patch.object(release.time,'sleep'):
            item=release.wait_for_public_release(self.store,self.v,get)
            self.assertEqual(item['sha256'],self.hash)
            self.assertEqual(attempts.count('latest/download/manifest'),2)
            self.gh.assets['SoundDivider.exe']=b'corrupt'
            with self.assertRaisesRegex(RuntimeError,'다운로드 검증 실패'):
                release.wait_for_public_release(self.store,self.v,get)
        with self.assertRaisesRegex(ValueError,'배포 성공'):
            release.retry(self.store,self.v,self.send)

    def test_stale_latest_manifest_blocks_notice(self):
        self.stage()
        self.gh.assets['manifest']=b'old manifest'
        with self.assertRaisesRegex(RuntimeError,'업데이트 목록'): self.activate()
        with self.assertRaisesRegex(ValueError,'배포 성공'): release.retry(self.store,self.v,self.send)


if __name__=='__main__': unittest.main()
