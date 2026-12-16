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
  let seq=3, ui=0;
  /* 界面偏好存在 localStorage 里，刷新 demo 页也能看到"保存"效果
   * （真机上这份值在 Flash 的配置记录里）。 */
  try{ui=parseInt(localStorage.getItem('demo.ui')||'0',10)||0;}catch(e){ui=0;}
  const chs=names.map(function(n,i){
    return {name:n,rpm:rpm[i],t:temp[i],own:own[i],row:row[i],al:al[i],
            src:0,asrc:(i%3===0?1:0),ctrl:(own[i]===1?1:0),
            manual:60,fs:45,kick:35,ct:BI_T.slice(),cd:BI_D[0].slice()};
  });
  function status(){
    const j={host:'toufu-0A3F',ip:'192.168.100.1',sn:'E6605823A1B2',
             model:'TOUFU FAN 10CH',name:'我的主机',fans:10,seq:seq,
             sok:1,led:1,msc:1,ipnet3:0,ui:ui,tb:352,tr:361,ch:[]};
    for(let i=0;i<10;i++){
      const c=chs[i];
      const duty=(c.own===1)?c.manual:(c.own===2?c.fs:c.cd[2]);
      j.ch.push({i:i,name:c.name,rpm:c.rpm,t:c.t,duty:duty,
        src:c.src,asrc:c.asrc,ctrl:c.ctrl,own:c.own,row:c.row,al:c.al,tl:0,ls:0,
        fs:c.fs,manual:c.manual,kick:c.kick,eg:100,per:2000,
        ct:c.ct.slice(),cd:c.cd.slice()});
    }
    return j;
  }
  function presets(){
    const bi=['Default','Silent','Balanced','Performance','Full speed'];
    const p=[];
    for(let i=0;i<10;i++){
      if(i<5) p.push({i:i,u:1,b:1,n:bi[i]});
      else    p.push({i:i,u:(i===5||i===7?1:0),b:0,n:(i===5?'夜间':(i===7?'夏天':'')),});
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
  window.fetch=async function(u,o){
    if(String(u).indexOf('/api/')<0) return {ok:true,status:200,json:async()=>({})};
    const body=(o&&o.body)?JSON.parse(o.body):{};
    if(String(u).indexOf('/api/status')>=0) return {ok:true,status:200,json:async()=>status()};
    if(String(u).indexOf('/api/presets')>=0) return {ok:true,status:200,json:async()=>presets()};
    if(String(u).indexOf('/api/history')>=0){
      const q=String(u).match(/[?&]i=(-?\d+)/);
      const idx=q?parseInt(q[1],10):0;
      return {ok:true,status:200,json:async()=>history(idx<0||idx>9?0:idx)};
    }
    if(String(u).indexOf('/api/save')>=0){
      const c=chs[body.ch];
      if(c){
        if(body.ctrl!==undefined)c.ctrl=body.ctrl;
        if(body.src!==undefined)c.src=body.src;
        if(Array.isArray(body.t))c.ct=body.t.slice();
        if(Array.isArray(body.d))c.cd=body.d.slice();
        if(body.name!==undefined)c.name=body.name;
        if(body.fs!==undefined)c.fs=body.fs;
        if(body.kick!==undefined)c.kick=body.kick;
        if(body.manual!==undefined)c.manual=body.manual;
        if(body.al!==undefined)c.al=body.al;
      }
      seq++;return {ok:true,status:200,json:async()=>({ok:true})};
    }
    if(String(u).indexOf('/api/control')>=0){
      if(body.cmd==='ui'){ ui=body.v|0; seq++;
        try{localStorage.setItem('demo.ui',String(ui));}catch(e){}
        return {ok:true,status:200,json:async()=>({ok:true})}; }
      if(body.cmd==='preset_load'&&typeof body.v==='number'){
        /* 全部通道一起换：曲线 / 控制方式 / 兜底 / 起转，和固件内置档位一致 */
        const v=(body.v>=0&&body.v<5)?body.v:0;
        for(const c of chs){
          c.ctrl=(v===4)?1:0; c.manual=(v===4)?100:50;
          c.fs=45; c.kick=35; c.own=(v===4)?1:3;
          c.ct=BI_T.slice(); c.cd=BI_D[v].slice();
        }
        seq++;
        return {ok:true,status:200,json:async()=>({ok:true,changed:false})};
      }
    }
    /* 其余 control / reboot / name / led / msc / ip / preset_* 一律简单应答 */
    return {ok:true,status:200,json:async()=>({ok:true,changed:false})};
  };
})();
'''

TAG = '''<div style="position:fixed;left:12px;bottom:12px;z-index:99;background:var(--panel);color:var(--ink2);
  border:1px solid var(--line);border-radius:5px;padding:6px 12px;font:11.5px/1.4 system-ui,sans-serif;
  box-shadow:0 4px 16px rgba(0,0,0,.10)">演示数据 · 未连接真实设备</div>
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
