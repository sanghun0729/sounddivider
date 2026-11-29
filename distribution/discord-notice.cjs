'use strict';
const fs = require('node:fs/promises');
const path = require('node:path');
const {createRequire} = require('node:module');
const {createHash} = require('node:crypto');

const guild = '1115527621619503174', forum = '1569972549130133504';
const thread = '1576397437533429761', bot = '1519440055960080554';
const route = '/channels/' + thread + '/messages';

async function operation(label, action) {
    try { return await action(); }
    catch (error) {
        const code = Number(error.code) || Number(error.status) || 0;
        const reason = {10003:'대상 스레드를 찾을 수 없음', 50001:'접근 권한 부족',
            50013:'작업 권한 부족', 50083:'보관된 스레드', 401:'봇 인증 실패',
            429:'Discord 요청 제한'}[code] || 'Discord 연결 또는 요청 실패';
        throw new Error(label + ' · ' + reason + (code ? ' (' + code + ')' : ''));
    }
}

async function connect(withImage) {
    const dir = path.join(process.env.USERPROFILE, 'discordbotwindow');
    const fromBot = createRequire(path.join(dir, 'package.json'));
    const {REST, Routes, PermissionFlagsBits: bit} = fromBot('discord.js');
    let token;
    try { token = fromBot('dotenv').parse(await fs.readFile(path.join(dir, '.env'))).DISCORD_TOKEN; }
    catch { throw new Error('JustBot 배포 계정의 기존 봇 설정을 열 수 없습니다.'); }
    if (!token) throw new Error('기존 JustBot 설정에 DISCORD_TOKEN이 없습니다.');
    const rest = new REST({version:'10', timeout:15000, retries:0}).setToken(token);
    const read = (label, url) => operation(label, () => rest.get(url));
    const [me,t,parent,member,roles] = await Promise.all([
        read('봇 신원', Routes.user('@me')), read('지정 게시글', Routes.channel(thread)),
        read('자료실', Routes.channel(forum)), read('서버 멤버', Routes.guildMember(guild,bot)),
        read('서버 역할', Routes.guildRoles(guild)),
    ]);
    if (!me.bot || me.id !== bot || t.id !== thread || t.type !== 11 || t.guild_id !== guild ||
        t.parent_id !== forum || parent.id !== forum || parent.guild_id !== guild || parent.type !== 15)
        throw new Error('JustBot 또는 지정한 자료실 게시글 ID와 유형이 일치하지 않습니다.');
    if (Date.parse(member.communication_disabled_until) > Date.now())
        throw new Error('JustBot에 서버 타임아웃이 적용되어 있습니다.');
    const owned = new Set([guild,...member.roles]);
    let p = roles.filter(r => owned.has(r.id)).reduce((a,r) => a | BigInt(r.permissions),0n);
    if (!(p & bit.Administrator)) {
        const apply = rows => {
            let allow=0n, deny=0n;
            for (const o of rows) { allow |= BigInt(o.allow); deny |= BigInt(o.deny); }
            p = (p & ~deny) | allow;
        };
        const rows = parent.permission_overwrites;
        apply(rows.filter(o => o.id === guild));
        apply(rows.filter(o => o.type === 0 && o.id !== guild && owned.has(o.id)));
        apply(rows.filter(o => o.type === 1 && o.id === bot));
        const required=['ViewChannel','ReadMessageHistory','SendMessagesInThreads'];
        if(withImage) required.push('AttachFiles');
        for (const name of required)
            if (!(p & bit[name])) throw new Error('자료실에서 JustBot에 ' + name + ' 권한이 필요합니다.');
    }
    if (t.thread_metadata.archived && t.thread_metadata.locked)
        throw new Error('지정 게시글이 잠금·보관 상태입니다. 게시글을 다시 열어 주세요.');
    return rest;
}
function content(item) {
    const guide=item.usage ? ['**사용 방법**', ...item.usage.map((s,i)=>(i+1)+'. '+s), ''] : [];
    const message = ['**Sound Divider ' + item.version + ' 업데이트**', '',
        ...item.notes.map(n => '• ' + n), '', ...guide, '[구성 명세(SBOM)](' + item.sbom + ')',
        '[Windows 다운로드](' + item.download + ')'].join('\n');
    if (message.length>2000) throw new Error('릴리스 노트가 Discord 한 메시지 길이를 초과합니다.');
    return message;
}
async function deliver(rest,item) {
    const text = content(item), first = text.split('\n')[0];
    const filename='SoundDivider-'+item.version+'.png';
    let before;
    for (;;) {
        const query = new URLSearchParams({limit:'100'});
        if (before) query.set('before',before);
        const rows = await operation('게시글 기록 조회', () => rest.get(route,{query}));
        const prior = rows.find(m => m.author.id===bot && m.content.split('\n')[0]===first);
        if (prior) {
            if(item.imageSha256 && !prior.attachments?.some(a=>a.filename===filename))
                throw new Error('해당 버전 공지는 이미 있지만 프로그램 화면 첨부가 없습니다.');
            return prior.id;
        }
        if (rows.length<100) break;
        before=rows.at(-1).id;
    }
    const nonce=createHash('sha256').update('Sound Divider:'+thread+':'+item.version).digest('hex').slice(0,24);
    const body={content:text, nonce, enforce_nonce:true, allowed_mentions:{parse:[]}};
    const request={body};
    if (item.imageSha256) {
        const data=Buffer.from(item.imageBase64 || '', 'base64');
        if (createHash('sha256').update(data).digest('hex')!==item.imageSha256)
            throw new Error('공지 이미지가 배포 시점의 화면과 일치하지 않습니다.');
        body.attachments=[{id:0,filename,description:'Sound Divider의 게임 EQ, 채널 볼륨 및 오디오 장치 선택 화면'}];
        request.files=[{name:filename,data,contentType:'image/png'}];
    }
    const sent = await operation('지정 게시글 공지 전송', () => rest.post(route,request));
    if (sent.channel_id!==thread || sent.author.id!==bot || sent.content!==text)
        throw new Error('Discord 응답이 지정 게시글 또는 공지 본문과 다릅니다.');
    if(item.imageSha256 && !sent.attachments?.some(a=>a.filename===filename))
        throw new Error('Discord에서 프로그램 화면 첨부를 확인하지 못했습니다.');
    return sent.id;
}
module.exports={content,deliver};
if(require.main===module) (async()=>{
    if(process.argv[2]==='--check') {
        const rest=await connect(true);
        await operation('게시글 기록 접근',()=>rest.get(route,{query:new URLSearchParams({limit:'1'})}));
        console.log('JustBot · 자료실 · Sound Divider 게시글 · 열람/기록/게시/첨부 권한 확인'); return;
    }
    if(process.argv[2]!=='--deliver') throw new Error('Expected --check or --deliver');
    process.stdin.setEncoding('utf8');
    let input=''; for await(const data of process.stdin) input+=data;
    const item=JSON.parse(input);
    console.log(await deliver(await connect(Boolean(item.imageSha256)),item));
})().catch(e=>{ console.error(e.message); process.exitCode=1; });
