'use strict';
const test=require('node:test'), assert=require('node:assert/strict');
const {deliver,content}=require('../discord-notice.cjs');
const image=require('node:fs').readFileSync(require('node:path').join(__dirname,'../../docs/mixer.png'));
const channel='1576397437533429761', bot='1519440055960080554';
const release={version:'1.2.3',notes:['게임 볼륨을 따로 조절할 수 있습니다.'],
    usage:['가상 오디오 설치를 누르세요.','게임과 채팅 출력을 선택하세요.'],
    imageSha256:require('node:crypto').createHash('sha256').update(image).digest('hex'),
    imageBase64:image.toString('base64'),
    sbom:'https://github.com/sanghun0729/sounddivider/releases/download/v1.2.3/SoundDivider-1.2.3.cdx.json',
    download:'https://github.com/sanghun0729/sounddivider/releases/download/v1.2.3/SoundDivider.exe'};
test('Lost delivery response and older history pages are reconciled without a second post',async()=>{
    const history=[]; let posts=0;
    const rest={
        get:async(url,{query})=>{
            assert.equal(url,'/channels/'+channel+'/messages');
            return query.has('before')?history: Array.from({length:100},(_,i)=>({id:String(i+1),author:{id:'other'},content:'unrelated'}));
        },
        post:async(url,{body,files})=>{
            assert.equal(url,'/channels/'+channel+'/messages');
            assert.equal(body.enforce_nonce,true); assert.ok(body.nonce.length<=25);
            assert.deepEqual(body.allowed_mentions,{parse:[]});
            posts++;
            assert.equal(files[0].contentType,'image/png');
            assert.equal(files[0].name,body.attachments[0].filename);
            assert.deepEqual(files[0].data,image);
            history.push({id:'1579000000000000000',channel_id:channel,content:body.content,author:{id:bot},attachments:body.attachments});
            throw Error('connection lost after delivery');
        }
    };
    await assert.rejects(deliver(rest,release));
    assert.equal(await deliver(rest,release),history[0].id);
    assert.equal(posts,1);
    assert.equal(content(release).split('\n')[0],'**Sound Divider 1.2.3 업데이트**');
    assert.ok(content(release).endsWith(release.download+')'));
    assert.ok(content(release).includes('**사용 방법**\n1. '+release.usage[0]));
});
