"""Collect two game-rendered takes at matching cue times for local A/B review."""
import json
import re
import shutil
import struct
from pathlib import Path

BUILD=Path(__file__).resolve().parents[2]/'build'
CAPTURES=BUILD/'sandbox'/'probe'
FACE=BUILD/'face'
TARGETS=[
    (39000,'Jerry','Chin contour',429,264,133),
    (40400,'Jerry','Mouth corners and lower lip',252,235,136),
    (30300,'Jerry','Profile after standing up',594,231,132),
    (87100,'Jerry','Jaw during the head turn',602,284,199),
    (94900,'Jerry','Open mouth during speech',416,225,189),
    (130000,'Victor','Mouth shape during the reply',366,239,166),
]
def samples(text):
    return {int(ms):int(frame) for ms,frame in
            re.findall(r'^PROBE frame ms=(\d+) sample=(\d+) size=800x600',text,re.M)}

def build():
    before=samples((FACE/'before-host.log').read_text())
    last=(BUILD/'sandbox'/'host.log').read_text(errors='replace').rsplit('HOST attaching',1)[-1]
    after=samples(last)
    if 'FAULT ' in last or 'HOST FAIL' in last or 'PACK VCSBOOT marker=VCS4 ok' not in last:
        raise ValueError('incomplete VCS run')
    rows=[]
    for ms,name,detail,x,y,width in TARGETS:
        file=f'{ms:06}.bmp'
        for folder,s in ((FACE/'before',before),(CAPTURES,after)):
            if ms not in s or abs(s[ms]-round(ms*.06))>6:
                raise ValueError(f'missing or late probe frame at {ms}')
            with (folder/file).open('rb') as f:
                header=f.read(54)
            if header[:2]!=b'BM' or struct.unpack_from('<ii',header,18)!=(800,-600):
                raise ValueError('unexpected capture size')
        rows.append(dict(ms=ms,name=name,detail=detail,x=x,y=y,width=width,file=file,
                         old=before[ms],new=after[ms]))
    (FACE/'after').mkdir(exist_ok=True)
    for row in rows:
        shutil.copyfile(CAPTURES/row['file'],FACE/'after'/row['file'])
    (FACE/'after-host.log').write_text(last,encoding='utf8')
    (FACE/'review.html').write_text(PAGE.replace('/*FRAMES*/',json.dumps(rows,ensure_ascii=False)),encoding='utf8')
    return rows

PAGE="""<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>VCS · Opening scene facial animation comparison</title>
<style>
*{box-sizing:border-box}body{background:#10151a;color:#eff3f5;font:16px/1.65 "Segoe UI","Microsoft YaHei",sans-serif;margin:0}
main{max-width:1130px;margin:auto;padding:clamp(16px,4vw,56px)}
header,.row{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap}
small,#time{color:#71dbc5;letter-spacing:.12em;font-weight:650}h1{font-size:clamp(22px,4vw,34px);margin:8px 0}
nav{display:flex;gap:7px;flex-wrap:wrap;margin:22px 0 26px}
button{font:inherit;font-size:14px;cursor:pointer;border:1px solid #3b454b;padding:8px 14px;border-radius:6px;background:#1d262e;color:#d9e1e5}
button:hover{border-color:#71dbc5}button[aria-pressed=true]{background:#92ebd6;color:#081715}
h2{font-size:20px;margin:0}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:14px;margin:14px 0}
figure{margin:0;background:#202a31;border-radius:8px;overflow:hidden}
figcaption{padding:10px 16px;font-size:14px;display:flex;justify-content:space-between}figcaption span,p{color:#a7b6be}
.crop{position:relative;width:100%;aspect-ratio:1.22;overflow:hidden;background:black}
img{position:absolute;transform:translate(calc(-1 * var(--x)),calc(-1 * var(--y)));left:50%;top:50%;width:var(--width);height:auto}
.wide .crop{aspect-ratio:4/3}.wide img{width:100%;inset:0;transform:none}
p{font-size:14px}a{color:#89e4d0}
@media(max-width:620px){.grid{gap:6px}figcaption{font-size:12px;display:block;padding:6px}figcaption span{display:block}nav{gap:4px}button{padding:6px 9px}}
</style><main>
<header><div><small>VICE CITY STORIES / JERA1</small><h1>Opening scene facial animation comparison</h1></div>
<button id="zoom" aria-pressed="false">Show full frame</button></header>
<nav id="shots" aria-label="Dialogue timestamps"></nav>
<div class="row"><h2 id="title"></h2><strong id="time"></strong></div>
<div class="grid" id="frames">
<figure><figcaption>Before<span id="old"></span></figcaption><div class="crop"><img id="before" alt="Game frame before the fix"></div></figure>
<figure><figcaption>After<span id="new"></span></figcaption><div class="crop"><img id="after" alt="Game frame after the fix"></div></figure>
</div>
<p>These frames come from two full runs of the opening. Use the left and right arrow keys to change timestamps. Click a frame to toggle the full view. Dialogue and subtitles share a timeline. Frame numbers refer to 60 Hz samples. Capture times may differ slightly between runs.</p>
</main><script>
const data=/*FRAMES*/;
const get=id=>document.getElementById(id);
let selected=0;
function show(i){
 selected=(i+data.length)%data.length;
 const f=data[selected],g=get('frames');
 g.style.setProperty('--x',f.x/8+'%');g.style.setProperty('--y',f.y/6+'%');
 g.style.setProperty('--width',80000/f.width+'%');
 get('before').src='before/'+f.file;get('after').src='after/'+f.file;
 get('title').textContent=f.name+' · '+f.detail;get('time').textContent=(f.ms/1000).toFixed(1)+' s';
 for(const id of ['old','new'])get(id).textContent='Sample '+f[id];
 [...get('shots').children].forEach((e,j)=>e.setAttribute('aria-pressed',j===selected));
}
data.forEach((f,i)=>{let b=document.createElement('button');b.textContent=(f.ms/1000).toFixed(1)+'s　'+f.name;b.onclick=()=>show(i);get('shots').append(b)});
get('zoom').onclick=get('frames').onclick=()=>{
 const on=get('frames').classList.toggle('wide');get('zoom').textContent=on?'Show face':'Show full frame';get('zoom').setAttribute('aria-pressed',on);
};
document.addEventListener('keydown',e=>{if(e.key==='ArrowLeft')show(selected-1);if(e.key==='ArrowRight')show(selected+1)});
show(0);
</script></html>"""
if __name__=='__main__':
    rows=build()
    print("Saved",len(rows),"pairs to",FACE/"review.html")
