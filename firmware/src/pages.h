// ============================================================ 页面
//
// 两个页面：
//   /      小白视图 —— 只关心「电脑醒着还是睡着」和「能不能叫醒」
//   /dev   开发者视图 —— 完整技术状态、发包阶段、事件日志
//
// 设计约束（很重要）：
//   ESP32 没有外网，页面必须完全自包含：不能引 CDN、不能用外部字体和图标。
//   动效一律用纯 CSS（transform/opacity 走合成层，ESP32 的 WiFi 带宽和
//   手机端性能都吃得消）。不要在这里加图片资源，flash 只有 4MB。

const char PAGE_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0b0e14">
<title>叫醒电脑</title>
<style>
  *,*::before,*::after{box-sizing:border-box}
  :root{
    --night:#0b0e14;
    --night-2:#121722;
    --day:#f4f6fb;
    --day-2:#e8eef9;
    --ink:#0f1522;
    --ink-soft:#5b6478;
    --on-night:#eef2fb;
    --on-night-soft:#8892a8;
    --accent:#5b8cff;
    --accent-2:#8fb0ff;
    --ok:#35c77a;
    --warn:#f0a83c;
    --bad:#ef5b5b;
    --t:.42s cubic-bezier(.22,1,.36,1);
  }
  html,body{height:100%}
  body{
    margin:0;
    font-family:system-ui,-apple-system,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif;
    background:var(--night);
    color:var(--on-night);
    -webkit-font-smoothing:antialiased;
    overflow-x:hidden;
    transition:background var(--t),color var(--t);
  }
  body.day{background:var(--day);color:var(--ink)}

  /* ---------- 背景：夜空 / 白昼 ---------- */
  .sky{position:fixed;inset:0;z-index:0;overflow:hidden;pointer-events:none}
  .stars{position:absolute;inset:0;opacity:1;transition:opacity var(--t)}
  body.day .stars{opacity:0}
  .star{position:absolute;width:2px;height:2px;border-radius:50%;background:#fff;
        animation:twinkle 3.4s ease-in-out infinite}
  @keyframes twinkle{0%,100%{opacity:.18}50%{opacity:.85}}
  .glow{position:absolute;left:50%;top:-28%;width:170vw;height:170vw;
        transform:translateX(-50%);
        background:radial-gradient(circle,rgba(91,140,255,.20),transparent 62%);
        opacity:1;transition:opacity var(--t),background var(--t)}
  body.day .glow{opacity:.9;
        background:radial-gradient(circle,rgba(255,196,88,.34),transparent 62%)}

  /* ---------- 布局 ---------- */
  .wrap{position:relative;z-index:1;min-height:100vh;min-height:100dvh;
        display:flex;flex-direction:column;align-items:center;
        padding:max(22px,env(safe-area-inset-top)) 20px 30px}

  /* ---------- 顶部：电脑状态 ---------- */
  .state{display:flex;align-items:center;gap:9px;font-size:15px;font-weight:600;
         letter-spacing:.2px;transition:color var(--t)}
  .pulse{width:9px;height:9px;border-radius:50%;background:var(--on-night-soft);
         position:relative;flex:none;transition:background var(--t)}
  .pulse::after{content:"";position:absolute;inset:-5px;border-radius:50%;
         border:2px solid currentColor;opacity:0}
  .state.up .pulse{background:var(--ok);box-shadow:0 0 0 4px rgba(53,199,122,.16)}
  .state.up .pulse::after{border-color:var(--ok);animation:ring 2.2s ease-out infinite}
  .state.sleep .pulse{background:#5a6b8c}
  @keyframes ring{0%{opacity:.55;transform:scale(.7)}100%{opacity:0;transform:scale(1.9)}}
  .state-sub{font-size:12.5px;color:var(--on-night-soft);margin-top:7px;
             text-align:center;transition:color var(--t);min-height:18px}
  body.day .state-sub{color:var(--ink-soft)}

  /* ---------- 主视觉：太阳 / 月亮 ---------- */
  .orb-stage{position:relative;width:min(62vw,238px);height:min(62vw,238px);
             margin:clamp(20px,6vh,46px) 0 clamp(16px,4vh,30px);
             display:grid;place-items:center}
  .orb{width:100%;height:100%;border-radius:50%;position:relative;
       background:radial-gradient(circle at 34% 30%,#5a6e9c,#2b3448 68%);
       box-shadow:0 0 0 1px rgba(255,255,255,.09) inset,
                  0 26px 70px rgba(0,0,0,.55),
                  0 0 52px rgba(120,160,255,.22);
       transition:background var(--t),box-shadow var(--t),transform var(--t)}
  body.day .orb{
       background:radial-gradient(circle at 34% 30%,#ffe08a,#ffb02e 66%);
       box-shadow:0 0 0 1px rgba(255,255,255,.5) inset,
                  0 22px 64px rgba(255,150,30,.34),
                  0 0 84px rgba(255,186,64,.5)}

  /* 月亮上的环形山，白天淡出 */
  .craters{position:absolute;inset:0;border-radius:50%;overflow:hidden;
           opacity:1;transition:opacity var(--t)}
  body.day .craters{opacity:0}
  .crater{position:absolute;border-radius:50%;
          background:rgba(255,255,255,.085);
          box-shadow:inset 0 -1px 3px rgba(0,0,0,.16),
                     inset 0 2px 3px rgba(255,255,255,.05)}

  /* 太阳光芒，夜里隐藏 */
  .rays{position:absolute;inset:-15%;opacity:0;transition:opacity var(--t);
        animation:spin 30s linear infinite}
  body.day .rays{opacity:.9}
  @keyframes spin{to{transform:rotate(360deg)}}
  /* 每条光芒从容器中心向外延伸：元素占上半部，旋转原点在它自己的底部
     （也就是容器中心），这样 12 条旋转出来才是均匀的放射状。
     早期写成 top:50% + height:46%，原点落到了容器下方，光芒全歪到一侧。 */
  .ray{position:absolute;left:50%;top:0;width:2px;height:50%;
       margin-left:-1px;transform-origin:50% 100%;
       background:linear-gradient(to top,rgba(255,196,88,0),rgba(255,208,110,.78));
       border-radius:2px}

  /* 睡眠时的 Z 字飘动（放右上角，避开月亮） */
  .zzz{position:absolute;right:2%;top:-2%;font-weight:700;color:#9fb4dd;
       opacity:0;transition:opacity var(--t);font-size:15px;line-height:1;
       pointer-events:none}
  .zzz span{display:block;animation:float 3.6s ease-in-out infinite}
  .zzz span:nth-child(2){font-size:19px;animation-delay:.45s;margin-left:12px}
  .zzz span:nth-child(3){font-size:24px;animation-delay:.9s;margin-left:26px}
  body.sleep .zzz{opacity:.9}
  body.day .zzz{opacity:0 !important}
  @keyframes float{0%,100%{transform:translateY(0);opacity:.4}50%{transform:translateY(-8px);opacity:1}}

  /* 唤醒时的光晕扩散 */
  .burst{position:absolute;inset:0;border-radius:50%;border:2px solid var(--ok);
         opacity:0;pointer-events:none}
  body.waking .burst{animation:burst 1.15s ease-out infinite}
  @keyframes burst{0%{opacity:.7;transform:scale(.86)}100%{opacity:0;transform:scale(1.42)}}

  /* ---------- 按钮 ---------- */
  .cta{position:relative;z-index:2;border:none;cursor:pointer;
       padding:19px 46px;border-radius:999px;font-size:17.5px;font-weight:700;
       letter-spacing:.4px;color:#fff;
       background:linear-gradient(160deg,var(--accent-2),var(--accent) 55%,#3d6ce0);
       box-shadow:0 14px 36px rgba(63,104,214,.44),inset 0 1px 0 rgba(255,255,255,.34);
       transition:transform .16s ease,box-shadow .16s ease,opacity .2s ease;
       -webkit-tap-highlight-color:transparent;min-width:186px}
  .cta:active{transform:scale(.965);box-shadow:0 7px 18px rgba(63,104,214,.42)}
  .cta:disabled{cursor:default;opacity:.55;transform:none;box-shadow:0 8px 20px rgba(63,104,214,.24)}
  .cta.waking{background:linear-gradient(160deg,#63dda0,#2fb96e 60%,#1f9a58);
              box-shadow:0 14px 36px rgba(45,168,104,.42)}

  /* 按钮上的进度条（发包时填充） */
  .cta .fill{position:absolute;inset:0;border-radius:999px;
             background:rgba(255,255,255,.24);transform-origin:left center;
             transform:scaleX(0);transition:transform .25s linear;z-index:-1}
  .cta > span{position:relative;z-index:1}

  .hint{margin-top:14px;font-size:12.5px;color:var(--on-night-soft);
        text-align:center;max-width:300px;line-height:1.6;min-height:20px;
        transition:color var(--t)}
  body.day .hint{color:var(--ink-soft)}

  /* ---------- 结果卡片 ---------- */
  .card{margin-top:clamp(18px,4vh,30px);width:100%;max-width:330px;
        display:flex;align-items:center;gap:13px;
        padding:15px 17px;border-radius:16px;
        background:rgba(255,255,255,.05);border:1px solid rgba(255,255,255,.09);
        transition:background var(--t),border-color var(--t),opacity var(--t)}
  body.day .card{background:#fff;border-color:#dbe4f4;
                 box-shadow:0 10px 30px rgba(31,58,110,.09)}
  .card .ico{width:38px;height:38px;border-radius:11px;flex:none;
             display:grid;place-items:center;font-size:18px}
  .card .txt{flex:1;min-width:0}
  .card .t{font-size:14px;font-weight:650;line-height:1.35}
  .card .s{font-size:12px;color:var(--on-night-soft);margin-top:3px;
           line-height:1.45;transition:color var(--t)}
  body.day .card .s{color:var(--ink-soft)}
  .card.ok .ico{background:rgba(53,199,122,.16);color:var(--ok)}
  .card.warn .ico{background:rgba(240,168,60,.16);color:var(--warn)}
  .card.bad .ico{background:rgba(239,91,91,.14);color:var(--bad)}
  .card.idle .ico{background:rgba(255,255,255,.07);color:var(--on-night-soft)}
  body.day .card.idle .ico{background:#eef2fa;color:#7b879c}

  /* ---------- 底部 ---------- */
  .foot{margin-top:auto;padding-top:26px;display:flex;align-items:center;gap:14px;
        font-size:11.5px;color:var(--on-night-soft);transition:color var(--t)}
  body.day .foot{color:var(--ink-soft)}
  .foot a{color:inherit;text-decoration:none;border-bottom:1px dotted currentColor;
          padding-bottom:1px}
  .srv{display:inline-flex;align-items:center;gap:5px}
  .srv i{width:5px;height:5px;border-radius:50%;background:var(--ok);
         animation:twinkle 2.6s ease-in-out infinite;font-style:normal}

  @media (prefers-reduced-motion:reduce){
    *{animation-duration:.001ms !important;animation-iteration-count:1 !important;
      transition-duration:.001ms !important}
  }
</style>
</head>
<body class="sleep">

<div class="sky">
  <div class="glow"></div>
  <div class="stars" id="stars"></div>
</div>

<div class="wrap">

  <div class="state" id="state">
    <span class="pulse"></span><span id="stateTxt">正在确认电脑状态…</span>
  </div>
  <div class="state-sub" id="stateSub">请稍候</div>

  <div class="orb-stage">
    <div class="rays" id="rays"></div>
    <div class="orb" id="orb">
      <div class="craters" id="craters"></div>
      <div class="burst"></div>
    </div>
    <div class="zzz"><span>z</span><span>z</span><span>z</span></div>
  </div>

  <button class="cta" id="btn" type="button">
    <span class="fill" id="fill"></span>
    <span id="btnTxt">叫醒电脑</span>
  </button>

  <div class="hint" id="hint">点一下，电脑就会醒来</div>

  <div class="card idle" id="card">
    <div class="ico" id="cardIco">·</div>
    <div class="txt">
      <div class="t" id="cardT">还没有试过</div>
      <div class="s" id="cardS">点上面的按钮试试看</div>
    </div>
  </div>

  <div class="foot">
    <span class="srv"><i></i><span id="remoteTxt">唤醒器在线</span></span>
    <a href="/dev">开发者视图 →</a>
  </div>
</div>

<script>
(function(){
  'use strict';

  var $ = function(id){ return document.getElementById(id); };
  var btn = $('btn'), btnTxt = $('btnTxt'), fill = $('fill');

  // 生成星空和太阳光芒（纯 DOM，无外部资源）
  (function build(){
    var stars = $('stars'), html = '';
    for (var i = 0; i < 46; i++){
      var x = Math.random()*100, y = Math.random()*100;
      var d = (Math.random()*3.4).toFixed(2);
      var s = Math.random() < .22 ? 3 : 2;
      html += '<i class="star" style="left:' + x.toFixed(2) + '%;top:' + y.toFixed(2) +
              '%;width:' + s + 'px;height:' + s + 'px;animation-delay:' + d + 's"></i>';
    }
    stars.innerHTML = html;

    var rays = $('rays'), rh = '';
    for (var r = 0; r < 12; r++){
      rh += '<i class="ray" style="transform:rotate(' + (r*30) + 'deg)"></i>';
    }
    rays.innerHTML = rh;

    var cr = $('craters'), ch = '';
    var pos = [[26,30,16],[58,22,11],[72,56,18],[36,66,13],[52,44,8],[20,58,7]];
    for (var c = 0; c < pos.length; c++){
      ch += '<i class="crater" style="left:' + pos[c][0] + '%;top:' + pos[c][1] +
            '%;width:' + pos[c][2] + '%;padding-bottom:' + pos[c][2] + '%"></i>';
    }
    cr.innerHTML = ch;
  })();

  var busy = false, fast = null, slow = null, lastPhase = '';

  function setBody(cls){ document.body.className = cls; }

  function txt(t){ btnTxt.textContent = t; }
  function setFill(p){ fill.style.transform = 'scaleX(' + Math.max(0,Math.min(1,p/100)) + ')'; }

  function wake(){
    if (busy) return;
    busy = true;
    btn.disabled = true;
    btn.classList.add('waking');
    txt('正在叫醒…');
    $('hint').textContent = '正在给电脑发唤醒信号';
    setFill(0);
    setCard('warn','…','正在发送唤醒信号','马上就好，请稍等');

    // 安全兜底：不管轮询有没有捕捉到 job，6 秒后必须解锁按钮。
    // 否则一旦发包在两次轮询之间就完成（一轮只要 1.3 秒），
    // busy 会永久为 true，按钮就再也点不动了。
    clearTimeout(unlockTimer);
    unlockTimer = setTimeout(function(){
      busy = false;
      btn.disabled = false;
      btn.classList.remove('waking');
      txt('叫醒电脑');
      if (!fast) pollFast();
    }, 6000);

    fetch('/wake', { method:'POST' })
      .then(function(r){ return r.json(); })
      .then(function(j){
        if (!j.ok) throw new Error('rejected');
        pollFast();
      })
      .catch(function(){
        clearTimeout(unlockTimer);
        busy = false;
        btn.classList.remove('waking');
        txt('再试一次');
        $('hint').textContent = '没连上唤醒器，检查手机和它在同一个 WiFi';
        setCard('bad','!','发送失败','唤醒器没有响应，请重试');
        setTimeout(function(){
          btn.disabled = false; txt('叫醒电脑');
        }, 1800);
      });
  }

  var unlockTimer = null;

  // 事件绑定必须在这里做。之前用 onclick="wake()" 写在 HTML 上，
  // 但 wake() 定义在 IIFE 内部，不是全局函数，点击时直接 ReferenceError，
  // 按钮完全没反应。这是踩过的真实 bug，别改回去。
  btn.addEventListener('click', wake);

  function setCard(kind, ico, title, sub){
    var card = $('card');
    card.className = 'card ' + kind;
    $('cardIco').textContent = ico;
    $('cardT').textContent = title;
    $('cardS').textContent = sub;
  }

  function tick(){
    fetch('/stats', { cache:'no-store' })
      .then(function(r){ return r.json(); })
      .then(render)
      .catch(function(){
        $('stateTxt').textContent = '连接不上唤醒器';
        $('stateSub').textContent = '确认手机连的是同一个 WiFi';
      });
  }

  function render(j){
    var job = j.job, last = j.last, on = j.online || {}, pr = j.probe || {};
    var waking = job.active;
    var sleeping = on.known && !on.up;
    var awake = on.known && on.up;

    // 底部状态：能远程唤醒就提示一下，这是新增的能力
    var mq = j.mqtt || {};
    var rt = document.getElementById('remoteTxt');
    if (rt) rt.textContent = mq.on ? '唤醒器在线 · 可远程唤醒' : '唤醒器在线 · 远程未连接';

    // ---- 背景：白天 / 夜晚 ----
    if (waking) setBody('waking night');
    else if (sleeping) setBody('sleep');
    else if (awake) setBody('day');
    else setBody('');

    // ---- 顶部一句话 ----
    // 注意 sleeping 只是「探测不到服务端口」，可能是睡眠、也可能关机/断网。
    // 文案写「叫不醒的电脑」，不说「睡着了」，避免把人往错的方向引。
    if (waking){
      $('stateTxt').textContent = '正在叫醒电脑…';
      $('stateSub').textContent = '已发出 ' + job.sent + ' / ' + job.total + ' 个信号';
    } else if (awake){
      $('stateTxt').textContent = '电脑是醒着的';
      $('stateSub').textContent = '已经在用了，不需要叫醒';
    } else if (sleeping){
      $('stateTxt').textContent = '电脑没有响应';
      $('stateSub').textContent = '可能正在睡觉 — 点按钮叫它起来';
    } else {
      $('stateTxt').textContent = '正在确认电脑状态…';
      $('stateSub').textContent = '请稍候';
    }

    // ---- 按钮 ----
    if (waking){
      btn.disabled = true;
      btn.classList.add('waking');
      txt('正在叫醒…');
      setFill(job.pct);
      $('hint').textContent = '已发出 ' + job.sent + ' / ' + job.total + ' 个信号';
    } else {
      // 发包结束：无论轮询是否捕捉到 active 态，都在这里解锁
      if (busy && !awake){
        busy = false;
        clearTimeout(unlockTimer);
      }
      btn.classList.remove('waking');
      setFill(0);
      // 电脑已经醒着时也要允许点击：用户可能就是想验证一下功能。
      // 之前这里把按钮 disable 了，等于把人锁在门外。
      txt('再叫一次');
      btn.disabled = false;
      if (awake){
        $('hint').textContent = '它已经醒着了，也可以再发一次试试';
      } else if (sleeping){
        $('hint').textContent = '点一下，电脑就会醒来';
      } else {
        $('hint').textContent = '点一下试试';
      }
    }

    // ---- 结果卡片 ----
    if (waking){
      // 发包中不覆盖卡片，避免闪烁
    } else if (last && last.has){
      if (awake && last.ok){
        setCard('ok','✓','已成功叫醒','电脑已经醒了' +
                (last.ago_s > 0 ? '（' + last.ago_s + ' 秒前下的指令）' : ''));
      } else if (pr.has && !pr.woke){
        setCard('warn','!','信号发完了，电脑还没醒',
                '可能要再等一会儿，或者电脑没接通电源');
      } else if (last.ok){
        setCard('ok','✓','信号已全部发出','共 ' + last.sent + ' 个，没有失败');
      } else {
        setCard('warn','!','有 ' + last.fail + ' 个信号没发出去',
                '网络可能不稳定，建议再试一次');
      }
    } else if (awake){
      setCard('ok','●','电脑醒着','一切正常，随时可以再叫它一次');
    } else if (sleeping){
      setCard('idle','·','还没有试过','点上面的按钮试试看');
    }

    // ---- 轮询节奏 ----
    var working = waking || pr.state === 'waiting';
    if (working && !fast) pollFast();
    if (!working && fast && !busy){ fastStop(); pollSlow(); }
  }

  function pollFast(){ if(!fast) fast = setInterval(tick, 400); tick(); }
  function fastStop(){ if(fast){ clearInterval(fast); fast = null; } }
  function pollSlow(){ if(!slow) slow = setInterval(tick, 3000); }

  tick();
  pollSlow();
})();
</script>
</body>
</html>
)HTML";

// ============================================================ 开发者页面
const char DEV_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0d1117">
<title>ESP32 唤醒器 · 开发者视图</title>
<style>
  *,*::before,*::after{box-sizing:border-box}
  :root{
    --bg:#0d1117;--panel:#141a23;--panel-2:#1a212c;--line:#232b38;
    --ink:#e6edf3;--ink-dim:#7d8798;--ink-faint:#4d5765;
    --acc:#4f8cff;--ok:#3fb950;--warn:#d29922;--bad:#f85149;
    --mono:ui-monospace,SFMono-Regular,Consolas,"Liberation Mono",monospace;
  }
  body{margin:0;background:var(--bg);color:var(--ink);
       font-family:system-ui,-apple-system,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif;
       font-size:13px;line-height:1.55;-webkit-font-smoothing:antialiased}
  .wrap{max-width:760px;margin:0 auto;padding:18px 16px 60px}

  header{display:flex;align-items:center;justify-content:space-between;gap:12px;
         padding-bottom:14px;border-bottom:1px solid var(--line);margin-bottom:18px;
         flex-wrap:wrap}
  h1{margin:0;font-size:15px;font-weight:650;letter-spacing:.2px;
     display:flex;align-items:center;gap:8px}
  h1 em{font-style:normal;font-size:10px;font-weight:700;letter-spacing:.7px;
        color:var(--acc);background:rgba(79,140,255,.13);padding:2px 6px;border-radius:4px}
  .nav{display:flex;gap:14px;font-size:12px}
  .nav a{color:var(--ink-dim);text-decoration:none;padding:3px 0;
         border-bottom:1px solid transparent;transition:.15s}
  .nav a:hover{color:var(--ink);border-bottom-color:var(--acc)}

  h2{font-size:10.5px;letter-spacing:1.1px;text-transform:uppercase;
     color:var(--ink-faint);margin:24px 0 9px;font-weight:700}
  h2:first-of-type{margin-top:0}

  .grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(168px,1fr));gap:9px}
  .cell{background:var(--panel);border:1px solid var(--line);border-radius:9px;
        padding:11px 13px}
  .cell .k{font-size:10.5px;letter-spacing:.5px;color:var(--ink-faint);
           text-transform:uppercase;font-weight:650}
  .cell .v{font-family:var(--mono);font-size:16px;margin-top:5px;
           font-variant-numeric:tabular-nums;word-break:break-all}
  .cell .v small{font-size:10.5px;color:var(--ink-dim);font-family:inherit;
                 margin-left:4px;font-weight:400}
  .v.ok{color:var(--ok)} .v.warn{color:var(--warn)} .v.bad{color:var(--bad)}
  .v.dim{color:var(--ink-dim)}

  /* 进度条 */
  .bar{height:5px;border-radius:3px;background:var(--panel-2);
       overflow:hidden;margin-top:8px;position:relative}
  .bar i{display:block;height:100%;width:100%;border-radius:3px;
         background:var(--acc);transform-origin:left center;
         transition:transform .25s linear;transform:scaleX(0)}
  .bar.ok i{background:var(--ok)}

  /* 阶段流水线 */
  .phases{display:flex;gap:6px;margin-top:10px;flex-wrap:wrap}
  .phase{flex:1;min-width:78px;background:var(--panel-2);border:1px solid var(--line);
         border-radius:7px;padding:7px 9px;font-size:11px;color:var(--ink-faint);
         transition:.2s;position:relative;overflow:hidden}
  .phase .n{font-family:var(--mono);font-size:10px;color:var(--ink-faint)}
  .phase.done{color:var(--ok);border-color:rgba(63,185,80,.34);
              background:rgba(63,185,80,.07)}
  .phase.done .n{color:var(--ok)}
  .phase.now{color:var(--acc);border-color:rgba(79,140,255,.5);
             background:rgba(79,140,255,.1)}
  .phase.now::after{content:"";position:absolute;left:0;bottom:0;height:2px;
             width:40%;background:var(--acc);animation:sweep 1.1s ease-in-out infinite}
  @keyframes sweep{0%{transform:translateX(-100%)}100%{transform:translateX(320%)}}

  /* 日志 */
  #log{background:#0a0e14;border:1px solid var(--line);border-radius:9px;
       padding:11px 13px;font-family:var(--mono);font-size:11px;line-height:1.78;
       max-height:300px;overflow-y:auto;white-space:pre-wrap;word-break:break-all;
       color:var(--ink-dim)}
  #log .ln{display:flex;gap:9px;padding:1px 0}
  #log .t{color:var(--ink-faint);flex:none;font-variant-numeric:tabular-nums;
          min-width:52px;text-align:right}
  #log .m{flex:1;min-width:0;color:var(--ink-dim)}
  #log .ok .m{color:var(--ok)}
  #log .warn .m{color:var(--warn)}
  #log .bad .m{color:var(--bad)}
  #log .acc .m{color:#7aa7ff}

  table{width:100%;border-collapse:collapse;font-size:12px}
  th,td{text-align:left;padding:7px 10px;border-bottom:1px solid var(--line)}
  th{font-size:10.5px;letter-spacing:.6px;text-transform:uppercase;
     color:var(--ink-faint);font-weight:700}
  td{font-family:var(--mono);font-size:11.5px}
  tr:last-child td{border-bottom:none}
  .tbl{background:var(--panel);border:1px solid var(--line);border-radius:9px;
       overflow:hidden}

  .btn{background:var(--acc);color:#fff;border:none;border-radius:7px;
       padding:8px 15px;font-size:12.5px;font-weight:600;cursor:pointer;
       transition:.15s;font-family:inherit}
  .btn:hover{filter:brightness(1.12)}
  .btn:active{transform:scale(.97)}
  .btn:disabled{opacity:.45;cursor:default;transform:none}
  .btn.ghost{background:var(--panel-2);border:1px solid var(--line);color:var(--ink-dim)}
  .row{display:flex;gap:9px;flex-wrap:wrap;align-items:center}

  .foot{margin-top:34px;padding-top:14px;border-top:1px solid var(--line);
        font-size:11px;color:var(--ink-faint);display:flex;
        justify-content:space-between;gap:12px;flex-wrap:wrap}
  .foot a{color:var(--ink-dim);text-decoration:none}
  .foot a:hover{color:var(--acc)}
</style>
</head>
<body>
<div class="wrap">

  <header>
    <h1>ESP32 唤醒器 <em>DEV</em> <span style="font-size:11px;color:#5a6473;font-weight:400" id="ver"></span></h1>
    <nav class="nav">
      <a href="/">← 简单视图</a>
      <a href="/log" target="_blank">原始日志</a>
      <a href="/stats" target="_blank">/stats JSON</a>
    </nav>
  </header>

  <h2>设备</h2>
  <div class="grid">
    <div class="cell"><div class="k">IP</div><div class="v dim" id="ip">-</div></div>
    <div class="cell"><div class="k">RSSI</div><div class="v" id="rssi">-</div></div>
    <div class="cell"><div class="k">Uptime</div><div class="v" id="up">-</div></div>
    <div class="cell"><div class="k">累计唤醒轮数</div><div class="v" id="count">-</div></div>
  </div>

  <h2>目标机</h2>
  <div class="grid">
    <div class="cell">
      <div class="k">在线状态 (ARP)</div>
      <div class="v" id="online">-</div>
      <div class="bar" id="onlineBar"><i></i></div>
    </div>
    <div class="cell"><div class="k">目标 IP</div><div class="v dim" id="tgt">-</div></div>
    <div class="cell"><div class="k">状态持续</div><div class="v dim" id="since">-</div></div>
    <div class="cell"><div class="k">探针结果</div><div class="v dim" id="probe">-</div></div>
    <div class="cell">
      <div class="k">远程通道 (MQTT)</div>
      <div class="v" id="mqtt">-</div>
      <div class="bar" id="mqttBar"><i></i></div>
    </div>
    <div class="cell">
      <div class="k">远程通道 (ntfy)</div>
      <div class="v" id="ntfy">-</div>
      <div class="bar" id="ntfyBar"><i></i></div>
    </div>
  </div>

  <h2>本轮唤醒任务</h2>
  <div class="cell">
    <div style="display:flex;justify-content:space-between;align-items:baseline;gap:10px">
      <div>
        <div class="k">发包进度</div>
        <div class="v" id="prog" style="font-size:15px">0 / 0<small>pkt</small></div>
      </div>
      <div style="text-align:right">
        <div class="k">失败</div>
        <div class="v" id="fail" style="font-size:15px">0</div>
      </div>
      <div style="text-align:right">
        <div class="k">来源</div>
        <div class="v dim" id="src" style="font-size:15px">-</div>
      </div>
    </div>
    <div class="bar" id="progBar"><i></i></div>
    <div class="phases" id="phases">
      <div class="phase" data-p="wifi-broadcast"><div>WiFi 广播</div><div class="n">16</div></div>
      <div class="phase" data-p="eth-broadcast"><div>有线广播</div><div class="n">16</div></div>
      <div class="phase" data-p="unicast"><div>单播</div><div class="n">16</div></div>
      <div class="phase" data-p="probe"><div>模式探测</div><div class="n">4</div></div>
    </div>
  </div>

  <h2>上一次结果</h2>
  <div class="tbl">
    <table>
      <tr><th style="width:34%">项目</th><th>值</th></tr>
      <tr><td>成功</td><td id="lastOk">-</td></tr>
      <tr><td>发出 / 总数</td><td id="lastSent">-</td></tr>
      <tr><td>失败</td><td id="lastFail">-</td></tr>
      <tr><td>触发来源</td><td id="lastSrc">-</td></tr>
      <tr><td>距今</td><td id="lastAgo">-</td></tr>
    </table>
  </div>

  <h2>操作</h2>
  <div class="row">
    <button class="btn" id="wakeBtn" type="button">触发一轮唤醒</button>
    <button class="btn ghost" id="reloadBtn" type="button">刷新页面</button>
  </div>

  <h2>设备端事件日志</h2>
  <div id="log">加载中…</div>

  <div class="foot">
    <span>ESP32-WROOM-32 · WoWLAN + WoL</span>
    <a href="/">← 返回简单视图</a>
  </div>
</div>

<script>
(function(){
  'use strict';
  var $ = function(id){ return document.getElementById(id); };
  var PHASES = ['wifi-broadcast','eth-broadcast','unicast','probe'];
  var SRC_CN = {web:'网页',serial:'串口',udp:'UDP',button:'按键',loop:'循环',delay:'延迟'};
  var timer = null, fast = null;

  function esc(s){
    return String(s).replace(/[<>&]/g, function(c){
      return {'<':'&lt;','>':'&gt;','&':'&amp;'}[c];
    });
  }

  function fmtUp(ms){
    var s = Math.floor(ms/1000);
    var h = Math.floor(s/3600), m = Math.floor(s%3600/60), x = s%60;
    if (h) return h + 'h' + (m<10?'0':'') + m + 'm';
    if (m) return m + 'm' + (x<10?'0':'') + x + 's';
    return x + 's';
  }

  function cls(el, base, state){
    el.className = base + ' ' + state;
  }

  function wake(){
    var b = $('wakeBtn');
    b.disabled = true;
    b.textContent = '发送中…';
    fetch('/wake', { method:'POST' })
      .then(function(r){ return r.json(); })
      .then(function(){ startFast(); })
      .catch(function(){
        b.textContent = '失败，重试';
        setTimeout(function(){ b.disabled=false; b.textContent='触发一轮唤醒'; }, 1600);
      });
  }

  function tick(){
    fetch('/stats', { cache:'no-store' })
      .then(function(r){ return r.json(); })
      .then(render)
      .catch(function(){
        $('ip').textContent = '离线';
        $('ip').className = 'v bad';
      });
  }

  function render(j){
    // 设备
    $('ip').textContent = j.ip || '-';
    if (j.version) document.getElementById('ver').textContent = 'v' + j.version;
    var r = j.rssi || 0;
    $('rssi').textContent = r + ' dBm';
    $('rssi').className = 'v ' + (r > -67 ? 'ok' : r > -75 ? 'warn' : 'bad');
    $('up').textContent = fmtUp(j.uptime || 0);
    $('count').textContent = j.count || 0;

    // 目标机
    // 判断依据是 TCP 应用层探测（445/135/139），**不是 ARP**。
    // 别改回 ARP：网卡的 ARP Offload 会在睡眠时代为应答，永远显示在线。
    var on = j.online || {};
    if (!on.known){
      $('online').textContent = '未知';
      $('online').className = 'v dim';
    } else if (on.up){
      $('online').textContent = 'ONLINE';
      $('online').className = 'v ok';
    } else {
      $('online').textContent = 'OFFLINE';
      $('online').className = 'v warn';
    }
    $('onlineBar').className = 'bar ' + (on.up ? 'ok' : '');
    $('onlineBar').firstElementChild.style.transform =
      'scaleX(' + (on.up ? 1 : 0) + ')';
    $('tgt').textContent = (on.ip && on.ip.length) ? on.ip : (j.target || '-');
    $('tgt').title = on.ip && on.ip.length ? '当前在线的那块网卡' : '配置的主 IP';
    $('since').textContent = on.known ? (on.since || 0) + 's' : '-';
    var pr = j.probe || {};
    // 显示命中的 TCP 端口，排查时能看出是靠哪个服务判断在线的
    $('probe').textContent = pr.has
      ? (pr.woke ? ('TCP ' + (on.port || '?')) : 'MISS')
      : (pr.state === 'waiting' ? '等待中' : '未触发');
    $('probe').className = 'v ' + (pr.has ? (pr.woke ? 'ok' : 'warn') : 'dim');

    // 远程通道（MQTT）：显示是否在线 + 收到过几条消息
    // 这是「从外面能不能叫醒」的直接指标
    var mq = j.mqtt || {};
    if (mq.on){
      $('mqtt').textContent = 'ONLINE · ' + (mq.msgs || 0) + ' msg';
      $('mqtt').className = 'v ok';
    } else {
      $('mqtt').textContent = 'OFFLINE';
      $('mqtt').className = 'v bad';
    }
    $('mqttBar').className = 'bar ' + (mq.on ? 'ok' : '');
    $('mqttBar').firstElementChild.style.transform =
      'scaleX(' + (mq.on ? 1 : 0) + ')';
    $('mqtt').title = '主题: ' + (mq.topic || '') + '\n最近消息: ' + (mq.last || '(无)');

    // ntfy 通道（给 iOS 快捷指令用，HTTP 轮询）
    var nf = j.ntfy || {};
    if (nf.on){
      $('ntfy').textContent = 'ONLINE · ' + (nf.wakes || 0) + ' wake';
      $('ntfy').className = 'v ok';
    } else {
      $('ntfy').textContent = (nf.fail || 0) > 0 ? ('ERR ' + (nf.err || '')) : 'OFFLINE';
      $('ntfy').className = 'v ' + ((nf.fail || 0) > 0 ? 'warn' : 'dim');
    }
    $('ntfyBar').className = 'bar ' + (nf.on ? 'ok' : '');
    $('ntfyBar').firstElementChild.style.transform =
      'scaleX(' + (nf.on ? 1 : 0) + ')';
    $('ntfy').title = '话题: ' + (nf.topic || '') +
                      '\n成功 ' + (nf.ok || 0) + ' 次 / 失败 ' + (nf.fail || 0) + ' 次';

    // 本轮任务
    var job = j.job || {};
    $('prog').innerHTML = (job.sent||0) + ' / ' + (job.total||0) + '<small>pkt</small>';
    cls($('fail'), 'v', job.fail > 0 ? 'bad' : 'dim');
    $('fail').textContent = job.fail || 0;
    $('src').textContent = SRC_CN[job.src] || job.src || '-';

    $('progBar').className = 'bar ' + (job.active ? '' : 'ok');
    $('progBar').firstElementChild.style.transform =
      'scaleX(' + ((job.pct||0)/100) + ')';

    // 阶段高亮
    var curIdx = PHASES.indexOf(job.phase);
    Array.prototype.forEach.call($('phases').children, function(el, i){
      el.className = 'phase';
      if (!job.active && job.phase === 'done'){ el.classList.add('done'); return; }
      if (curIdx < 0) return;
      if (i < curIdx) el.classList.add('done');
      else if (i === curIdx) el.classList.add('active');
      if (i === curIdx && job.active) el.classList.add('now');
    });

    // 上一次
    var last = j.last || {};
    if (last.has){
      $('lastOk').innerHTML = last.ok
        ? '<span style="color:var(--ok)">✓ 成功</span>'
        : '<span style="color:var(--warn)">有失败</span>';
    } else {
      $('lastOk').textContent = '还没有触发过';
    }
    $('lastSent').textContent = last.has ? (last.sent + ' / ' + last.total) : '-';
    $('lastFail').textContent = last.has ? (last.fail || 0) : '-';
    $('lastSrc').textContent = last.has ? (SRC_CN[last.src] || last.src) : '-';
    $('lastAgo').textContent = last.has ? ((last.ago_s||0) + ' 秒前') : '-';

    // 按钮
    var b = $('wakeBtn');
    if (job.active){ b.disabled = true; b.textContent = '发送中 ' + (job.pct||0) + '%'; }
    else { b.disabled = false; b.textContent = '触发一轮唤醒'; }

    // 日志
    if (j.log && j.log.length){
      var box = $('log');
      var atBottom = box.scrollHeight - box.scrollTop - box.clientHeight < 30;
      var out = '';
      for (var i = 0; i < j.log.length; i++){
        var line = j.log[i];
        var m = line.match(/^(\d+\.\d{3})\s+(.*)$/);
        var ts = m ? m[1] : '';
        var body = m ? m[2] : line;
        var c = '';
        if (/DONE .* ok|HIT|ONLINE|online$/.test(body)) c = 'ok';
        else if (/FAILED|MISS|aborted|OFFLINE|offline$/.test(body)) c = 'warn';
        else if (/^job|^http|^probe armed/.test(body)) c = 'acc';
        out += '<div class="ln' + (c ? ' ' + c : '') + '">' +
               '<span class="t">' + esc(ts) + '</span>' +
               '<span class="m">' + esc(body) + '</span></div>';
      }
      box.innerHTML = out;
      if (atBottom) box.scrollTop = box.scrollHeight;
    } else {
      $('log').textContent = '（还没有日志）';
    }

    // 轮询节奏
    var working = job.active || (pr.state === 'waiting');
    if (working && !fast) startFast();
    if (!working && fast){ stopFast(); }
  }

  function startFast(){ if(!fast) fast = setInterval(tick, 400); tick(); }
  function stopFast(){ if(fast){ clearInterval(fast); fast = null; } }

  // 同简单视图：不能用内联 onclick，wake() 在 IIFE 里不是全局函数
  $('wakeBtn').addEventListener('click', wake);
  $('reloadBtn').addEventListener('click', function(){ location.reload(); });

  tick();
  timer = setInterval(tick, 3000);
})();
</script>
</body>
</html>
)HTML";

