#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""从 web-proto/firmware.html 生成 web-proto/demo.html（注入模拟数据，可本地直接打开）。

gen_page.py 只读 firmware.html；本脚本同样只读 firmware.html，
在主脚本最前面插入 fetch 拦截，把 /api/* 全部换成假数据，
另在左下角加一个“演示数据”角标（不进固件）。
改完源网页后两个生成命令各跑一次：
    python web-proto/gen_page.py     # 真正烧进固件的页面
    python web-proto/gen_demo.py     # 本地看效果的演示页
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'firmware.html')
DST = os.path.join(HERE, 'demo.html')

MOCK = r'''
/* ================= DEMO · 模拟数据 =================
 * 仅 demo.html 使用，拦截 fetch 返回假状态；firmware.html 里没有这段代码。
 * 数据形状与真机 /api/status 一致：tb/tr 为 0.1°C，无效为 -999。
 * 每个通道持有自己的一份配置，载入预设会真的改全部通道（和固件一致）。 */
(function(){
  const names=['CPU 进风','CPU 排风','显卡进风','前面板','顶部排风','硬盘位','','机箱底部','','冷排下'];
  const rpm =[1240,1180,0,960,1420,0,0,0,1330,1270];
  const temp=[352,349,355,351,360,348,346,353,358,350];
  const own =[0,3,3,1,2,3,3,3,3,3];   /* 0=PC 1=固定 2=失效兜底 3=自动曲线 */
  const row =[0,0,3,0,0,2,1,3,0,0];   /* 0=正常 1=丢转速 2=不报警 3=未接 */
  const al  =[1,1,1,1,1,0,1,1,1,1];   /* 5 号关了报警：丢转速只提示不报警 */
  const BI_T=[20,40,60,70,80,90,100];
  const BI_D=[[40,40,65,65,65,95,100],[20,25,40,50,65,85,100],
              [20,35,55,70,85,95,100],[20,50,70,85,95,100,100],
              [100,100,100,100,100,100,100]];
  const bi=['Default','Silent','Balanced','Performance','Full speed'];
  const upName=['','','','','','夜间','','夏天','',''];
  let seq=3, ui=0, devName='我的主机', led=1, msc=1, ipnet3=100, downUntil=0, lostBase=Date.now(), simOff=false;
  const pSaved={5:{ctrl:0,manual:50,fs:45,kick:35,t:BI_T.slice(),d:BI_D[1].slice()},
                7:{ctrl:0,manual:50,fs:45,kick:35,t:BI_T.slice(),d:BI_D[3].slice()}};
  try{ui=parseInt(localStorage.getItem('demo.ui')||'0',10)||0;}catch(e){ui=0;}
  const chs=names.map(function(n,i){
    return {name:n,rpm:rpm[i],t:temp[i],own:own[i],row:row[i],al:al[i],
            src:0,asrc:(i%3===0?1:0),ctrl:(own[i]===1?1:0),
            manual:60,fs:45,kick:35,ct:BI_T.slice(),cd:BI_D[0].slice()};
  });
  function status(){
    if(simOff||Date.now()<downUntil)return null;
    const j={host:'toufu-0A3F',ip:'192.168.'+ipnet3+'.1',sn:'E6605823A1B2',
             model:'TOUFU FAN 10CH',name:devName,fans:10,seq:seq,
             sok:1,led:led,msc:msc,ipnet3:ipnet3,ui:ui,tb:352,tr:361,ch:[]};
    const lostSec=Math.max(1,Math.floor((Date.now()-lostBase)/1000));
    for(let i=0;i<10;i++){
      const c=chs[i];
      const duty=(c.ctrl===1||c.own===1)?c.manual:(c.own===2?c.fs:c.cd[2]);
      j.ch.push({i:i,name:c.name,rpm:c.rpm,t:c.t,duty:duty,
        src:c.src,asrc:c.asrc,ctrl:c.ctrl,own:c.own,row:c.row,al:c.al,tl:0,
        ls:(c.row===1||c.row===2)?lostSec:0,
        fs:c.fs,manual:c.manual,kick:c.kick,eg:100,per:2000,
        ct:c.ct.slice(),cd:c.cd.slice()});
    }
    return j;
  }
  function presets(){
    const p=[];
    for(let i=0;i<10;i++){
      if(i<5) p.push({i:i,u:1,b:1,n:bi[i]});
      else    p.push({i:i,u:upName[i]?1:0,b:0,n:upName[i]});
    }
    return {p:p};
  }
  /* 60 分钟转速历史：180 点 × 20 s，仿真数据带缓慢漂移和小幅抖动，
   * 形状与 /api/history 一致（ms=每点毫秒，r=RPM，d=%，t=0.1℃）。 */
  function history(i){
    const c=chs[i]||chs[0];
    const n=180, ms=20000, r=[], d=[], t=[];
    const base=c.rpm||600;
    for(let k=0;k<n;k++){
      const ph=k/n*Math.PI*2;
      let v=base*(1+0.06*Math.sin(ph*1.7)+0.025*Math.sin(ph*7.3));
      v+=((k*37+i*11)%9-4)*base*0.004;          /* 确定性抖动，不用 Math.random */
      if(k>120&&k<134&&i%3!==0)v*=0.55;         /* 中间来一段掉速，看得出曲线在动 */
      if(c.row===3)v=0;
      r.push(Math.max(0,Math.round(v)));
      d.push(Math.round(Math.min(100,Math.max(0,(c.cd[2]||60)+8*Math.sin(ph*1.7)))));
      t.push(Math.round((c.t||350)+55*Math.sin(ph*1.7-0.6)));
    }
    return {ms:ms,n:n,r:r,d:d,t:t};
  }
  const J=x=>({ok:true,status:200,json:async()=>x,text:async()=>JSON.stringify(x)});
  const T=x=>({ok:true,status:200,text:async()=>x,json:async()=>({})});
  window.demoSimToggle=function(btn){simOff=!simOff;btn.textContent=simOff?'恢复连接':'模拟断线';};
  window.fetch=async function(u,o){
    const url=String(u);
    if(url.indexOf('/download')>=0)return T('demo fan data\n');
    if(url.indexOf('/api/tdiag')>=0){
      if(simOff||Date.now()<downUntil)return {ok:false,status:503,text:async()=>'offline',json:async()=>({})};
      if(url.indexOf('lang=en')>=0)return T(
        'Channel 0 (BRT onboard)\r\n'+
        '  Online: Yes\r\n'+
        '  Temperature: 35.1 °C\r\n'+
        '  Device present: Yes    CRC: Non-standard\r\n'+
        '  Raw 9 bytes: 33 02 4B 46 7F FF 0C 10 DE\r\n'+
        '  Status: OK\r\n\r\n'+
        'Channel 1 (RMT external)\r\n'+
        '  Online: Yes\r\n'+
        '  Temperature: 36.0 °C\r\n'+
        '  Device present: Yes    CRC: OK\r\n'+
        '  Raw 9 bytes: 41 02 4B 46 7F FF 0C 10 B8\r\n'+
        '  Status: OK\r\n\r\n');
      return T(
        '通道 0（BRT 板载）\r\n'+
        '  在线：是\r\n'+
        '  温度：35.1 ℃\r\n'+
        '  器件应答：有    CRC：非标准\r\n'+
        '  原始 9 字节：33 02 4B 46 7F FF 0C 10 DE\r\n'+
        '  状态：正常\r\n\r\n'+
        '通道 1（RMT 外接）\r\n'+
        '  在线：是\r\n'+
        '  温度：36.0 ℃\r\n'+
        '  器件应答：有    CRC：正确\r\n'+
        '  原始 9 字节：41 02 4B 46 7F FF 0C 10 B8\r\n'+
        '  状态：正常\r\n\r\n');
    }
    if(url.indexOf('/api/config')>=0){
      if(o&&o.method==='POST'){
        if(typeof o.body!=='string'||o.body.indexOf('TFC1:')!==0)return J({ok:false,changed:0,p:0});
        return J({ok:true,changed:0,p:0});
      }
      return T('TFC1:DEMO-EXPORT-DATA');
    }
    if(url.indexOf('/api/')<0) return J({});
    let body={};
    try{if(o&&o.body&&typeof o.body==='string')body=JSON.parse(o.body);}catch(e){}
    if(url.indexOf('/api/status')>=0){
      const st=status();
      if(!st)return {ok:false,status:503,json:async()=>({ok:false}),text:async()=>'rebooting'};
      return J(st);
    }
    if(url.indexOf('/api/presets')>=0) return J(presets());
    if(url.indexOf('/api/history')>=0){
      if(simOff||Date.now()<downUntil)return {ok:false,status:503,json:async()=>({ok:false}),text:async()=>'offline'};
      const q=url.match(/[?&]i=(-?\d+)/);
      const idx=q?parseInt(q[1],10):0;
      return J(history(idx<0||idx>9?0:idx));
    }
    if(url.indexOf('/api/save')>=0){
      const c=chs[body.ch];
      const seq0=seq;
      if(c){
        if(body.ctrl!==undefined)c.ctrl=body.ctrl;
        if(body.src!==undefined)c.src=body.src;
        if(Array.isArray(body.t))c.ct=body.t.slice();
        if(Array.isArray(body.d))c.cd=body.d.slice();
        if(body.name!==undefined)c.name=body.name;
        if(body.fs!==undefined)c.fs=body.fs;
        if(body.kick!==undefined)c.kick=body.kick;
        if(body.manual!==undefined)c.manual=body.manual;
        if(body.alarm!==undefined)c.al=body.alarm;
      }
      setTimeout(()=>{seq++;},250);
      return J({ok:true,seq:seq0});
    }
    if(url.indexOf('/api/control')>=0){
      if(body.cmd==='ui'){ ui=body.v|0; seq++;
        try{localStorage.setItem('demo.ui',String(ui));}catch(e){}
        return J({ok:true}); }
      if(body.cmd==='copy'){
        const s=chs[body.src];
        if(s&&Array.isArray(body.dst))for(const d of body.dst){
          const c=chs[d];if(!c)continue;
          if(body.mask&1){c.ct=s.ct.slice();c.cd=s.cd.slice();c.fs=s.fs;c.manual=s.manual;}
          if(body.mask&2)c.src=s.src;
          if(body.mask&4)c.al=s.al;
          if(body.mask&8)c.kick=s.kick;
        }
        setTimeout(()=>{seq++;},200);
        return J({ok:true,msg:'copied'});
      }
      if(body.cmd==='name'){devName=body.name||devName;return J({ok:true});}
      if(body.cmd==='led'){led=body.v?1:0;return J({ok:true});}
      if(body.cmd==='ip'){
        ipnet3=body.v|0;
        if(ipnet3===0)ipnet3=100;
        return J({ok:true,msg:'ip set, rebooting'});
      }
      if(body.cmd==='reboot'||body.cmd==='msc'){downUntil=Date.now()+3500;return J({ok:true});}
      if(body.cmd==='reset'){
        devName='TOUFU FAN 10CH';ui=0;ipnet3=100;downUntil=Date.now()+3500;
        try{localStorage.setItem('demo.ui','0');}catch(e){}
        return J({ok:true});
      }
      if(body.cmd==='preset_save'){
        const v=body.v|0;
        if(v>=5){upName[v]=String(body.name||'').slice(0,31);
          pSaved[v]={ctrl:chs[0].ctrl,manual:chs[0].manual,fs:chs[0].fs,kick:chs[0].kick,t:chs[0].ct.slice(),d:chs[0].cd.slice()};}
        return J({ok:true});
      }
      if(body.cmd==='preset_del'){const v=body.v|0;if(v>=5){upName[v]='';delete pSaved[v];}return J({ok:true});}
      if(body.cmd==='preset_load'&&typeof body.v==='number'){
        const idx=body.v|0;
        if(idx>=5&&!upName[idx])return J({ok:false});
        const cfg=idx<5?{ctrl:(idx===4)?1:0,manual:idx===4?100:50,fs:45,kick:35,t:BI_T,d:BI_D[idx]}:pSaved[idx];
        for(const c of chs){
          c.ctrl=cfg.ctrl; c.manual=cfg.manual; c.fs=cfg.fs; c.kick=cfg.kick;
          c.own=c.ctrl===1?1:3; c.ct=cfg.t.slice(); c.cd=cfg.d.slice();
        }
        seq++;
        return J({ok:true,changed:false});
      }
    }
    return J({ok:true,changed:false});
  };
})();
'''

TAG = '''<div style="position:fixed;left:12px;bottom:12px;z-index:99;background:var(--panel);color:var(--ink2);
  border:1px solid var(--line);border-radius:5px;padding:6px 12px;font:11.5px/1.4 system-ui,sans-serif;
  box-shadow:0 4px 16px rgba(0,0,0,.10)">演示数据 · 未连接真实设备<button onclick="window.demoSimToggle(this)" style="margin-left:10px;padding:2px 8px;border:1px solid var(--line);background:var(--panel2);color:var(--ink);border-radius:4px;cursor:pointer;font-size:11px">模拟断线</button></div>
'''


def main():
    src = open(SRC, 'r', encoding='utf-8').read()
    # 页面里有多个 <script>（头部有首帧定主题的那段），要注入的是最后一个主脚本
    idx = src.rfind('<script>')
    if idx < 0:
        raise SystemExit('firmware.html 里找不到 <script>')
    cut = idx + len('<script>')
    out = src[:cut] + MOCK + src[cut:]
    out = out.replace('</body>', TAG + '</body>', 1)
    with open(DST, 'w', encoding='utf-8', newline='') as f:
        f.write(out)
    print('generated %s from %s (%d B)' % (os.path.basename(DST), os.path.basename(SRC), len(out.encode('utf-8'))))


if __name__ == '__main__':
    main()
