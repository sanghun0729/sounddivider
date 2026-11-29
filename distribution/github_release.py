"""Publish and verify immutable release assets using the deploy account's Git credential helper."""
import json
import os
import subprocess
from pathlib import Path
import re
import urllib.error
import urllib.request
from urllib.parse import quote, urlsplit
from sbom import sha

REPO = 'sanghun0729/sounddivider'
WEB = 'https://github.com/'+REPO
API = 'https://api.github.com/repos/'+REPO


class SafeRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        dest = super().redirect_request(req, fp, code, msg, headers, newurl)
        if dest and urlsplit(dest.full_url).netloc != urlsplit(req.full_url).netloc:
            dest.remove_header('Authorization')
        return dest


class GitHub:
    def __init__(self):
        # Never place the credential in a command line, log, state file or URL.
        result = subprocess.run(['git','credential','fill'],input='protocol=https\nhost=github.com\npath='+REPO+'.git\n\n',
            text=True,capture_output=True,env={**os.environ,'GIT_TERMINAL_PROMPT':'0','GCM_INTERACTIVE':'never'})
        values=dict(s.split('=',1) for s in result.stdout.splitlines() if '=' in s)
        if result.returncode or not values.get('password'):
            raise RuntimeError('GitHub 배포 계정의 저장소 인증을 확인하세요.')
        self.token=values['password']
        self.opener=urllib.request.build_opener(SafeRedirect())

    def request(self,url,method='GET',data=None,kind='application/json',binary=False):
        if urlsplit(url).hostname not in ('api.github.com','uploads.github.com'):
            raise ValueError('Unexpected GitHub API host')
        headers={'Accept':'application/octet-stream' if binary else 'application/vnd.github+json',
                 'Authorization':'Bearer '+self.token,'User-Agent':'SoundDivider-publisher','Content-Type':kind}
        if isinstance(data,dict):
            data=json.dumps(data).encode()
        req=urllib.request.Request(url,data=data,headers=headers,method=method)
        with self.opener.open(req,timeout=45) as resp:
            raw=resp.read()
            return raw if binary else json.loads(raw)

    def release(self,version):
        try:
            return self.request(API+'/releases/tags/v'+version)
        except urllib.error.HTTPError as exc:
            if exc.code!=404: raise
        page=1
        while True:
            rows=self.request(API+f'/releases?per_page=100&page={page}')
            for r in rows:
                if r['tag_name']=='v'+version: return r
            if len(rows)<100: return None
            page+=1

    def publish(self,version,body,assets,release):
        tag='v'+version
        if not release:
            try:
                self.request(API+'/git/ref/tags/'+tag)
            except urllib.error.HTTPError as exc:
                if exc.code!=404: raise
                root=Path(__file__).resolve().parent.parent
                def git(*args):
                    return subprocess.check_output(['git',*args],cwd=root,text=True).strip()
                commit=git('rev-parse','HEAD')
                source_version=re.search(r'#define SD_VERSION_STR "([^"]+)"',git('show','HEAD:version.h'))
                if (not source_version or source_version[1]!=version or git('status','--porcelain') or
                        self.request(API+'/git/ref/heads/main')['object']['sha']!=commit):
                    raise RuntimeError('릴리스할 버전의 소스와 노트를 main에 커밋·푸시한 후 배포하세요.')
                self.request(API+'/git/refs','POST',{'ref':'refs/tags/'+tag,'sha':commit})
            release=self.request(API+'/releases','POST',{'tag_name':tag,'name':'Sound Divider '+version,
                                                         'body':body,'draft':True})
        if release.get('prerelease') or (release.get('body') or '').strip().splitlines()!=body.strip().splitlines():
            raise RuntimeError('GitHub 정식 릴리스 노트와 배포 노트가 일치하지 않습니다.')
        for name,data in assets.items():
            asset=next((a for a in release['assets'] if a['name']==name),None)
            if asset and asset['state']=='starter' and asset['size']==0:
                # GitHub leaves an empty starter asset after a 502 upload. Only remove this incomplete artifact.
                req=urllib.request.Request(asset['url'],method='DELETE',headers={'Authorization':'Bearer '+self.token,'User-Agent':'SoundDivider-publisher'})
                with self.opener.open(req,timeout=30): pass
                asset=None
            if not asset:
                upload=release['upload_url'].split('{',1)[0]+'?name='+quote(name)
                asset=self.request(upload,'POST',data,'application/json' if name.endswith('.json') else 'application/octet-stream')
            if asset['state']!='uploaded' or asset.get('digest')!='sha256:'+sha(data):
                raise RuntimeError('GitHub 배포 파일 해시 불일치: '+name)
        if release['draft']:
            self.request(release['url'],'PATCH',{'draft':False,'make_latest':'true'})
        live=self.request(API+'/releases/tags/'+tag)
        if live['draft'] or live['prerelease']: raise RuntimeError('GitHub 정식 릴리스가 공개되지 않았습니다.')
        for name,data in assets.items():
            item=next(a for a in live['assets'] if a['name']==name)
            if self.request(item['url'],binary=True)!=data:
                raise RuntimeError('GitHub 다운로드 검증 실패: '+name)