// ============================================================ 配置页
// 纯表单，不依赖 JS 框架。字段值用 @@XXX@@ 占位符，由 C++ 侧替换。
const char CONFIG_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0d1117">
<title>ESP32 唤醒器 · 配置</title>
<style>
  *,*::before,*::after{box-sizing:border-box}
  :root{
    --bg:#0d1117;--panel:#151b24;--panel2:#1b222d;--line:#252d3a;
    --ink:#e6edf3;--dim:#8b94a5;--faint:#5a6473;
    --acc:#4f8cff;--ok:#3fb950;--warn:#d29922;--bad:#f85149;
    --mono:ui-monospace,SFMono-Regular,Consolas,monospace;
  }
  body{margin:0;background:var(--bg);color:var(--ink);
       font-family:system-ui,-apple-system,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif;
       font-size:14px;line-height:1.6;-webkit-font-smoothing:antialiased}
  .wrap{max-width:640px;margin:0 auto;padding:20px 16px 60px}

  header{display:flex;align-items:center;justify-content:space-between;
         gap:12px;padding-bottom:14px;border-bottom:1px solid var(--line);
         margin-bottom:22px;flex-wrap:wrap}
  h1{margin:0;font-size:16px;font-weight:650;display:flex;align-items:center;gap:8px}
  h1 em{font-style:normal;font-size:10px;font-weight:700;letter-spacing:.7px;
        color:var(--acc);background:rgba(79,140,255,.13);padding:2px 6px;border-radius:4px}
  nav{display:flex;gap:14px;font-size:12.5px}
  nav a{color:var(--dim);text-decoration:none;padding:3px 0;border-bottom:1px solid transparent}
  nav a:hover{color:var(--ink);border-bottom-color:var(--acc)}

  .banner{background:rgba(79,140,255,.1);border:1px solid rgba(79,140,255,.3);
          border-radius:9px;padding:12px 14px;margin-bottom:22px;font-size:12.5px;
          color:#9db8e8;line-height:1.6}
  .banner b{color:#cfe0ff}

  fieldset{border:none;padding:0;margin:0 0 26px}
  legend{font-size:11px;letter-spacing:1px;text-transform:uppercase;
         color:var(--faint);font-weight:700;margin-bottom:12px;padding:0}

  .field{margin-bottom:15px}
  .field label{display:block;font-size:12px;color:var(--dim);
               margin-bottom:5px;font-weight:600}
  .field .hint{font-size:11px;color:var(--faint);margin-top:4px;line-height:1.5}
  .field input[type=text],.field input[type=password],.field input[type=number]{
    width:100%;background:var(--panel2);border:1px solid var(--line);
    border-radius:7px;padding:9px 11px;color:var(--ink);font-size:13.5px;
    font-family:var(--mono);transition:border-color .15s}
  .field input:focus{outline:none;border-color:var(--acc);
                     box-shadow:0 0 0 3px rgba(79,140,255,.13)}
  .field input::placeholder{color:#4a5361}

  .row{display:grid;grid-template-columns:1fr 1fr;gap:12px}
  @media(max-width:520px){.row{grid-template-columns:1fr}}

  .switch{display:flex;align-items:center;gap:10px;margin-bottom:15px}
  .switch input{width:auto;margin:0}
  .switch label{margin:0;font-size:13px;color:var(--ink);cursor:pointer}

  .actions{display:flex;gap:10px;flex-wrap:wrap;margin-top:8px}
  button{border:none;border-radius:8px;padding:11px 22px;font-size:14px;
         font-weight:600;cursor:pointer;font-family:inherit;transition:.15s}
  .primary{background:linear-gradient(160deg,#5b8cff,#3d6ce0);color:#fff}
  .primary:hover{filter:brightness(1.1)}
  .danger{background:transparent;border:1px solid rgba(248,81,73,.4);
          color:#f85149}
  .danger:hover{background:rgba(248,81,73,.1)}

  .msg{border-radius:8px;padding:11px 14px;margin-bottom:18px;font-size:13px;display:none}
  .msg.err{display:block;background:rgba(248,81,73,.1);
           border:1px solid rgba(248,81,73,.35);color:#ff9b95}
  .msg.ok{display:block;background:rgba(63,185,80,.1);
          border:1px solid rgba(63,185,80,.35);color:#7ee787}

  .foot{margin-top:34px;padding-top:14px;border-top:1px solid var(--line);
        font-size:11.5px;color:var(--faint);display:flex;
        justify-content:space-between;gap:12px;flex-wrap:wrap}
  .foot a{color:var(--dim);text-decoration:none}
  .foot a:hover{color:var(--acc)}
  code{font-family:var(--mono);background:var(--panel2);padding:1px 5px;
       border-radius:3px;font-size:12px;color:#b8c8e0}

  /* 小按钮（扫描用） */
  button.mini{padding:8px 16px;font-size:12.5px;border-radius:7px;
              background:var(--panel2);border:1px solid var(--line);
              color:var(--dim);font-weight:600;white-space:nowrap}
  button.mini:hover{border-color:var(--acc);color:var(--ink)}
  button.mini:disabled{opacity:.5;cursor:default}

  /* 可选列表 */
  .picklist{margin-top:9px;border-radius:8px;overflow:hidden;display:none}
  .picklist.show{display:block;border:1px solid var(--line)}
  .picklist .item{display:flex;align-items:center;gap:10px;
                  padding:9px 12px;cursor:pointer;font-size:12.5px;
                  background:var(--panel);border-bottom:1px solid var(--line);
                  transition:background .12s}
  .picklist .item:last-child{border-bottom:none}
  .picklist .item:hover{background:var(--panel2)}
  .picklist .item .ico{flex:none;font-size:14px;width:18px;text-align:center}
  .picklist .item .main{flex:1;min-width:0}
  .picklist .item .name{color:var(--ink);font-family:var(--mono);
                        font-size:12.5px;overflow:hidden;text-overflow:ellipsis;
                        white-space:nowrap}
  .picklist .item .sub{color:var(--faint);font-size:11px;margin-top:1px;
                       font-family:var(--mono)}
  .picklist .item .tag{flex:none;font-size:10px;padding:1px 6px;border-radius:4px;
                       background:rgba(63,185,80,.15);color:#7ee787}
  .picklist .empty{padding:14px;text-align:center;color:var(--faint);font-size:12px}
</style>
</head>
<body>
<div class="wrap">

  <header>
    <h1>ESP32 唤醒器 <em>CONFIG</em> <span style="font-size:11px;color:#5a6473;font-weight:400">v@@VER@@</span></h1>
    <nav>
      <a href="/">← 控制台</a>
      <a href="/dev">开发者视图</a>
    </nav>
  </header>

  <div class="banner" id="banner">
    改完点<b>保存并重启</b>。配置存在芯片的 NVS 里，掉电不丢。
    <div style="margin-top:6px;font-size:11.5px;color:#6b7a94">
      配好网之后请用 ESP32 的实际 IP 访问本页 ——
      <code style="background:rgba(255,255,255,.06);padding:1px 5px;border-radius:3px">192.168.4.1</code>
      只在配网模式（能搜到 ESP32-Wake-Setup 热点）下有效。
    </div>
  </div>

  <div class="msg" id="msg"></div>

  <form method="POST" action="/config" id="f">

    <fieldset>
      <legend>WiFi</legend>
      <div class="field">
        <label for="ssid">WiFi 名称（SSID）</label>
        <div style="display:flex;gap:8px">
          <input type="text" id="ssid" name="ssid" value="@@SSID@@"
                 placeholder="你的 2.4G WiFi 名称" maxlength="32" required
                 style="flex:1">
          <button type="button" class="mini" onclick="scanWifi()">扫描</button>
        </div>
        <div class="hint">ESP32 只支持 2.4GHz。点「扫描」会列出周边 WiFi，选中自动填</div>
        <div id="wifiList" class="picklist"></div>
      </div>
      <div class="field">
        <label for="pass">WiFi 密码</label>
        <input type="password" id="pass" name="pass" value="@@PASS@@"
               placeholder="WiFi 密码" maxlength="64">
        <div class="hint">密码必须手填（没法自动获取）</div>
      </div>
    </fieldset>

    <fieldset>
      <legend>目标电脑</legend>

      <div class="field">
        <div style="display:flex;align-items:center;gap:8px;margin-bottom:8px">
          <label style="margin:0;flex:1">自动发现</label>
          <button type="button" class="mini" onclick="scanLan()" id="scanBtn">
            扫描局域网
          </button>
        </div>
        <div class="hint" style="margin-top:0">
          扫描会列出同网段所有在线设备，点一下自动填好 IP 和 MAC。
          <br>标「💻」的是探测到 Windows 端口的，最可能就是你的电脑。
        </div>
        <div id="lanList" class="picklist">
          <div class="empty">点上面的「扫描局域网」开始</div>
        </div>
      </div>

      <div class="row">
        <div class="field">
          <label for="tip">目标 IP</label>
          <input type="text" id="tip" name="tip" value="@@TIP@@"
                 placeholder="192.168.1.100" maxlength="15">
        </div>
        <div class="field">
          <label for="tipa">备用 IP（可选）</label>
          <input type="text" id="tipa" name="tipa" value="@@TIPA@@"
                 placeholder="192.168.1.101" maxlength="15">
        </div>
      </div>

      <div class="row">
        <div class="field">
          <label for="macw">WiFi 网卡 MAC</label>
          <input type="text" id="macw" name="macw" value="@@MACW@@"
                 placeholder="AA:BB:CC:DD:EE:FF" maxlength="17">
        </div>
        <div class="field">
          <label for="mace">有线网卡 MAC（可选）</label>
          <input type="text" id="mace" name="mace" value="@@MACE@@"
                 placeholder="AA:BB:CC:DD:EE:FF" maxlength="17">
        </div>
      </div>
      <div class="hint">
        两块网卡都会发魔术包，谁醒算谁的。
        只有一块网卡时，把同一个 MAC 填进两个框也可以。
      </div>
    </fieldset>

    <fieldset>
      <legend>远程通道 · MQTT（推送，最快）</legend>
      <div class="switch">
        <input type="checkbox" id="mqon" name="mqon" value="1" @@MQON@@>
        <label for="mqon">启用 MQTT</label>
      </div>
      <div class="field">
        <label for="mqhost">Broker 地址</label>
        <input type="text" id="mqhost" name="mqhost" value="@@MQHOST@@"
               placeholder="broker.emqx.io" maxlength="63">
      </div>
      <div class="row">
        <div class="field">
          <label for="mqport">端口</label>
          <input type="number" id="mqport" name="mqport" value="@@MQPORT@@"
                 min="1" max="65535">
        </div>
        <div class="field">
          <label for="mqtopic">主题</label>
          <input type="text" id="mqtopic" name="mqtopic" value="@@MQTOPIC@@"
                 placeholder="wake/你的随机串" maxlength="95">
        </div>
      </div>
      <div class="field">
        <label for="mqtoken">校验串（token）</label>
        <input type="text" id="mqtoken" name="mqtoken" value="@@MQTOKEN@@"
               placeholder="消息内容必须包含它" maxlength="63">
        <div class="hint">主题和 token 都要随机，两者共同构成访问控制</div>
      </div>
    </fieldset>

    <fieldset>
      <legend>远程通道 · ntfy（给 iOS 快捷指令）</legend>
      <div class="switch">
        <input type="checkbox" id="nfon" name="nfon" value="1" @@NFON@@>
        <label for="nfon">启用 ntfy</label>
      </div>
      <div class="row">
        <div class="field">
          <label for="nfhost">服务器</label>
          <input type="text" id="nfhost" name="nfhost" value="@@NFHOST@@"
                 placeholder="ntfy.sh" maxlength="63">
        </div>
        <div class="field">
          <label for="nftopic">话题</label>
          <input type="text" id="nftopic" name="nftopic" value="@@NFTOPIC@@"
                 placeholder="你的随机话题" maxlength="95">
        </div>
      </div>
      <div class="field">
        <label for="nftoken">校验串（token）</label>
        <input type="text" id="nftoken" name="nftoken" value="@@NFTOKEN@@"
               placeholder="消息内容必须包含它" maxlength="63">
      </div>
    </fieldset>

    <fieldset>
      <legend>高级</legend>
      <div class="row">
        <div class="field">
          <label for="udp">UDP 监听端口</label>
          <input type="number" id="udp" name="udp" value="@@UDP@@"
                 min="1" max="65535">
        </div>
        <div class="field">
          <label for="rep">每目标重复发几包</label>
          <input type="number" id="rep" name="rep" value="@@REP@@"
                 min="1" max="16">
        </div>
      </div>
      <div class="hint">发包数太少唤醒率低，太多拖慢响应。默认 4 就很好</div>
    </fieldset>

    <div class="actions">
      <button type="submit" class="primary">保存并重启</button>
      <button type="button" class="danger"
              onclick="if(confirm('确定清除所有配置？重启后需要重新配网。'))location.href='/config?reset=1'">
        恢复出厂设置
      </button>
    </div>
  </form>

  <div class="foot">
    <span>配置存在 NVS，固件重刷也不会丢</span>
    <a href="/">← 返回控制台</a>
  </div>
</div>

<script>
// 基本的前端校验，减少无效提交（后端还会再校验一次）
// ---- 扫描 WiFi：列出周边 SSID，点选自动填 ----
// 注意：ESP32 扫 WiFi 要切信道，实测 10 秒左右，期间会短暂断连。
// 这是硬件限制不是 bug，所以 UI 上加倒计时提示，别让用户以为卡死。
function scanWifi(){
  var box = document.getElementById('wifiList');
  box.className = 'picklist show';
  var sec = 0;
  box.innerHTML = '<div class="empty">扫描中… <span id="wsec">0</span> 秒' +
                  '<br><span style="font-size:11px">ESP32 扫 WiFi 约需 10 秒，期间可能短暂断连，请耐心等</span></div>';
  var t = setInterval(function(){
    sec++;
    var el = document.getElementById('wsec');
    if (el) el.textContent = sec;
  }, 1000);

  fetch('/api/scan-wifi').then(function(r){return r.json();}).then(function(j){
    clearInterval(t);
    if (!j.ssids || !j.ssids.length){
      box.innerHTML = '<div class="empty">没扫到 WiFi</div>';
      return;
    }
    var h = '';
    j.ssids.forEach(function(s){
      var cls = s.enc ? '🔒' : '📶';
      h += '<div class="item" onclick="pickSsid(this)" data-s="' + esc(s.s) + '">' +
           '<span class="ico">' + cls + '</span>' +
           '<span class="main"><span class="name">' + esc(s.s) + '</span>' +
           '<span class="sub">' + s.r + ' dBm · ch' + s.ch + '</span></span>' +
           (s.enc ? '<span class="tag">加密</span>' : '') +
           '</div>';
    });
    box.innerHTML = h;
  }).catch(function(){
    clearInterval(t);
    box.innerHTML = '<div class="empty">扫描失败（可能已断连），重试一次</div>';
  });
}

function pickSsid(el){
  document.getElementById('ssid').value = el.getAttribute('data-s');
  document.getElementById('wifiList').className = 'picklist';
  document.getElementById('pass').focus();
}

// ---- 扫描局域网：列出设备，点选自动填 IP + MAC ----
function scanLan(){
  var btn = document.getElementById('scanBtn');
  var box = document.getElementById('lanList');
  btn.disabled = true;
  btn.textContent = '扫描中…';
  box.className = 'picklist show';
  box.innerHTML = '<div class="empty">正在扫描网段，约 3-5 秒…</div>';

  fetch('/api/scan-lan').then(function(r){return r.json();}).then(function(j){
    btn.disabled = false;
    btn.textContent = '重新扫描';
    if (!j.devices || !j.devices.length){
      box.innerHTML = '<div class="empty">没发现设备。确认 ESP32 和目标机在同一网段</div>';
      return;
    }
    var h = '';
    j.devices.forEach(function(d){
      h += '<div class="item" onclick="pickDevice(this)" data-ip="' + d.ip +
           '" data-mac="' + d.mac + '">' +
           '<span class="ico">' + (d.win ? '💻' : '•') + '</span>' +
           '<span class="main"><span class="name">' + d.ip + '</span>' +
           '<span class="sub">' + d.mac + '</span></span>' +
           (d.win ? '<span class="tag">可能是电脑</span>' : '') +
           '</div>';
    });
    box.innerHTML = h;
  }).catch(function(){
    btn.disabled = false;
    btn.textContent = '扫描局域网';
    box.innerHTML = '<div class="empty">扫描失败，重试一次</div>';
  });
}

function pickDevice(el){
  var ip  = el.getAttribute('data-ip');
  var mac = el.getAttribute('data-mac');
  // 主 IP 空着就填主 IP，否则填备用
  var tip = document.getElementById('tip');
  var tipa = document.getElementById('tipa');
  if (!tip.value.trim()) tip.value = ip;
  else if (!tipa.value.trim() && tipa.value !== ip) tipa.value = ip;

  // 主 MAC 空着填主 MAC，否则填备用；满了就覆盖主
  var macw = document.getElementById('macw');
  var mace = document.getElementById('mace');
  if (!macw.value.trim() || macw.value.trim().toUpperCase() === mac.toUpperCase()) macw.value = mac;
  else if (!mace.value.trim()) mace.value = mac;
  else macw.value = mac;

  el.style.background = 'rgba(63,185,80,.15)';
  setTimeout(function(){ el.style.background = ''; }, 600);
}

function esc(s){
  return String(s).replace(/[<>&"]/g, function(c){
    return {'<':'&lt;','>':'&gt;','&':'&amp;','"':'&quot;'}[c];
  });
}

document.getElementById('f').addEventListener('submit', function(e){
  var msg = document.getElementById('msg');
  function fail(t){ e.preventDefault(); msg.className='msg err'; msg.textContent=t; return false; }

  var macRe = /^([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}$/;
  var ipRe  = /^(\d{1,3}\.){3}\d{1,3}$/;

  var macw = document.getElementById('macw').value.trim();
  var mace = document.getElementById('mace').value.trim();
  if (!document.getElementById('ssid').value.trim()) return fail('WiFi 名称不能为空');
  if (macw && !macRe.test(macw)) return fail('WiFi 网卡 MAC 格式不对，应该是 AA:BB:CC:DD:EE:FF');
  if (mace && !macRe.test(mace)) return fail('有线网卡 MAC 格式不对');

  var tip = document.getElementById('tip').value.trim();
  var tipa = document.getElementById('tipa').value.trim();
  if (tip && !ipRe.test(tip)) return fail('目标 IP 格式不对');
  if (tipa && !ipRe.test(tipa)) return fail('备用 IP 格式不对');

  if (document.getElementById('mqon').checked) {
    if (!document.getElementById('mqtopic').value.trim()) return fail('启用了 MQTT 但没填主题');
    if (!document.getElementById('mqtoken').value.trim()) return fail('启用了 MQTT 但没填校验串');
  }
  if (document.getElementById('nfon').checked) {
    if (!document.getElementById('nftopic').value.trim()) return fail('启用了 ntfy 但没填话题');
    if (!document.getElementById('nftoken').value.trim()) return fail('启用了 ntfy 但没填校验串');
  }
});
</script>
</body>
</html>
)HTML";

