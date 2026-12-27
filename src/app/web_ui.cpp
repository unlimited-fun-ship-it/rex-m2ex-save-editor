// /EHsc island - the browser UI lives here so it can be edited without touching
// the HTTP/API code in main.cpp. Everything between the raw string delimiters is
// served verbatim as the single-page app.
//
// The page is authored as plain HTML/CSS/JS (no external fonts, images, CDN or
// network requests) and baked into this raw string literal. It talks to the JSON
// API in WEB_API.md:
//   POST /api/report      {save_b64, data_dir?}                 -> JSON report
//   POST /api/apply-json  {save_b64, filename?, data_dir?, edits} -> edited bytes
// and degrades to the legacy /api/inspect + /api/apply endpoints (with an
// in-page "v2 pending" notice) while the v2 API is unavailable.
#include "web_ui.hpp"

namespace {

const char* kHtml = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="color-scheme" content="light">
<link rel="icon" href="data:,">
<title>Campaign Save Editor &mdash; The Chronicle Desk</title>
<style>
/* ============================================================
   THE CHRONICLE DESK &mdash; an offline parchment save-editor
   All styling is inline CSS: no external fonts, images or CDN.
   ============================================================ */
:root{
  --ink:#2a1c10; --ink-soft:#4a3418; --ink-dim:#6b4c1e;
  --parch-0:#fbf3df; --parch-1:#f4e7c8; --parch-2:#e9d6ac; --parch-3:#dcc18d;
  --gold:#c9a24d; --gold-hi:#ecd9a2; --gold-lo:#8a6d2f;
  --leather:#2c1c11; --leather-2:#1c110a; --leather-3:#3a2717;
  --oxblood:#6d1f1a; --oxblood-hi:#8c2c22;
  --forest:#3d5a31; --forest-hi:#5d7d48;
  --warning:#8a6410; --warning-bg:#f6e9bf;
  --serif: 'P052','Palatino Linotype','Book Antiqua',Palatino,'URW Palladio L',Georgia,'Times New Roman',serif;
  --display: 'MathJax_Fraktur','UnifrakturCook','UnifrakturMaguntia','Old English Text MT','Luminari',var(--serif);
  --chancery: 'Z003','URW Chancery L','Apple Chancery',var(--serif);
  --mono: 'DejaVu Sans Mono','Consolas','Liberation Mono',monospace;
}
*{box-sizing:border-box}
html{min-height:100%;background:#170e08}
body{
  margin:0; min-height:100vh; color:var(--ink);
  font-family:var(--serif); font-size:15px; line-height:1.45;
  background:
    radial-gradient(1500px 760px at 50% -12%, rgba(126,91,48,.55), rgba(0,0,0,0) 62%),
    radial-gradient(900px 500px at 8% 108%, rgba(90,60,30,.35), rgba(0,0,0,0) 60%),
    repeating-linear-gradient(92deg, rgba(255,255,255,.018) 0 1px, rgba(0,0,0,0) 1px 3px),
    linear-gradient(160deg,#3b2a1a 0%,#241810 55%,#170e08 100%);
  background-attachment:fixed;
}
a{color:var(--oxblood)}
::selection{background:rgba(201,162,77,.45)}

/* ---------- page frame ---------- */
.desk{max-width:1440px;margin:0 auto;padding:22px 26px 34px}
.masthead{
  position:relative;display:flex;align-items:center;gap:22px;
  padding:18px 24px;border:1px solid var(--gold-lo);border-radius:5px;
  background:
    radial-gradient(700px 160px at 12% -10%, rgba(201,162,77,.20), rgba(0,0,0,0) 65%),
    radial-gradient(500px 200px at 96% 130%, rgba(109,31,26,.35), rgba(0,0,0,0) 60%),
    linear-gradient(175deg,#3d2a18 0%,#281a10 52%,#1b110a 100%);
  box-shadow:
    0 0 0 1px #0c0704,
    0 0 0 4px rgba(201,162,77,.16),
    0 14px 34px rgba(0,0,0,.5),
    inset 0 1px 0 rgba(255,235,190,.14);
}
.masthead::after{content:"";position:absolute;inset:5px;border:1px solid rgba(201,162,77,.22);border-radius:3px;pointer-events:none}
.crest{
  position:relative;flex:0 0 auto;width:64px;height:64px;border-radius:50% 50% 47% 47%/56% 56% 44% 44%;
  background:
    radial-gradient(circle at 34% 28%, rgba(255,220,170,.35), rgba(0,0,0,0) 46%),
    radial-gradient(circle at 60% 78%, rgba(0,0,0,.42), rgba(0,0,0,0) 60%),
    linear-gradient(160deg,#8c2c22,#5a1712 62%,#3c0d0a);
  border:2px solid var(--gold);
  box-shadow:0 0 0 2px #120a05,0 0 0 4px rgba(201,162,77,.35),inset 0 0 12px rgba(0,0,0,.55),0 6px 14px rgba(0,0,0,.45);
}
.crest::before,.crest::after{content:"";position:absolute;left:50%;top:50%;background:linear-gradient(180deg,var(--gold-hi),var(--gold) 45%,#96732f);box-shadow:0 0 3px rgba(0,0,0,.5)}
.crest::before{width:7px;height:38px;transform:translate(-50%,-50%)}
.crest::after{width:26px;height:7px;transform:translate(-50%,-50%);top:43%}
.mast-titles{flex:1 1 auto;min-width:0}
.mast-titles h1{
  margin:0;font-family:var(--display);font-size:41px;line-height:1.02;letter-spacing:.045em;
  color:var(--gold-hi);text-shadow:0 2px 0 #120a05,0 4px 12px rgba(0,0,0,.55);
}
@supports ((-webkit-background-clip:text) or (background-clip:text)){
  .mast-titles h1{background:linear-gradient(180deg,#f8ecc4 0%,#e6cd8c 40%,#b9924a 70%,#eeddab 100%);
    -webkit-background-clip:text;background-clip:text;-webkit-text-fill-color:transparent;color:var(--gold-hi)}
}
.mast-titles .subtitle{
  margin:5px 0 0;font-family:var(--serif);font-size:12.5px;letter-spacing:.19em;text-transform:uppercase;
  color:#c9b283;white-space:nowrap;overflow:hidden;text-overflow:ellipsis
}
.mast-side{flex:0 0 auto;display:flex;flex-direction:column;align-items:flex-end;gap:8px}
.seal{
  display:inline-flex;align-items:center;gap:7px;padding:5px 12px;border-radius:3px;
  border:1px solid var(--gold-lo);background:rgba(10,6,3,.5);
  color:#d9c49a;font-size:11px;letter-spacing:.14em;text-transform:uppercase;white-space:nowrap;
}
.seal .dot{width:8px;height:8px;border-radius:50%;background:#8a8a8a;box-shadow:0 0 6px currentColor}
.seal.v2{border-color:#6f8f52;color:#d7e8bd}.seal.v2 .dot{background:#7fb35e}
.seal.v1{border-color:#b8860b;color:#f0d79a}.seal.v1 .dot{background:#d9a929}
.seal.pending{border-color:#9a6a12;color:#e8cf94}.seal.pending .dot{background:#c39a3a}
.seal.err{border-color:#a33a2a;color:#f0c4ba}.seal.err .dot{background:#c94b38}
.file-chip{
  max-width:330px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;
  font-size:12.5px;color:#e7d7ae;padding:4px 10px;border:1px dashed rgba(201,162,77,.5);border-radius:3px;
}
.file-chip b{color:#f6e8bf;font-weight:600}

/* ---------- banners ---------- */
.banners{display:flex;flex-direction:column;gap:8px;margin:14px 0 0}
.banner{
  display:flex;gap:11px;align-items:flex-start;padding:10px 14px;border-radius:3px;border:1px solid;
  font-size:14px;box-shadow:0 6px 16px rgba(0,0,0,.28);
  animation:banner-in .22s ease-out;
}
@keyframes banner-in{from{opacity:0;transform:translateY(-5px)}to{opacity:1;transform:none}}
.banner .b-glyph{font-size:15px;line-height:1.25;flex:0 0 auto;opacity:.9}
.banner .b-body{flex:1 1 auto;min-width:0}
.banner .b-title{font-weight:700;letter-spacing:.03em}
.banner .b-text{margin-top:2px;font-size:13.5px;opacity:.95;word-wrap:break-word}
.banner .b-close{
  flex:0 0 auto;border:0;background:none;color:inherit;font-size:17px;line-height:1;cursor:pointer;opacity:.7;padding:0 2px;
}
.banner .b-close:hover{opacity:1}
.banner.ok{background:linear-gradient(#eef6dd,#dceac3);border-color:#7d9a5a;color:#2e4417}
.banner.err{background:linear-gradient(#fae7e0,#f2d0c6);border-color:#a33a2a;color:#5c1d12}
.banner.warn{background:linear-gradient(#faf0d2,#f2e3b4);border-color:#b8860b;color:#5a430c}
.banner.info{background:linear-gradient(#eef1f4,#dde3ea);border-color:#7d8fa3;color:#22303e}
.banner.work{background:linear-gradient(#f6efdd,#eadfc2);border-color:#a8854a;color:#4a3418}

/* ---------- panels & parchment ---------- */
.panel{
  position:relative;margin:16px 0 0;padding:16px 20px 18px;border:1px solid #b99a63;border-radius:4px;
  background:
    radial-gradient(circle at 12% 6%, rgba(255,255,255,.55), rgba(0,0,0,0) 42%),
    radial-gradient(circle at 88% 96%, rgba(120,84,40,.16), rgba(0,0,0,0) 55%),
    radial-gradient(circle at 4% 80%, rgba(120,84,40,.10), rgba(0,0,0,0) 40%),
    repeating-linear-gradient(0deg, rgba(120,84,40,.035) 0 1px, rgba(0,0,0,0) 1px 3px),
    linear-gradient(158deg,var(--parch-0) 0%,var(--parch-1) 45%,var(--parch-2) 100%);
  box-shadow:
    inset 0 0 0 1px rgba(255,252,240,.55),
    inset 0 0 26px rgba(120,84,40,.14),
    0 10px 26px rgba(0,0,0,.38),
    0 0 0 1px rgba(60,38,12,.30);
}
.panel::before{
  content:"";position:absolute;inset:6px;border:1px solid rgba(138,109,47,.30);border-radius:2px;pointer-events:none;
}
.panel-title{
  display:flex;align-items:center;gap:14px;margin:0 0 14px;font-family:var(--serif);
  font-variant:small-caps;font-weight:600;font-size:20px;letter-spacing:.10em;color:#4a2f14;
  text-shadow:0 1px 0 rgba(255,250,232,.65);
}
.panel-title::before,.panel-title::after{
  content:"";height:1px;flex:1 1 auto;
  background:linear-gradient(90deg,rgba(138,109,47,0),rgba(138,109,47,.65) 25%,rgba(138,109,47,.65) 75%,rgba(138,109,47,0));
}
.panel-title .orn{color:var(--gold-lo);font-size:13px;transform:translateY(-1px)}
.subhead{
  display:flex;align-items:baseline;gap:10px;margin:4px 0 9px;
  font-variant:small-caps;letter-spacing:.07em;font-size:16px;font-weight:600;color:#563a19;
}
.subhead .hint{font-variant:normal;text-transform:none;letter-spacing:0;font-size:12px;color:var(--ink-dim);font-weight:400}
.subhead-row{display:flex;align-items:center;justify-content:space-between;gap:12px;margin:14px 0 6px}
.subhead-row h4{display:flex;align-items:center;gap:10px;margin:0;font-variant:small-caps;letter-spacing:.07em;font-size:15px;color:#563a19}
.subhead-row h4::after{content:"";height:1px;width:60px;background:linear-gradient(90deg,rgba(138,109,47,.6),rgba(138,109,47,0))}

/* ---------- load bar ---------- */
.load-row{display:grid;grid-template-columns:minmax(300px,1.3fr) minmax(300px,1.2fr);gap:18px;align-items:stretch}
.dropzone{
  position:relative;display:flex;align-items:center;gap:14px;padding:14px 16px;cursor:pointer;
  border:2px dashed rgba(138,109,47,.55);border-radius:4px;
  background:linear-gradient(160deg,rgba(255,250,235,.55),rgba(233,214,172,.32));
  transition:border-color .15s,background .15s,box-shadow .15s;
}
.dropzone:hover,.dropzone.dragover{border-color:var(--gold);background:linear-gradient(160deg,rgba(255,250,235,.85),rgba(236,217,162,.55));box-shadow:0 0 0 3px rgba(201,162,77,.18)}
.dropzone input[type=file]{position:absolute;inset:0;opacity:0;cursor:pointer;width:100%;height:100%}
.dz-icon{font-size:26px;color:var(--gold-lo);text-shadow:0 1px 0 #fff8e4;flex:0 0 auto}
.dz-text{display:flex;flex-direction:column;gap:2px;min-width:0}
.dz-text b{font-variant:small-caps;letter-spacing:.07em;font-size:17px;color:#4a2f14}
.dz-text small{font-size:12.5px;color:var(--ink-dim)}
.load-opts{display:flex;flex-direction:column;gap:8px;justify-content:center;min-width:0}
.load-opts .field span em{font-style:normal;font-size:11.5px;color:var(--ink-dim);letter-spacing:0;text-transform:none}
.load-note{font-size:12.5px;color:var(--ink-dim);min-height:18px}
.load-hint{font-size:12.5px;color:#6b4c1e;padding:6px 10px;border:1px dashed rgba(138,109,47,.45);border-radius:3px;background:rgba(184,134,11,.07)}
.load-hint.hidden{display:none}
.load-hint .mono{font-size:11.5px}
.load-left{display:flex;flex-direction:column;gap:10px;min-width:0}
.path-row{display:flex;gap:7px;align-items:center;flex-wrap:wrap}
.path-row input{flex:1 1 240px;min-width:0}
.data-state{margin-top:2px;padding:8px 11px;border:1px solid rgba(138,109,47,.4);border-radius:3px;background:rgba(255,250,235,.4)}
.data-state-title{font-variant:small-caps;letter-spacing:.07em;font-size:12px;color:#5a3d1c;margin-bottom:5px}
.data-state .chip.ok{color:#2e4417;border-color:#7d9a5a}
.data-state .chip.off{color:#8a7a5f;border-style:dashed}
.detected-list{list-style:none;margin:6px 0;padding:0;display:flex;flex-direction:column;gap:4px}
.detected-list li{display:flex;gap:8px;align-items:center;justify-content:space-between;font-family:var(--mono);font-size:11.5px;background:rgba(255,252,240,.55);border:1px solid rgba(138,109,47,.3);border-radius:3px;padding:4px 8px}
.detected-list li .dirpath{word-break:break-all}
.detected-notes{font-size:12px;color:#5a430c;margin:4px 0}
.check-notes-toggle{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:#5a430c;margin-left:10px}
.detected-notes li{margin:2px 0}
.convert-bar{display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin:6px 0 4px}
.format-badge{display:inline-flex;align-items:center;gap:6px;padding:4px 11px;border-radius:3px;border:1px solid var(--gold-lo);font-variant:small-caps;letter-spacing:.1em;font-size:12px;color:#4a3418;background:rgba(255,250,235,.5)}
.format-badge.v3{border-color:#6f8f52;color:#2e4417;background:rgba(125,154,90,.12)}
.format-badge.v2{border-color:#8a6d2f;color:#5a430c;background:rgba(184,134,11,.08)}
.mast-side .format-badge{background:rgba(10,6,3,.5);color:#e9d9a8;border-color:rgba(201,162,77,.55);
  font-size:11px;padding:3px 10px;letter-spacing:.12em}
.mast-side .format-badge.v3{color:#d7e8bd;border-color:#6f8f52;background:rgba(61,90,49,.28)}
.mast-side .format-badge.v2{color:#f0d79a;border-color:#b8860b;background:rgba(184,134,11,.16)}
.army-writ-grid{display:grid;grid-template-columns:minmax(0,1.2fr) minmax(0,1.8fr);gap:16px;align-items:start}
@media (max-width:1120px){.army-writ-grid{grid-template-columns:1fr}}
.load-actions{display:flex;gap:10px;align-items:center;flex-wrap:wrap}

/* ---------- tabs ---------- */
.tabbar{display:flex;gap:5px;flex-wrap:wrap;margin:20px 0 0;border-bottom:2px solid var(--gold-lo);padding:0 2px}
.tab{
  position:relative;border:1px solid var(--gold-lo);border-bottom:0;border-radius:6px 6px 0 0;
  padding:8px 16px 7px;cursor:pointer;font-family:var(--serif);font-size:14.5px;
  font-variant:small-caps;letter-spacing:.08em;color:#5a3d1c;
  background:linear-gradient(180deg,#efe1bd,#dfc99a 90%);
  box-shadow:inset 0 1px 0 rgba(255,252,238,.7),0 -2px 5px rgba(0,0,0,.10);
  transition:background .15s,color .15s,transform .1s;
  top:2px;
}
.tab:hover{background:linear-gradient(180deg,#f7edd2,#e8d5ab);color:#3f2a11}
.tab .num{font-family:var(--serif);font-size:10.5px;letter-spacing:.1em;color:var(--gold-lo);margin-right:5px}
.tab.active{
  background:linear-gradient(180deg,#fcf5e2,#f1e3c0 85%);color:#2f1e0b;font-weight:700;top:1px;
  box-shadow:inset 0 2px 0 var(--gold),0 2px 8px rgba(0,0,0,.18);
  border-color:#a8854a;
  padding-bottom:8px;
}
.tab .flagdot{display:inline-block;width:7px;height:7px;border-radius:50%;background:var(--oxblood-hi);margin-left:6px;vertical-align:1px;box-shadow:0 0 4px rgba(140,44,34,.7)}
.tab-page{display:none;padding-top:4px}
.tab-page.active{display:block;animation:page-in .18s ease-out}
@keyframes page-in{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:none}}

/* ---------- forms ---------- */
.field{display:flex;flex-direction:column;gap:4px;min-width:0}
.field>span{
  font-variant:small-caps;letter-spacing:.07em;font-size:12.5px;color:#5a3d1c;text-transform:none;
}
input,select,textarea{
  font-family:var(--serif);font-size:14px;color:#2b1d10;background:#fdf6e6;
  border:1px solid #b99a63;border-radius:3px;padding:5px 8px;
  box-shadow:inset 0 1px 3px rgba(90,60,20,.22),0 1px 0 rgba(255,252,238,.6);
  transition:border-color .12s,box-shadow .12s;
}
input:hover,select:hover{border-color:#a8854a}
input:focus,select:focus,textarea:focus{
  outline:none;border-color:var(--gold);box-shadow:0 0 0 2px rgba(201,162,77,.28),inset 0 1px 3px rgba(90,60,20,.18);
}
input:disabled,select:disabled{background:#efe4c8;color:#8a7a5f;cursor:not-allowed;box-shadow:none}
input[type=number]{font-variant-numeric:tabular-nums}
input.dirty,select.dirty{background:#fff2c9;border-color:#c08a1e;box-shadow:0 0 0 1px rgba(192,138,30,.45),inset 0 1px 3px rgba(90,60,20,.18)}
input[type=checkbox]{width:auto;accent-color:#8a6d2f;transform:translateY(1px)}
.checkline{display:flex;align-items:center;gap:8px;font-size:14px;padding-top:20px}
.formgrid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px;margin:4px 0 2px}
.formgrid.tight{grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:10px}
.search{min-width:230px;flex:0 0 auto}
.search input{width:100%}

/* ---------- buttons ---------- */
.btn{
  display:inline-flex;align-items:center;justify-content:center;gap:7px;
  font-family:var(--serif);font-variant:small-caps;letter-spacing:.08em;font-size:14.5px;
  padding:8px 17px;border-radius:3px;cursor:pointer;white-space:nowrap;
  color:#3a2410;border:1px solid #7a5a26;
  background:linear-gradient(180deg,#f2e2b1 0%,#e2c986 48%,#cbb069 100%);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.75),inset 0 -2px 0 rgba(120,84,40,.28),0 2px 5px rgba(0,0,0,.28);
  transition:filter .12s,transform .06s;
  text-shadow:0 1px 0 rgba(255,250,235,.5);
}
.btn:hover:not(:disabled){filter:brightness(1.05)}
.btn:active:not(:disabled){transform:translateY(1px)}
.btn:disabled{opacity:.55;cursor:not-allowed;filter:grayscale(.35)}
.btn.gold{
  color:#2c1a06;border-color:#7c5a1c;
  background:linear-gradient(180deg,#f6e6b4 0%,#e3c474 40%,#c9a24d 72%,#a8854a 100%);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.8),inset 0 -2px 0 rgba(110,76,25,.35),0 3px 8px rgba(0,0,0,.32);
  font-weight:700;
}
.btn.iron{
  color:#f0e2bd;border-color:#120a05;
  background:linear-gradient(180deg,#5b4028,#3a2717 55%,#241810);
  box-shadow:inset 0 1px 0 rgba(255,235,190,.18),0 2px 6px rgba(0,0,0,.38);
  text-shadow:0 1px 0 rgba(0,0,0,.55);
}
.btn.iron:hover:not(:disabled){filter:brightness(1.18)}
.btn.danger{color:#f4ded6;border-color:#3c0d0a;background:linear-gradient(180deg,#8c2c22,#6d1f1a 55%,#4a120e);text-shadow:0 1px 0 rgba(0,0,0,.5)}
.btn.tiny{font-size:12px;padding:4px 10px;letter-spacing:.05em}
.btn.ghost{
  background:transparent;border:1px solid rgba(138,109,47,.6);box-shadow:none;color:#5a3d1c;
  text-shadow:none;font-size:13px;padding:5px 11px;
}
.btn.ghost:hover:not(:disabled){background:rgba(201,162,77,.16)}
.iconbtn{
  border:1px solid rgba(109,31,26,.45);background:rgba(255,250,235,.6);color:#6d1f1a;
  border-radius:3px;cursor:pointer;font-size:13px;line-height:1;padding:3px 7px;
  font-family:var(--serif);transition:background .12s;
}
.iconbtn:hover{background:rgba(109,31,26,.14)}
.iconbtn.undo{color:#3d5a31;border-color:rgba(61,90,49,.45)}
.iconbtn.undo:hover{background:rgba(61,90,49,.14)}

/* ---------- tables ---------- */
.tablewrap{
  position:relative;overflow:auto;max-height:min(62vh,560px);
  border:1px solid #b99a63;border-radius:3px;background:#f8f0da;
  box-shadow:inset 0 1px 6px rgba(120,84,40,.14);
}
table{border-collapse:collapse;width:100%;font-size:13.5px}
thead th{
  position:sticky;top:0;z-index:2;
  background:linear-gradient(180deg,#54371b,#3a2410 60%,#2d1b0c);
  color:#ecd9a2;font-family:var(--serif);font-variant:small-caps;font-weight:600;
  letter-spacing:.07em;text-align:left;padding:8px 10px;white-space:nowrap;
  border-right:1px solid rgba(201,162,77,.22);border-bottom:2px solid #231407;
  cursor:pointer;user-select:none;
}
thead th:last-child{border-right:0}
thead th:hover{color:#fff4cc;background:linear-gradient(180deg,#654424,#432b13 60%,#35200e)}
thead th .arrow{display:inline-block;width:9px;margin-left:5px;font-size:9px;opacity:.85;transform:translateY(-1px)}
thead th.sorted{color:#fff6d4}
thead th.sorted-asc .arrow::after{content:"\25B2"}
thead th.sorted-desc .arrow::after{content:"\25BC"}
tbody td{padding:4px 10px;border-bottom:1px solid rgba(150,116,66,.24);vertical-align:middle}
tbody tr:nth-child(even){background:rgba(120,84,40,.055)}
tbody tr:hover{background:rgba(201,162,77,.15)}
tbody tr.selected{background:rgba(201,162,77,.30);box-shadow:inset 3px 0 0 var(--gold-lo)}
tbody tr.row-dirty{box-shadow:inset 3px 0 0 #c08a1e}
tbody tr.row-dirty.selected{box-shadow:inset 3px 0 0 #c08a1e,inset 0 0 0 1px rgba(192,138,30,.35)}
tbody tr.flag-error{background:rgba(140,35,24,.13)}
tbody tr.flag-error:hover{background:rgba(140,35,24,.19)}
tbody tr.flag-error td:first-child{box-shadow:inset 3px 0 0 #8c2c22}
tbody tr.flag-warning{background:rgba(184,134,11,.13)}
tbody tr.flag-warning:hover{background:rgba(184,134,11,.2)}
tbody tr.flag-warning td:first-child{box-shadow:inset 3px 0 0 #b8860b}
.flagmark{color:#8c2c22;font-size:11px;cursor:help}
tr.flag-warning .flagmark{color:#9a6a12}
td.num,th.num{text-align:right;font-variant-numeric:tabular-nums}
td.idx{color:#6b4c1e;width:1%;white-space:nowrap;font-variant-numeric:tabular-nums}
td .sub{display:block;font-size:11.5px;color:#7a6140;line-height:1.25}
.cell-input{width:96px}
.cell-input.narrow{width:70px}
.cell-select{max-width:190px;width:100%;font-size:13px;padding:3px 6px}
.tbl-toolbar{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin-bottom:10px}
.tbl-toolbar .count{font-size:12.5px;color:var(--ink-dim);margin-left:auto}
.empty-state{padding:26px 18px;text-align:center;color:#6b4c1e;font-style:italic;font-size:14px;background:rgba(255,252,240,.35);border:1px dashed rgba(138,109,47,.4);border-radius:3px}
.empty-state .big{display:block;font-size:26px;margin-bottom:6px;color:var(--gold-lo);font-style:normal}
.hint-note{font-size:12.5px;color:var(--ink-dim);margin:8px 0 0;font-style:italic}

/* ---------- badges / chips ---------- */
.badge{
  display:inline-block;font-family:var(--serif);font-variant:small-caps;font-size:11px;letter-spacing:.07em;
  padding:1px 8px;border-radius:9px;border:1px solid currentColor;background:rgba(255,255,255,.35);
  white-space:nowrap;line-height:1.5;
}
.badge.k-general{color:#7c1f18;background:rgba(140,44,34,.10)}
.badge.k-captain{color:#6b4520;background:rgba(107,69,32,.10)}
.badge.k-admiral{color:#1f3f63;background:rgba(31,63,99,.10)}
.badge.k-spy{color:#3a3a3a;background:rgba(58,58,58,.10)}
.badge.k-diplomat{color:#1c5f5a;background:rgba(28,95,90,.10)}
.badge.k-assassin{color:#4a0f0f;background:rgba(74,15,15,.12)}
.badge.k-priest{color:#5a2a74;background:rgba(90,42,116,.10)}
.badge.k-inquisitor{color:#43205e;background:rgba(67,32,94,.10)}
.badge.k-merchant{color:#7a5a12;background:rgba(122,90,18,.12)}
.badge.k-princess{color:#8c2a55;background:rgba(140,42,85,.10)}
.badge.k-witch{color:#2f4f2d;background:rgba(47,79,45,.12)}
.badge.k-heretic{color:#5a4a12;background:rgba(90,74,18,.12)}
.badge.k-unknown{color:#6b6152;background:rgba(107,97,82,.10)}
.badge.inferred{opacity:.75}
.badge.type-castle{color:#5a3b73;background:rgba(90,59,115,.10)}
.badge.type-town{color:#6b4520;background:rgba(107,69,32,.10)}
.badge.type-city{color:#7c1f18;background:rgba(140,44,34,.10)}
.badge.type-village{color:#3d5a31;background:rgba(61,90,49,.10)}
.badge.pending{color:#8a7a5f;border-style:dashed;background:transparent}
.badge.k-named_character{color:#5a2a12;background:rgba(140,80,34,.10)}
.field>span.field-note{display:block;margin-top:2px;font-size:11px;color:#8a7452;font-style:italic;
  letter-spacing:0;text-transform:none;font-variant:normal;font-weight:400}
.badge.dirty{color:#8a5c0a;border-color:#c08a1e;background:#fff2c9}
.chips{display:flex;flex-wrap:wrap;gap:5px;align-items:center}
.chip{
  display:inline-block;font-size:11.5px;padding:1px 8px;border-radius:3px;
  background:rgba(60,38,12,.10);border:1px solid rgba(138,109,47,.4);color:#4a3418;
}
.sev{display:inline-block;font-variant:small-caps;letter-spacing:.08em;font-size:11px;padding:1px 8px;border-radius:3px;border:1px solid}
.sev.error{color:#f4ded6;background:#8c2c22;border-color:#5c1d12}
.sev.warning{color:#4a3418;background:#e6c465;border-color:#8a6410}
.sev.note{color:#4a3418;background:#e8d9b0;border-color:#b08a3c}

/* ---------- overview ---------- */
.statgrid{display:grid;grid-template-columns:repeat(auto-fit,minmax(128px,1fr));gap:10px;margin-bottom:16px}
.stat{
  padding:11px 12px 9px;text-align:center;border:1px solid #c2a56b;border-radius:3px;
  background:linear-gradient(165deg,rgba(255,252,242,.7),rgba(240,226,190,.55));
  box-shadow:inset 0 1px 0 rgba(255,255,255,.6),0 2px 6px rgba(90,60,20,.12);
}
.stat .label{display:block;font-variant:small-caps;letter-spacing:.10em;font-size:11.5px;color:#6b4c1e}
.stat .value{display:block;font-size:23px;line-height:1.15;color:#3a2410;font-variant-numeric:tabular-nums;margin-top:2px}
.stat .value.small{font-size:17px}
.stat .foot{display:block;font-size:11px;color:#8a7452;margin-top:2px}
.ov-cols{display:grid;grid-template-columns:minmax(0,1.25fr) minmax(0,1fr);gap:22px;align-items:start}
.guide-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:14px}
.guide-step{position:relative;padding:12px 14px 12px 50px;border:1px solid #c2a56b;border-radius:3px;background:rgba(255,252,242,.45)}
.guide-step .guide-num{
  position:absolute;left:12px;top:11px;width:27px;height:27px;display:grid;place-items:center;
  border-radius:50%;border:1px solid var(--gold-lo);color:#6b4c1e;font-size:12px;font-variant:small-caps;letter-spacing:.03em;
  background:radial-gradient(circle at 35% 30%,#fdf6e4,#e7d3a6);
}
.guide-step h4{margin:0 0 4px;font-variant:small-caps;letter-spacing:.06em;font-size:15px;color:#4a2f14}
.guide-step p{margin:0;font-size:13px;color:#4a3418}
.meta-list{display:grid;grid-template-columns:auto 1fr;gap:3px 14px;font-size:13.5px}
.meta-list dt{color:#6b4c1e;font-variant:small-caps;letter-spacing:.05em;white-space:nowrap}
.meta-list dd{margin:0;color:#2b1d10;word-break:break-word;font-variant-numeric:tabular-nums}
.meta-list dd .file{font-family:var(--mono);font-size:12px}
.notice{margin-top:10px;padding:9px 13px;border:1px dashed #b8860b;background:rgba(184,134,11,.08);font-size:13.5px;color:#5a430c;border-radius:3px}
.notice.error{border-color:#a33a2a;background:rgba(163,58,42,.08);color:#5c1d12}
.notice.ok{border-color:#7d9a5a;background:rgba(125,154,90,.10);color:#2e4417}
.notice.info{border-color:#7d8fa3;background:rgba(125,143,163,.10);color:#22303e}
.integrity{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:10px}
.int-card{border:1px solid #c2a56b;border-radius:3px;padding:10px 13px;background:rgba(255,252,242,.5)}
.int-card h5{margin:0 0 6px;font-variant:small-caps;letter-spacing:.07em;font-size:13.5px;color:#563a19}
.int-card p{margin:0;font-size:12.5px;color:#4a3418}
.int-card .mono{font-family:var(--mono);font-size:11.5px;color:#6b4c1e;overflow-wrap:anywhere}
.warn-list{margin:6px 0 0;padding:0 0 0 0;list-style:none}
.warn-list li{padding:6px 10px;border-left:3px solid var(--warning);background:rgba(184,134,11,.09);margin:5px 0;font-size:13.5px}
.more-works-list{list-style:none;margin:10px 0 0;padding:0;display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:7px 16px}
.more-works-list li{font-size:13px;line-height:1.45;color:var(--ink-dim);padding:5px 0;border-bottom:1px dotted rgba(138,109,47,.25)}
.more-works-list li a{font-weight:600;color:var(--oxblood);text-decoration:none;border-bottom:1px solid rgba(128,64,40,.3)}
.more-works-list li a:hover{color:var(--gold-lo);border-bottom-color:var(--gold-lo)}
.more-works-all{margin-top:12px;font-size:12.5px}
.more-works-all a{font-weight:600}

/* ---------- split / detail ---------- */
.split{display:grid;grid-template-columns:minmax(0,1.6fr) minmax(330px,1fr);gap:18px;align-items:start}
.detail{
  border:1px solid #b99a63;border-radius:4px;padding:14px 16px 16px;
  background:
    radial-gradient(circle at 90% 4%, rgba(255,255,255,.5), rgba(0,0,0,0) 50%),
    linear-gradient(160deg,#f9f1dd,#efdfb9);
  box-shadow:inset 0 0 0 1px rgba(255,252,240,.6),0 4px 14px rgba(0,0,0,.18);
  max-height:min(72vh,700px);overflow:auto;
}
.detail-head{display:flex;align-items:flex-start;justify-content:space-between;gap:10px;margin-bottom:10px;flex-wrap:wrap}
.detail-head h3{margin:0;font-family:var(--serif);font-variant:small-caps;letter-spacing:.06em;font-size:19px;color:#3f2a11}
.detail .field{margin-bottom:9px}
.detail .field>span{font-size:12px}
.minitable-wrap{border:1px solid #c2a56b;border-radius:3px;max-height:230px;overflow:auto;background:#fbf5e6}
.minitable{width:100%;font-size:13px}
.minitable thead th{padding:6px 8px;font-size:12px;border-bottom:1px solid #231407}
.minitable tbody td{padding:3px 8px}
.minitable input{width:64px;padding:3px 5px;font-size:13px}
.minitable td:last-child,.minitable th:last-child{white-space:nowrap;text-align:right}
.minitable td:nth-child(2) input{width:58px}
.minitable input.wide{width:100%}
.minitable tr.removed{opacity:.55}
.minitable tr.removed td{text-decoration:line-through}
.minitable tr.added{background:rgba(61,90,49,.08)}
.addrow{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-top:8px;padding:7px 9px;border:1px dashed rgba(138,109,47,.5);border-radius:3px;background:rgba(255,250,235,.4)}
.addrow input{width:88px}
.addrow input.grow{flex:1 1 120px;width:auto;min-width:90px}
#unit-add-name{flex:1 1 220px;min-width:170px}
.addrow .lbl{font-variant:small-caps;font-size:12px;letter-spacing:.06em;color:#6b4c1e}
.pending{padding:9px 12px;border:1px dashed #a8854a;background:rgba(184,134,11,.07);color:#6b4c1e;font-size:12.5px;border-radius:3px;margin:6px 0}

/* ---------- checks ---------- */
.check-summary{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;margin:12px 0}
.check-summary .stat .value{font-size:21px}
.src-note{font-size:12.5px;color:var(--ink-dim);font-style:italic;margin:2px 0 10px}
.check-table td{vertical-align:top}
.check-table .msg{max-width:420px}
.check-table .code{font-family:var(--mono);font-size:11.5px;color:#6b4c1e}
.check-actions{display:flex;gap:5px;flex-wrap:wrap}
.check-empty{padding:20px;text-align:center;border:1px dashed #7d9a5a;background:rgba(125,154,90,.08);color:#2e4417;border-radius:3px;font-size:14px}

/* ---------- script / foreign / diplomacy / messages views ---------- */
.script-view{
  max-height:min(64vh,620px);overflow:auto;border:1px solid #b99a63;border-radius:3px;
  background:#241710;color:#e8d8ac;font-family:var(--mono);font-size:12px;line-height:1.55;
  padding:7px 0;box-shadow:inset 0 1px 6px rgba(0,0,0,.4);
}
.script-line{display:flex;gap:10px;padding:0 12px;white-space:pre-wrap;word-break:break-word}
.script-line:hover{background:rgba(201,162,77,.10)}
.script-ln{flex:0 0 46px;text-align:right;color:#8a7a5f;user-select:none;font-variant-numeric:tabular-nums}
.script-text{flex:1 1 auto;min-width:0;white-space:pre-wrap;word-break:break-word}
.script-view mark{background:rgba(201,162,77,.78);color:#1c110a;border-radius:2px;padding:0 1px}
.script-line.script-target{background:rgba(201,162,77,.22);box-shadow:inset 3px 0 0 var(--gold)}
.script-line.script-target .script-ln{color:#ecd9a2}
.script-empty-view{padding:22px 16px;text-align:center;color:#c9b283;font-family:var(--serif);font-style:italic}
.script-jump{display:inline-flex;align-items:center;gap:6px}
.script-jump input{width:88px}
.msg-text{max-width:460px;white-space:pre-wrap;word-break:break-word}
.diplo-cell{max-width:340px}
.diplo-cell .chips{gap:3px}
.check-filter{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:#5a430c}
.check-filter select{font-size:12.5px;padding:3px 6px}
.check-filter-label{font-variant:small-caps;letter-spacing:.07em;font-size:12.5px;color:#5a3d1c;display:flex;flex-direction:column;gap:4px}

/* ---------- export ---------- */
.export-grid{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1.2fr);gap:22px;align-items:start}
.edit-summary{display:flex;flex-direction:column;gap:6px;font-size:13.5px}
.edit-summary .line{display:flex;justify-content:space-between;gap:12px;padding:5px 0;border-bottom:1px dotted rgba(138,109,47,.35)}
.edit-summary .line b{font-variant-numeric:tabular-nums}
.edit-summary .line .zero{color:#8a7a5f}
details.payload{margin-top:12px;border:1px solid #b99a63;border-radius:3px;background:rgba(255,250,235,.4)}
details.payload summary{cursor:pointer;padding:8px 12px;font-variant:small-caps;letter-spacing:.06em;color:#4a2f14;font-size:13.5px;user-select:none}
details.payload summary:hover{background:rgba(201,162,77,.12)}
details.payload pre{
  margin:0;padding:12px;max-height:330px;overflow:auto;
  background:#241710;color:#e8d8ac;font-family:var(--mono);font-size:12px;line-height:1.45;
  border-top:1px solid var(--gold-lo);border-radius:0 0 3px 3px;white-space:pre-wrap;word-break:break-word;
}
.apply-bar{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin-top:14px;padding-top:14px;border-top:1px solid rgba(138,109,47,.35)}
.apply-status{font-size:13.5px;color:#4a3418;flex:1 1 220px}
.apply-status.working{font-style:italic}
.apply-status.ok{color:#2e4417}
.apply-status.err{color:#8c2c22}
.spinner{
  display:inline-block;width:11px;height:11px;border:2px solid rgba(138,109,47,.35);border-top-color:#8a6d2f;
  border-radius:50%;animation:spin .8s linear infinite;vertical-align:-1px;margin-right:6px;
}
@keyframes spin{to{transform:rotate(360deg)}}
.target-note{font-size:12px;color:var(--ink-dim);margin-top:4px}
.colophon{
  margin:22px 0 0;padding:12px 4px 0;text-align:center;color:#a68f63;font-size:12px;letter-spacing:.12em;
  border-top:1px solid rgba(201,162,77,.22);font-variant:small-caps;
}
.colophon .orn{color:var(--gold);margin:0 10px}
.hidden{display:none!important}
.mono{font-family:var(--mono)}
.ellipsis{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:320px}
.nowrap{white-space:nowrap}
.center{text-align:center}
.right{text-align:right}
.dim{color:var(--ink-dim)}
.small{font-size:12px}
.tab-alert{display:inline-block;min-width:16px;padding:0 5px;border-radius:8px;background:#8c2c22;color:#fff;font-size:10px;text-align:center;margin-left:5px;vertical-align:1px}

/* ---------- responsive ---------- */
@media (max-width:1120px){
  .split{grid-template-columns:1fr}
  .detail{max-height:none}
  .ov-cols{grid-template-columns:1fr}
  .load-row{grid-template-columns:1fr}
  .export-grid{grid-template-columns:1fr}
}
@media (max-width:760px){
  .desk{padding:14px 12px 26px}
  .masthead{flex-wrap:wrap;gap:14px}
  .mast-titles h1{font-size:31px}
  .mast-side{flex-direction:row;align-items:center;flex-wrap:wrap}
  .mast-titles .subtitle{white-space:normal}
}
</style>
</head>
<body>
<div class="desk">

  <header class="masthead">
    <div class="crest" aria-hidden="true"></div>
    <div class="mast-titles">
      <h1>Campaign Save Editor</h1>
      <p class="subtitle">The Chronicle Desk &middot; an offline atelier for Mediaeval campaign saves</p>
    </div>
    <div class="mast-side">
      <span class="format-badge hidden" id="format-badge">V?</span>
      <span class="seal" id="api-badge"><span class="dot"></span><span id="api-badge-text">awaiting a chronicle</span></span>
      <span class="file-chip hidden" id="file-chip"></span>
      <button class="btn gold" id="apply-top" disabled title="Stage your edits, then press here to write the chronicle">Apply &amp; Download</button>
    </div>
  </header>

  <div class="banners" id="banners" role="status" aria-live="polite"></div>

  <section class="panel" id="loadbar">
    <div class="load-row">
      <div class="load-left">
        <label class="dropzone" id="dropzone">
          <input type="file" id="file" accept=".sav,application/octet-stream">
          <span class="dz-icon">&#9670;</span>
          <span class="dz-text">
            <b>Lay a chronicle upon the desk</b>
            <small>Choose a <span class="mono">.sav</span> save file, or drag one here. The game need not be running.</small>
          </span>
        </label>
        <label class="field"><span>Or open a local save by path <em>(server-local path &mdash; the desk can auto-detect the game data folders beside it)</em></span>
          <span class="path-row">
            <input type="text" id="save-path" spellcheck="false" placeholder="e.g. C:\Games\Medieval II Total War\saves\Quicksave.sav">
            <button class="btn iron tiny" id="open-path">Open path</button>
            <button class="btn ghost tiny" id="detect-data">Detect data folders</button>
          </span>
        </label>
        <div class="load-hint hidden" id="path-hint"></div>
      </div>
      <div class="load-opts">
        <label class="field"><span>Game data directory <em>(optional override &mdash; resolves trait, ancillary, building, unit and faction names)</em></span>
          <input type="text" id="data-dir" spellcheck="false" placeholder="e.g. C:\Games\Medieval II Total War\data"></label>
        <div class="load-actions">
          <button class="btn ghost" id="reparse" disabled>Re-read chronicle</button>
          <span class="load-note" id="load-note">No save loaded. Edits are staged in this page until you press Apply.</span>
        </div>
        <div class="data-state hidden" id="data-state">
          <div class="data-state-title">Resolved name tables</div>
          <div class="chips" id="data-table-flags"></div>
        </div>
        <div class="load-hint hidden" id="detected-block">
          <div class="detected-head"><b id="detected-title">Detected game data folders</b> <span class="dim small">ordered overlay &mdash; first wins</span></div>
          <ul class="detected-list" id="detected-dirs"></ul>
          <ul class="detected-notes" id="detected-notes"></ul>
          <div class="load-actions">
            <button class="btn tiny" id="apply-overlay" disabled>Apply as data overlay</button>
            <span class="small dim" id="detect-status"></span>
          </div>
        </div>
        <div class="load-hint hidden" id="datadir-hint"></div>
        <div class="load-hint hidden" id="path-note">Uploaded saves cannot auto-detect paths &mdash; use the data-directory override above, or open the save by its local path.</div>
      </div>
    </div>
  </section>

  <nav class="tabbar hidden" id="tabbar">
    <button class="tab active" data-tab="overview"><span class="num">I</span>Overview</button>
    <button class="tab" data-tab="factions"><span class="num">II</span>Realm</button>
    <button class="tab" data-tab="settlements"><span class="num">III</span>Settlements</button>
    <button class="tab" data-tab="characters"><span class="num">IV</span>Characters</button>
    <button class="tab" data-tab="armies"><span class="num">V</span>Armies</button>
    <button class="tab" data-tab="foreign"><span class="num">VI</span>Foreign armies</button>
    <button class="tab" data-tab="agents"><span class="num">VII</span>Agents</button>
    <button class="tab" data-tab="checks"><span class="num">VIII</span>Problems<span class="tab-alert hidden" id="tab-check-alert"></span></button>
    <button class="tab" data-tab="diplomacy"><span class="num">IX</span>Diplomacy</button>
    <button class="tab" data-tab="messages"><span class="num">X</span>Messages</button>
    <button class="tab" data-tab="script"><span class="num">XI</span>Script</button>
    <button class="tab" data-tab="export"><span class="num">XII</span>Export</button>
  </nav>

  <!-- ======================= OVERVIEW ======================= -->
  <section class="tab-page active" id="page-overview">
    <section class="panel" id="welcome-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> A Word to the Chronicler <span class="orn">&#9670;</span></h2>
      <div class="guide-grid">
        <div class="guide-step"><span class="guide-num">I</span><h4>Load a chronicle</h4>
          <p>Choose or drag a <span class="mono">.sav</span> onto the desk. The save is read in your browser and posted to the local editor server &mdash; the game stays closed.</p></div>
        <div class="guide-step"><span class="guide-num">II</span><h4>Stage your edits</h4>
          <p>Change treasuries, characters, settlements, traits and buildings. Nothing is written until you seal the chronicle; staged values glow in gold.</p></div>
        <div class="guide-step"><span class="guide-num">III</span><h4>Consult the Inquisition</h4>
          <p>The <b>Problems</b> tab (the Inquisition&rsquo;s findings) lists every check the server runs &mdash; hosts standing upon foreign settlements, stranded characters, owner/list mismatches, walls, ancillaries, traits and data hashes &mdash; with filters and jumps to the affected records.</p></div>
        <div class="guide-step"><span class="guide-num">IV</span><h4>Seal &amp; download</h4>
          <p>The editor reassembles the save, refreshes its checksum and offers the edited <span class="mono">.sav</span> for download. Always keep the original as a backup.</p></div>
      </div>
    </section>
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Chronicle Overview <span class="orn">&#9670;</span></h2>
      <div class="statgrid" id="ov-stats"></div>
      <div class="ov-cols">
        <div>
          <h3 class="subhead">The Reckoning <span class="hint">staged edits are written only when you apply</span></h3>
          <div class="formgrid" id="date-form">
            <label class="field"><span>Turn number</span><input type="number" min="0" max="1000000" id="turn"></label>
            <label class="field"><span>Year</span><input type="number" step="0.5" id="world-year"><span class="field-note" id="year-note"></span></label>
            <label class="field"><span>Season</span>
              <select id="world-season">
                <option value="0">Summer</option><option value="1">Winter</option>
                <option value="2">Spring</option><option value="3">Autumn</option>
              </select></label>
            <label class="field"><span>Turns per year</span><input type="number" min="1" max="32" id="turns-per-year" title="Structural edit: the save stores a season sequence that follows this value"></label>
          </div>
          <div id="campaign-notice" class="notice hidden"></div>
        </div>
        <div>
          <h3 class="subhead">The Save Container</h3>
          <dl class="meta-list" id="meta"></dl>
        </div>
      </div>
    </section>
    <section class="panel" id="integrity-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Integrity &amp; Checksum <span class="orn">&#9670;</span></h2>
      <div class="integrity" id="integrity"></div>
    </section>
    <section class="panel hidden" id="warnings-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Parser Warnings <span class="orn">&#9670;</span></h2>
      <ul class="warn-list" id="warnings-list"></ul>
    </section>
    <section class="panel" id="update-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Editor Updates <span class="orn">&#9670;</span></h2>
      <p class="hint-note">Current version <span class="mono" id="update-version">checking&hellip;</span>. The editor is offline by default; it contacts GitHub Releases only when you ask it to check or update, or when the startup check below is enabled. A manual update downloads the platform binary and verifies the release&rsquo;s SHA256SUMS before replacing or staging it. On Windows a running editor cannot be replaced in place, so the verified file is left beside it as <span class="mono">.new.exe</span>.</p>
      <label class="checkline"><input type="checkbox" id="update-startup-check"> <span>Check for updates on startup and notify me <em>(saved in editor config; applies at the next start)</em></span></label>
      <div class="load-actions">
        <button class="btn iron" id="update-check" type="button">Check for updates</button>
        <button class="btn gold hidden" id="update-now" type="button">Update now</button>
        <span class="apply-status" id="update-status"></span>
      </div>
      <div class="notice hidden" id="update-notice"></div>
    </section>
    <section class="panel" id="more-works-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> More from this Author <span class="orn">&#9670;</span></h2>
      <p class="hint-note">Other unofficial REX/M2EX tools and guides. These are separate projects by the same author; this list is hardcoded and makes no network request.</p>
      <ul class="more-works-list">
        <li><a href="https://github.com/unlimited-fun-ship-it/m2tw-build-tool" target="_blank" rel="noopener noreferrer">m2tw-build-tool</a> &mdash; build pipeline, launcher and Build Manager GUI for REX/M2EX.</li>
        <li><a href="https://github.com/unlimited-fun-ship-it/rex-m2ex-menu-campaign-battle-ui-editor" target="_blank" rel="noopener noreferrer">rex-m2ex-menu-campaign-battle-ui-editor</a> &mdash; menu, campaign and battle UI editor.</li>
        <li><a href="https://github.com/unlimited-fun-ship-it/rex-m2ex-testing-hub" target="_blank" rel="noopener noreferrer">rex-m2ex-testing-hub</a> &mdash; testing framework, build matrix and evidence forms.</li>
        <li><a href="https://github.com/unlimited-fun-ship-it/totalwar-script-converter" target="_blank" rel="noopener noreferrer">totalwar-script-converter</a> &mdash; classic Total War/REX campaign scripts to Squirrel.</li>
        <li><a href="https://github.com/unlimited-fun-ship-it/rex-squirrel-guide" target="_blank" rel="noopener noreferrer">rex-squirrel-guide</a> &mdash; Squirrel/Quirrel scripting guide for the REX community patch.</li>
        <li><a href="https://github.com/unlimited-fun-ship-it/squirrel-api-documentation" target="_blank" rel="noopener noreferrer">squirrel-api-documentation</a> &mdash; Squirrel/Quirrel API documentation parser.</li>
      </ul>
      <p class="more-works-all"><a href="https://github.com/unlimited-fun-ship-it?tab=repositories" target="_blank" rel="noopener noreferrer">See all my public projects &rarr;</a></p>
    </section>
  </section>

  <!-- ======================= FACTIONS ======================= -->
  <section class="tab-page" id="page-factions">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> The Realm &mdash; Factions <span class="orn">&#9670;</span></h2>
      <div class="tbl-toolbar">
        <label class="search field"><span>Search factions</span><input type="search" id="faction-search" placeholder="name, index or status&hellip;" spellcheck="false"></label>
        <span class="count" id="faction-count"></span>
      </div>
      <div class="tablewrap">
        <table data-table="factions" id="faction-table">
          <thead><tr>
            <th data-key="index" data-num="1">#<span class="arrow"></span></th>
            <th data-key="name">Faction<span class="arrow"></span></th>
            <th data-key="type" data-num="1">Type<span class="arrow"></span></th>
            <th data-key="gold" data-num="1">Treasury <span class="dim small">(denari)</span><span class="arrow"></span></th>
            <th data-key="status" data-num="1">Status<span class="arrow"></span></th>
            <th data-key="chars" data-num="1">Characters<span class="arrow"></span></th>
            <th data-key="armies" data-num="1">Armies<span class="arrow"></span></th>
            <th data-key="settlements" data-num="1">Settlements<span class="arrow"></span></th>
          </tr></thead>
          <tbody></tbody>
        </table>
      </div>
      <p class="hint-note" id="factions-hint">Gold and faction status are fixed-width patches the game reads directly. Faction names are resolved from the game&rsquo;s data files when a v2 report with a data directory is available.</p>
    </section>
  </section>

  <!-- ======================= SETTLEMENTS ======================= -->
  <section class="tab-page" id="page-settlements">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Settlements &amp; Strongholds <span class="orn">&#9670;</span></h2>
      <div class="split">
        <div>
          <div class="tbl-toolbar">
            <label class="search field"><span>Search settlements</span><input type="search" id="settle-search" placeholder="name, region or owner&hellip;" spellcheck="false"></label>
            <span class="count" id="settle-count"></span>
          </div>
          <div class="tablewrap">
            <table data-table="settlements" id="settlement-table">
              <thead><tr>
                <th data-key="index" data-num="1">#<span class="arrow"></span></th>
                <th data-key="name">Settlement<span class="arrow"></span></th>
                <th data-key="label">Region<span class="arrow"></span></th>
                <th data-key="level" data-num="1">Level<span class="arrow"></span></th>
                <th data-key="typeName">Type<span class="arrow"></span></th>
                <th data-key="population" data-num="1">Population<span class="arrow"></span></th>
                <th data-key="ownerName">Owner<span class="arrow"></span></th>
              </tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <p class="hint-note" id="settlements-hint">Click a settlement to edit it in the writ on the right. Ownership transfers rewrite both factions&rsquo; settlement lists and every integrity marker; population, level, castle and buildings require the v2 apply path.</p>
        </div>
        <div class="detail" id="settle-detail">
          <div class="detail-head">
            <h3 id="settle-title">Select a settlement</h3>
            <div class="chips" id="settle-chips"></div>
          </div>
          <label class="field"><span>Settlement</span><select id="settle-picker"></select></label>
          <div class="formgrid tight">
            <label class="field"><span>Owner faction</span><select id="se-owner"></select></label>
            <label class="field"><span>Population</span><input type="number" min="0" id="se-population"></label>
            <label class="field"><span>Level</span><input type="number" min="0" id="se-level"></label>
            <label class="field"><span>Type label</span><input type="text" id="se-type" disabled placeholder="v2 detail"></label>
          </div>
          <label class="checkline"><input type="checkbox" id="se-castle"> <span>Castle (walled stronghold)</span></label>
          <div class="subhead-row"><h4>Buildings</h4><button class="btn tiny" id="building-add-btn">+ Add building</button></div>
          <div class="pending" id="buildings-pending">Building data is not in this report yet &mdash; it arrives with the v2 campaign parser. Staged building edits will be included once available.</div>
          <div class="minitable-wrap" id="building-wrap">
            <table class="minitable" data-table="buildings" id="building-table">
              <thead><tr>
                <th data-key="id" data-num="1">ID<span class="arrow"></span></th>
                <th data-key="level" data-num="1">Level<span class="arrow"></span></th>
                <th data-key="name">Name<span class="arrow"></span></th>
                <th data-key="state">State<span class="arrow"></span></th>
                <th class="right">Action</th>
              </tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <div class="addrow" id="building-add-row">
            <span class="lbl">New building</span>
            <input type="text" id="building-add-id" list="building-name-list" placeholder="building name or id">
            <datalist id="building-name-list"></datalist>
            <input type="number" id="building-add-level" placeholder="level" min="0" value="1">
            <button class="btn tiny" id="building-add-submit">Add</button>
          </div>
          <p class="hint-note" id="building-hint">Buildings are stored by name in the save. Add/remove and database-based level edits need a game data directory resolving <span class="mono">export_descr_buildings.txt</span>.</p>
        </div>
      </div>
    </section>
  </section>

  <!-- ======================= CHARACTERS ======================= -->
  <section class="tab-page" id="page-characters">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Characters, Lords &amp; Agents <span class="orn">&#9670;</span></h2>
      <div class="split">
        <div>
          <div class="tbl-toolbar">
            <label class="search field"><span>Search characters</span><input type="search" id="char-search" placeholder="name, kind or faction&hellip;" spellcheck="false"></label>
            <span class="count" id="char-count"></span>
          </div>
          <div class="tablewrap">
            <table data-table="characters" id="character-table">
              <thead><tr>
                <th data-key="faction" data-num="1">Faction<span class="arrow"></span></th>
                <th data-key="index" data-num="1">#<span class="arrow"></span></th>
                <th data-key="name">Name<span class="arrow"></span></th>
                <th data-key="kind">Kind<span class="arrow"></span></th>
                <th data-key="age" data-num="1">Age<span class="arrow"></span></th>
                <th data-key="sx" data-num="1">X<span class="arrow"></span></th>
                <th data-key="sy" data-num="1">Y<span class="arrow"></span></th>
              </tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <p class="hint-note" id="characters-hint">Age and map position are fixed-width patches; moving a character moves their army too. Traits and ancillaries need the v2 parser and apply path.</p>
        </div>
        <div class="detail" id="char-detail">
          <div class="detail-head">
            <h3 id="char-title">Select a character</h3>
            <div class="chips" id="char-chips"></div>
          </div>
          <label class="field"><span>Character</span><select id="char-picker"></select></label>
          <div class="formgrid tight">
            <label class="field"><span>Age</span><input type="number" id="ce-age"></label>
            <label class="field"><span>Map X</span><input type="number" id="ce-sx"></label>
            <label class="field"><span>Map Y</span><input type="number" id="ce-sy"></label>
          </div>
          <div class="subhead-row"><h4>Traits</h4><button class="btn tiny" id="trait-add-btn">+ Add trait</button></div>
          <div class="pending" id="traits-pending">Trait data is not in this report yet &mdash; it arrives with the v2 campaign parser. Staged trait edits will be included once available.</div>
          <div class="minitable-wrap" id="trait-wrap">
            <table class="minitable" data-table="traits" id="trait-table">
              <thead><tr>
                <th data-key="id" data-num="1">ID<span class="arrow"></span></th>
                <th data-key="points" data-num="1">Points<span class="arrow"></span></th>
                <th data-key="level" data-num="1">Level<span class="arrow"></span></th>
                <th data-key="name">Trait<span class="arrow"></span></th>
                <th data-key="state">State<span class="arrow"></span></th>
                <th class="right">Action</th>
              </tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <div class="addrow" id="trait-add-row">
            <span class="lbl">New trait</span>
            <input type="number" id="trait-add-id" placeholder="trait id" min="0">
            <input type="number" id="trait-add-level" placeholder="points" min="0" title="Trait points (level derives from the trait database)">
            <button class="btn tiny" id="trait-add-submit">Add</button>
          </div>
          <p class="hint-note" id="trait-hint">Trait points are stored directly in the save. Levels are derived from <span class="mono">export_descr_character_traits.txt</span> when a game data directory is supplied.</p>
          <div class="subhead-row"><h4>Ancillaries</h4><button class="btn tiny" id="ancillary-add-btn">+ Add ancillary</button></div>
          <div class="pending" id="ancillary-pending">Ancillary data is not in this report yet &mdash; it arrives with the v2 campaign parser. Staged ancillary edits will be included once available.</div>
          <div class="minitable-wrap" id="ancillary-wrap">
            <table class="minitable" data-table="ancillaries" id="ancillary-table">
              <thead><tr>
                <th data-key="id" data-num="1">ID<span class="arrow"></span></th>
                <th data-key="name">Ancillary<span class="arrow"></span></th>
                <th data-key="state">State<span class="arrow"></span></th>
                <th class="right">Action</th>
              </tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <div class="addrow" id="ancillary-add-row">
            <span class="lbl">New ancillary</span>
            <input type="number" id="ancillary-add-id" placeholder="id" min="0">
            <button class="btn tiny" id="ancillary-add-submit">Add</button>
          </div>
        </div>
      </div>
    </section>
  </section>

  <!-- ======================= ARMIES ======================= -->
  <section class="tab-page" id="page-armies">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Hosts &amp; Armies <span class="orn">&#9670;</span></h2>
      <div class="tbl-toolbar">
        <label class="search field"><span>Search armies</span><input type="search" id="army-search" placeholder="faction, general&hellip;" spellcheck="false"></label>
        <span class="count" id="army-count"></span>
      </div>
      <div class="tablewrap">
        <table data-table="armies" id="army-table">
          <thead><tr>
            <th data-key="faction" data-num="1">Faction<span class="arrow"></span></th>
            <th data-key="index" data-num="1">#<span class="arrow"></span></th>
            <th data-key="units" data-num="1">Units<span class="arrow"></span></th>
            <th data-key="generalName">General<span class="arrow"></span></th>
            <th data-key="tileX" data-num="1">Tile<span class="arrow"></span></th>
            <th data-key="isGeneral" data-num="1">Led<span class="arrow"></span></th>
            <th data-key="flags">Condition<span class="arrow"></span></th>
            <th data-key="detailCount" data-num="1">Unit detail<span class="arrow"></span></th>
          </tr></thead>
          <tbody></tbody>
        </table>
      </div>
      <p class="hint-note" id="armies-hint">Army positions follow their general on the campaign map. Unit rosters and is-general flags arrive with the v2 report.</p>
    </section>
    <section class="panel hidden" id="army-writ-panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Host Roster <span class="orn">&#9670;</span></h2>
      <div class="detail" id="army-writ">
        <div class="detail-head"><h3 id="army-title">Select a host</h3><div class="chips" id="army-chips"></div></div>
        <div class="pending" id="units-pending">Unit rosters are available when the report carries <span class="mono">unit_details</span>.</div>
        <div class="minitable-wrap" id="unit-wrap">
          <table class="minitable" data-table="units" id="unit-table">
            <thead><tr>
              <th data-key="id" data-num="1">Slot<span class="arrow"></span></th>
              <th data-key="name">Unit type<span class="arrow"></span></th>
              <th data-key="count" data-num="1">Count<span class="arrow"></span></th>
              <th data-key="state">State<span class="arrow"></span></th>
              <th class="right">Action</th>
            </tr></thead><tbody></tbody>
          </table>
        </div>
        <div class="addrow" id="unit-add-row">
          <span class="lbl">New unit</span>
          <input type="text" id="unit-add-name" list="unit-name-list" placeholder="unit name or slot id">
          <datalist id="unit-name-list"></datalist>
          <input type="number" id="unit-add-count" placeholder="count" min="1" value="1">
          <button class="btn tiny" id="unit-add-submit">Add</button>
        </div>
        <p class="hint-note" id="unit-hint">The save stores units by slot; names resolve from the game data tables. Add and remove are refused by the server where the engine cannot keep the army consistent.</p>
      </div>
    </section>
  </section>

  <!-- ======================= FOREIGN ARMIES ======================= -->
  <section class="tab-page" id="page-foreign">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Foreign Armies <span class="orn">&#9670;</span></h2>
      <p class="dim" style="margin:0 0 10px">
        Other factions&rsquo; land hosts standing inside regions held by the chosen faction. A host is attributed to a region through its
        <span class="mono">region</span> field; region ownership comes from the report&rsquo;s settlements. Navies
        (<span class="mono">is_navy</span>) and garrisons (<span class="mono">in_garrison</span>) are excluded, and rebels are included as
        an ordinary foreign faction. This mirrors the <span class="mono">--foreign-armies</span> CLI view.
      </p>
      <div id="foreign-picker-bar">
        <div class="tbl-toolbar">
          <label class="field"><span>Faction whose regions to inspect</span><select id="foreign-faction"></select></label>
          <span class="count" id="foreign-count"></span>
        </div>
      </div>
      <div class="empty-state hidden" id="foreign-empty"></div>
      <div id="foreign-body" class="hidden">
        <div class="statgrid foreign-stats" id="foreign-stats"></div>
        <div class="notice hidden" id="foreign-note"></div>
        <div class="tablewrap" id="foreign-wrap">
          <table data-table="foreign" id="foreign-table">
            <thead><tr>
              <th data-key="region">Region<span class="arrow"></span></th>
              <th data-key="faction">Host faction<span class="arrow"></span></th>
              <th data-key="general">General<span class="arrow"></span></th>
              <th data-key="soldiers" data-num="1">Soldiers<span class="arrow"></span></th>
              <th data-key="tileX" data-num="1">X<span class="arrow"></span></th>
              <th data-key="tileY" data-num="1">Y<span class="arrow"></span></th>
              <th data-key="armyIndex" data-num="1">Host #<span class="arrow"></span></th>
            </tr></thead>
            <tbody></tbody>
          </table>
        </div>
        <div class="check-empty hidden" id="foreign-clean"></div>
      </div>
      <p class="hint-note" id="foreign-hint">Regions require map data: the M2EX report resolves <span class="mono">map_regions.tga</span> and <span class="mono">descr_regions.txt</span> from the game data directory, which fills settlement and army <span class="mono">region</span> names. Without it (and for REX reports, which do not carry region names yet) this view shows a no-map state rather than guessing. Soldier counts sum <span class="mono">unit_details[].count</span>; they appear as &mdash; when the report has no unit rosters.</p>
    </section>
  </section>

  <!-- ======================= AGENTS ======================= -->
  <section class="tab-page" id="page-agents">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Agents of the Realm <span class="orn">&#9670;</span></h2>
      <div class="statgrid" id="agent-stats"></div>
      <div class="empty-state hidden" id="agent-pending"><span class="big">&#9670;</span>Agent classification awaits the v2 campaign parser. When the report carries character <span class="mono">kind</span> or a top-level <span class="mono">agents</span> list, every spy, diplomat, assassin, priest, merchant and princess will be mustered here.</div>
      <div class="tablewrap hidden" id="agent-wrap">
        <table data-table="agents" id="agent-table">
          <thead><tr>
            <th data-key="faction" data-num="1">Faction<span class="arrow"></span></th>
            <th data-key="index" data-num="1">#<span class="arrow"></span></th>
            <th data-key="name">Name<span class="arrow"></span></th>
            <th data-key="kind">Kind<span class="arrow"></span></th>
            <th data-key="sx" data-num="1">X<span class="arrow"></span></th>
            <th data-key="sy" data-num="1">Y<span class="arrow"></span></th>
            <th data-key="settlement">Residence<span class="arrow"></span></th>
            <th class="right">Action</th>
          </tr></thead>
          <tbody></tbody>
        </table>
      </div>
      <p class="hint-note" id="agents-hint">Agents are derived from the v2 report&rsquo;s character kinds. The residence column shows the settlement occupying an agent&rsquo;s map tile, where known.</p>
    </section>
  </section>

  <!-- ======================= PROBLEMS (Inquisition) ======================= -->
  <section class="tab-page" id="page-checks">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> The Inquisition &mdash; Problems &amp; Consistency <span class="orn">&#9670;</span></h2>
      <p class="dim" style="margin:0 0 10px">
        Every consistency check the server reports for this save, plus the browser-computed residence rules when the server does not supply
        <span class="mono">checks</span>. That includes the three original findings &mdash;
        <span class="mono">army_on_foreign_settlement</span>, <span class="mono">character_on_settlement_without_army</span> and
        <span class="mono">settlement_owner_mismatch</span> &mdash; and the diagnostics added since (walls vs level, ancillary limit, unique
        ancillary, missing definitions, shared anti-traits, dead leader/heir, one-sided stances, data-hash notes). Notes are hidden until
        <b>Show notes</b> is ticked, as in m2sav.
      </p>
      <div class="tbl-toolbar">
        <button class="btn gold" id="check-btn">Check consistency</button>
        <label class="check-filter-label"><span>Severity</span>
          <select id="check-severity">
            <option value="all">All severities</option>
            <option value="error">Errors only</option>
            <option value="warning">Warnings only</option>
            <option value="note">Notes only</option>
          </select></label>
        <label class="check-notes-toggle"><input type="checkbox" id="check-show-notes"> Show notes</label>
        <label class="search field"><span>Filter findings</span><input type="search" id="check-text" placeholder="code, message, faction, settlement&hellip;" spellcheck="false"></label>
        <button class="btn ghost tiny" id="check-clear">Clear filters</button>
        <span class="count" id="check-count"></span>
      </div>
      <span class="src-note" id="check-source">No chronicle loaded.</span>
      <div class="check-summary" id="check-summary"></div>
      <div class="int-card hidden" id="check-datahash"></div>
      <div class="tablewrap hidden" id="check-wrap">
        <table class="check-table" data-table="checks" id="check-table">
          <thead><tr>
            <th data-key="severity" data-num="1">Severity<span class="arrow"></span></th>
            <th data-key="code">Code<span class="arrow"></span></th>
            <th data-key="message">Finding<span class="arrow"></span></th>
            <th data-key="involved">Involved<span class="arrow"></span></th>
          </tr></thead>
          <tbody></tbody>
        </table>
      </div>
      <div class="check-empty hidden" id="check-clean">&#10003; No consistency violations found in this chronicle.</div>
      <p class="hint-note" id="check-hint">Findings come from the server&rsquo;s <span class="mono">checks</span> in <span class="mono">/api/report</span> (or the browser rule when the server has none). <b>Reveal</b> &mdash; or double-clicking a row &mdash; jumps to the affected character, settlement or faction. The <span class="mono">data_hash</span> card shows the P2-07 data-hash verdict even when its note is hidden.</p>
    </section>
  </section>

  <!-- ======================= DIPLOMACY ======================= -->
  <section class="tab-page" id="page-diplomacy">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Diplomacy &mdash; Stances &amp; Treaties <span class="orn">&#9670;</span></h2>
      <p class="dim" style="margin:0 0 10px">
        The read-only diplomacy view from the server&rsquo;s diplomacy model: each present faction&rsquo;s recorded stance towards the others
        (allies and wars as the saved matrix stores them), ceasefire ages, and the one-sided stance findings the server derives from the same
        matrix. Nothing here is inferred: rows, stances and findings are the server&rsquo;s own JSON.
      </p>
      <div class="empty-state hidden" id="diplo-empty"></div>
      <div id="diplo-body" class="hidden">
        <div class="statgrid" id="diplo-stats"></div>
        <p class="src-note" id="diplo-matrix-note"></p>
        <div class="tbl-toolbar">
          <label class="search field"><span>Filter factions</span><input type="search" id="diplo-search" placeholder="faction, ally or enemy&hellip;" spellcheck="false"></label>
          <button class="btn ghost tiny" id="diplo-clear">Clear filter</button>
          <span class="count" id="diplo-count"></span>
        </div>
        <div class="tablewrap" id="diplo-wrap">
          <table id="diplo-table">
            <thead><tr>
              <th>Faction</th><th>Status</th><th>Allies</th><th>At war</th><th>Ceasefires</th>
            </tr></thead>
            <tbody></tbody>
          </table>
        </div>
        <div class="check-empty hidden" id="diplo-none"></div>
        <div id="diplo-mismatch-block" class="hidden">
          <h3 class="subhead">One-sided stance findings <span class="hint">both stances are read from the saved matrix; the game sets both</span></h3>
          <div class="tablewrap" id="diplo-mismatch-wrap">
            <table id="diplo-mismatch-table">
              <thead><tr><th>First</th><th>Second</th><th>First stance</th><th>Second stance</th><th>Finding</th></tr></thead>
              <tbody></tbody>
            </table>
          </div>
        </div>
      </div>
      <p class="hint-note" id="diplo-hint">Read-only. This view appears when the report carries <span class="mono">campaign.diplomacy</span>; it is absent for save types without a diplomacy model. Stance edits belong to a later edit surface.</p>
    </section>
  </section>

  <!-- ======================= MESSAGES ======================= -->
  <section class="tab-page" id="page-messages">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Messages &mdash; The Event Log <span class="orn">&#9670;</span></h2>
      <p class="dim" style="margin:0 0 10px">
        The faction event log as the server&rsquo;s messages model read it: journal messages (type, date, faction, subject, title and text)
        and the raw AI mission records saved alongside them. Long logs are windowed; filter by type or text to narrow them.
      </p>
      <div class="empty-state hidden" id="msg-empty"></div>
      <div id="msg-body" class="hidden">
        <div class="statgrid" id="msg-stats"></div>
        <div class="chips" id="msg-type-counts"></div>
        <div class="tbl-toolbar" style="margin-top:12px">
          <label class="field"><span>Message type</span><select id="msg-type"><option value="">All message types</option></select></label>
          <label class="search field"><span>Filter messages</span><input type="search" id="msg-search" placeholder="subject, title, text, faction&hellip;" spellcheck="false"></label>
          <button class="btn ghost tiny" id="msg-clear">Clear filters</button>
          <span class="count" id="msg-count"></span>
        </div>
        <div class="tablewrap" id="msg-wrap">
          <table data-table="messages" id="msg-table">
            <thead><tr>
              <th data-key="index" data-num="1">#<span class="arrow"></span></th>
              <th data-key="type">Type<span class="arrow"></span></th>
              <th data-key="date">Date<span class="arrow"></span></th>
              <th data-key="faction">Faction<span class="arrow"></span></th>
              <th data-key="subject">Subject<span class="arrow"></span></th>
              <th data-key="title">Title<span class="arrow"></span></th>
              <th data-key="text">Text<span class="arrow"></span></th>
            </tr></thead>
            <tbody></tbody>
          </table>
        </div>
        <div class="check-empty hidden" id="msg-clean"></div>
        <div class="load-actions" id="msg-more-bar">
          <button class="btn ghost tiny" id="msg-more">Show more messages</button>
          <span class="small dim" id="msg-more-note"></span>
        </div>
        <div id="msg-mission-block" class="hidden">
          <h3 class="subhead">AI mission records <span class="hint">saved mission payloads, raw (character pointers are not resolved)</span></h3>
          <div class="tablewrap" id="msg-mission-wrap">
            <table id="msg-mission-table">
              <thead><tr><th>#</th><th>Type</th><th>Faction</th><th>Character pointer</th><th>Success</th><th>Outcome</th></tr></thead>
              <tbody></tbody>
            </table>
          </div>
          <div class="load-actions">
            <button class="btn ghost tiny" id="msg-mission-more">Show more mission records</button>
            <span class="small dim" id="msg-mission-note"></span>
          </div>
        </div>
      </div>
      <p class="hint-note" id="msg-hint">Read-only. This view appears when the report carries <span class="mono">campaign.messages</span>; the server omits it for save types whose event log it does not read (for example REX).</p>
    </section>
  </section>

  <!-- ======================= SCRIPT ======================= -->
  <section class="tab-page" id="page-script">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> The Cached Script <span class="orn">&#9670;</span></h2>
      <p class="dim" style="margin:0 0 10px">
        The campaign script cached inside the save (<span class="mono">CAMPAIGN_SCRIPT</span>, LZO1X-compressed): the text the engine will run
        for this campaign. This is a read-only view onto the report&rsquo;s top-level <span class="mono">script</span> block.
      </p>
      <div class="empty-state hidden" id="script-empty"></div>
      <div id="script-body" class="hidden">
        <div class="statgrid" id="script-stats"></div>
        <dl class="meta-list" id="script-meta"></dl>
        <div class="tbl-toolbar" id="script-tools" style="margin-top:14px">
          <label class="search field"><span>Search the script</span><input type="search" id="script-search" placeholder="literal text, e.g. spawn_army" spellcheck="false"></label>
          <label class="check-notes-toggle"><input type="checkbox" id="script-matchcase"> Match case</label>
          <button class="btn ghost tiny" id="script-clear">Clear</button>
          <span class="script-jump"><span class="small">Jump to line</span><input type="number" min="1" step="1" id="script-jump" placeholder="1"><button class="btn ghost tiny" id="script-jump-btn">Go</button></span>
          <span class="count" id="script-count"></span>
        </div>
        <div class="script-view" id="script-view" tabindex="0" aria-label="Cached campaign script, line numbered"></div>
        <div class="load-actions" id="script-more-bar" style="margin-top:8px">
          <button class="btn ghost tiny" id="script-more">Show more lines</button>
          <span class="small dim" id="script-more-note"></span>
        </div>
        <p class="hint-note" id="script-hint">Line numbers match the cached text&rsquo;s own lines. Only a window of lines is rendered at a time, so the 100k-plus-character script stays responsive; use search or Jump to line to reach a passage.</p>
      </div>
    </section>
  </section>

  <!-- ======================= EXPORT ======================= -->
  <section class="tab-page" id="page-export">
    <section class="panel">
      <h2 class="panel-title"><span class="orn">&#9670;</span> Seal the Chronicle &mdash; Export <span class="orn">&#9670;</span></h2>
      <div class="notice hidden" id="edit-scope-note"></div>
      <div class="export-grid">
        <div>
          <h3 class="subhead">Staged Changes</h3>
          <div class="edit-summary" id="edit-summary"></div>
          <h3 class="subhead" style="margin-top:16px">Output</h3>
          <div class="formgrid">
            <label class="field"><span>Download name</span><input type="text" id="filename" spellcheck="false" placeholder="edited.sav"></label>
          </div>
          <div class="apply-bar">
            <button class="btn gold" id="apply-btn" disabled>Apply &amp; Download</button>
            <button class="btn ghost" id="discard-btn" disabled>Discard staged edits</button>
            <span class="apply-status" id="apply-status"></span>
          </div>
          <div class="notice hidden" id="export-pending"></div>

          <h3 class="subhead" style="margin-top:18px">Convert container <span class="hint">server-side conversion; downloads a new save</span></h3>
          <div class="convert-bar">
            <span class="format-badge v2" id="format-badge-export">V?</span>
            <button class="btn iron" id="convert-v2" disabled title="Convert the save container to V2">Convert to V2</button>
            <button class="btn iron" id="convert-v3" disabled title="Convert the save container to V3">Convert to V3</button>
            <span class="apply-status" id="convert-status"></span>
          </div>
          <div class="notice hidden" id="convert-note"></div>
        </div>
        <div>
          <h3 class="subhead">The Writ of Edits <span class="hint">JSON that will be sent to the server</span></h3>
          <details class="payload" id="payload-details" open>
            <summary>Show / hide the pending edit payload</summary>
            <pre id="payload-preview">Load a chronicle to compose edits.</pre>
          </details>
          <p class="hint-note" id="export-mode-note">The desk posts the whole save plus this JSON to <span class="mono">/api/apply-json</span> when the v2 API is present; otherwise it falls back to the v1 header-based endpoint for the edits v1 supports.</p>
        </div>
      </div>
    </section>
  </section>

  <footer class="colophon">
    <span class="orn">&#9670;</span> Staged in parchment, written in bytes <span class="orn">&#9670;</span>
    Standalone save editor &middot; no game running &middot; offline by default &middot; updates checked only when you ask &middot; always keep a backup of your saves
  </footer>
</div>
<script>
/* ============================================================================
   The Chronicle Desk \u2014 Campaign Save Editor front end (vanilla JS, offline)
   Talks to:
     POST /api/report      {save_b64, data_dir?}   -> JSON report (+checks/agents)
     POST /api/apply-json  {save_b64, filename?, data_dir?, edits} -> .sav bytes
     GET  /api/version, /api/update/check; POST /api/update/apply -> update JSON
   Falls back to the legacy v1 endpoints:
     POST /api/inspect     raw .sav bytes -> JSON report
     POST /api/apply       raw .sav bytes + X-* headers -> .sav bytes
   ========================================================================== */
'use strict';
(function () {
  // ---------------------------------------------------------------- utilities
  const $ = (id) => document.getElementById(id);
  const $$ = (sel, root) => Array.from((root || document).querySelectorAll(sel));

  const STATUS_NAMES = ['ALIVE', 'DEATH_PENDING', 'DEAD', 'DEAD_UNTIL_RESURRECTED', 'DEAD_UNTIL_EMERGED'];
  const SEASON_NAMES = ['Summer', 'Winter', 'Spring', 'Autumn'];
  const KIND_LABELS = {
    general: 'General', captain: 'Captain', admiral: 'Admiral', spy: 'Spy', diplomat: 'Diplomat',
    assassin: 'Assassin', priest: 'Priest', merchant: 'Merchant', princess: 'Princess',
    inquisitor: 'Inquisitor', witch: 'Witch', heretic: 'Heretic',
    named_character: 'Named character', unknown: 'Unknown'
  };
  const MILITARY_KINDS = { general: 1, captain: 1, admiral: 1, named_character: 1, unknown: 0 };
  // Season wire codes differ per engine: M2EX 0=Summer.., REX (RTW) 0=Winter,
  // 1=Spring, 2=Summer, 3=Autumn (winter_spring_summer_autumn in the engine).
  const SEASON_ORDER = {
    m2ex: ['Summer', 'Winter', 'Spring', 'Autumn'],
    rex: ['Winter', 'Spring', 'Summer', 'Autumn']
  };
  const CODE_LABELS = {
    army_on_foreign_settlement: 'Host on a foreign settlement',
    character_on_settlement_without_army: 'Character without a host',
    settlement_owner_mismatch: 'Settlement owner / list mismatch',
    walls_vs_level: 'Walls vs settlement level',
    ancillary_limit: 'Ancillary limit',
    unique_ancillary: 'Unique ancillary duplicated',
    missing_definition: 'Missing trait/ancillary definition',
    anti_trait: 'Shared anti-trait',
    dead_leader_heir: 'Dead leader / heir',
    building_chain_duplicate: 'Duplicate building chain',
    data_hash: 'Data hash (validate_data)',
    stance: 'One-sided stance'
  };
  // DIPLOMATIC_STANCE wire values (src/game/common_types.h); 200 is neutral.
  const STANCE_LABELS = { 0: 'allied', 100: 'suspicious', 200: 'neutral', 400: 'hostile', 600: 'at war' };

  function esc(v) {
    return String(v === undefined || v === null ? '' : v).replace(/[&<>"']/g, (c) => (
      { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]
    ));
  }
  function numOr(v, fallback) {
    const n = typeof v === 'number' ? v : parseFloat(v);
    return Number.isFinite(n) ? n : fallback;
  }
  function intOr(v, fallback) {
    const n = typeof v === 'number' ? v : parseInt(v, 10);
    return Number.isFinite(n) ? n : fallback;
  }
  function isNum(v) { return typeof v === 'number' && Number.isFinite(v); }
  function fmtInt(v) {
    const n = numOr(v, NaN);
    if (!Number.isFinite(n)) return '&mdash;';
    return String(Math.trunc(n)).replace(/\B(?=(\d{3})+(?!\d))/g, ',');
  }
  function fmtBytes(n) {
    const v = numOr(n, NaN);
    if (!Number.isFinite(v)) return '&mdash;';
    if (v < 1024) return v + ' B';
    if (v < 1024 * 1024) return (v / 1024).toFixed(1) + ' KiB';
    return (v / (1024 * 1024)).toFixed(2) + ' MiB';
  }
  function debounce(fn, ms) {
    let t = 0;
    return function () { clearTimeout(t); const a = arguments, s = this; t = setTimeout(() => fn.apply(s, a), ms); };
  }
  function uniq(a) { return Array.from(new Set(a)); }
  function seasonLabels() {
    const eng = (cb() && cb().engine) || (S.report && S.report.engine) || 'm2ex';
    return SEASON_ORDER[eng] || SEASON_ORDER.m2ex;
  }
  function seasonName(v) {
    const n = intOr(v, -1);
    return seasonLabels()[n] || ('season ' + esc(v));
  }
  function formatYear(v) {
    const n = numOr(v, NaN);
    if (!Number.isFinite(n)) return '\u2014';
    if (n < 0) {
      const abs = Math.abs(n);
      return (Number.isInteger(abs) ? String(abs) : abs.toFixed(1)) + ' BC';
    }
    return Number.isInteger(n) ? String(n) : n.toFixed(1);
  }
  function ageValue(ch) {
    if (!ch) return undefined;
    if (ch.age && typeof ch.age === 'object') return ch.age.value;
    return ch.age;
  }
  function seasonIsRex() {
    return ((cb() && cb().engine) || '') === 'rex';
  }
  function titleCase(text) {
    const t = String(text === undefined || text === null ? '' : text);
    if (!t) return t;
    return t.charAt(0).toUpperCase() + t.slice(1).toLowerCase();
  }
  function statusName(v) { return STATUS_NAMES[intOr(v, -1)] || ('status ' + esc(v)); }
  function kindLabel(k) { return KIND_LABELS[k] || (k ? String(k) : 'Unknown'); }
  function humanCode(code) {
    if (CODE_LABELS[code]) return CODE_LABELS[code];
    return String(code || '?').replace(/_/g, ' ').replace(/\b\w/g, (m) => m.toUpperCase());
  }
  function errText(res) {
    return (async () => {
      let text = '';
      try { text = await res.text(); } catch (e) { /* ignore */ }
      try {
        const j = JSON.parse(text);
        if (j && (j.error || j.message)) return String(j.error || j.message);
        return JSON.stringify(j);
      } catch (e) {
        return text || ('the server answered ' + res.status);
      }
    })();
  }
  function bytesToBase64(u8) {
    let out = '';
    const chunk = 0x8000;
    for (let i = 0; i < u8.length; i += chunk) {
      out += String.fromCharCode.apply(null, u8.subarray(i, Math.min(i + chunk, u8.length)));
    }
    return btoa(out);
  }
  function base64ToBytes(b64) {
    const bin = atob(String(b64 || '').replace(/\s+/g, ''));
    const out = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
    return out;
  }
  function downloadBlob(blob, name) {
    const a = document.createElement('a');
    const url = URL.createObjectURL(blob);
    a.href = url;
    a.download = name || 'edited.sav';
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 4000);
  }

  // ------------------------------------------------------------------- state
  const S = {
    file: null,
    fileB64: null,
    report: null,
    apiMode: 'unknown',       // 'unknown' | 'v1' | 'v2'
    loading: false,
    tab: 'overview',
    // Where the loaded chronicle came from: an uploaded file or a server-local path.
    source: { mode: 'upload', path: '', name: '' },
    // Auto data-dir discovery (report data_dirs / POST /api/detect-data).
    data: { detected: [], detectedNotes: [], overlay: [], detectSource: '', activeDir: '' },
    // Endpoint capability probes: null = untried, true = available, false = missing.
    caps: { pathReport: null, detectData: null, convert: null, savePathApply: null },
    convert: { targets: null, status: '' },
    features: {},
    dv: null,                 // derived indices
    sel: { char: null, settle: null, army: null },
    edits: emptyEdits(),
    sort: {
      factions: { key: 'index', dir: 1 },
      settlements: { key: 'index', dir: 1 },
      characters: { key: 'faction', dir: 1 },
      armies: { key: 'faction', dir: 1 },
      foreign: { key: 'region', dir: 1 },
      agents: { key: 'faction', dir: 1 },
      checks: { key: 'severity', dir: 1 },
      messages: { key: 'index', dir: 1 },
      traits: { key: 'id', dir: 1 },
      ancillaries: { key: 'id', dir: 1 },
      buildings: { key: 'id', dir: 1 },
      units: { key: 'id', dir: 1 }
    },
    filters: { factions: '', settlements: '', characters: '', armies: '' },
    checks: { items: [], source: null, at: null },
    flags: { factions: {}, settlements: {}, characters: {}, armies: {} },
    // Read-only view state (P2-10). The DOM inputs hold the current filter
    // text; these fields hold what must survive a re-render/new report.
    foreign: { faction: null },
    script: { start: 0, limit: 300, target: null, lines: null, linesText: null },
    messages: { limit: 200, missionLimit: 200 },
    exportDirty: true
  };

  function emptyEdits() {
    return {
      turn: undefined, year: undefined, season: undefined, turns_per_year: undefined, target: 'keep',
      factions: {}, settlements: {}, characters: {}, armies: {}
    };
  }

  // -------------------------------------------------------- report accessors
  function cb() { return S.report ? (S.report.campaign || S.report) : {}; }
  function factions() { return cb().factions || []; }
  function settlements() { return cb().settlements || []; }
  function factionByIndex(i) { return S.dv ? S.dv.factionByIndex[i] : null; }
  function factionLabel(f) {
    if (!f) return 'Unknown faction';
    if (f.name) return f.name;
    if (f.faction_key) return titleCase(String(f.faction_key).replace(/_/g, ' '));
    if (f.name_label) return f.name_label;
    return 'Faction ' + f.index;
  }
  function factionLabelByIndex(i) { return factionLabel(factionByIndex(i)); }
  function factionLabelLong(f) {
    const base = factionLabel(f);
    return (f && f.culture) ? base + ' \u00b7 ' + titleCase(f.culture) : base;
  }
  function settlementLabel(s) {
    if (!s) return 'Unknown settlement';
    return s.name || s.label || ('Settlement #' + s.index);
  }
  function charLabel(c) {
    if (!c) return 'Unknown character';
    if (c.name) return c.name;
    const parts = [c.name_label, c.surname_label].filter((x) => x && String(x).trim() !== '');
    if (parts.length) return parts.join(' ');
    return 'Character #' + c.index;
  }
  function charSurname(c) {
    if (!c) return '';
    return c.surname || c.surname_label || '';
  }
  function charKey(fi, ci) { return fi + ':' + ci; }
  function popValue(s) {
    if (!s) return undefined;
    if (s.population && typeof s.population === 'object') return s.population.value;
    return s.population;
  }
  function traitListOf(ch) { return Array.isArray(ch && ch.traits) ? ch.traits : null; }
  function ancillaryListOf(ch) { return Array.isArray(ch && ch.ancillaries) ? ch.ancillaries : null; }
  function buildingListOf(s) { return Array.isArray(s && s.buildings) ? s.buildings : null; }
  function armyTile(a) {
    if (a && isNum(a.sx) && isNum(a.sy)) return { x: a.sx, y: a.sy };
    return null;
  }
  function charKind(ch) {
    if (ch && typeof ch.kind === 'string') return { kind: ch.kind, inferred: false };
    if (ch && ch.has_army) return { kind: 'general', inferred: true };
    return null;
  }
  function kindBadge(ch) {
    const k = charKind(ch);
    if (!k) return '<span class="badge pending" title="Character kind arrives with the v2 report">kind pending</span>';
    return '<span class="badge k-' + esc(k.kind) + (k.inferred ? ' inferred' : '') + '"' +
      (k.inferred ? ' title="Inferred from an army general link; the v2 report carries the explicit kind"' : '') +
      '>' + esc(kindLabel(k.kind)) + '</span>';
  }
  function settlementTypeBadge(s) {
    if (s && s.type_name) {
      const t = String(s.type_name).toLowerCase();
      const cls = /castle|fortress|citadel/.test(t) ? 'type-castle' : /city|large_city|huge_city/.test(t) ? 'type-city'
        : /town/.test(t) ? 'type-town' : /village/.test(t) ? 'type-village' : 'type-town';
      return '<span class="badge ' + cls + '">' + esc(s.type_name) + '</span>';
    }
    if (s && s.castle) return '<span class="badge type-castle">castle</span>';
    return '<span class="badge pending" title="Settlement type labels arrive with the v2 report">type pending</span>';
  }
  function serverChecks() {
    const c = cb();
    if (Array.isArray(c.checks)) return c.checks;
    if (S.report && Array.isArray(S.report.checks)) return S.report.checks;
    return null;
  }
  function serverAgents() {
    const c = cb();
    if (Array.isArray(c.agents)) return c.agents;
    if (S.report && Array.isArray(S.report.agents)) return S.report.agents;
    return null;
  }
  function dataFiles() {
    const c = cb();
    if (c.data_files && typeof c.data_files === 'object') return c.data_files;
    if (S.report && S.report.data_files && typeof S.report.data_files === 'object') return S.report.data_files;
    return null;
  }

  // --------------------------------------------- P2-10 read-view accessors
  // Each read model is optional and additive. Script lives at the top level of
  // the report; diplomacy/messages live under campaign (a top-level copy is
  // accepted too so the transport can move them without breaking the view).
  function reportSection(key) {
    if (!S.report) return null;
    const top = S.report[key];
    if (top !== undefined && top !== null) return top;
    const c = cb();
    if (c && c[key] !== undefined && c[key] !== null) return c[key];
    return null;
  }
  function scriptInfo() {
    const sc = reportSection('script');
    return (sc && typeof sc === 'object' && !Array.isArray(sc)) ? sc : null;
  }
  function scriptLinesOf(sc) {
    if (!sc || typeof sc.text !== 'string') return null;
    if (S.script.linesText === sc.text && Array.isArray(S.script.lines)) return S.script.lines;
    S.script.lines = sc.text.split(/\r\n|\r|\n/);
    S.script.linesText = sc.text;
    return S.script.lines;
  }
  function stanceLabel(v) {
    return STANCE_LABELS[intOr(v, -999)] || ('stance ' + esc(v));
  }
  // Escape text and wrap literal query matches in <mark>, case-sensitively when
  // asked. Operating on the raw string with indexOf keeps regex metacharacters
  // in script/search text literal and safe.
  function highlightText(text, query, matchCase) {
    const s = String(text === undefined || text === null ? '' : text);
    if (!query) return esc(s);
    const needle = matchCase ? String(query) : String(query).toLowerCase();
    if (!needle) return esc(s);
    const hay = matchCase ? s : s.toLowerCase();
    let out = '', from = 0;
    while (from <= hay.length) {
      const at = hay.indexOf(needle, from);
      if (at < 0) break;
      out += esc(s.slice(from, at)) + '<mark>' + esc(s.slice(at, at + needle.length)) + '</mark>';
      from = at + needle.length;
    }
    return out + esc(s.slice(from));
  }

  function detectFeatures() {
    const fs = factions(), ss = settlements();
    const chars = [], armies = [];
    fs.forEach((f) => {
      (f.characters || []).forEach((c) => chars.push(c));
      (f.armies || []).forEach((a) => armies.push(a));
    });
    const feats = {
      kinds: chars.some((c) => typeof c.kind === 'string'),
      traits: chars.some((c) => Array.isArray(c.traits)),
      ancillaries: chars.some((c) => Array.isArray(c.ancillaries)),
      population: ss.some((s) => popValue(s) !== undefined),
      buildings: ss.some((s) => Array.isArray(s.buildings)),
      typeNames: ss.some((s) => s.type_name !== undefined),
      walls: ss.some((s) => s.has_walls !== undefined),
      armyPositions: armies.some((a) => a.sx !== undefined),
      unitDetails: armies.some((a) => Array.isArray(a.unit_details)),
      agents: serverAgents() !== null,
      serverChecks: serverChecks() !== null,
      dataFiles: dataFiles() || {},
      canEditTraitLevels: false,
      canEditBuildings: false,
      canEditUnitIds: false
    };
    const df = feats.dataFiles;
    feats.canEditTraitLevels = !!(df.traits || chars.some((c) => (c.traits || []).some((t) => intOr(t.level, -1) >= 0)));
    feats.canEditBuildings = !!(df.buildings || ss.some((x) => (x.buildings || []).some((b) => intOr(b.id, -1) >= 0)));
    feats.canEditUnitIds = !!(df.units || armies.some((a) => (a.unit_details || []).some((u) => intOr(u.id, -1) >= 0)));
    return feats;
  }

  function buildDerived() {
    const dv = {
      chars: [], charByPointer: {}, charByKey: {}, factionByIndex: {}, settlementByIndex: {},
      armies: [], tileIndex: {}
    };
    factions().forEach((f) => {
      dv.factionByIndex[f.index] = f;
      (f.characters || []).forEach((ch) => {
        const rec = { fi: f.index, f: f, ch: ch, key: charKey(f.index, ch.index) };
        dv.chars.push(rec);
        dv.charByKey[rec.key] = rec;
        if (ch.pointer !== undefined) dv.charByPointer[ch.pointer] = rec;
      });
      (f.armies || []).forEach((a) => dv.armies.push({ fi: f.index, f: f, a: a, key: charKey(f.index, a.index) }));
    });
    settlements().forEach((s) => {
      dv.settlementByIndex[s.index] = s;
      if (s.tile && Array.isArray(s.tile) && s.tile[0] >= 0) {
        const k = s.tile[0] + ',' + s.tile[1];
        (dv.tileIndex[k] = dv.tileIndex[k] || []).push(s);
      }
    });
    dv.chars.sort((a, b) => (a.fi - b.fi) || (intOr(a.ch.index, 0) - intOr(b.ch.index, 0)));
    dv.armies.sort((a, b) => (a.fi - b.fi) || (intOr(a.a.index, 0) - intOr(b.a.index, 0)));
    S.dv = dv;
  }

  function setDefaults() {
    if (!S.dv) return;
    if (!S.sel.char || !S.dv.charByKey[S.sel.char]) {
      const pick = S.dv.chars.find((c) => c.ch.has_army) || S.dv.chars[0];
      S.sel.char = pick ? pick.key : null;
    }
    if (S.sel.settle === null || !S.dv.settlementByIndex[S.sel.settle]) {
      S.sel.settle = settlements().length ? settlements()[0].index : null;
    }
    if ((!S.sel.army || !selectedArmyRec()) && S.dv.armies.length) {
      const first = S.dv.armies[0];
      S.sel.army = first.fi + ':' + intOr(first.a.index, 0);
    }
  }

  // ---------------------------------------------------------------- banners
  function notify(kind, title, html, opts) {
    opts = opts || {};
    const wrap = $('banners');
    if (!wrap) return { close() {} };
    const glyphs = { ok: '&#10003;', err: '&#10007;', warn: '&#9888;', info: '&#8505;', work: '' };
    const div = document.createElement('div');
    div.className = 'banner ' + kind;
    div.innerHTML =
      '<span class="b-glyph">' + (opts.glyph || glyphs[kind] || '&#9670;') + '</span>' +
      '<div class="b-body"><div class="b-title">' + esc(title || '') + '</div>' +
      (html ? '<div class="b-text">' + html + '</div>' : '') + '</div>' +
      '<button class="b-close" type="button" title="Dismiss" aria-label="Dismiss">&#215;</button>';
    div.querySelector('.b-close').addEventListener('click', () => div.remove());
    wrap.appendChild(div);
    while (wrap.children.length > 5) wrap.firstElementChild.remove();
    const life = opts.timeout !== undefined ? opts.timeout : (kind === 'err' ? 0 : kind === 'work' ? 0 : 9000);
    if (life > 0) setTimeout(() => { if (div.parentNode) div.remove(); }, life);
    return { close() { if (div.parentNode) div.remove(); } };
  }
  function clearBanners() { const w = $('banners'); if (w) w.innerHTML = ''; }

  // ------------------------------------------------------------- load / API
  class ApiError extends Error {}

  // ------------------------------------------------------- small API helpers
  async function postJson(path, body) {
    const res = await fetch(path, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body || {})
    });
    let text = '';
    try { text = await res.text(); } catch (e) { /* ignore */ }
    let json = null;
    try { json = text ? JSON.parse(text) : null; } catch (e) { json = null; }
    return { ok: res.ok, status: res.status, ct: res.headers.get('content-type') || '', text: text, json: json };
  }
  function responseErrorText(r) {
    if (r && r.json && (r.json.error || r.json.message)) return String(r.json.error || r.json.message);
    if (r && r.text) return r.text;
    return 'the server answered ' + (r ? r.status : '?');
  }
  function baseName(p) {
    const t = String(p || '').replace(/\\/g, '/');
    const i = t.lastIndexOf('/');
    return i >= 0 ? t.slice(i + 1) : t;
  }
  function normalizeDataDirs(report) {
    const r = report || {};
    const c = r.campaign || r;
    const rawDirs = (c && c.data_dirs) || r.data_dirs || [];
    const src = Array.isArray(rawDirs) ? rawDirs : (rawDirs ? [rawDirs] : []);
    const dirs = [];
    src.forEach((d) => {
      if (typeof d === 'string' && d) dirs.push(d);
      else if (d && typeof d === 'object') {
        const pth = d.path || d.dir || d.data_dir || d.folder;
        if (typeof pth === 'string' && pth) dirs.push(pth);
      }
    });
    let rawNotes = (c && (c.data_dirs_notes || c.data_dir_notes || c.data_notes)) || r.data_dirs_notes || [];
    if (!Array.isArray(rawNotes)) rawNotes = rawNotes ? [String(rawNotes)] : [];
    let source = (c && (c.data_dirs_source || c.data_dir_source)) || r.data_dirs_source || '';
    if (Array.isArray(source)) source = source.filter(Boolean).join(' ');
    return { dirs: dirs, notes: rawNotes.map(String), source: typeof source === 'string' ? source : '' };
  }
  function reportBody() {
    const body = {};
    if (S.source.mode === 'path' && S.source.path) body.save_path = S.source.path;
    if (S.fileB64) body.save_b64 = S.fileB64;
    const dataDir = ($('data-dir') ? $('data-dir').value : '').trim();
    if (dataDir) body.data_dir = dataDir;
    const overlay = (S.data.overlay || []).filter(Boolean);
    if (overlay.length) body.data_dirs = overlay.slice();
    return body;
  }
  function updatePathHint(html, kind) {
    const el = $('path-hint');
    if (!el) return;
    if (!html) { el.classList.add('hidden'); el.textContent = ''; return; }
    el.classList.remove('hidden');
    el.innerHTML = html;
    el.style.borderColor = kind === 'pending' ? '#b8860b' : '';
  }
  function renderDataPanel() {
    const state = $('data-state'), flagsEl = $('data-table-flags');
    const block = $('detected-block'), list = $('detected-dirs'), notesEl = $('detected-notes');
    const pathNote = $('path-note'), detectStatus = $('detect-status');
    const hasReport = !!S.report;
    const df = (S.features && S.features.dataFiles) || {};
    const order = [['traits', 'Traits'], ['ancillaries', 'Ancillaries'], ['units', 'Units'],
      ['buildings', 'Buildings'], ['factions', 'Factions']];
    const known = order.some((k) => df[k[0]] !== undefined);
    if (state) {
      state.classList.toggle('hidden', !hasReport || !known);
      if (flagsEl) {
        flagsEl.innerHTML = order.map((k) => {
          const on = df[k[0]] === true;
          return '<span class="chip ' + (on ? 'ok' : 'off') + '" title="' +
            (on ? 'resolved from the game data tables' : 'not resolved (numeric ids / raw names)') + '">' +
            k[1] + (on ? ' &#10003;' : ' &mdash;') + '</span>';
        }).join('');
      }
    }
    const dirs = (S.data.detected || []).filter((d) => typeof d === 'string');
    const notes = S.data.detectedNotes || [];
    if (block) {
      block.classList.toggle('hidden', dirs.length === 0 && notes.length === 0);
      if (list) {
        list.innerHTML = dirs.map((d, i) =>
          '<li><span class="dirpath">' + esc(d) + '</span>' +
          '<button class="btn tiny ghost" data-act="use-data-dir" data-row="' + i + '" title="Use this folder as the data directory">Use</button></li>').join('');
      }
      if (notesEl) notesEl.innerHTML = notes.map((n) => '<li>' + esc(n) + '</li>').join('');
      if (detectStatus && S.data.detectSource) detectStatus.textContent = S.data.detectSource;
      const detTitle = $('detected-title');
      if (detTitle) {
        detTitle.textContent = /explicit/i.test(S.data.detectSource || '')
          ? 'Game data folders in use (explicit override)'
          : 'Detected game data folders';
      }
    }
    if (pathNote) pathNote.classList.toggle('hidden', !hasReport || S.source.mode === 'path');
    const overlayBtn = $('apply-overlay');
    if (overlayBtn) overlayBtn.disabled = dirs.length === 0;
  }

  // ------------------------------------------------------------- load / API
  async function fetchReport() {
    const dataDir = ($('data-dir') ? $('data-dir').value : '').trim();
    const overlay = (S.data.overlay || []).filter(Boolean);
    const base = {};
    if (S.source.mode === 'path' && S.source.path) base.save_path = S.source.path;
    if (S.fileB64) base.save_b64 = S.fileB64;
    const attempt = (extra) => postJson('/api/report', Object.assign({}, base, extra));
    let r = await attempt({
      data_dir: dataDir || undefined,
      data_dirs: overlay.length ? overlay.slice() : undefined
    });
    if (r.ok) {
      if (S.source.mode === 'path') S.caps.pathReport = true;
      return { report: r.json, mode: 'v2' };
    }
    if (r.ct.indexOf('json') !== -1) {
      let msg = responseErrorText(r);
      if (S.source.mode === 'path' && /save_b64/i.test(msg) && !/save_path/i.test(msg)) {
        S.caps.pathReport = false;
        throw new ApiError('This server build cannot open a save by path yet: <span class="mono">POST /api/report {"save_path"}</span> ' +
          'is still pending. Upload the <span class="mono">.sav</span> file instead, or retry after the server update.');
      }
      if (overlay.length && /data_dirs/i.test(msg)) {
        // Older build without overlay support: fall back to the first folder.
        r = await attempt({ data_dir: dataDir || overlay[0] });
        if (r.ok) {
          if (S.source.mode === 'path') S.caps.pathReport = true;
          return { report: r.json, mode: 'v2' };
        }
        msg = responseErrorText(r);
      }
      throw new ApiError(msg);
    }
    // Non-JSON failure: legacy (pre-v2) uploads can still use /api/inspect.
    if (S.source.mode === 'upload' && S.file) {
      const res = await fetch('/api/inspect', { method: 'POST', body: S.file });
      if (!res.ok) {
        let msg = '';
        try { msg = await res.text(); } catch (e) { /* ignore */ }
        throw new ApiError(msg || ('the server answered ' + res.status));
      }
      return { report: await res.json(), mode: 'v1' };
    }
    throw new ApiError(responseErrorText(r));
  }

  async function handleFile(file) {
    if (!file || S.loading) return;
    if (!/\.sav$/i.test(file.name)) {
      notify('warn', 'That does not look like a save', 'Please choose a <span class="mono">.sav</span> file (the editor reads the raw save bytes).');
      return;
    }
    if (S.source.mode !== 'upload' || S.source.name !== file.name) S.data.overlay = [];
    S.file = file;
    S.source = { mode: 'upload', path: '', name: file.name };
    S.loading = true;
    $('load-note').textContent = 'Reading ' + file.name + ' (' + fmtBytes(file.size) + ', decoding base64)\u2026';
    $('reparse').disabled = true;
    try {
      const buf = await file.arrayBuffer();
      S.fileB64 = bytesToBase64(new Uint8Array(buf));
      await loadReport();
    } catch (err) {
      notify('err', 'Could not load the chronicle', esc(err && err.message ? err.message : String(err)));
      $('load-note').textContent = 'Load failed \u2014 ' + (file ? file.name : '');
    } finally {
      S.loading = false;
      $('reparse').disabled = false;
    }
  }

  async function openByPath() {
    if (S.loading) return;
    const path = ($('save-path') ? $('save-path').value : '').trim();
    if (!path) {
      notify('warn', 'Enter a save path', 'Paste the server-local path of a <span class="mono">.sav</span> file, then press Open path.');
      return;
    }
    S.loading = true;
    S.file = null;
    S.fileB64 = null;
    if (S.source.mode !== 'path' || S.source.path !== path) S.data.overlay = [];
    S.source = { mode: 'path', path: path, name: baseName(path) };
    $('reparse').disabled = true;
    try {
      await loadReport();
    } catch (err) {
      // loadReport notifies by itself; keep the hint visible
    } finally {
      S.loading = false;
      $('reparse').disabled = false;
    }
  }

  async function detectDataFolders() {
    const path = (($('save-path') || {}).value || '').trim() || S.source.path || '';
    const statusEl = $('detect-status');
    const setStatus = (t) => { if (statusEl) statusEl.textContent = t; };
    if (!path) {
      notify('warn', 'Where is the save?', 'Enter a save path (or an install folder) above so the server can look for the adjacent game data folders.');
      return;
    }
    setStatus('Detecting\u2026');
    try {
      const r = await postJson('/api/detect-data', { path: path });
      if (r.ok && r.json) {
        const dirs = (Array.isArray(r.json.dirs) ? r.json.dirs
          : Array.isArray(r.json.data_dirs) ? r.json.data_dirs
            : Array.isArray(r.json.detected) ? r.json.detected : []).filter((d) => typeof d === 'string');
        const notes = (Array.isArray(r.json.notes) ? r.json.notes
          : Array.isArray(r.json.warnings) ? r.json.warnings : []).map(String);
        S.caps.detectData = true;
        S.data.detected = dirs;
        S.data.detectedNotes = notes;
        S.data.detectSource = dirs.length
          ? 'Detected by the server (' + dirs.length + ' folder' + (dirs.length === 1 ? '' : 's') + ').'
          : 'The server found no game data folders for that path.';
        updatePathHint('');
        renderDataPanel();
        notify('info', 'Data folders detected',
          dirs.length ? dirs.map(esc).join('<br>') : (notes.map(esc).join('<br>') || 'No game data folders were found beside that path.'));
        return;
      }
      const text = responseErrorText(r);
      const pending = r.status === 404 || /not found/i.test(r.text);
      if (pending) {
        S.caps.detectData = false;
        setStatus('detection endpoint pending');
        updatePathHint('Data-folder detection is not available on this server build yet (' + esc(text) +
          '). Enter the game data directory override instead.', 'pending');
        notify('warn', 'Data detection pending',
          'The server does not expose <span class="mono">/api/detect-data</span> yet; use the data-directory override for now.');
      } else {
        S.caps.detectData = true;
        setStatus('detection failed');
        notify('err', 'Data detection failed', esc(text));
      }
    } catch (err) {
      setStatus('detection failed');
      notify('err', 'Data detection failed', esc(err && err.message ? err.message : String(err)));
    }
  }

  async function applyDetectedOverlay() {
    const dirs = (S.data.detected || []).filter((d) => typeof d === 'string');
    if (!dirs.length) return;
    S.data.overlay = dirs.slice();
    if (S.report || S.file || S.fileB64) await loadReport();
    notify('info', 'Data overlay applied', 'Trait, ancillary, unit, building and faction names resolve from:<br>' +
      dirs.map(esc).join('<br>'));
    renderDataPanel();
  }

  async function useDetectedDir(index) {
    const dirs = (S.data.detected || []).filter((d) => typeof d === 'string');
    if (!dirs[index]) return;
    const input = $('data-dir');
    if (input) input.value = dirs[index];
    S.data.overlay = [];
    if (S.report || S.file || S.fileB64) await loadReport();
    notify('info', 'Data directory set', 'Using <span class="mono">' + esc(dirs[index]) + '</span> as the override.');
  }

  async function loadReport() {
    const hasSource = !!S.file || !!S.fileB64 || (S.source.mode === 'path' && !!S.source.path);
    if (!hasSource) return;
    const displayName = S.source.name || (S.file ? S.file.name : 'save');
    clearBanners();
    setApiBadge('reading');
    $('load-note').textContent = 'Parsing ' + displayName + (S.source.mode === 'path' ? ' (server path)' : '') + '\u2026';
    $('apply-top').disabled = true;
    $('apply-btn').disabled = true;
    // Clear stale detection state; the new report repopulates it when the
    // server detected folders for this save.
    S.data.detected = [];
    S.data.detectedNotes = [];
    S.data.detectSource = '';
    try {
      const got = await fetchReport();
      S.report = got.report;
      S.apiMode = got.mode;
      S.features = detectFeatures();
      S.checks = { items: [], source: null, at: null };
      S.flags = { factions: {}, settlements: {}, characters: {}, armies: {} };
      S.edits = emptyEdits();
      S.sel = { char: null, settle: null, army: null };
      S.filters = { factions: '', settlements: '', characters: '', armies: '' };
      ['faction-search', 'settle-search', 'char-search', 'army-search'].forEach((id) => { const el = $(id); if (el) el.value = ''; });
      // Reset the P2-10 read views and their filters for the new chronicle.
      S.foreign = { faction: null };
      S.script = { start: 0, limit: 300, target: null, lines: null, linesText: null };
      S.messages = { limit: 200, missionLimit: 200 };
      ['check-text', 'script-search', 'script-jump', 'diplo-search', 'msg-search'].forEach((id) => { const el = $(id); if (el) el.value = ''; });
      const chkSev = $('check-severity'); if (chkSev) chkSev.value = 'all';
      const msgType = $('msg-type'); if (msgType) msgType.value = '';
      const scriptCase = $('script-matchcase'); if (scriptCase) scriptCase.checked = false;

      // Data folders the server auto-detected for this save.
      const dd = normalizeDataDirs(S.report);
      if (dd.dirs.length || dd.notes.length) {
        S.data.detected = dd.dirs;
        S.data.detectedNotes = dd.notes;
        const how = dd.source ? ' (' + dd.source + ')' : '';
        S.data.detectSource = S.source.mode === 'path'
          ? 'Auto-detected beside the save path' + how + '.'
          : 'Reported by the server' + how + '.';
      }
      // A path-based report may echo the save bytes back so edits can still be
      // applied without a browser upload.
      if (!S.fileB64 && S.report && typeof S.report.save_b64 === 'string' && S.report.save_b64) {
        S.fileB64 = S.report.save_b64;
      }

      buildDerived();
      setDefaults();
      buildPickers();
      populateNameLists();
      runChecks(true);

      document.title = displayName + ' \u2014 Campaign Save Editor';
      const welcome = $('welcome-panel');
      if (welcome) welcome.classList.add('hidden');
      $('tabbar').classList.remove('hidden');
      const chip = $('file-chip');
      chip.classList.remove('hidden');
      const size = S.report && S.report.file_size !== undefined ? S.report.file_size : (S.file ? S.file.size : 0);
      chip.innerHTML = '<b>' + esc(displayName) + '</b> &middot; ' + fmtBytes(size) +
        (S.source.mode === 'path' ? ' &middot; local path' : '');
      chip.title = S.source.mode === 'path' ? S.source.path : '';
      const cap = editCapability();
      $('load-note').textContent = 'Chronicle read: ' + (factions().length) + ' factions, ' + settlements().length +
        ' settlements. ' + (rexReadOnly() ? 'This REX save is view-only in this build (no edits are staged).'
          : 'Edits are staged until you press Apply.');
      renderAll();

      const c = cb();
      if (c && c.supported === false) {
        notify('err', 'Campaign state is not editable in this save',
          esc(c.reason || 'The offline parser does not understand this world payload. The save header was still read; editing is disabled.'));
      } else {
        const bits = [];
        bits.push(factions().length + ' factions');
        bits.push(settlements().length + ' settlements');
        bits.push(S.dv.chars.length + ' characters');
        bits.push(S.dv.armies.length + ' armies');
        const dirs = (S.data.detected || []).length;
        notify('ok', 'Chronicle read: ' + displayName,
          bits.join(' &middot; ') + ' &middot; ' + esc(engineLabel()) +
          (dirs ? ' &middot; ' + dirs + ' data folder' + (dirs === 1 ? '' : 's') + ' auto-detected' : ''));
      }
      const capInfo = editCapability();
      if (rexReadOnly()) {
        notify('warn', 'REX save \u2014 read-only (server capability flags)',
          'The server reports <span class="mono">read_only: true</span> for this save' +
          (capInfo.notes ? ': ' + esc(withPeriod(capInfo.notes)) : '.') +
          ' Every editor is disabled and Apply is unavailable; the report and checks are still available.', { timeout: 0 });
      } else if (capInfo.partial && capInfo.notes) {
        notify('info', 'Partial edit support for this save',
          '<b>' + esc(engineLabel()) + '</b> \u2014 the server advertises a <b>partial</b> edit scope: ' +
          esc(withPeriod(capInfo.notes)), { timeout: 0 });
      } else if (S.apiMode === 'v1') {
        notify('warn', 'Legacy v1 API \u2014 some v2 features pending',
          'The server does not expose <span class="mono">/api/report</span> yet, so this page is using the original inspect/apply endpoints. ' +
          'Trait, ancillary, building, population, agent and server-side consistency data will light up once the v2 API and parser land; ' +
          'those editors show a <b>pending</b> notice meanwhile.');
      } else if (c && c.v2 === false) {
        notify('warn', 'v2 API present, parser fields pending',
          'The server answered <span class="mono">/api/report</span>, but the campaign parser still returns the v1 field set. ' +
          'v2 editors (traits, ancillaries, buildings, population, agents) stay pending until the parser lands.');
      }
      if (cb().engine === 'rex') {
        const ro = rexReadOnly();
        const setHint = (id, text) => { const el = $(id); if (el) el.innerHTML = text; };
        setHint('factions-hint', 'REX save: treasuries and faction status are fixed-width values in the save' +
          (ro ? '. The server advertises read-only for this save, so the fields cannot be edited.'
            : '; edit them and press Apply. Structural faction edits may be refused by the server.'));
        setHint('settlements-hint', 'REX save: ownership, population, level and named buildings are read from the save ' +
          '(REX has no castle flag). Click a settlement to inspect it in the writ on the right' +
          (ro ? '; editing is disabled for this save.' : '; population, level, buildings and unit rosters can be edited.'));
        setHint('characters-hint', 'REX save: ages, map positions, trait points and ancillaries are read from the save. ' +
          'Click a character to inspect the writ on the right' +
          (ro ? '; editing is disabled for this save.' : '; age, position and existing-trait points can be edited.'));
        setHint('armies-hint', 'REX save: host positions, generals, unit counts and named unit rosters are read from the save.' +
          (ro ? ' This save is read-only.' : ' Click a host to open its roster; unit counts and add/remove are server-side edits.'));
        setHint('agents-hint', 'REX save: agents are derived from the parsed character kinds (only spies and diplomats on this save).');
      }
      setApiBadge(S.apiMode);
      $('apply-top').disabled = !editable() || summarizeEdits().b.counts.total === 0;
      renderDataPanel();
      renderExport();
    } catch (err) {
      const msg = err && err.message ? err.message : String(err);
      setApiBadge('error');
      if (S.caps.pathReport === false) {
        updatePathHint(msg, 'pending');
        notify('warn', 'Path loading pending', msg);
      } else {
        notify('err', 'The chronicle could not be read', esc(msg));
      }
      $('load-note').textContent = 'Parse failed \u2014 ' + displayName;
      if (S.source.mode === 'path') updatePathHint(esc(msg), 'pending');
      $('apply-top').disabled = true;
    }
  }

  function engineLabel() {
    const eng = (cb() && cb().engine) || (S.report && S.report.engine) || 'unknown';
    const fmt = S.report && S.report.version ? ' ' + S.report.version : '';
    return (eng === 'm2ex' ? 'M2EX' : eng === 'rex' ? 'REX' : 'unknown engine') + fmt;
  }
  // Container format (V2/V3). Capability flags, not the format, decide editing.
  function saveFormat() {
    const r = S.report || {};
    const c = r.campaign || r;
    const raw = (c && (c.container || c.format || c.save_format)) || r.version || (c && c.version) || '';
    const text = String(raw || '').toLowerCase();
    if (text.indexOf('v3') !== -1 || text === '3') return 'v3';
    if (text.indexOf('v2') !== -1 || text === '2') return 'v2';
    return '';
  }
  function setFormatBadge() {
    const fmt = S.report ? saveFormat() : '';
    [$('format-badge'), $('format-badge-export')].forEach((el) => {
      if (!el) return;
      if (!fmt) { el.classList.add('hidden'); return; }
      el.classList.remove('hidden');
      el.className = 'format-badge ' + fmt;
      el.textContent = fmt.toUpperCase() + ' container';
      el.title = 'Save container format: ' + fmt.toUpperCase() +
        (fmt === 'v3' ? ' (engine V3; editing follows the server capability flags)' : '');
    });
  }

  // REX campaign data is readable but the edit adapter is still being finished;
  // until the report advertises write support, REX saves are view-only.
  function rexReadOnly() {
    const c = cb();
    if (!c || c.engine !== 'rex' || c.supported === false) return false;
    if (c.editable === true || c.read_only === false || c.edits_supported === true) return false;
    if (c.capabilities && (c.capabilities.edits === true || c.capabilities.apply === true)) return false;
    return true;
  }
  function editable() {
    const c = cb();
    return !!(S.report && c && c.supported !== false) && !rexReadOnly();
  }
  // Server-advertised edit capability (editor-api adds these v2 report fields).
  function withPeriod(text) {
    const t = String(text || '').trim();
    if (!t) return '';
    return /[.!?]$/.test(t) ? t : t + '.';
  }
  function editCapability() {
    const c = cb() || {};
    const notesRaw = c.edit_notes;
    const notes = Array.isArray(notesRaw) ? notesRaw.filter(Boolean).join(' ') :
      (typeof notesRaw === 'string' ? notesRaw.trim() : '');
    const scope = (typeof c.edit_scope === 'string' && c.edit_scope) || null;
    return {
      scope: scope,
      partial: scope === 'partial' || scope === 'limited' || c.edit_scope_partial === true,
      notes: notes,
      writable: editable()
    };
  }
  function setApiBadge(state) {
    const badge = $('api-badge');
    const text = $('api-badge-text');
    if (!badge || !text) return;
    badge.className = 'seal';
    if (state === 'reading') { text.textContent = 'reading the chronicle\u2026'; return; }
    if (state === 'error') { badge.classList.add('err'); text.textContent = 'read failed'; return; }
    if (state === 'unknown') { text.textContent = 'awaiting a chronicle'; return; }
    if (S.apiMode === 'v2') {
      const pending = !!(cb() && cb().v2 === false);
      const cap = editCapability();
      badge.classList.add(pending || rexReadOnly() || cap.partial ? 'pending' : 'v2');
      text.textContent = rexReadOnly() ? 'REX \u00b7 read-only (view)'
        : cap.partial ? 'API v2 \u00b7 partial edits'
          : pending ? 'API v2 \u00b7 parser fields pending' : 'API v2 \u00b7 JSON report';
    } else {
      badge.classList.add('v1');
      text.textContent = 'legacy API v1 \u00b7 v2 pending';
    }
  }

  // ---------------------------------------------------------------- sorting
  const SORT_GETTERS = {
    settlements: {
      ownerName: (r) => r.ownerName,
      prevName: (r) => r.prevName,
      typeName: (r) => r.typeName,
      population: (r) => r.population
    },
    characters: {
      kind: (r) => r.kindLabel
    },
    armies: {
      generalName: (r) => r.generalName,
      tileX: (r) => r.tileX,
      isGeneral: (r) => (r.isGeneral ? 1 : 0),
      detailCount: (r) => r.detailCount
    },
    agents: {
      kind: (r) => r.kindLabel,
      settlement: (r) => r.residenceName,
      name: (r) => r.name
    },
    traits: {
      points: (r) => r.points,
      level: (r) => r.level,
      name: (r) => r.name
    },
    units: {
      id: (r) => r.id,
      name: (r) => r.name,
      count: (r) => r.count,
      state: (r) => r.state
    },
    checks: {
      severity: (r) => (r.severity === 'error' ? 0 : r.severity === 'warning' ? 1 : 2),
      code: (r) => humanCode(r.code),
      message: (r) => r.message,
      involved: (r) => r.involvedText
    },
    foreign: {
      region: (r) => r.region,
      faction: (r) => r.faction,
      general: (r) => r.general || r.generalPtr || '',
      soldiers: (r) => r.soldiers,
      tileX: (r) => r.tileX,
      tileY: (r) => r.tileY,
      armyIndex: (r) => r.armyIndex
    },
    messages: {
      index: (r) => r.index,
      type: (r) => r.type,
      date: (r) => r.date,
      faction: (r) => r.faction,
      subject: (r) => r.subject,
      title: (r) => r.title,
      text: (r) => r.text
    }
  };

  function sortRows(tableName, rows) {
    const st = S.sort[tableName] || { key: null, dir: 1 };
    if (!st.key) return rows;
    const getters = SORT_GETTERS[tableName] || {};
    const get = getters[st.key] || ((r) => r[st.key]);
    return rows.slice().sort((a, b) => {
      let va = get(a), vb = get(b);
      const aEmpty = va === undefined || va === null || va === '';
      const bEmpty = vb === undefined || vb === null || vb === '';
      if (aEmpty && bEmpty) return (a._order || 0) - (b._order || 0);
      if (aEmpty) return st.dir;
      if (bEmpty) return -st.dir;
      let cmp = 0;
      if (typeof va === 'number' || typeof vb === 'number') {
        cmp = numOr(va, 0) - numOr(vb, 0);
      } else if (/^-?\d+(\.\d+)?$/.test(String(va).trim()) && /^-?\d+(\.\d+)?$/.test(String(vb).trim())) {
        cmp = parseFloat(va) - parseFloat(vb);
      } else {
        cmp = String(va).localeCompare(String(vb), undefined, { numeric: true, sensitivity: 'base' });
      }
      return (cmp * st.dir) || ((a._order || 0) - (b._order || 0));
    });
  }

  function markSortHeaders(tableName) {
    const table = document.querySelector('table[data-table="' + tableName + '"]');
    if (!table) return;
    const st = S.sort[tableName] || {};
    $$('th[data-key]', table).forEach((th) => {
      th.classList.remove('sorted', 'sorted-asc', 'sorted-desc');
      if (th.dataset.key === st.key) {
        th.classList.add('sorted', st.dir > 0 ? 'sorted-asc' : 'sorted-desc');
        th.setAttribute('aria-sort', st.dir > 0 ? 'ascending' : 'descending');
      } else {
        th.removeAttribute('aria-sort');
      }
    });
  }

  document.addEventListener('click', (e) => {
    const th = e.target.closest('th[data-key]');
    if (!th) return;
    const table = th.closest('table[data-table]');
    if (!table) return;
    const name = table.dataset.table;
    const fn = TABLE_RENDER[name];
    if (!fn) return;
    const st = S.sort[name] || (S.sort[name] = { key: null, dir: 1 });
    if (st.key === th.dataset.key) st.dir = -st.dir; else { st.key = th.dataset.key; st.dir = 1; }
    fn();
  });

  // ------------------------------------------------------------ dirty helpers
  function markInput(input, dirty) {
    if (!input) return;
    input.classList.toggle('dirty', !!dirty);
  }
  function dateOrig(field) {
    const c = cb();
    if (field === 'turn') return c.turn_number ? String(c.turn_number.value) : '';
    if (field === 'year') return c.year ? String(c.year.value) : '';
    if (field === 'season') return c.season ? String(c.season.value) : '';
    return '';
  }
  function markDateDirty(input, field) {
    if (!input) return;
    const orig = dateOrig(field);
    const val = String(input.value);
    markInput(input, orig !== '' && val !== orig && val.trim() !== '');
  }
  function factionEdit(fi) {
    if (!S.edits.factions[fi]) S.edits.factions[fi] = {};
    return S.edits.factions[fi];
  }
  function settlementEdit(idx) {
    if (!S.edits.settlements[idx]) S.edits.settlements[idx] = {};
    return S.edits.settlements[idx];
  }
  function characterEdit(key) {
    if (!S.edits.characters[key]) S.edits.characters[key] = {};
    return S.edits.characters[key];
  }
  function charRec(key) { return S.dv ? S.dv.charByKey[key] : null; }
  function settleRec(idx) { return S.dv ? S.dv.settlementByIndex[idx] : null; }

  function traitRowsFor(key, ch) {
    const e = characterEdit(key);
    if (!e.traits) {
      const list = traitListOf(ch);
      e.traitsAvailable = list !== null;
      e.traits = (list || []).map((t) => ({
        id: intOr(t.id, -1), points: intOr(t.points, 0), level: intOr(t.level, -1),
        name: t.name || '', origId: intOr(t.id, -1), origPoints: intOr(t.points, 0),
        origLevel: intOr(t.level, -1), removed: false, added: false
      }));
    }
    return e.traits;
  }
  function ancillaryRowsFor(key, ch) {
    const e = characterEdit(key);
    if (!e.ancillaries) {
      const list = ancillaryListOf(ch);
      e.ancillariesAvailable = list !== null;
      e.ancillaries = (list || []).map((a) => ({
        id: intOr(a.id, a.id), name: a.name || '', origId: intOr(a.id, a.id),
        removed: false, added: false
      }));
    }
    return e.ancillaries;
  }
  function buildingRowsFor(idx, s) {
    const e = settlementEdit(idx);
    if (!e.buildings) {
      const list = buildingListOf(s);
      e.buildingsAvailable = list !== null;
      e.buildings = (list || []).map((b, index) => ({
        slot: index, id: intOr(b.id, -1), level: intOr(b.level, 0), name: b.name || '',
        levelName: b.level_name || '', fortLevel: intOr(b.fortification_level, -1),
        origId: intOr(b.id, -1), origLevel: intOr(b.level, 0), origName: b.name || '',
        removed: false, added: false
      }));
    }
    return e.buildings;
  }
  function canEditBuildingsNow() {
    return editable() && (!!(S.features && S.features.canEditBuildings) || cb().engine === 'rex');
  }
  function rowsDirty(rows) {
    if (!rows) return false;
    return rows.some((r) => r.added || r.removed || r.id !== r.origId || r.level !== r.origLevel ||
      (r.points !== undefined && r.points !== r.origPoints));
  }
  function charIsDirty(key) {
    const rec = charRec(key);
    const e = S.edits.characters[key];
    if (!rec || !e) return false;
    const ch = rec.ch;
    if (e.age !== undefined && String(e.age) !== String(ageValue(ch))) return true;
    if (e.sx !== undefined || e.sy !== undefined) {
      if ((e.sx !== undefined && String(e.sx) !== String(ch.sx)) ||
        (e.sy !== undefined && String(e.sy) !== String(ch.sy))) return true;
    }
    if (rowsDirty(e.traits)) return true;
    if (rowsDirty(e.ancillaries)) return true;
    return false;
  }
  function settleIsDirty(idx) {
    const rec = settleRec(idx);
    const e = S.edits.settlements[idx];
    if (!rec || !e) return false;
    const s = rec;
    if (e.owner !== undefined && String(e.owner) !== String(s.owner_faction)) return true;
    if (e.population !== undefined && String(e.population) !== String(popValue(s))) return true;
    if (e.level !== undefined && String(e.level) !== String(s.level)) return true;
    if (e.castle !== undefined && !!e.castle !== !!s.castle) return true;
    if (rowsDirty(e.buildings)) return true;
    return false;
  }
  function factionIsDirty(fi) {
    const f = factionByIndex(fi);
    const e = S.edits.factions[fi];
    if (!f || !e) return false;
    if (e.gold !== undefined && String(e.gold) !== String(f.treasury.value)) return true;
    if (e.status !== undefined && String(e.status) !== String(f.status.value)) return true;
    return false;
  }
  function syncRowDirty(kind, id) {
    let tr = null;
    if (kind === 'char') tr = document.querySelector('tr[data-select="char:' + id + '"]');
    if (kind === 'settle') tr = document.querySelector('tr[data-select="settle:' + id + '"]');
    if (kind === 'faction') tr = document.querySelector('tr[data-select="faction:' + id + '"]');
    if (!tr) return;
    const dirty = kind === 'char' ? charIsDirty(id) : kind === 'settle' ? settleIsDirty(intOr(id, -1)) : factionIsDirty(intOr(id, -1));
    tr.classList.toggle('row-dirty', dirty);
  }
  const refreshTopApply = debounce(function () {
    if (!S.report) return;
    const top = $('apply-top');
    if (!top) return;
    if (!editable()) { top.disabled = true; return; }
    const sum = summarizeEdits();
    top.disabled = sum.b.counts.total === 0;
  }, 260);

  function touchExport() {
    S.exportDirty = true;
    if (S.tab === 'export') renderExport();
    refreshTopApply();
  }

  // -------------------------------------------------------- table renderers
  function statusOptions(selected) {
    return STATUS_NAMES.map((n, i) =>
      '<option value="' + i + '"' + (intOr(selected, -1) === i ? ' selected' : '') + '>' + n + '</option>').join('');
  }

  function renderFactions() {
    const table = $('faction-table');
    if (!table) return;
    markSortHeaders('factions');
    const tbody = table.tBodies[0];
    const q = S.filters.factions.toLowerCase().trim();
    const rows = factions().map((f) => {
      const e = S.edits.factions[f.index] || {};
      const goldStr = e.gold !== undefined ? String(e.gold) : String(f.treasury.value);
      const statusVal = e.status !== undefined ? e.status : f.status.value;
      const name = factionLabel(f);
      return {
        _order: f.index, raw: f, index: f.index, type: f.type, name: name,
        gold: numOr(goldStr, 0), goldStr: goldStr, status: numOr(statusVal, 0), statusVal: statusVal,
        chars: (f.characters || []).length, armies: (f.armies || []).length,
        culture: f.culture || '',
        settlements: isNum(f.settlements) ? f.settlements : settlementCountFor(f.index),
        search: (name + ' ' + f.index + ' ' + f.type + ' ' + statusName(statusVal)).toLowerCase()
      };
    }).filter((r) => !q || r.search.indexOf(q) !== -1);
    tbody.innerHTML = sortRows('factions', rows).map((r) => {
      const f = r.raw;
      const goldDirty = r.goldStr !== String(f.treasury.value);
      const statusDirty = String(r.statusVal) !== String(f.status.value);
      const flag = S.flags.factions[f.index];
      return '<tr data-select="faction:' + f.index + '" class="' + (factionIsDirty(f.index) ? 'row-dirty ' : '') +
        (flag ? 'flag-' + flag + ' ' : '') + '">' +
        '<td class="idx">' + f.index + '</td>' +
        '<td>' + esc(r.name) + (flag ? ' <span class="flagmark" title="Flagged by the consistency checker">&#9888;</span>' : '') + '</td>' +
        '<td class="num">' + esc(f.type) + (r.culture ? '<span class="sub">' + esc(r.culture) + '</span>' : '') + '</td>' +
        '<td><input type="number" class="cell-input' + (goldDirty ? ' dirty' : '') + '" data-bind="f-gold" data-idx="' + f.index + '" value="' + esc(r.goldStr) + '" title="Treasury in denari"' + (editable() ? '' : ' disabled') + '></td>' +
        '<td><select class="cell-select' + (statusDirty ? ' dirty' : '') + '" data-bind="f-status" data-idx="' + f.index + '"' + (editable() ? '' : ' disabled') + '>' + statusOptions(r.statusVal) + '</select></td>' +
        '<td class="num">' + r.chars + '</td><td class="num">' + r.armies + '</td><td class="num">' + r.settlements + '</td></tr>';
    }).join('') || '<tr><td colspan="8"><div class="empty-state">No factions match this search.</div></td></tr>';
    $('faction-count').textContent = rows.length + ' of ' + factions().length + ' factions';
  }

  function settlementCountFor(fi) {
    return settlements().filter((s) => s.owner_faction === fi).length;
  }
  function ownerSelectOptions(selected) {
    const opts = factions().map((f) =>
      '<option value="' + f.index + '"' + (intOr(selected, -2) === f.index ? ' selected' : '') + '>' +
      esc(factionLabelLong(f)) + ' [' + f.index + ']</option>').join('');
    return (intOr(selected, -2) === -1 ? '<option value="-1" selected>(unresolved owner)</option>' : '') + opts;
  }
  function prevOwnerLabel(prev) {
    const n = intOr(prev, -1);
    return n === -1 ? '&mdash;' : '<span class="dim">type ' + n + '</span>';
  }

  function renderSettlements() {
    const table = $('settlement-table');
    if (!table) return;
    markSortHeaders('settlements');
    const tbody = table.tBodies[0];
    const q = S.filters.settlements.toLowerCase().trim();
    const rows = settlements().map((s) => {
      const e = S.edits.settlements[s.index] || {};
      const ownerVal = e.owner !== undefined ? e.owner : s.owner_faction;
      const pop = popValue(s);
      const popStr = e.population !== undefined ? String(e.population) : (pop !== undefined ? String(pop) : '');
      const ownerName = intOr(ownerVal, -1) >= 0 ? factionLabelByIndex(intOr(ownerVal, -1)) : '(unresolved)';
      const typeName = s.type_name || '';
      const tile = (s.tile && s.tile[0] >= 0) ? (s.tile[0] + ', ' + s.tile[1]) : '&mdash;';
      return {
        _order: s.index, raw: s, index: s.index, name: settlementLabel(s), label: s.label || '\u2014',
        level: intOr(s.level, 0), typeName: typeName || (s.castle ? 'castle' : ''),
        population: pop !== undefined ? numOr(pop, 0) : -1, popStr: popStr, hasPop: pop !== undefined,
        ownerVal: ownerVal, ownerName: ownerName, prevName: intOr(s.previous_owner, -1),
        tileX: (s.tile && s.tile[0] >= 0) ? s.tile[0] : -1, tile: tile,
        search: (settlementLabel(s) + ' ' + (s.label || '') + ' ' + ownerName).toLowerCase()
      };
    }).filter((r) => !q || r.search.indexOf(q) !== -1);
    tbody.innerHTML = sortRows('settlements', rows).map((r) => {
      const s = r.raw;
      const flag = S.flags.settlements[s.index];
      const dirty = settleIsDirty(s.index);
      const popCell = r.hasPop
        ? '<input type="number" min="0" class="cell-input" data-bind="s-pop" data-idx="' + s.index + '" value="' + esc(r.popStr) + '" title="Population (v2 edit)"' + (editable() ? '' : ' disabled') + '>'
        : '<span class="dim" title="Population arrives with the v2 report">&mdash;</span>';
      const selected = S.sel.settle === s.index;
      return '<tr data-select="settle:' + s.index + '" class="' + (selected ? 'selected ' : '') + (dirty ? 'row-dirty ' : '') + (flag ? 'flag-' + flag + ' ' : '') + '">' +
        '<td class="idx">' + s.index + '</td>' +
        '<td><b>' + esc(r.name) + '</b>' + (flag ? ' <span class="flagmark" title="Flagged by the consistency checker">&#9888;</span>' : '') + '</td>' +
        '<td>' + esc(r.label) + '</td>' +
        '<td class="num">' + r.level + '</td>' +
        '<td>' + settlementTypeBadge(s) + '</td>' +
        '<td>' + popCell + '</td>' +
        '<td>' + esc(r.ownerName) + '</td></tr>';
    }).join('') || '<tr><td colspan="7"><div class="empty-state">No settlements match this search.</div></td></tr>';
    $('settle-count').textContent = rows.length + ' of ' + settlements().length + ' settlements';
    renderSettleDetail();
  }

  function charArmyLabel(ch) {
    if (ch && isNum(ch.army_index) && ch.army_index >= 0) return 'army #' + ch.army_index;
    return ch && ch.has_army ? 'army' : '&mdash;';
  }
  function renderCharacters() {
    const table = $('character-table');
    if (!table) return;
    markSortHeaders('characters');
    const tbody = table.tBodies[0];
    const q = S.filters.characters.toLowerCase().trim();
    const rows = (S.dv ? S.dv.chars : []).map((rec) => {
      const ch = rec.ch, e = S.edits.characters[rec.key] || {};
      const kind = charKind(ch);
      const ageStr = e.age !== undefined ? String(e.age) : String(ageValue(ch));
      const sxStr = e.sx !== undefined ? String(e.sx) : String(ch.sx);
      const syStr = e.sy !== undefined ? String(e.sy) : String(ch.sy);
      const kindText = kind ? kindLabel(kind.kind) : '';
      return {
        _order: rec.fi * 10000 + intOr(ch.index, 0),
        fi: rec.fi, f: rec.f, ch: ch, key: rec.key, index: ch.index,
        faction: rec.fi, factionName: factionLabel(rec.f), name: charLabel(ch),
        kindLabel: kindText, age: numOr(ageStr, 0), ageStr: ageStr, sx: numOr(sxStr, 0), sxStr: sxStr,
        sy: numOr(syStr, 0), syStr: syStr, hasArmy: !!ch.has_army,
        armyIndex: isNum(ch.army_index) ? ch.army_index : -1,
        search: (charLabel(ch) + ' ' + kindText + ' ' + factionLabel(rec.f) + ' ' + rec.key).toLowerCase()
      };
    }).filter((r) => !q || r.search.indexOf(q) !== -1);
    tbody.innerHTML = sortRows('characters', rows).map((r) => {
      const ch = r.ch, e = S.edits.characters[r.key] || {};
      const flag = S.flags.characters[r.key];
      const dirty = charIsDirty(r.key);
      const selected = S.sel.char === r.key;
      const ageDirty = String(r.ageStr) !== String(ageValue(ch));
      const sxDirty = String(r.sxStr) !== String(ch.sx);
      const syDirty = String(r.syStr) !== String(ch.sy);
      return '<tr data-select="char:' + r.key + '" class="' + (selected ? 'selected ' : '') + (dirty ? 'row-dirty ' : '') + (flag ? 'flag-' + flag + ' ' : '') + '">' +
        '<td class="idx" title="' + esc(r.factionName) + '">' + r.fi + '</td>' +
        '<td class="idx">' + r.index + '</td>' +
        '<td><b>' + esc(r.name) + '</b>' + (flag ? ' <span class="flagmark" title="Flagged by the consistency checker">&#9888;</span>' : '') + '</td>' +
        '<td>' + kindBadge(ch) + '</td>' +
        '<td><input type="number" class="cell-input narrow' + (ageDirty ? ' dirty' : '') + '" data-bind="c-age" data-key="' + r.key + '" value="' + esc(r.ageStr) + '"' + (editable() ? '' : ' disabled') + '></td>' +
        '<td><input type="number" class="cell-input narrow' + (sxDirty ? ' dirty' : '') + '" data-bind="c-sx" data-key="' + r.key + '" value="' + esc(r.sxStr) + '"' + (editable() ? '' : ' disabled') + '></td>' +
        '<td><input type="number" class="cell-input narrow' + (syDirty ? ' dirty' : '') + '" data-bind="c-sy" data-key="' + r.key + '" value="' + esc(r.syStr) + '"' + (editable() ? '' : ' disabled') + '></td></tr>';
    }).join('') || '<tr><td colspan="7"><div class="empty-state">No characters match this search.</div></td></tr>';
    $('char-count').textContent = rows.length + ' of ' + (S.dv ? S.dv.chars.length : 0) + ' characters';
    renderCharDetail();
  }

  // ----------------------------------------------------------- army rosters
  function armyKeyOf(fi, ai) { return fi + ':' + ai; }
  function armyEdit(fi, ai) {
    const key = armyKeyOf(fi, ai);
    if (!S.edits.armies[key]) S.edits.armies[key] = {};
    return S.edits.armies[key];
  }
  function unitRowsFor(rec) {
    const a = rec.a;
    const e = armyEdit(rec.fi, intOr(a.index, 0));
    if (!e.units) {
      const list = Array.isArray(a.unit_details) ? a.unit_details : null;
      e.unitsAvailable = list !== null;
      e.units = (list || []).map((u, slot) => ({
        slot: slot,
        id: intOr(u.id, -1),
        name: u.name || '',
        count: intOr(u.count, intOr(u.starting, 0)),
        origCount: intOr(u.count, intOr(u.starting, 0)),
        origId: intOr(u.id, -1),
        origName: u.name || '',
        removed: false, added: false
      }));
    }
    return e.units;
  }
  function selectedArmyRec() {
    if (!S.dv || !S.sel.army) return null;
    const parts = String(S.sel.army).split(':');
    const fi = intOr(parts[0], -1), ai = intOr(parts[1], -1);
    return S.dv.armies.find((r) => r.fi === fi && intOr(r.a.index, -1) === ai) || null;
  }
  function renderArmyWrit() {
    const panel = $('army-writ-panel');
    if (!panel) return;
    const isRex = (cb().engine === 'rex');
    const show = !!S.report && isRex && S.dv && S.dv.armies.length > 0;
    panel.classList.toggle('hidden', !show);
    if (!show) return;
    const rec = selectedArmyRec() || S.dv.armies[0];
    if (!rec) return;
    if (!S.sel.army) S.sel.army = armyKeyOf(rec.fi, intOr(rec.a.index, 0));
    const a = rec.a;
    const title = $('army-title'), chips = $('army-chips');
    if (title) title.textContent = 'Host #' + intOr(a.index, 0) + ' \u2014 ' + factionLabel(rec.f);
    if (chips) {
      const bits = [];
      bits.push('<span class="chip">' + esc(factionLabel(rec.f)) + ' [' + rec.fi + ']</span>');
      if (isNum(a.units)) bits.push('<span class="chip">' + esc(a.units) + ' unit slots</span>');
      if (a.is_general !== undefined) bits.push('<span class="chip">' + (a.is_general ? 'general-led' : 'captain-led') + '</span>');
      if (a.is_navy) bits.push('<span class="chip">navy</span>');
      if (a.under_siege) bits.push('<span class="chip">besieged</span>');
      if (isNum(a.sx) && isNum(a.sy)) bits.push('<span class="chip">tile ' + esc(a.sx) + ', ' + esc(a.sy) + '</span>');
      chips.innerHTML = bits.join('');
    }
    const pending = $('units-pending'), wrap = $('unit-wrap'), addRow = $('unit-add-row');
    const avail = Array.isArray(a.unit_details);
    if (pending) pending.classList.toggle('hidden', avail);
    if (wrap) wrap.classList.toggle('hidden', !avail);
    const canEdit = editable();
    if (addRow) addRow.classList.toggle('hidden', !avail || !canEdit);
    ['unit-add-name', 'unit-add-count', 'unit-add-submit'].forEach((id) => {
      const el = $(id); if (el) el.disabled = !canEdit;
    });
    if (!avail) return;
    const rows = unitRowsFor(rec);
    markSortHeaders('units');
    const view = sortRows('units', rows.map((r, i) => {
      const changed = intOr(r.count, 0) !== r.origCount;
      return {
        _order: i, row: r, id: intOr(r.id, -1) >= 0 ? intOr(r.id, -1) : r.slot,
        name: r.name || '', count: intOr(r.count, 0),
        state: r.added ? 'added' : r.removed ? 'removed' : changed ? 'changed' : 'saved'
      };
    }));
    $('unit-table').tBodies[0].innerHTML = view.map((v) => {
      const r = v.row;
      const i = rows.indexOf(r);
      const changed = intOr(r.count, 0) !== r.origCount;
      const stateBadge = r.added ? '<span class="badge pending">added</span>' :
        r.removed ? '<span class="badge dirty">removed</span>' :
          changed ? '<span class="badge dirty">changed</span>' : '<span class="dim">saved</span>';
      const slotCell = r.added
        ? '<span class="dim">new</span>'
        : '<span class="mono">' + esc(intOr(r.id, -1) >= 0 ? r.id : r.slot) + '</span>';
      const nameCell = r.added
        ? '<input type="text" class="cell-input" list="unit-name-list" value="' + esc(r.name) +
          '" data-bind="u-name" data-row="' + i + '" placeholder="unit name">'
        : (esc(r.name) || '<span class="dim">unit ' + esc(r.slot) + '</span>');
      const countCell = canEdit
        ? '<input type="number" min="1" value="' + esc(r.count) + '" data-bind="u-count" data-row="' + i + '"' + (r.removed ? ' disabled' : '') + '>'
        : '<span class="dim">' + esc(r.count) + '</span>';
      const action = !canEdit
        ? '<span class="dim" title="Read-only for this save">\u2014</span>'
        : (r.removed
          ? '<button class="iconbtn undo" data-act="unit-restore" data-row="' + i + '" title="Restore">restore</button>'
          : '<button class="iconbtn" data-act="unit-remove" data-row="' + i + '" title="Mark for removal">remove</button>');
      return '<tr class="' + (r.removed ? 'removed ' : '') + (r.added ? 'added' : '') + '">' +
        '<td>' + slotCell + '</td>' +
        '<td>' + nameCell + '</td>' +
        '<td>' + countCell + '</td>' +
        '<td>' + stateBadge + '</td>' +
        '<td class="right">' + action + '</td></tr>';
    }).join('') || '<tr><td colspan="5"><div class="empty-state">No units recorded for this host.</div></td></tr>';
  }
  function addUnitRow() {
    if (!editable()) return;
    const rec = selectedArmyRec();
    if (!rec || !Array.isArray(rec.a.unit_details)) return;
    const raw = (($('unit-add-name') || {}).value || '').trim();
    const count = Math.max(1, intOr(($('unit-add-count') || {}).value, 1));
    if (!raw) {
      notify('warn', 'A unit needs a type', 'Type the unit type name (or a slot id) from the army roster.');
      return;
    }
    const asId = /^\d+$/.test(raw) ? intOr(raw, -1) : -1;
    const name = asId >= 0 ? '' : raw;
    const rows = unitRowsFor(rec);
    rows.push({
      slot: rows.length, id: asId, name: name, count: count,
      origCount: 0, origId: asId, origName: name, removed: false, added: true
    });
    const e = armyEdit(rec.fi, intOr(rec.a.index, 0));
    e.units = rows;
    if ($('unit-add-name')) $('unit-add-name').value = '';
    if ($('unit-add-count')) $('unit-add-count').value = '1';
    afterArmyEdit();
    notify('info', 'Unit staged', (asId >= 0 ? 'Unit slot ' + asId : '\u201c' + esc(name) + '\u201d') +
      ' \u00d7' + count + ' will be added to host #' + intOr(rec.a.index, 0) + ' when the chronicle is sealed.');
  }
  function afterArmyEdit() {
    touchExport();
    renderArmyWrit();
    renderExport();
    renderShell();
  }
  function populateNameLists() {
    const units = new Set(), buildings = new Set();
    ((S.dv && S.dv.armies) || []).forEach((rec) => {
      (rec.a.unit_details || []).forEach((u) => { if (u && u.name) units.add(String(u.name)); });
    });
    settlements().forEach((st) => {
      (st.buildings || []).forEach((b) => { if (b && b.name) buildings.add(String(b.name)); });
    });
    const fill = (id, set) => {
      const dl = $(id);
      if (!dl) return;
      dl.innerHTML = Array.from(set).sort().map((v) => '<option value="' + esc(v) + '"></option>').join('');
    };
    fill('unit-name-list', units);
    fill('building-name-list', buildings);
  }

  function renderArmies() {
    const table = $('army-table');
    if (!table) return;
    const isRex = (cb().engine === 'rex');
    let rosterTh = table.querySelector('thead th[data-key="roster"]');
    if (isRex && !rosterTh) {
      rosterTh = document.createElement('th');
      rosterTh.dataset.key = 'roster';
      rosterTh.innerHTML = 'Roster';
      table.tHead.rows[0].appendChild(rosterTh);
    } else if (!isRex && rosterTh) {
      rosterTh.remove();
    }
    markSortHeaders('armies');
    const tbody = table.tBodies[0];
    const q = S.filters.armies.toLowerCase().trim();
    const rows = (S.dv ? S.dv.armies : []).map((rec) => {
      const a = rec.a;
      const gen = a.general !== undefined ? (S.dv.charByPointer[a.general] || null) : null;
      const pos = armyTile(a) || (gen ? { x: gen.ch.sx, y: gen.ch.sy, derived: true } : null);
      const kind = gen ? charKind(gen.ch) : null;
      const flags = [];
      if (a.is_navy) flags.push('navy');
      if (a.under_siege) flags.push('besieged');
      const details = Array.isArray(a.unit_details) ? a.unit_details.length : -1;
      const roster = details >= 0 ? a.unit_details.map((u) => (u.name || (intOr(u.id, -1) >= 0 ? 'unit ' + u.id : 'unit')) + ' \u00d7' + intOr(u.count, 0)).join('; ') : '';
      const isGeneral = a.is_general !== undefined ? !!a.is_general : !!gen;
      return {
        _order: rec.fi * 10000 + intOr(a.index, 0),
        fi: rec.fi, f: rec.f, a: a, index: a.index, faction: rec.fi, factionName: factionLabel(rec.f),
        units: intOr(a.unit_count, intOr(a.units, 0)),
        generalName: gen ? charLabel(gen.ch) : (a.general ? 'character ' + a.general : '\u2014'),
        generalRec: gen, tileX: pos ? numOr(pos.x, -1) : -1, tileY: pos ? numOr(pos.y, -1) : -1,
        tileDerived: !!(pos && pos.derived), isGeneral: isGeneral, flags: flags.join(', ') || '\u2014',
        detailCount: details, roster: roster,
        search: (factionLabel(rec.f) + ' ' + a.index + ' ' + (gen ? charLabel(gen.ch) : '')).toLowerCase()
      };
    }).filter((r) => !q || r.search.indexOf(q) !== -1);
    tbody.innerHTML = sortRows('armies', rows).map((r) => {
      const flag = S.flags.armies[r.fi + ':' + r.index];
      const tileText = r.tileX >= 0 ? (r.tileX + ', ' + r.tileY + (r.tileDerived ? ' <span class="dim" title="derived from the army general\'s position; the v2 report carries the army tile">~</span>' : '')) : '&mdash;';
      const selected = S.sel.army === armyKeyOf(r.fi, r.index);
      return '<tr data-select="army:' + r.fi + ':' + r.index + '" class="' + (selected ? 'selected ' : '') + (flag ? 'flag-' + flag + ' ' : '') + '">' +
        '<td class="idx" title="' + esc(r.factionName) + '">' + r.fi + '</td>' +
        '<td class="idx">' + r.index + '</td>' +
        '<td class="num">' + r.units + '</td>' +
        '<td>' + esc(r.generalName) + (flag ? ' <span class="flagmark" title="Flagged by the consistency checker">&#9888;</span>' : '') + '</td>' +
        '<td class="nowrap">' + tileText + '</td>' +
        '<td class="center">' + (r.isGeneral ? '&#10003;' : '&mdash;') + '</td>' +
        '<td>' + esc(r.flags) + '</td>' +
        '<td class="num" title="' + esc(r.roster) + '">' + (r.detailCount >= 0 ? r.detailCount + ' units' : '&mdash;') + '</td>' +
        (isRex ? '<td class="right"><button class="btn ghost tiny" data-act="open-army" data-key="' + r.fi + ':' + r.index + '">Open</button></td>' : '') +
        '</tr>';
    }).join('') || '<tr><td colspan="' + (isRex ? 9 : 8) + '"><div class="empty-state">No armies match this search.</div></td></tr>';
    $('army-count').textContent = rows.length + ' of ' + (S.dv ? S.dv.armies.length : 0) + ' armies';
    renderArmyWrit();
  }

  function agentRows() {
    const out = [];
    const raw = serverAgents();
    if (raw) {
      raw.forEach((a, i) => {
        const fi = intOr(a.faction !== undefined ? a.faction : a.fi, -1);
        const ci = intOr(a.character !== undefined ? a.character : a.index, -1);
        const rec = (fi >= 0 && ci >= 0) ? (S.dv ? S.dv.charByKey[charKey(fi, ci)] : null) : null;
        const kind = typeof a.kind === 'string' ? a.kind : (rec ? (charKind(rec.ch) || {}).kind : '');
        const sx = a.sx !== undefined ? intOr(a.sx, -1) : (rec ? intOr(rec.ch.sx, -1) : -1);
        const sy = a.sy !== undefined ? intOr(a.sy, -1) : (rec ? intOr(rec.ch.sy, -1) : -1);
        const name = a.name || (rec ? charLabel(rec.ch) : ('Character #' + ci));
        out.push({
          _order: i, fi: fi, ci: ci, rec: rec, index: rec ? rec.ch.index : ci, faction: fi,
          factionName: fi >= 0 ? factionLabelByIndex(fi) : '&mdash;', kind: kind || 'unknown',
          kindLabel: kindLabel(kind || 'unknown'), name: name, sx: sx, sy: sy,
          settlement: null
        });
      });
    } else if (S.features.kinds && S.dv) {
      S.dv.chars.forEach((rec, i) => {
        const k = charKind(rec.ch);
        if (!k || (MILITARY_KINDS[k.kind] && k.kind !== 'unknown')) return;
        if (k.kind === 'general') return;
        out.push({
          _order: i, fi: rec.fi, ci: rec.ch.index, rec: rec, index: rec.ch.index, faction: rec.fi,
          factionName: factionLabel(rec.f), kind: k.kind, kindLabel: kindLabel(k.kind),
          name: charLabel(rec.ch), sx: intOr(rec.ch.sx, -1), sy: intOr(rec.ch.sy, -1),
          settlement: null
        });
      });
    }
    // residence annotation
    if (S.dv) {
      out.forEach((r) => {
        const tile = S.dv.tileIndex[r.sx + ',' + r.sy];
        if (tile && tile.length) {
          r.settlement = tile[0];
          r.residenceName = settlementLabel(tile[0]) + (tile[0].owner_faction !== r.fi ? ' (foreign!)' : '');
          r.foreignResidence = tile[0].owner_faction !== r.fi;
        } else {
          r.residenceName = '';
        }
      });
      // enrich from character if a server agent omitted kind/name
      out.forEach((r) => {
        if (r.rec && (!r.kind || r.kind === 'unknown')) {
          const k = charKind(r.rec.ch);
          if (k) { r.kind = k.kind; r.kindLabel = kindLabel(k.kind); }
        }
      });
    }
    return out;
  }

  function renderAgents() {
    const wrap = $('agent-wrap'), pending = $('agent-pending'), stats = $('agent-stats');
    const rows = agentRows();
    const table = $('agent-table');
    if (!table) return;
    markSortHeaders('agents');
    const hasData = rows.length > 0;
    const known = (serverAgents() !== null) || S.features.kinds;
    if (!hasData) {
      wrap.classList.add('hidden');
      pending.classList.remove('hidden');
      pending.innerHTML = known
        ? '<span class="big">&#9670;</span>No agents are recorded in this chronicle\u2019s character kinds.'
        : '<span class="big">&#9670;</span>Agent classification awaits the v2 campaign parser. When the report carries character <span class="mono">kind</span> or a top-level <span class="mono">agents</span> list, every spy, diplomat, assassin, priest, merchant and princess will be mustered here.';
      stats.innerHTML = '';
      return;
    }
    wrap.classList.remove('hidden');
    pending.classList.add('hidden');
    // kind tallies
    const tally = {};
    rows.forEach((r) => { tally[r.kind] = (tally[r.kind] || 0) + 1; });
    const order = Object.keys(tally).sort((a, b) => tally[b] - tally[a] || a.localeCompare(b));
    stats.innerHTML = '<div class="stat"><span class="label">Agents present</span><span class="value">' + rows.length + '</span></div>' +
      order.map((k) => '<div class="stat"><span class="label">' + esc(kindLabel(k)) + '</span><span class="value">' + tally[k] + '</span></div>').join('');
    table.tBodies[0].innerHTML = sortRows('agents', rows).map((r) => {
      const flag = S.flags.characters[r.fi + ':' + r.ci];
      const resid = r.residenceName
        ? '<span' + (r.foreignResidence ? ' title="Standing on a settlement held by another faction"' : '') + '>' +
        esc(r.residenceName) + (r.foreignResidence ? ' <span class="flagmark">&#9888;</span>' : '') + '</span>'
        : '<span class="dim">&mdash;</span>';
      return '<tr data-select="char:' + r.fi + ':' + r.ci + '" class="' + (S.sel.char === (r.fi + ':' + r.ci) ? 'selected ' : '') + (flag ? 'flag-' + flag + ' ' : '') + '">' +
        '<td class="idx" title="' + esc(r.factionName) + '">' + r.fi + '</td>' +
        '<td class="idx">' + r.index + '</td>' +
        '<td><b>' + esc(r.name) + '</b></td>' +
        '<td><span class="badge k-' + esc(r.kind) + '">' + esc(r.kindLabel) + '</span></td>' +
        '<td class="num">' + (r.sx >= 0 ? r.sx : '&mdash;') + '</td>' +
        '<td class="num">' + (r.sy >= 0 ? r.sy : '&mdash;') + '</td>' +
        '<td>' + resid + '</td>' +
        '<td class="right"><button class="btn ghost tiny" data-act="open-char" data-key="' + r.fi + ':' + r.ci + '">Open</button></td></tr>';
    }).join('');
  }

  // ------------------------------------------------------------ detail panels
  function buildPickers() {
    const csel = $('char-picker');
    if (csel) {
      const groups = {};
      (S.dv ? S.dv.chars : []).forEach((rec) => {
        (groups[rec.fi] = groups[rec.fi] || []).push(rec);
      });
      csel.innerHTML = Object.keys(groups).map((fi) => {
        const f = factionByIndex(intOr(fi, 0));
        return '<optgroup label="' + esc(factionLabel(f)) + '">' +
          groups[fi].map((rec) => {
            const k = charKind(rec.ch);
            return '<option value="' + rec.key + '">#' + rec.ch.index + ' ' + esc(charLabel(rec.ch)) +
              (k ? ' \u2014 ' + esc(kindLabel(k.kind)) : '') + '</option>';
          }).join('') + '</optgroup>';
      }).join('');
      if (S.sel.char) csel.value = S.sel.char;
    }
    const ssel = $('settle-picker');
    if (ssel) {
      ssel.innerHTML = settlements().map((s) =>
        '<option value="' + s.index + '">#' + s.index + ' ' + esc(settlementLabel(s)) + '</option>').join('');
      if (S.sel.settle !== null) ssel.value = String(S.sel.settle);
    }
  }

  function flagChips(key, kind) {
    const out = [];
    const sev = kind === 'char' ? S.flags.characters[key] : kind === 'settle' ? S.flags.settlements[key] : null;
    if (sev) {
      const items = S.checks.items.filter((it) => {
        if (kind === 'char') return it.indices.character !== undefined && it.indices.faction !== undefined &&
          charKey(it.indices.faction, it.indices.character) === key;
        return it.indices.settlement !== undefined && it.indices.settlement === intOr(key, -1);
      });
      items.slice(0, 3).forEach((it) => {
        out.push('<span class="chip" title="' + esc(it.message) + '"><span class="sev ' + it.severity + '">' + it.severity + '</span> ' + esc(humanCode(it.code)) + '</span>');
      });
      if (items.length > 3) out.push('<span class="chip">+' + (items.length - 3) + ' more</span>');
    }
    return out.join('');
  }

  function renderSettleDetail() {
    const panel = $('settle-detail');
    if (!panel) return;
    if (!S.report || !settlements().length) {
      $('settle-title').textContent = 'Select a settlement';
      $('settle-chips').innerHTML = '';
      return;
    }
    const s = settleRec(S.sel.settle) || settlements()[0];
    if (!s) return;
    if (S.sel.settle !== s.index) S.sel.settle = s.index;
    const e = S.edits.settlements[s.index] || {};
    const picker = $('settle-picker');
    if (picker && picker.value !== String(s.index)) picker.value = String(s.index);
    $('settle-title').textContent = settlementLabel(s) + ' \u2014 #' + s.index;
    const chips = [];
    chips.push('<span class="chip">' + esc(s.label || 'no region label') + '</span>');
    chips.push(settlementTypeBadge(s));
    if (s.has_walls !== undefined) chips.push('<span class="chip">' + (s.has_walls ? 'walls' : 'no walls') + '</span>');
    if (s.fortification_level !== undefined && s.fortification_level >= 0) {
      chips.push('<span class="chip">fortification ' + esc(s.fortification_level) + '</span>');
    }
    if (s.governor) chips.push('<span class="chip">governor present</span>');
    if (s.port) chips.push('<span class="chip">port</span>');
    if (s.tile && s.tile[0] >= 0) chips.push('<span class="chip">tile ' + s.tile[0] + ', ' + s.tile[1] + '</span>');
    chips.push(flagChips(s.index, 'settle'));
    $('settle-chips').innerHTML = chips.join('');

    const ownerSel = $('se-owner');
    const ownerVal = e.owner !== undefined ? e.owner : s.owner_faction;
    ownerSel.innerHTML = ownerSelectOptions(ownerVal);
    ownerSel.classList.toggle('dirty', String(ownerVal) !== String(s.owner_faction));
    ownerSel.disabled = !editable();

    const pop = popValue(s);
    const popInput = $('se-population');
    popInput.value = e.population !== undefined ? String(e.population) : (pop !== undefined ? String(pop) : '');
    popInput.disabled = !editable() || !S.features.population;
    popInput.title = S.features.population ? 'Population stored in the settlement record (v2 edit)' : 'Population arrives with the v2 report';
    markInput(popInput, pop !== undefined && String(popInput.value) !== String(pop));

    const lvl = $('se-level');
    lvl.value = e.level !== undefined ? String(e.level) : String(s.level);
    lvl.disabled = !editable();
    markInput(lvl, String(lvl.value) !== String(s.level));

    const castle = $('se-castle');
    castle.checked = e.castle !== undefined ? !!e.castle : !!s.castle;
    const rexNoCastle = (cb().engine === 'rex');
    castle.disabled = !editable() || rexNoCastle;
    castle.title = rexNoCastle ? 'REX saves have no castle flag (castles are an M2EX concept)'
      : 'Castle (walled stronghold)';
    markInput(castle, !!castle.checked !== !!s.castle && !rexNoCastle);

    const typeInput = $('se-type');
    typeInput.value = s.type_name || '';

    // buildings
    const pending = $('buildings-pending'), wrap = $('building-wrap'), addRow = $('building-add-row');
    const addBtn = $('building-add-btn'), hint = $('building-hint');
    if (!S.features.buildings) {
      pending.classList.remove('hidden'); wrap.classList.add('hidden'); addRow.classList.add('hidden'); addBtn.disabled = true;
      return;
    }
    ['building-add-id', 'building-add-level', 'building-add-submit'].forEach((id) => {
      const el = $(id); if (el) el.disabled = !editable();
    });
    const canEditB = canEditBuildingsNow();
    pending.classList.add('hidden'); wrap.classList.remove('hidden');
    addRow.classList.toggle('hidden', !canEditB);
    addBtn.disabled = !canEditB;
    if (hint) {
      hint.innerHTML = canEditB
        ? 'Buildings are stored by name in the save; add one by name or database id. Level patches and removals use the id when resolved, otherwise the stored name. Refusals (construction queue, damage) are shown verbatim.'
        : (cb().engine === 'rex'
          ? 'Building names and levels are read straight from the REX save; this save reports no write capability (read-only capability flags).'
          : 'Building names are read from the save. Database ids are unresolved \u2014 supply a game data directory (or open the save by path) to add, remove or level-edit buildings.');
    }
    const rows = buildingRowsFor(s.index, s);
    markSortHeaders('buildings');
    const view = sortRows('buildings', rows.map((r, i) => ({
      _order: i, row: r, id: intOr(r.id, -1), level: intOr(r.level, 0), name: r.name || '',
      state: r.added ? 'added' : r.removed ? 'removed' : (r.level !== r.origLevel) ? 'changed' : 'saved'
    })));
    $('building-table').tBodies[0].innerHTML = view.map((v) => {
      const r = v.row;
      const i = rows.indexOf(r);
      const stateBadge = r.added ? '<span class="badge pending">added</span>' :
        r.removed ? '<span class="badge dirty">removed</span>' :
          r.level !== r.origLevel ? '<span class="badge dirty">changed</span>' : '<span class="dim">saved</span>';
      const idCell = r.added
        ? '<input type="text" class="cell-input" list="building-name-list" value="' + esc(r.id >= 0 ? r.id : (r.name || '')) +
          '" data-bind="b-id" data-row="' + i + '" placeholder="name or id">'
        : (r.id >= 0 ? '<span class="mono">' + esc(r.id) + '</span>'
          : '<span class="mono">' + esc(r.name || '\u2014') + '</span><span class="sub">by name</span>');
      const canLevel = canEditB;
      const levelCell = canLevel
        ? '<input type="number" min="0" value="' + esc(r.level) + '" data-bind="b-level" data-row="' + i + '"' + (r.removed ? ' disabled' : '') + '>'
        : '<span class="dim" title="Level edits need an editable save">' + esc(r.level) + '</span>';
      return '<tr class="' + (r.removed ? 'removed ' : '') + (r.added ? 'added' : '') + '">' +
        '<td>' + idCell + '</td>' +
        '<td>' + levelCell + '</td>' +
        '<td>' + (r.name ? esc(r.name) : '<span class="dim">&mdash;</span>') +
        (r.levelName ? '<span class="sub">' + esc(r.levelName) + '</span>' : '') +
        (r.fortLevel >= 0 ? '<span class="sub">fortification ' + esc(r.fortLevel) + '</span>' : '') + '</td>' +
        '<td>' + stateBadge + '</td>' +
        '<td class="right">' + (!canEditB
          ? '<span class="dim" title="Read-only for this save">\u2014</span>'
          : (r.removed
            ? '<button class="iconbtn undo" data-act="building-restore" data-row="' + i + '" title="Restore">restore</button>'
            : '<button class="iconbtn" data-act="building-remove" data-row="' + i + '" title="Mark for removal">remove</button>')) + '</td></tr>';
    }).join('') || '<tr><td colspan="5"><div class="empty-state">No buildings in the report for this settlement.</div></td></tr>';
  }

  function renderCharDetail() {
    const panel = $('char-detail');
    if (!panel) return;
    if (!S.report || !S.dv || !S.dv.chars.length) {
      $('char-title').textContent = 'Select a character';
      $('char-chips').innerHTML = '';
      return;
    }
    const rec = charRec(S.sel.char) || S.dv.chars[0];
    if (!rec) return;
    if (S.sel.char !== rec.key) S.sel.char = rec.key;
    const ch = rec.ch, key = rec.key;
    const e = S.edits.characters[key] || {};
    const picker = $('char-picker');
    if (picker && picker.value !== key) picker.value = key;
    $('char-title').textContent = charLabel(ch) + ' \u2014 #' + ch.index;
    const chips = [];
    chips.push('<span class="chip">' + esc(factionLabelLong(rec.f)) + ' [' + rec.fi + ']</span>');
    chips.push(kindBadge(ch));
    if (ch.has_army || (isNum(ch.army_index) && ch.army_index >= 0)) {
      chips.push('<span class="chip">leads ' + esc(charArmyLabel(ch)) + '</span>');
    }
    if (charSurname(ch)) chips.push('<span class="chip">' + esc(charSurname(ch)) + '</span>');
    if (ch.is_faction_leader) chips.push('<span class="chip">faction leader</span>');
    if (ch.is_faction_heir) chips.push('<span class="chip">faction heir</span>');
    if (ch.is_alive === false) chips.push('<span class="chip" style="color:#8c2c22">deceased</span>');
    if (ch.in_garrison) chips.push('<span class="chip">in garrison</span>');
    if (ch.has_position) chips.push('<span class="chip">tile ' + esc(ch.sx) + ', ' + esc(ch.sy) + '</span>');
    chips.push(flagChips(key, 'char'));
    $('char-chips').innerHTML = chips.join('');

    const age = $('ce-age'); age.value = e.age !== undefined ? String(e.age) : String(ageValue(ch));
    age.disabled = !editable(); markInput(age, String(age.value) !== String(ageValue(ch)));
    const sx = $('ce-sx'); sx.value = e.sx !== undefined ? String(e.sx) : String(ch.sx);
    sx.disabled = !editable() || !ch.has_position; markInput(sx, String(sx.value) !== String(ch.sx));
    const sy = $('ce-sy'); sy.value = e.sy !== undefined ? String(e.sy) : String(ch.sy);
    sy.disabled = !editable() || !ch.has_position; markInput(sy, String(sy.value) !== String(ch.sy));

    ['trait-add-id', 'trait-add-level', 'trait-add-submit', 'ancillary-add-id', 'ancillary-add-submit'].forEach((id) => {
      const el = $(id); if (el) el.disabled = !editable();
    });
    const traitPending = $('traits-pending'), traitWrap = $('trait-wrap'), traitAdd = $('trait-add-row');
    const traitBtn = $('trait-add-btn');
    if (!S.features.traits) {
      traitPending.classList.remove('hidden'); traitWrap.classList.add('hidden'); traitAdd.classList.add('hidden');
      traitBtn.disabled = true;
    } else {
      traitPending.classList.add('hidden'); traitWrap.classList.remove('hidden'); traitAdd.classList.remove('hidden');
      traitBtn.disabled = !editable();
      renderTraitTable(rec);
    }
    const ancPending = $('ancillary-pending'), ancWrap = $('ancillary-wrap'), ancAdd = $('ancillary-add-row');
    const ancBtn = $('ancillary-add-btn');
    if (!S.features.ancillaries) {
      ancPending.classList.remove('hidden'); ancWrap.classList.add('hidden'); ancAdd.classList.add('hidden'); ancBtn.disabled = true;
    } else {
      ancPending.classList.add('hidden'); ancWrap.classList.remove('hidden'); ancAdd.classList.remove('hidden');
      ancBtn.disabled = !editable();
      renderAncillaryTable(rec);
    }
  }

  function renderTraitTable(rec) {
    const rows = traitRowsFor(rec.key, rec.ch);
    const canLevel = !!S.features.canEditTraitLevels;
    markSortHeaders('traits');
    const view = sortRows('traits', rows.map((r, i) => ({
      _order: i, row: r, id: intOr(r.id, -1), points: numOr(r.points, 0), level: intOr(r.level, -1),
      name: r.name || '',
      state: r.added ? 'added' : r.removed ? 'removed' : (r.points !== r.origPoints || r.id !== r.origId || r.level !== r.origLevel) ? 'changed' : 'saved'
    })));
    $('trait-table').tBodies[0].innerHTML = view.map((v) => {
      const r = v.row;
      const i = rows.indexOf(r);
      const changed = r.points !== r.origPoints || r.id !== r.origId || r.level !== r.origLevel;
      const stateBadge = r.added ? '<span class="badge pending">added</span>' :
        r.removed ? '<span class="badge dirty">removed</span>' :
          changed ? '<span class="badge dirty">changed</span>' : '<span class="dim">saved</span>';
      const idCell = r.added
        ? '<input type="number" min="0" value="' + esc(r.id) + '" data-bind="t-id" data-row="' + i + '">'
        : (r.id >= 0 ? '<span class="mono">' + esc(r.id) + '</span>'
          : '<span class="dim" title="The trait id needs a game data directory to resolve">&#8212;</span>');
      const levelCell = canLevel
        ? '<input type="number" min="0" value="' + esc(r.level >= 0 ? r.level : '') + '" data-bind="t-level" data-row="' + i + '"' + (r.removed || !editable() ? ' disabled' : '') + '>'
        : (r.level >= 0 ? esc(r.level)
          : '<span class="dim" title="Trait levels are derived from export_descr_character_traits.txt; set a game data directory">&#8212;</span>');
      return '<tr class="' + (r.removed ? 'removed ' : '') + (r.added ? 'added' : '') + '">' +
        '<td>' + idCell + '</td>' +
        '<td><input type="number" min="0" value="' + esc(r.points) + '" data-bind="t-points" data-row="' + i + '"' + (r.removed || !editable() ? ' disabled' : '') + '></td>' +
        '<td>' + levelCell + '</td>' +
        '<td>' + (r.name ? esc(r.name) : '<span class="dim">&mdash;</span>') + '</td>' +
        '<td>' + stateBadge + '</td>' +
        '<td class="right">' + (!editable()
          ? '<span class="dim" title="Read-only in this build">\u2014</span>'
          : (r.removed
            ? '<button class="iconbtn undo" data-act="trait-restore" data-row="' + i + '" title="Restore">restore</button>'
            : '<button class="iconbtn" data-act="trait-remove" data-row="' + i + '" title="Mark for removal">remove</button>')) + '</td></tr>';
    }).join('') || '<tr><td colspan="6"><div class="empty-state">No traits recorded for this character.</div></td></tr>';
  }

  function renderAncillaryTable(rec) {
    const rows = ancillaryRowsFor(rec.key, rec.ch);
    markSortHeaders('ancillaries');
    const view = sortRows('ancillaries', rows.map((r, i) => ({
      _order: i, row: r, id: intOr(r.id, -1), name: r.name || '',
      state: r.added ? 'added' : r.removed ? 'removed' : 'saved'
    })));
    $('ancillary-table').tBodies[0].innerHTML = view.map((v) => {
      const r = v.row;
      const i = rows.indexOf(r);
      const stateBadge = r.added ? '<span class="badge pending">added</span>' :
        r.removed ? '<span class="badge dirty">removed</span>' : '<span class="dim">saved</span>';
      return '<tr class="' + (r.removed ? 'removed ' : '') + (r.added ? 'added' : '') + '">' +
        '<td><input type="number" min="0" value="' + esc(r.id) + '" ' + (r.added ? 'data-bind="a-id" data-row="' + i + '"' : 'disabled') + '></td>' +
        '<td>' + (r.name ? esc(r.name) : '<span class="dim">&mdash;</span>') + '</td>' +
        '<td>' + stateBadge + '</td>' +
        '<td class="right">' + (!editable()
          ? '<span class="dim" title="Read-only in this build">\u2014</span>'
          : (r.removed
            ? '<button class="iconbtn undo" data-act="ancillary-restore" data-row="' + i + '" title="Restore">restore</button>'
            : '<button class="iconbtn" data-act="ancillary-remove" data-row="' + i + '" title="Mark for removal">remove</button>')) + '</td></tr>';
    }).join('') || '<tr><td colspan="4"><div class="empty-state">No ancillaries recorded for this character.</div></td></tr>';
  }

  // ------------------------------------------------------------------ checks
  function normalizeCheck(c) {
    const ix = (c && c.indices && typeof c.indices === 'object') ? c.indices : (c || {});
    const out = {
      code: String((c && c.code) || ''),
      severity: (c && (c.severity === 'error' || c.severity === 'warning' || c.severity === 'note')) ? c.severity : 'warning',
      message: String((c && c.message) || ''),
      indices: {}
    };
    ['faction', 'character', 'army', 'settlement'].forEach((k) => {
      const v = intOr(ix[k], -1);
      if (v >= 0) out.indices[k] = v;
    });
    return out;
  }

  function computeBrowserChecks() {
    const items = [];
    if (!S.dv) return items;
    const ownerOf = (s) => (s && intOr(s.owner_faction, -1) >= 0 ? factionLabelByIndex(s.owner_faction) : 'an unresolved owner');
    // residence invariant: a host on a tile holding a settlement it does not own
    S.dv.armies.forEach((rec) => {
      const a = rec.a;
      const gen = a.general !== undefined ? S.dv.charByPointer[a.general] : null;
      const pos = armyTile(a) || (gen ? { x: gen.ch.sx, y: gen.ch.sy } : null);
      if (!pos) return;
      const tiles = S.dv.tileIndex[pos.x + ',' + pos.y];
      if (!tiles) return;
      tiles.forEach((s) => {
        if (!isNum(s.owner_faction) || s.owner_faction === rec.fi) return;
        items.push({
          code: 'army_on_foreign_settlement',
          severity: 'error',
          message: 'Host #' + a.index + ' of ' + factionLabel(rec.f) + ' stands upon ' + settlementLabel(s) +
            ', which is held by ' + ownerOf(s) + '. The residence invariant is broken.',
          indices: { faction: rec.fi, army: intOr(a.index, -1), character: gen ? intOr(gen.ch.index, -1) : -1, settlement: intOr(s.index, -1) }
        });
      });
    });
    // characters on a settlement tile with no host link
    S.dv.chars.forEach((rec) => {
      const ch = rec.ch;
      if (!ch.has_position) return;
      if (ch.has_army) return;
      const kind = charKind(ch);
      if (kind && !MILITARY_KINDS[kind.kind]) return; // agents are not stranded hosts
      const tiles = S.dv.tileIndex[ch.sx + ',' + ch.sy];
      if (!tiles || !tiles.length) return;
      const s = tiles[0];
      if (s.governor) return; // a governor's residence is legitimate
      items.push({
        code: 'character_on_settlement_without_army',
        severity: 'warning',
        message: charLabel(ch) + ' (' + factionLabel(rec.f) + ') is on the tile of ' + settlementLabel(s) +
          ' but has no army or garrison link in the save.',
        indices: { faction: rec.fi, character: intOr(ch.index, -1), settlement: intOr(s.index, -1) }
      });
    });
    // owner/list mismatch: faction settlement count word vs owner pointers
    const allResolved = settlements().every((s) => s.resolved !== false);
    if (allResolved) {
      factions().forEach((f) => {
        const counted = settlementCountFor(f.index);
        const listed = isNum(f.settlements) ? f.settlements : null;
        if (listed !== null && counted !== listed) {
          items.push({
            code: 'settlement_owner_mismatch',
            severity: 'warning',
            message: factionLabel(f) + ' owns ' + counted + ' settlement(s) through owner pointers but stores ' +
              listed + ' in its own settlement list.',
            indices: { faction: f.index }
          });
        }
      });
    }
    return items;
  }

  function buildFlags() {
    S.flags = { factions: {}, settlements: {}, characters: {}, armies: {} };
    const rank = { warning: 1, error: 2 };
    const bump = (bag, key, sev) => {
      if (!rank[sev]) return;
      if (!bag[key] || rank[bag[key]] < rank[sev]) bag[key] = sev;
    };
    S.checks.items.forEach((it) => {
      const ix = it.indices || {};
      // Only mark a faction row when the finding is faction-level (an error or a
      // list mismatch); a warning about one character should not tint the realm.
      if (ix.faction !== undefined && (it.severity === 'error' || it.code === 'settlement_owner_mismatch')) {
        bump(S.flags.factions, ix.faction, it.severity);
      }
      if (ix.settlement !== undefined) bump(S.flags.settlements, ix.settlement, it.severity);
      if (ix.faction !== undefined && ix.character !== undefined) bump(S.flags.characters, charKey(ix.faction, ix.character), it.severity);
      if (ix.faction !== undefined && ix.army !== undefined) bump(S.flags.armies, ix.faction + ':' + ix.army, it.severity);
    });
  }

  function runChecks(auto) {
    if (!S.report) { S.checks = { items: [], source: null, at: null }; buildFlags(); renderChecksPanel(); return; }
    if (cb().supported === false) {
      S.checks = { items: [], source: 'unsupported', at: Date.now() };
      buildFlags();
      renderChecksPanel();
      updateTabAlert();
      return;
    }
    const raw = serverChecks();
    let items, source;
    if (raw !== null && !(raw.length === 0 && cb().engine === 'rex')) {
      source = 'server';
      items = raw.map(normalizeCheck);
    } else {
      // No server checks for this engine yet (REX) or no checks array at all:
      // apply the residence rule in the browser.
      source = 'browser';
      items = computeBrowserChecks();
    }
    items.sort((a, b) => {
      const sev = (x) => (x.severity === 'error' ? 0 : 1);
      return (sev(a) - sev(b)) || a.code.localeCompare(b.code) || a.message.localeCompare(b.message);
    });
    S.checks = { items: items, source: source, at: Date.now() };
    buildFlags();
    renderChecksPanel();
    updateTabAlert();
    if (!auto) {
      renderOverview();
      renderFactions(); renderSettlements(); renderCharacters(); renderArmies(); renderAgents();
    }
  }

  function updateTabAlert() {
    const el = $('tab-check-alert');
    if (!el) return;
    const errors = S.checks.items.filter((i) => i.severity === 'error').length;
    const total = S.checks.items.length;
    if (!total) { el.classList.add('hidden'); el.textContent = ''; return; }
    el.textContent = String(total);
    el.style.background = errors ? '#8c2c22' : '#b8860b';
    el.classList.remove('hidden');
  }

  function involvedChips(it) {
    const ix = it.indices || {};
    const chips = [];
    if (ix.faction !== undefined) chips.push('<span class="chip">' + esc(factionLabelByIndex(ix.faction)) + '</span>');
    if (ix.settlement !== undefined && S.dv && S.dv.settlementByIndex[ix.settlement]) {
      chips.push('<span class="chip">' + esc(settlementLabel(S.dv.settlementByIndex[ix.settlement])) + '</span>');
    }
    if (ix.character !== undefined && ix.faction !== undefined) {
      const rec = S.dv ? S.dv.charByKey[charKey(ix.faction, ix.character)] : null;
      if (rec) chips.push('<span class="chip">' + esc(charLabel(rec.ch)) + '</span>');
    }
    if (ix.army !== undefined) chips.push('<span class="chip">host #' + ix.army + '</span>');
    return chips.join('');
  }

  // Plain-text counterpart of involvedChips for the Problems text filter.
  function involvedLabels(it) {
    const ix = (it && it.indices) || {};
    const labels = [];
    if (ix.faction !== undefined) labels.push(factionLabelByIndex(ix.faction));
    if (ix.settlement !== undefined && S.dv && S.dv.settlementByIndex[ix.settlement]) {
      labels.push(settlementLabel(S.dv.settlementByIndex[ix.settlement]));
    }
    if (ix.character !== undefined && ix.faction !== undefined) {
      const rec = S.dv ? S.dv.charByKey[charKey(ix.faction, ix.character)] : null;
      if (rec) labels.push(charLabel(rec.ch));
    }
    if (ix.army !== undefined) labels.push('host #' + ix.army);
    return labels;
  }

  function revealCheck(it) {
    const ix = it.indices || {};
    if (ix.character !== undefined && ix.faction !== undefined) {
      const key = charKey(ix.faction, ix.character);
      if (charRec(key)) { S.sel.char = key; switchTab('characters'); return; }
    }
    if (ix.settlement !== undefined && settleRec(ix.settlement)) {
      S.sel.settle = ix.settlement; switchTab('settlements'); return;
    }
    if (ix.faction !== undefined) { switchTab('factions'); return; }
    switchTab('checks');
  }

  // The data-hash verdict (P2-07) is shown as a card even when the matching
  // check is a note and Show notes is off, so it never disappears silently.
  function renderDataHashCard() {
    const el = $('check-datahash');
    if (!el) return;
    const dh = S.report && cb().data_hash;
    if (!dh || typeof dh !== 'object') { el.classList.add('hidden'); el.innerHTML = ''; return; }
    const status = String(dh.status || 'unknown');
    const color = status === 'match' ? '#3d5a31' : status === 'mismatch' ? '#8c2c22'
      : status === 'not-applicable' ? '#8a7a5f' : '#8a6410';
    const notes = Array.isArray(dh.notes) ? dh.notes : [];
    const files = Array.isArray(dh.files) ? dh.files : null;
    const save = (dh.save && typeof dh.save === 'object') ? dh.save : null;
    const bits = [];
    if (files) bits.push(files.filter((f) => f && f.present).length + ' of ' + files.length + ' hashed files present');
    if (dh.file_hash_sum_hex) bits.push('file hash sum <span class="mono">' + esc(dh.file_hash_sum_hex) + '</span>');
    if (save) {
      bits.push('validate_data=' + (save.validate_data ? '1' : '0'));
      bits.push(save.data_checksum_known
        ? 'stored checksum <span class="mono">' + esc(save.reported_data_checksum_hex || save.reported_data_checksum) + '</span>'
        : 'stored checksum not available');
    }
    el.innerHTML =
      '<h5>Data-hash check <span class="badge" style="color:' + color + '">' + esc(status) + '</span></h5>' +
      '<p>' + esc(dh.summary || 'The server did not supply a data-hash summary.') + '</p>' +
      (notes.length ? '<ul class="warn-list">' + notes.map((n) => '<li>' + esc(n) + '</li>').join('') + '</ul>' : '') +
      (bits.length ? '<p class="small dim" style="margin-top:6px">' + bits.join(' &middot; ') + '</p>' : '');
    el.classList.remove('hidden');
  }

  function renderChecksPanel() {
    const summary = $('check-summary'), wrap = $('check-wrap'), table = $('check-table');
    const src = $('check-source'), clean = $('check-clean'), countEl = $('check-count');
    if (!summary) return;
    renderDataHashCard();
    if (!S.report) {
      summary.innerHTML = '';
      wrap.classList.add('hidden');
      clean.classList.add('hidden');
      src.textContent = 'No chronicle loaded.';
      if (countEl) countEl.textContent = '';
      return;
    }
    const errors = S.checks.items.filter((i) => i.severity === 'error').length;
    const warnings = S.checks.items.filter((i) => i.severity === 'warning').length;
    const notes = S.checks.items.filter((i) => i.severity === 'note').length;
    const showNotes = !!($('check-show-notes') && $('check-show-notes').checked);
    const sevEl = $('check-severity');
    const textEl = $('check-text');
    const severity = sevEl ? (sevEl.value || 'all') : 'all';
    const query = textEl ? String(textEl.value || '').trim().toLowerCase() : '';
    const matchesSev = (i) => severity === 'all' || i.severity === severity;
    const matchesText = (i) => {
      if (!query) return true;
      const hay = [i.code, humanCode(i.code), i.severity, i.message].concat(involvedLabels(i)).join(' ').toLowerCase();
      return hay.indexOf(query) >= 0;
    };
    const sevFiltered = S.checks.items.filter(matchesSev);
    const sevTextFiltered = sevFiltered.filter(matchesText);
    const hiddenNotes = showNotes ? 0 : sevFiltered.filter((i) => i.severity === 'note').length;
    const visible = sevTextFiltered.filter((i) => showNotes || i.severity !== 'note');
    summary.innerHTML =
      '<div class="stat"><span class="label">Errors</span><span class="value" style="color:' + (errors ? '#8c2c22' : '#3d5a31') + '">' + errors + '</span></div>' +
      '<div class="stat"><span class="label">Warnings</span><span class="value" style="color:' + (warnings ? '#8a6410' : '#3d5a31') + '">' + warnings + '</span></div>' +
      '<div class="stat"><span class="label">Notes</span><span class="value" style="color:' + (notes ? '#5a430c' : '#3d5a31') + '">' + notes + '</span></div>' +
      '<div class="stat"><span class="label">Findings</span><span class="value">' + S.checks.items.length + '</span></div>';
    if (S.checks.source === 'server') {
      src.textContent = 'Checked against the server\u2019s checks from /api/report.';
    } else if (S.checks.source === 'browser') {
      src.textContent = (cb().engine === 'rex')
        ? 'The REX parser does not emit consistency checks yet \u2014 the residence rule is computed in the browser from the parsed REX data (approximate).'
        : 'Server checks unavailable \u2014 residence rule computed in the browser from report data (approximate: governors and non-military agents are not flagged).';
    } else if (S.checks.source === 'unsupported') {
      src.textContent = 'Campaign state was not parsed for this save, so consistency checks are unavailable.';
      wrap.classList.add('hidden');
      clean.classList.add('hidden');
      summary.innerHTML = '';
      if (countEl) countEl.textContent = '';
      return;
    } else {
      src.textContent = 'Press \u201cCheck consistency\u201d to inspect the chronicle.';
    }
    if (countEl) {
      countEl.textContent = S.checks.items.length
        ? (visible.length + ' of ' + S.checks.items.length + ' finding' + (S.checks.items.length === 1 ? '' : 's') + ' shown')
        : '';
    }
    if (!visible.length) {
      wrap.classList.add('hidden');
      clean.classList.remove('hidden');
      let msg;
      if (!S.checks.items.length) {
        msg = S.checks.source === 'server'
          ? '\u2713 No consistency violations found in this chronicle.'
          : '\u2713 No browser-computed consistency violations found.';
      } else if (severity !== 'all' && !sevFiltered.length) {
        msg = 'No ' + severity + ' findings in this chronicle.';
      } else if (hiddenNotes && !sevTextFiltered.some((i) => showNotes || i.severity !== 'note')) {
        msg = hiddenNotes + ' note' + (hiddenNotes === 1 ? '' : 's') + ' hidden \u2014 tick Show notes to display ' +
          (hiddenNotes === 1 ? 'it' : 'them') + '.';
      } else if (query && !sevTextFiltered.length) {
        msg = 'No findings match the current filter.';
      } else {
        msg = 'No findings to show with the current filters.';
      }
      clean.textContent = msg;
      return;
    }
    clean.classList.add('hidden');
    wrap.classList.remove('hidden');
    markSortHeaders('checks');
    const rows = visible.map((it) => ({
      _order: S.checks.items.indexOf(it), it: it, severity: it.severity, code: it.code, message: it.message,
      involvedText: involvedChips(it), involved: involvedChips(it)
    }));
    table.tBodies[0].innerHTML = sortRows('checks', rows).map((r) => {
      const it = r.it;
      const chips = involvedChips(it);
      return '<tr data-check-row="' + r._order + '">' +
        '<td><span class="sev ' + it.severity + '">' + it.severity + '</span></td>' +
        '<td class="code">' + esc(it.code) + '<div class="small dim">' + esc(humanCode(it.code)) + '</div></td>' +
        '<td class="msg">' + esc(it.message) + '</td>' +
        '<td><div class="check-actions">' + (chips || '<span class="dim">&mdash;</span>') +
        '<button class="btn ghost tiny" data-act="reveal-check" data-row="' + r._order + '">Reveal</button></div></td></tr>';
    }).join('');
  }

  // ------------------------------------------------------------------ script
  function renderScript() {
    const empty = $('script-empty'), body = $('script-body');
    if (!empty || !body) return;
    const engine = (S.report && S.report.engine) || (cb() && cb().engine) || 'unknown';
    if (!S.report) {
      body.classList.add('hidden');
      empty.classList.remove('hidden');
      empty.innerHTML = '<span class="big">&#9670;</span>Load a chronicle to read its cached campaign script.';
      return;
    }
    const sc = scriptInfo();
    if (!sc) {
      body.classList.add('hidden');
      empty.classList.remove('hidden');
      let why;
      if (engine === 'rex') {
        why = 'This REX save carries no cached campaign script. The engine loads the script from the mod&rsquo;s data files when the campaign starts, so there is no script text stored in the save to read.';
      } else if (S.apiMode === 'v1') {
        why = 'This report came from the legacy inspect endpoint, which does not carry the cached script. Re-read the save against <span class="mono">/api/report</span> to include it.';
      } else {
        why = 'No cached script was found in this save: the report has no top-level <span class="mono">script</span> block (the cached <span class="mono">CAMPAIGN_SCRIPT</span> chunk was absent or could not be decoded).';
      }
      empty.innerHTML = '<span class="big">&#9670;</span><b>No cached script.</b> ' + why;
      return;
    }
    const lines = scriptLinesOf(sc);
    body.classList.remove('hidden');
    empty.classList.add('hidden');
    const lineTotal = lines ? lines.length : intOr(sc.line_count, 0);
    const reportedLines = intOr(sc.line_count, -1);
    $('script-stats').innerHTML = [
      ['Lines', fmtInt(lineTotal), (reportedLines >= 0 && reportedLines !== lineTotal) ? 'report says ' + fmtInt(reportedLines) : 'numbered in the view'],
      ['Script text', fmtBytes(sc.text_size), isNum(sc.text_size) ? fmtInt(sc.text_size) + ' bytes' : ''],
      ['Stored block', fmtBytes(sc.stored_size), isNum(sc.stored_size) ? fmtInt(sc.stored_size) + ' bytes' : ''],
      ['State block', fmtBytes(sc.state_size), isNum(sc.state_size) ? fmtInt(sc.state_size) + ' bytes' : '']
    ].map((d) => '<div class="stat"><span class="label">' + d[0] + '</span><span class="value' + (String(d[1]).length > 7 ? ' small' : '') + '">' + d[1] + '</span>' +
      (d[2] ? '<span class="foot">' + esc(d[2]) + '</span>' : '') + '</div>').join('');
    $('script-meta').innerHTML = [
      ['Source path', sc.source_path ? '<span class="file">' + esc(sc.source_path) + '</span>' : '&mdash;'],
      ['Text bytes', isNum(sc.text_size) ? fmtInt(sc.text_size) : '&mdash;'],
      ['Stored bytes', isNum(sc.stored_size) ? fmtInt(sc.stored_size) : '&mdash;'],
      ['Chunk offset', isNum(sc.chunk_offset) ? fmtInt(sc.chunk_offset) : '&mdash;'],
      ['Text offset', isNum(sc.text_offset) ? fmtInt(sc.text_offset) : '&mdash;'],
      ['State block', isNum(sc.state_size) ? fmtInt(sc.state_size) + ' bytes' : '&mdash;'],
      ['Lines reported', reportedLines >= 0 ? fmtInt(reportedLines) : '&mdash;']
    ].map((r) => '<dt>' + r[0] + '</dt><dd>' + r[1] + '</dd>').join('');

    const view = $('script-view'), tools = $('script-tools'), countEl = $('script-count');
    const moreBar = $('script-more-bar'), moreNote = $('script-more-note');
    const searchEl = $('script-search'), caseEl = $('script-matchcase'), jumpEl = $('script-jump');
    if (!lines) {
      if (tools) tools.classList.add('hidden');
      if (moreBar) moreBar.classList.add('hidden');
      if (view) view.innerHTML = '<div class="script-empty-view">The report carries script metadata but no <span class="mono">text</span> field, so there is nothing to display.</div>';
      if (countEl) countEl.textContent = '';
      return;
    }
    if (tools) tools.classList.remove('hidden');
    if (jumpEl) jumpEl.max = String(Math.max(1, lines.length));
    const query = searchEl ? String(searchEl.value || '') : '';
    const matchCase = !!(caseEl && caseEl.checked);
    let hits = null;
    let matchCount = 0;
    if (query) {
      const needle = matchCase ? query : query.toLowerCase();
      hits = [];
      for (let i = 0; i < lines.length; i++) {
        const hay = matchCase ? lines[i] : lines[i].toLowerCase();
        let from = 0, n = 0;
        while (true) {
          const at = hay.indexOf(needle, from);
          if (at < 0) break;
          n++;
          from = at + needle.length;
        }
        if (n) { hits.push(i); matchCount += n; }
      }
    }
    const total = hits ? hits.length : lines.length;
    const limit = Math.max(50, Math.min(intOr(S.script.limit, 300), 6000));
    let start = intOr(S.script.start, 0);
    if (start < 0) start = 0;
    if (start > Math.max(0, total - 1)) start = Math.max(0, total - 1);
    S.script.start = start;
    const end = Math.min(total, start + limit);
    let html = '';
    if (!total) {
      html = '<div class="script-empty-view">' + (query ? 'No line of the cached script matches the search.' : 'The cached script text is empty.') + '</div>';
    } else {
      for (let k = start; k < end; k++) {
        const idx = hits ? hits[k] : k;
        const no = idx + 1;
        const cls = 'script-line' + (!query && S.script.target === no ? ' script-target' : '');
        html += '<div class="' + cls + '"><span class="script-ln">' + no + '</span><span class="script-text">' +
          highlightText(lines[idx], query, matchCase) + '</span></div>';
      }
    }
    if (view) view.innerHTML = html;
    if (countEl) {
      countEl.textContent = query
        ? (fmtInt(matchCount) + ' match' + (matchCount === 1 ? '' : 'es') + ' in ' + fmtInt(total) + ' line' + (total === 1 ? '' : 's'))
        : (fmtInt(lines.length) + ' line' + (lines.length === 1 ? '' : 's'));
    }
    if (moreBar) moreBar.classList.toggle('hidden', end >= total);
    if (moreNote) {
      moreNote.textContent = total
        ? ('Showing ' + (hits ? 'matching lines ' : 'lines ') + fmtInt(start + 1) + '\u2013' + fmtInt(end) + ' of ' + fmtInt(total))
        : '';
    }
  }

  // ------------------------------------------------------------------ foreign
  function foreignRows(selected) {
    const regionOwner = {};
    settlements().forEach((s) => {
      const region = s && typeof s.region === 'string' ? s.region : '';
      if (region) regionOwner[region] = intOr(s.owner_faction, -1);
    });
    let regionsHeld = 0;
    Object.keys(regionOwner).forEach((r) => { if (regionOwner[r] === selected) regionsHeld++; });
    const rows = [];
    factions().forEach((f) => {
      const fi = intOr(f.index, -1);
      if (fi === selected) return;
      const chars = Array.isArray(f.characters) ? f.characters : [];
      (Array.isArray(f.armies) ? f.armies : []).forEach((a) => {
        if (!a || a.is_navy || a.in_garrison) return;
        const region = typeof a.region === 'string' ? a.region : '';
        if (!region || regionOwner[region] !== selected) return;
        const gptr = intOr(a.general, 0);
        const gen = gptr > 0 ? chars.find((c) => c && intOr(c.pointer, -1) === gptr) : null;
        let soldiers = null;
        if (Array.isArray(a.unit_details)) {
          soldiers = a.unit_details.reduce((n, u) => n + Math.max(0, intOr(u && u.count, 0)), 0);
        }
        rows.push({
          _order: rows.length,
          region: region,
          factionIndex: fi,
          faction: factionLabel(f),
          general: gen ? (gen.display_name || gen.name || gen.console_name || charLabel(gen)) : '',
          generalConsole: gen ? (gen.console_name || '') : '',
          generalPtr: gen ? 0 : gptr,
          hasGeneral: !!gen,
          soldiers: soldiers === null ? '' : soldiers,
          tileX: intOr(a.sx, 0),
          tileY: intOr(a.sy, 0),
          armyIndex: intOr(a.index, 0)
        });
      });
    });
    return { rows: rows, regionsHeld: regionsHeld };
  }

  function renderForeign() {
    const empty = $('foreign-empty'), body = $('foreign-body');
    const sel = $('foreign-faction'), countEl = $('foreign-count');
    if (!empty || !body) return;
    const showEmpty = (html) => {
      body.classList.add('hidden');
      empty.classList.remove('hidden');
      empty.innerHTML = html;
      if (countEl) countEl.textContent = '';
    };
    if (!S.report) { showEmpty('<span class="big">&#9670;</span>Load a chronicle to inspect foreign hosts.'); return; }
    const engine = (S.report && S.report.engine) || (cb() && cb().engine) || 'unknown';
    if (cb().supported === false) {
      showEmpty('<span class="big">&#9670;</span>Campaign state was not parsed for this save, so foreign hosts cannot be located.');
      return;
    }
    const fsList = factions();
    if (!fsList.length) {
      showEmpty('<span class="big">&#9670;</span>This report carries no factions, so there is nothing to inspect.');
      return;
    }
    const map = cb().map_regions;
    const mapLoaded = !!(map && (map.loaded === true || (Array.isArray(map.regions) && map.regions.length > 0)));
    const namedSettlements = settlements().filter((s) => s && typeof s.region === 'string' && s.region).length;
    if (!namedSettlements) {
      const detail = engine === 'rex'
        ? 'This REX report does not carry region names (no <span class="mono">map_regions</span> or army <span class="mono">region</span> fields yet), so a host cannot be placed in a region.'
        : (mapLoaded
          ? '<span class="mono">map_regions</span> is loaded, but no settlement carries a <span class="mono">region</span> name, so ownership cannot be joined to hosts.'
          : 'Region ownership comes from settlement <span class="mono">region</span> names, which need <span class="mono">map_regions.tga</span> and <span class="mono">descr_regions.txt</span> from a game data directory. Open the save with a data directory (or by local path so it auto-detects) and re-read the chronicle.');
      if (sel) sel.innerHTML = '';
      showEmpty('<span class="big">&#9670;</span><b>No region map in this report.</b> ' + detail);
      return;
    }
    let chosen = S.foreign.faction;
    const hasFaction = (idx) => fsList.some((f) => intOr(f.index, -1) === idx);
    if (chosen === null || !hasFaction(intOr(chosen, -999))) {
      const lp = intOr(S.report.local_player, -1);
      const playerF = fsList.find((f) => f && (f.player === true || f.is_player === true));
      chosen = hasFaction(lp) ? lp : (playerF ? intOr(playerF.index, 0) : intOr(fsList[0].index, 0));
    }
    S.foreign.faction = chosen;
    if (sel) {
      const opts = fsList.slice().sort((a, b) => intOr(a.index, 0) - intOr(b.index, 0)).map((f) =>
        '<option value="' + esc(f.index) + '">' + esc(factionLabel(f)) + ' (#' + esc(f.index) + ')</option>').join('');
      if (sel.innerHTML !== opts) sel.innerHTML = opts;
      sel.value = String(chosen);
    }
    const built = foreignRows(chosen);
    const rows = built.rows;
    body.classList.remove('hidden');
    empty.classList.add('hidden');
    const selectedF = fsList.find((f) => intOr(f.index, -1) === chosen);
    const selectedName = selectedF ? factionLabel(selectedF) : ('Faction #' + chosen);
    const hasKnown = rows.some((r) => r.soldiers !== '');
    const allKnown = rows.length > 0 && rows.every((r) => r.soldiers !== '');
    const knownSoldiers = rows.reduce((n, r) => n + (r.soldiers === '' ? 0 : r.soldiers), 0);
    $('foreign-stats').innerHTML = [
      { label: 'Faction', value: esc(selectedName), small: true, foot: '#' + chosen + ' selected' },
      { label: 'Regions held', value: fmtInt(built.regionsHeld), foot: 'named regions owned' },
      { label: 'Foreign hosts', value: fmtInt(rows.length), foot: 'land hosts in those regions' },
      { label: 'Soldiers', value: hasKnown ? fmtInt(knownSoldiers) : '&mdash;', foot: allKnown ? 'in listed hosts' : (hasKnown ? 'hosts with rosters only' : 'unit rosters unavailable') }
    ].map((d) => '<div class="stat"><span class="label">' + d.label + '</span><span class="value' + (d.small ? ' small' : '') + '">' + d.value + '</span>' +
      '<span class="foot">' + d.foot + '</span></div>').join('');
    const note = $('foreign-note');
    if (note) {
      if (rows.length && !allKnown) {
        note.innerHTML = 'Some hosts have no <span class="mono">unit_details</span> in this report, so their soldier counts are shown as &mdash;.';
        note.classList.remove('hidden');
      } else {
        note.classList.add('hidden');
      }
    }
    const wrap = $('foreign-wrap'), clean = $('foreign-clean');
    if (countEl) {
      countEl.textContent = built.regionsHeld + ' region' + (built.regionsHeld === 1 ? '' : 's') + ' held \u00b7 ' +
        rows.length + ' foreign host' + (rows.length === 1 ? '' : 's');
    }
    if (!rows.length) {
      wrap.classList.add('hidden');
      clean.classList.remove('hidden');
      clean.textContent = 'No foreign land hosts stand in ' + selectedName + '\u2019s regions.';
      return;
    }
    clean.classList.add('hidden');
    wrap.classList.remove('hidden');
    markSortHeaders('foreign');
    $('foreign-table').tBodies[0].innerHTML = sortRows('foreign', rows).map((r) => {
      const gen = r.general
        ? esc(r.general) + (r.generalConsole && r.generalConsole !== r.general ? '<span class="sub">' + esc(r.generalConsole) + '</span>' : '')
        : (r.generalPtr
          ? '<span class="dim" title="saved general pointer ' + esc(r.generalPtr) + '">unresolved general</span>'
          : '<span class="dim">&mdash;</span>');
      return '<tr>' +
        '<td>' + esc(r.region) + '</td>' +
        '<td>' + esc(r.faction) + '<span class="sub">#' + esc(r.factionIndex) + '</span></td>' +
        '<td>' + gen + '</td>' +
        '<td class="num">' + (r.soldiers === '' ? '<span class="dim">&mdash;</span>' : fmtInt(r.soldiers)) + '</td>' +
        '<td class="num">' + fmtInt(r.tileX) + '</td>' +
        '<td class="num">' + fmtInt(r.tileY) + '</td>' +
        '<td class="num">' + fmtInt(r.armyIndex) + '</td>' +
        '</tr>';
    }).join('');
  }

  // ---------------------------------------------------------------- diplomacy
  function diplomacyView() {
    const raw = reportSection('diplomacy');
    if (!raw) return null;
    if (Array.isArray(raw)) return { rows: raw, mismatches: [], matrix_summary: null, supported: true, parsed: true, error: '' };
    if (typeof raw !== 'object') return null;
    return {
      rows: Array.isArray(raw.rows) ? raw.rows : [],
      mismatches: Array.isArray(raw.mismatches) ? raw.mismatches : [],
      matrix_summary: (raw.matrix_summary && typeof raw.matrix_summary === 'object') ? raw.matrix_summary : null,
      supported: raw.supported !== false,
      parsed: raw.parsed !== false,
      error: typeof raw.error === 'string' ? raw.error : ''
    };
  }

  function diplomacyCellList(names) {
    if (!Array.isArray(names) || !names.length) return '<span class="dim">&mdash;</span>';
    return '<div class="chips">' + names.map((n) => '<span class="chip">' +
      esc(typeof n === 'string' ? n : ((n && n.name) || '')) + '</span>').join('') + '</div>';
  }

  function renderDiplomacy() {
    const empty = $('diplo-empty'), body = $('diplo-body');
    if (!empty || !body) return;
    const showEmpty = (html) => {
      body.classList.add('hidden');
      empty.classList.remove('hidden');
      empty.innerHTML = html;
    };
    if (!S.report) { showEmpty('<span class="big">&#9670;</span>Load a chronicle to read diplomacy.'); return; }
    const view = diplomacyView();
    if (!view) {
      showEmpty('<span class="big">&#9670;</span><b>Diplomacy is not in this report.</b> The report carries no <span class="mono">campaign.diplomacy</span> block, so the server&rsquo;s diplomacy read model is unavailable for this save (or this build does not integrate it yet).');
      return;
    }
    if (view.supported === false || view.parsed === false) {
      showEmpty('<span class="big">&#9670;</span><b>Diplomacy is not available for this save.</b> ' +
        (view.error ? esc(view.error) : 'The server&rsquo;s diplomacy model reports the matrix as not parsed for this save.'));
      return;
    }
    body.classList.remove('hidden');
    empty.classList.add('hidden');
    const rows = view.rows;
    const ms = view.matrix_summary;
    let directedAllied = 0, directedAtWar = 0, ceasefires = 0;
    rows.forEach((r) => {
      if (!r) return;
      if (Array.isArray(r.allies)) directedAllied += r.allies.length;
      if (Array.isArray(r.at_war)) directedAtWar += r.at_war.length;
      if (Array.isArray(r.ceasefires)) ceasefires += r.ceasefires.length;
    });
    const active = rows.filter((r) => r && r.active).length;
    // Stats follow the visible view (rows between present factions). The raw
    // matrix summary counts every saved slot, including self and absent
    // factions, so it is shown separately instead of as an "alliance" count.
    $('diplo-stats').innerHTML = [
      ['Factions', fmtInt(rows.length), fmtInt(active) + ' active'],
      ['Allied stances', fmtInt(directedAllied), 'directed, in rows'],
      ['War stances', fmtInt(directedAtWar), 'directed, in rows'],
      ['Ceasefires', fmtInt(ceasefires), 'in rows'],
      ['One-sided', fmtInt(view.mismatches.length), 'stance findings']
    ].map((d) => '<div class="stat"><span class="label">' + d[0] + '</span><span class="value">' + d[1] + '</span>' +
      '<span class="foot">' + d[2] + '</span></div>').join('');
    const matrixNote = $('diplo-matrix-note');
    if (matrixNote) {
      const rawBits = [];
      if (ms && isNum(ms.directed_allied)) rawBits.push(fmtInt(ms.directed_allied) + ' allied');
      if (ms && isNum(ms.directed_at_war)) rawBits.push(fmtInt(ms.directed_at_war) + ' at war');
      if (ms && isNum(ms.ceasefire_entries)) rawBits.push(fmtInt(ms.ceasefire_entries) + ' ceasefire');
      if (ms && isNum(ms.marriage_values_nonzero)) rawBits.push(fmtInt(ms.marriage_values_nonzero) + ' marriage');
      matrixNote.textContent = rawBits.length
        ? 'Raw saved matrix (all slots, including self and absent factions): ' + rawBits.join(' \u00b7 ') + ' directed entries.'
        : '';
      matrixNote.classList.toggle('hidden', !rawBits.length);
    }
    const searchEl = $('diplo-search');
    const query = searchEl ? String(searchEl.value || '').trim().toLowerCase() : '';
    const matches = (r) => {
      if (!r) return false;
      if (!query) return true;
      const parts = [r.name, r.status, r.player ? 'player' : '', r.active ? 'active' : 'inactive'];
      (Array.isArray(r.allies) ? r.allies : []).forEach((n) => parts.push(typeof n === 'string' ? n : (n && n.name)));
      (Array.isArray(r.at_war) ? r.at_war : []).forEach((n) => parts.push(typeof n === 'string' ? n : (n && n.name)));
      (Array.isArray(r.ceasefires) ? r.ceasefires : []).forEach((c) => parts.push(c && c.name));
      return parts.filter(Boolean).join(' ').toLowerCase().indexOf(query) >= 0;
    };
    const shown = rows.filter(matches);
    const wrap = $('diplo-wrap'), none = $('diplo-none'), countEl = $('diplo-count');
    if (countEl) {
      countEl.textContent = query
        ? (shown.length + ' of ' + rows.length + ' factions match')
        : (rows.length + ' faction' + (rows.length === 1 ? '' : 's'));
    }
    if (!rows.length) {
      wrap.classList.add('hidden');
      none.classList.remove('hidden');
      none.textContent = 'The diplomacy matrix was read, but the view has no present faction rows to show.';
    } else if (!shown.length) {
      wrap.classList.add('hidden');
      none.classList.remove('hidden');
      none.textContent = 'No factions match the current filter.';
    } else {
      none.classList.add('hidden');
      wrap.classList.remove('hidden');
      const tbody = $('diplo-table').tBodies[0];
      tbody.innerHTML = shown.map((r) => {
        const cease = (Array.isArray(r.ceasefires) ? r.ceasefires : []).map((c) => {
          if (!c) return '';
          const turns = intOr(c.turns, -1);
          const age = turns === 0 ? 'this turn' : (turns > 0 ? turns + ' turn' + (turns === 1 ? '' : 's') + ' ago' : '');
          return '<span class="chip">' + esc(c.name || ('#' + c.type)) +
            (age ? ' <span class="dim">(' + esc(age) + ')</span>' : '') +
            (c.inactive ? ' <span class="dim">(inactive)</span>' : '') + '</span>';
        }).join('');
        const ceaseCell = cease ? '<div class="chips">' + cease + '</div>' : '<span class="dim">&mdash;</span>';
        const status = String(r.status || '');
        return '<tr>' +
          '<td><b>' + esc(r.name || ('#' + intOr(r.type, '?'))) + '</b>' + (r.player ? ' <span class="badge k-general">player</span>' : '') + '</td>' +
          '<td>' + (status ? esc(status) : '<span class="dim">&mdash;</span>') + '</td>' +
          '<td class="diplo-cell">' + diplomacyCellList(r.allies) + '</td>' +
          '<td class="diplo-cell">' + diplomacyCellList(r.at_war) + '</td>' +
          '<td class="diplo-cell">' + ceaseCell + '</td>' +
          '</tr>';
      }).join('');
    }
    const block = $('diplo-mismatch-block');
    if (block) {
      if (view.mismatches.length) {
        block.classList.remove('hidden');
        $('diplo-mismatch-table').tBodies[0].innerHTML = view.mismatches.map((m) => {
          if (!m) return '';
          return '<tr>' +
            '<td>' + esc(m.first || '?') + '</td>' +
            '<td>' + esc(m.second || '?') + '</td>' +
            '<td>' + stanceLabel(m.first_stance) + '</td>' +
            '<td>' + stanceLabel(m.second_stance) + '</td>' +
            '<td class="msg">' + esc(m.text || m.line || '') + '</td>' +
            '</tr>';
        }).join('');
      } else {
        block.classList.add('hidden');
      }
    }
  }

  // ----------------------------------------------------------------- messages
  function messagesView() {
    const raw = reportSection('messages');
    if (!raw) return null;
    if (Array.isArray(raw)) {
      return { messages: raw, missions: [], type_counts: null, supported: true, parsed: true, error: '',
        counts: { event: raw.length, messages: raw.length, missions: 0, disasters: 0, other: 0 } };
    }
    if (typeof raw !== 'object') return null;
    const messages = Array.isArray(raw.messages) ? raw.messages : [];
    const missions = Array.isArray(raw.missions) ? raw.missions : [];
    return {
      messages: messages,
      missions: missions,
      type_counts: Array.isArray(raw.type_counts) ? raw.type_counts : null,
      supported: raw.supported !== false,
      parsed: raw.parsed !== false,
      error: typeof raw.error === 'string' ? raw.error : '',
      counts: {
        event: isNum(raw.event_count) ? raw.event_count : messages.length + missions.length,
        messages: isNum(raw.message_count) ? raw.message_count : messages.length,
        missions: isNum(raw.mission_count) ? raw.mission_count : missions.length,
        disasters: isNum(raw.disaster_count) ? raw.disaster_count : 0,
        other: isNum(raw.other_count) ? raw.other_count : 0
      }
    };
  }

  function renderMessages() {
    const empty = $('msg-empty'), body = $('msg-body');
    if (!empty || !body) return;
    const showEmpty = (html) => {
      body.classList.add('hidden');
      empty.classList.remove('hidden');
      empty.innerHTML = html;
    };
    if (!S.report) { showEmpty('<span class="big">&#9670;</span>Load a chronicle to read the event log.'); return; }
    const view = messagesView();
    if (!view) {
      showEmpty('<span class="big">&#9670;</span><b>Messages are not in this report.</b> The report carries no <span class="mono">campaign.messages</span> block, so the server&rsquo;s event-log read model is unavailable for this save (for example REX, whose event log is not read; or this build does not integrate it yet).');
      return;
    }
    if (view.supported === false || view.parsed === false) {
      showEmpty('<span class="big">&#9670;</span><b>Messages are not available for this save.</b> ' +
        (view.error ? esc(view.error) : 'The server&rsquo;s messages model reports the event log as not parsed for this save.'));
      return;
    }
    body.classList.remove('hidden');
    empty.classList.add('hidden');
    const messages = view.messages, missions = view.missions, c = view.counts;
    $('msg-stats').innerHTML = [
      ['Messages', fmtInt(c.messages), fmtInt(c.event) + ' log entries'],
      ['AI missions', fmtInt(c.missions), 'raw mission records'],
      ['Disasters', fmtInt(c.disasters), 'volcano events'],
      ['Other', fmtInt(c.other), 'unclassified event ids']
    ].map((d) => '<div class="stat"><span class="label">' + d[0] + '</span><span class="value">' + d[1] + '</span>' +
      '<span class="foot">' + d[2] + '</span></div>').join('');
    let typeCounts = view.type_counts;
    if (!typeCounts) {
      const bag = {};
      messages.forEach((m) => { const t = String((m && m.type) || '?'); bag[t] = (bag[t] || 0) + 1; });
      typeCounts = Object.keys(bag).map((t) => ({ type: t, count: bag[t] }));
    }
    const tc = $('msg-type-counts');
    if (tc) {
      tc.innerHTML = typeCounts.length
        ? typeCounts.map((t) => '<span class="chip">' + esc(t && t.type ? t.type : '?') + ' &middot; ' + fmtInt(t && t.count) + '</span>').join('')
        : '<span class="dim small">No messages to count.</span>';
    }
    const typeSel = $('msg-type');
    const types = uniq(messages.map((m) => (m && m.type ? String(m.type) : '')).filter(Boolean))
      .sort((a, b) => a.localeCompare(b));
    if (typeSel) {
      const current = typeSel.value;
      typeSel.innerHTML = '<option value="">All message types</option>' +
        types.map((t) => '<option value="' + esc(t) + '">' + esc(t) + '</option>').join('');
      typeSel.value = types.indexOf(current) >= 0 ? current : '';
    }
    const searchEl = $('msg-search');
    const query = searchEl ? String(searchEl.value || '').trim().toLowerCase() : '';
    const type = typeSel ? (typeSel.value || '') : '';
    const filtered = messages.filter((m) => {
      if (!m) return false;
      if (type && String(m.type || '') !== type) return false;
      if (!query) return true;
      const hay = [m.type, m.subject, m.title, m.text, m.faction, m.date, m.year, m.event_id]
        .filter((x) => x !== undefined && x !== null).join(' ').toLowerCase();
      return hay.indexOf(query) >= 0;
    });
    const rows = filtered.map((m, i) => ({
      _order: i,
      index: intOr(m.index, i),
      type: String(m.type || ''),
      date: m.date !== undefined ? String(m.date) : (m.year !== undefined ? String(m.year) : ''),
      faction: (m.faction !== undefined && m.faction !== null && String(m.faction) !== '')
        ? String(m.faction) : (m.faction_type !== undefined ? '#' + m.faction_type : ''),
      subject: String(m.subject || ''),
      title: String(m.title || ''),
      text: String(m.text || '')
    }));
    const ordered = sortRows('messages', rows);
    const limit = Math.max(50, Math.min(intOr(S.messages.limit, 200), 5000));
    const shown = ordered.slice(0, limit);
    const total = ordered.length;
    const wrap = $('msg-wrap'), clean = $('msg-clean'), table = $('msg-table');
    const countEl = $('msg-count'), more = $('msg-more'), moreBar = $('msg-more-bar'), moreNote = $('msg-more-note');
    if (countEl) {
      countEl.textContent = messages.length
        ? (filtered.length === messages.length
          ? (fmtInt(messages.length) + ' message' + (messages.length === 1 ? '' : 's'))
          : (fmtInt(filtered.length) + ' of ' + fmtInt(messages.length) + ' messages'))
        : '';
    }
    if (!shown.length) {
      wrap.classList.add('hidden');
      clean.classList.remove('hidden');
      if (!messages.length) clean.textContent = 'The event log contains no messages.';
      else if (!filtered.length) clean.textContent = 'No messages match the current filter.';
      else clean.textContent = 'No messages to show.';
    } else {
      clean.classList.add('hidden');
      wrap.classList.remove('hidden');
      markSortHeaders('messages');
      table.tBodies[0].innerHTML = shown.map((r) =>
        '<tr>' +
        '<td class="num">' + fmtInt(r.index) + '</td>' +
        '<td>' + esc(r.type) + '</td>' +
        '<td>' + esc(r.date) + '</td>' +
        '<td>' + esc(r.faction) + '</td>' +
        '<td>' + esc(r.subject) + '</td>' +
        '<td>' + esc(r.title) + '</td>' +
        '<td class="msg-text">' + esc(r.text) + '</td>' +
        '</tr>').join('');
    }
    if (moreBar) moreBar.classList.toggle('hidden', !total);
    if (more) more.classList.toggle('hidden', total <= limit);
    if (moreNote) {
      moreNote.textContent = total
        ? ('Showing ' + fmtInt(1) + '\u2013' + fmtInt(Math.min(limit, total)) + ' of ' + fmtInt(total) + ' message' + (total === 1 ? '' : 's'))
        : '';
    }
    const mBlock = $('msg-mission-block');
    if (mBlock) {
      if (missions.length) {
        mBlock.classList.remove('hidden');
        const mLimit = Math.max(50, Math.min(intOr(S.messages.missionLimit, 200), 5000));
        const mShown = missions.slice(0, mLimit);
        $('msg-mission-table').tBodies[0].innerHTML = mShown.map((m) => {
          if (!m) return '';
          return '<tr>' +
            '<td class="num">' + fmtInt(m.index) + '</td>' +
            '<td>' + esc(m.type || '') + '</td>' +
            '<td>' + esc(m.faction || (m.faction_type !== undefined ? '#' + m.faction_type : '')) + '</td>' +
            '<td class="mono">' + esc(m.character_pointer || '') + '</td>' +
            '<td class="num">' + esc(m.success === undefined ? '' : m.success) + '</td>' +
            '<td class="num">' + esc(m.outcome === undefined ? '' : m.outcome) + '</td>' +
            '</tr>';
        }).join('');
        const mMore = $('msg-mission-more'), mNote = $('msg-mission-note');
        if (mMore) mMore.classList.toggle('hidden', missions.length <= mLimit);
        if (mNote) {
          mNote.textContent = 'Showing ' + fmtInt(1) + '\u2013' + fmtInt(Math.min(mLimit, missions.length)) + ' of ' +
            fmtInt(missions.length) + ' mission record' + (missions.length === 1 ? '' : 's');
        }
      } else {
        mBlock.classList.add('hidden');
      }
    }
  }

  // ------------------------------------------------------------------ export
  function countSupportedV1(b) {
    // edits the legacy /api/apply endpoint can express
    let n = 0;
    if (b.payload.turn !== undefined || b.payload.year !== undefined || b.payload.season !== undefined) n++;
    (b.payload.factions || []).forEach((f) => { if (f.gold !== undefined || f.status !== undefined) n++; });
    (b.payload.settlements || []).forEach((s) => { if (s.owner !== undefined) n++; });
    (b.payload.characters || []).forEach((c) => {
      if (c.age !== undefined || c.sx !== undefined || c.sy !== undefined) n++;
    });
    if (b.payload.target) n++;
    return n;
  }

  function buildEdits() {
    const c = cb();
    const payload = {};
    const counts = {
      date: 0, tpy: 0, factions: 0, settlements: 0, characters: 0, traits: 0, ancillaries: 0,
      buildings: 0, armies: 0, units: 0, target: 0, v2only: 0, total: 0
    };
    const issues = [];
    if (!S.report) return { payload: payload, counts: counts, issues: issues };

    // date
    const dTurn = S.edits.turn !== undefined && String(S.edits.turn).trim() !== '' ? String(S.edits.turn).trim() : null;
    if (dTurn !== null && String(c.turn_number ? c.turn_number.value : '') !== dTurn) {
      const v = intOr(dTurn, NaN);
      if (Number.isFinite(v) && v >= 0) { payload.turn = v; counts.date++; }
      else issues.push('Turn number must be a non-negative integer.');
    }
    const dYear = S.edits.year !== undefined && String(S.edits.year).trim() !== '' ? String(S.edits.year).trim() : null;
    if (dYear !== null && String(c.year ? c.year.value : '') !== dYear) {
      const v = numOr(dYear, NaN);
      if (Number.isFinite(v)) { payload.year = v; counts.date++; }
      else issues.push('Year must be a number.');
    }
    const dSeason = S.edits.season !== undefined && String(S.edits.season) !== String(c.season ? c.season.value : '') ? S.edits.season : null;
    if (dSeason !== null) {
      const v = intOr(dSeason, NaN);
      if (Number.isFinite(v) && v >= 0) { payload.season = v; counts.date++; }
      else issues.push('Season must be a whole number.');
    }
    const dTpy = S.edits.turns_per_year !== undefined && String(S.edits.turns_per_year).trim() !== ''
      ? String(S.edits.turns_per_year).trim() : null;
    if (dTpy !== null && String(c.turns_per_year !== undefined ? c.turns_per_year : '') !== dTpy) {
      const v = intOr(dTpy, NaN);
      if (!Number.isFinite(v) || v < 1 || v > 32) issues.push('Turns per year must be an integer between 1 and 32.');
      else { payload.turns_per_year = v; counts.tpy++; counts.v2only++; }
    }
    if (S.edits.target && S.edits.target !== 'keep') { payload.target = S.edits.target; counts.target++; }

    // factions
    const factionList = [];
    Object.keys(S.edits.factions).forEach((k) => {
      const fi = intOr(k, -1);
      const f = factionByIndex(fi);
      if (!f) return;
      const e = S.edits.factions[k];
      const out = { index: fi };
      let any = false;
      if (e.gold !== undefined && String(e.gold).trim() !== '') {
        const v = intOr(e.gold, NaN);
        if (!Number.isFinite(v)) issues.push('Faction ' + fi + ': treasury must be an integer.');
        else if (v !== intOr(f.treasury.value, NaN)) { out.gold = v; any = true; }
      }
      if (e.status !== undefined) {
        const v = intOr(e.status, NaN);
        if (!Number.isFinite(v)) issues.push('Faction ' + fi + ': status must be an integer.');
        else if (v !== intOr(f.status.value, NaN)) { out.status = v; any = true; }
      }
      if (any) factionList.push(out);
    });
    if (factionList.length) { payload.factions = factionList; counts.factions = factionList.length; }

    // settlements
    const settlementList = [];
    Object.keys(S.edits.settlements).forEach((k) => {
      const s = settleRec(intOr(k, -1));
      if (!s) return;
      const e = S.edits.settlements[k];
      const out = { index: s.index };
      let any = false;
      if (e.owner !== undefined && intOr(e.owner, -999) !== intOr(s.owner_faction, -998)) {
        const v = intOr(e.owner, NaN);
        if (!Number.isFinite(v) || v < 0) issues.push('Settlement ' + s.index + ': owner must be a faction index.');
        else { out.owner = v; any = true; }
      }
      if (e.population !== undefined && String(e.population).trim() !== '' && S.features.population) {
        const orig = popValue(s);
        const v = intOr(e.population, NaN);
        if (!Number.isFinite(v) || v < 0) issues.push('Settlement ' + s.index + ': population must be a non-negative integer.');
        else if (String(v) !== String(orig)) { out.population = v; any = true; counts.v2only++; }
      }
      if (e.level !== undefined && String(e.level).trim() !== '') {
        const v = intOr(e.level, NaN);
        if (!Number.isFinite(v) || v < 0) issues.push('Settlement ' + s.index + ': level must be a non-negative integer.');
        else if (v !== intOr(s.level, NaN)) { out.level = v; any = true; counts.v2only++; }
      }
      if (e.castle !== undefined && !!e.castle !== !!s.castle) {
        if (cb().engine === 'rex') {
          issues.push('Settlement ' + s.index + ': REX saves have no castle flag (castles are an M2EX concept).');
        } else {
          out.castle = !!e.castle; any = true; counts.v2only++;
        }
      }
      const brows = e.buildings || [];
      const bops = [];
      const canEditB = editable() && (!!S.features.canEditBuildings || (S.report && (S.report.campaign || S.report).engine === 'rex'));
      const rexBuildings = cb().engine === 'rex';
      brows.forEach((r) => {
        const id = intOr(r.added ? r.id : r.origId, -1);
        const slot = intOr(r.slot, -1);
        const name = String(r.name || (r.added ? '' : r.origName) || '').trim();
        // The JSON contract always carries an integer "id"; for REX that id is
        // the index reported in settlements[].buildings[] (or -1 for a new one)
        // and the server also matches by "name".
        const refId = rexBuildings ? (r.added ? -1 : slot) : id;
        if (r.added) {
          if (!canEditB) { issues.push('Settlement ' + s.index + ': adding a building needs an editable save with building support.'); return; }
          if (rexBuildings) {
            if (!name && id < 0) { issues.push('Settlement ' + s.index + ': a new building needs a building name.'); return; }
            bops.push({ id: refId, name: name, level: Math.max(0, intOr(r.level, 0)) });
          } else {
            if (id < 0) { issues.push('Settlement ' + s.index + ': adding an M2EX building needs its numeric database id (resolve a data directory).'); return; }
            bops.push({ id: id, level: Math.max(0, intOr(r.level, 0)) });
          }
          counts.buildings++; counts.v2only++;
        } else if (r.removed) {
          if (rexBuildings) bops.push({ id: refId, name: name, remove: true });
          else if (id >= 0) bops.push({ id: id, remove: true });
          else { issues.push('Settlement ' + s.index + ': building has no resolved id to remove.'); return; }
          counts.buildings++; counts.v2only++;
        } else if (intOr(r.level, 0) !== r.origLevel) {
          if (rexBuildings) bops.push({ id: refId, name: name, level: Math.max(0, intOr(r.level, 0)) });
          else if (id >= 0) bops.push({ id: intOr(r.origId, -1), level: Math.max(0, intOr(r.level, 0)) });
          else { issues.push('Settlement ' + s.index + ': building level edit needs a resolved database id.'); return; }
          counts.buildings++; counts.v2only++;
        }
      });
      if (bops.length) { out.buildings = bops; any = true; }
      if (any) settlementList.push(out);
    });
    if (settlementList.length) { payload.settlements = settlementList; counts.settlements = settlementList.length; }

    // characters
    const charList = [];
    Object.keys(S.edits.characters).forEach((key) => {
      const rec = charRec(key);
      if (!rec) return;
      const ch = rec.ch, e = S.edits.characters[key];
      const out = { faction: rec.fi, index: ch.index };
      let any = false;
      if (e.age !== undefined && String(e.age).trim() !== '') {
        const v = intOr(e.age, NaN);
        if (!Number.isFinite(v)) issues.push(charLabel(ch) + ': age must be an integer.');
        else if (v !== intOr(ageValue(ch), NaN)) { out.age = v; any = true; counts.characters++; }
      }
      const sxChanged = e.sx !== undefined && String(e.sx).trim() !== '' && intOr(e.sx, NaN) !== intOr(ch.sx, NaN);
      const syChanged = e.sy !== undefined && String(e.sy).trim() !== '' && intOr(e.sy, NaN) !== intOr(ch.sy, NaN);
      if (sxChanged || syChanged) {
        const sx = sxChanged ? intOr(e.sx, NaN) : intOr(ch.sx, NaN);
        const sy = syChanged ? intOr(e.sy, NaN) : intOr(ch.sy, NaN);
        if (!Number.isFinite(sx) || !Number.isFinite(sy)) issues.push(charLabel(ch) + ': map position must be integers.');
        else { out.sx = sx; out.sy = sy; any = true; counts.characters++; }
      }
      const trows = e.traits || [];
      const tops = [];
      trows.forEach((r) => {
        if (r.added) {
          const id = intOr(r.id, -1);
          if (id < 0) { issues.push(charLabel(ch) + ': a new trait needs a non-negative id, which requires a game data directory.'); return; }
          tops.push({ id: id, points: Math.max(0, intOr(r.points, 1)) });
          counts.traits++; counts.v2only++;
        } else if (r.removed) {
          if (intOr(r.origId, -1) < 0) return;
          tops.push({ id: intOr(r.origId, -1), remove: true });
          counts.traits++; counts.v2only++;
        } else if (r.origId < 0) {
          if (intOr(r.points, 0) !== r.origPoints) {
            issues.push(charLabel(ch) + ': the saved trait id is unresolved (game data directory needed), so its points cannot be patched.');
          }
        } else {
          const id = intOr(r.id, r.origId);
          if (id !== r.origId && r.origId >= 0 && id >= 0) {
            tops.push({ id: r.origId, remove: true });
            tops.push({ id: id, points: Math.max(0, intOr(r.points, 0)) });
            counts.traits += 2; counts.v2only += 2;
          } else if (r.origId >= 0 && intOr(r.points, 0) !== r.origPoints) {
            tops.push({ id: r.origId, points: Math.max(0, intOr(r.points, 0)) });
            counts.traits++; counts.v2only++;
          } else if (r.level >= 0 && r.origLevel >= 0 && intOr(r.level, -1) !== r.origLevel) {
            if (!S.features.canEditTraitLevels) {
              issues.push(charLabel(ch) + ': trait level edits need a game data directory; edit points instead.');
            } else {
              tops.push({ id: r.origId, level: Math.max(0, intOr(r.level, 0)) });
              counts.traits++; counts.v2only++;
            }
          }
        }
      });
      if (tops.length) { out.traits = tops; any = true; }
      const arows = e.ancillaries || [];
      const aops = [];
      arows.forEach((r) => {
        if (r.added) {
          const id = intOr(r.id, NaN);
          if (!Number.isFinite(id) || id < 0) { issues.push(charLabel(ch) + ': a new ancillary needs a non-negative id.'); return; }
          aops.push({ id: id });
          counts.ancillaries++; counts.v2only++;
        } else if (r.removed) {
          aops.push({ id: intOr(r.origId, NaN), remove: true });
          counts.ancillaries++; counts.v2only++;
        }
      });
      if (aops.length) { out.ancillaries = aops; any = true; }
      if (any) charList.push(out);
    });
    if (charList.length) { payload.characters = charList; counts.characters = Math.max(counts.characters, charList.length); }

    // unit rosters (armies): count patches, adds and removals by slot id or name
    const armyList = [];
    Object.keys(S.edits.armies || {}).forEach((armyKey) => {
      const parts = String(armyKey).split(':');
      const fi = intOr(parts[0], -1), ai = intOr(parts[1], -1);
      const rec = (S.dv && S.dv.armies) ? S.dv.armies.find((r) => r.fi === fi && intOr(r.a.index, -1) === ai) : null;
      if (!rec) return;
      const e = S.edits.armies[armyKey];
      const rows = e.units || [];
      const ops = [];
      rows.forEach((r) => {
        const id = intOr(r.added ? r.id : r.origId, -1);
        const name = String(r.name || (r.added ? '' : r.origName) || '').trim();
        if (r.added) {
          if (id < 0 && !name) { issues.push('Host ' + ai + ': a new unit needs a type name or slot id.'); return; }
          if (id >= 0 && !name) { issues.push('Host ' + ai + ': type a unit type name to append a new unit (a bare slot id only patches an existing slot).'); return; }
          if (id >= 0) ops.push({ id: id, count: Math.max(1, intOr(r.count, 1)), add: true });
          else ops.push({ name: name, count: Math.max(1, intOr(r.count, 1)), add: true });
          counts.units++; counts.v2only++;
        } else if (r.removed) {
          if (id >= 0) ops.push({ id: id, remove: true });
          else if (name) ops.push({ name: name, remove: true });
          else return;
          counts.units++; counts.v2only++;
        } else if (intOr(r.count, 0) !== r.origCount) {
          if (id >= 0) ops.push({ id: id, count: Math.max(1, intOr(r.count, 1)) });
          else if (name) ops.push({ name: name, count: Math.max(1, intOr(r.count, 1)) });
          else {
            issues.push('Host ' + ai + ': unit slot ' + r.slot + ' has no resolved id/name to patch.');
            return;
          }
          counts.units++; counts.v2only++;
        }
      });
      if (ops.length) {
        armyList.push({ faction: fi, index: ai, units: ops });
      }
    });
    if (armyList.length) { payload.armies = armyList; counts.armies = armyList.length; }

    counts.total = counts.date + counts.tpy + counts.factions + counts.settlements + counts.characters +
      counts.traits + counts.ancillaries + counts.buildings + counts.units + counts.target;
    return { payload: payload, counts: counts, issues: issues };
  }

  function summarizeEdits() {
    const b = buildEdits();
    const cn = b.counts;
    const v1Supported = countSupportedV1(b);
    const v2only = cn.v2only;
    const lines = [
      ['Date &amp; turn', cn.date],
      ['Turns per year', cn.tpy],
      ['Factions', cn.factions],
      ['Settlements', cn.settlements],
      ['Characters (age / position)', cn.characters],
      ['Traits', cn.traits],
      ['Ancillaries', cn.ancillaries],
      ['Buildings', cn.buildings],
      ['Unit rosters', cn.units],
      ['Format conversion', cn.target]
    ];
    return { b: b, v1Supported: v1Supported, v2only: v2only, lines: lines };
  }

  function renderExport() {
    const summary = $('edit-summary');
    if (!summary) return;
    const scopeNote = $('edit-scope-note');
    if (scopeNote) {
      const cap = S.report ? editCapability() : null;
      if (cap && !rexReadOnly() && cap.partial) {
        scopeNote.classList.remove('hidden');
        scopeNote.className = 'notice info';
        scopeNote.innerHTML = '<b>Server edit scope: ' + esc(cap.scope || 'partial') + '.</b> ' +
          (cap.notes ? esc(withPeriod(cap.notes)) + ' ' : '') +
          'Edits outside that scope are refused by the server with a clear error; nothing partial is written.';
      } else {
        scopeNote.classList.add('hidden');
      }
    }
    if (!S.report) {
      summary.innerHTML = '<span class="dim">Load a chronicle to compose edits.</span>';
      $('payload-preview').textContent = 'Load a chronicle to compose edits.';
      $('apply-btn').disabled = true;
      $('discard-btn').disabled = true;
      return;
    }
    const sum = summarizeEdits();
    summary.innerHTML = sum.lines.map((l) =>
      '<div class="line"><span>' + l[0] + '</span><b class="' + (l[1] ? '' : 'zero') + '">' + l[1] + '</b></div>').join('') +
      (sum.b.issues.length ? '<div class="notice error" style="margin-top:10px">' + sum.b.issues.map(esc).join('<br>') + '</div>' : '');
    const fname = $('filename');
    if (fname && !fname.value) fname.placeholder = defaultOutputName();

    const hasChanges = sum.b.counts.total > 0;
    const pending = $('export-pending');
    const applyBtn = $('apply-btn');
    applyBtn.disabled = !editable() || !hasChanges;
    $('discard-btn').disabled = !hasChanges;
    $('apply-top').disabled = !editable() || !hasChanges;
    if (rexReadOnly()) {
      pending.classList.remove('hidden');
      pending.className = 'notice';
      pending.innerHTML = '<b>Read-only save.</b> The server capability flags mark this save as read-only, so ' +
        '<b>Apply</b> and <b>Discard</b> are unavailable. The report, tables, checks and payload preview still work; ' +
        'editing lights up automatically when the server advertises <span class="mono">editable: true</span>.';
    } else if (S.apiMode !== 'v2' && sum.v2only > 0) {
      pending.classList.remove('hidden');
      pending.className = 'notice';
      pending.innerHTML = '<b>Legacy API:</b> ' + sum.v2only + ' staged change(s) need the v2 apply path ' +
        '(<span class="mono">/api/apply-json</span>: traits, ancillaries, buildings, population, level, castle). ' +
        'The v1 fallback can only write the ' + sum.v1Supported + ' supported change(s): gold, status, settlement owner, date, age and position.';
    } else if (!hasChanges) {
      pending.classList.remove('hidden');
      pending.className = 'notice';
      pending.textContent = 'Nothing is staged yet. Edit a treasury, a character or a settlement to compose the write.';
    } else {
      pending.classList.add('hidden');
    }
    const payload = JSON.parse(JSON.stringify(sum.b.payload));
    $('payload-preview').textContent = JSON.stringify({
      save_b64: S.fileB64
        ? '<' + fmtBytes(S.fileB64.length * 3 / 4) + ' of save bytes, base64>'
        : undefined,
      save_path: S.source.mode === 'path' ? S.source.path : undefined,
      filename: ($('filename').value || '').trim() || defaultOutputName(),
      data_dir: ($('data-dir').value || '').trim() || undefined,
      edits: payload
    }, null, 2);
    $('export-mode-note').innerHTML = rexReadOnly()
      ? 'This save is read-only per the server capability flags: <span class="mono">/api/apply-json</span> would refuse writes. ' +
        'The payload preview shows what the UI would submit once editing is enabled.'
      : (S.apiMode === 'v2'
        ? 'This desk posts the save plus this JSON to <span class="mono">/api/apply-json</span> and downloads the edited bytes' +
          (S.source.mode === 'path' ? ' (path-loaded saves are sent as <span class="mono">save_path</span>).' : '.')
        : 'The v2 API is not present yet: this desk posts to the legacy <span class="mono">/api/apply</span> endpoint and sends only the edits it can express.');
    renderConvertSection();
  }

  function normalizeConvertTargets() {
    const c = cb() || {};
    const r = S.report || {};
    const raw = (c && c.convert_targets) || r.convert_targets;
    const out = {
      known: false, note: '',
      v2: { available: true, reason: '' },
      v3: { available: true, reason: '' }
    };
    if (!raw) return out;
    out.known = true;
    const applyEntry = (target, value) => {
      if (!target || !out[target]) return;
      if (value === undefined || value === null) return;
      if (value === true) { out[target].available = true; return; }
      if (value === false) { out[target].available = false; return; }
      if (typeof value === 'string') {
        const t = value.trim();
        if (/^(yes|true|available|ok|1)$/i.test(t)) { out[target].available = true; }
        else if (/^(no|false|unavailable|refused|0)$/i.test(t)) { out[target].available = false; out[target].reason = t; }
        else { out[target].reason = t; }
        return;
      }
      if (typeof value === 'object') {
        if (value.available === false || value.enabled === false || value.allowed === false) {
          out[target].available = false;
          out[target].reason = value.reason || value.error || value.note || '';
        } else {
          out[target].reason = value.reason || value.note || '';
        }
      }
    };
    if (Array.isArray(raw)) {
      raw.forEach((entry) => {
        if (typeof entry === 'string') applyEntry(String(entry).toLowerCase().replace(/^v/, 'v'), true);
        else if (entry && typeof entry === 'object') {
          const target = String(entry.target || entry.to || entry.name || '').toLowerCase();
          applyEntry(target, entry);
        }
      });
    } else if (typeof raw === 'object') {
      const allowed = raw.allowed || raw.targets || raw.available;
      if (Array.isArray(allowed)) {
        out.v2.available = allowed.some((t) => /v?2$/i.test(String(t)));
        out.v3.available = allowed.some((t) => /v?3$/i.test(String(t)));
      }
      applyEntry('v2', raw.v2);
      applyEntry('v3', raw.v3);
      out.note = raw.note || raw.notes || '';
    }
    return out;
  }
  function renderConvertSection() {
    const v2 = $('convert-v2'), v3 = $('convert-v3');
    const note = $('convert-note'), badge = $('format-badge-export');
    if (!v2 || !v3) return;
    const fmt = S.report ? saveFormat() : '';
    if (badge) {
      badge.className = 'format-badge' + (fmt ? ' ' + fmt : '');
      badge.textContent = fmt ? fmt.toUpperCase() + ' container' : 'V?';
    }
    if (!S.report) {
      v2.disabled = true; v3.disabled = true;
      if (note) note.classList.add('hidden');
      return;
    }
    const ct = normalizeConvertTargets();
    const staged = summarizeEdits().b.counts.total > 0;
    const setButton = (btn, target) => {
      const t = ct[target];
      const same = fmt === target;
      const enabled = !!t.available && !same && !S.loading;
      btn.disabled = !enabled;
      btn.title = same ? 'The save is already in a ' + target.toUpperCase() + ' container'
        : !t.available ? (t.reason ? 'Unavailable: ' + t.reason : 'The server reports this conversion as unavailable')
          : 'Convert the loaded save to a ' + target.toUpperCase() + ' container (staged edits are not included)';
    };
    setButton(v2, 'v2');
    setButton(v3, 'v3');
    if (note) {
      const parts = [];
      if (!ct.known) {
        parts.push('The server does not advertise <span class="mono">convert_targets</span> yet; availability is reported when you convert.');
      } else {
        ['v2', 'v3'].forEach((t) => {
          if (!ct[t].available) parts.push('<b>' + t.toUpperCase() + ' unavailable</b>' + (ct[t].reason ? ': ' + esc(ct[t].reason) : '.'));
        });
        if (ct.note) parts.push(esc(String(ct.note)));
      }
      if (staged) {
        parts.push('<b>Staged edits are not part of a container conversion</b> &mdash; press Apply first if you want them in the converted save.');
      }
      if (S.source.mode === 'path' && !S.fileB64) {
        parts.push('Path-loaded save: the conversion runs on the server using <span class="mono">save_path</span>.');
      }
      if (parts.length) {
        note.classList.remove('hidden');
        note.className = 'notice' + (staged ? ' info' : '');
        note.innerHTML = parts.join(' ');
      } else {
        note.classList.add('hidden');
      }
    }
  }
  async function convertSave(target) {
    if (!S.report) return;
    const statusEl = $('convert-status');
    const setStatus = (html, cls) => {
      if (!statusEl) return;
      statusEl.className = 'apply-status ' + (cls || '');
      statusEl.innerHTML = html;
    };
    setStatus('<span class="spinner"></span>Converting to ' + target.toUpperCase() + '\u2026', 'working');
    const v2 = $('convert-v2'), v3 = $('convert-v3');
    if (v2) v2.disabled = true;
    if (v3) v3.disabled = true;
    const name = convertedName(target);
    const body = { target: target, filename: name };
    if (S.fileB64) body.save_b64 = S.fileB64;
    else if (S.source.mode === 'path') body.save_path = S.source.path;
    const dataDir = ($('data-dir').value || '').trim();
    if (dataDir) body.data_dir = dataDir;
    const overlay = (S.data.overlay || []).filter(Boolean);
    if (overlay.length) body.data_dirs = overlay.slice();
    try {
      const res = await fetch('/api/convert', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body)
      });
      if (!res.ok) {
        const ct = res.headers.get('content-type') || '';
        let msg = '';
        try { msg = await res.text(); } catch (e) { /* ignore */ }
        let json = null;
        try { json = msg ? JSON.parse(msg) : null; } catch (e) { json = null; }
        const errMsg = (json && (json.error || json.message)) ? String(json.error || json.message) : (msg || ('the server answered ' + res.status));
        const endpointMissing = ct.indexOf('json') === -1 && /not found/i.test(msg);
        if (endpointMissing) {
          // Fall back to the apply-json conversion path for uploaded saves.
          S.caps.convert = false;
          if (S.fileB64 && S.apiMode === 'v2') {
            const legacy = await fetch('/api/apply-json', {
              method: 'POST', headers: { 'Content-Type': 'application/json' },
              body: JSON.stringify({ save_b64: S.fileB64, filename: name, edits: { target: target } })
            });
            if (legacy.ok) {
              const blob = await legacy.blob();
              if (!blob.size) throw new Error('the server returned an empty save');
              downloadBlob(blob, res.headers.get('x-save-filename') || name);
              setStatus('Converted via the pending-API fallback \u2014 downloaded <b>' + esc(name) + '</b> (' + fmtBytes(blob.size) + ').', 'ok');
              notify('warn', 'Conversion endpoint pending',
                'The server does not expose <span class="mono">/api/convert</span> yet, so the desk used the ' +
                '<span class="mono">/api/apply-json</span> target conversion instead.');
              await refreshFromBytes(new Uint8Array(await blob.arrayBuffer()), name);
              setStatus('Converted \u2014 now ' + ((saveFormat() || '?').toUpperCase()) + ' container.', 'ok');
              return;
            }
            const lmsg = await legacy.text().catch(function () { return ''; });
            throw new Error(lmsg || 'both conversion paths failed');
          }
          setStatus('Conversion endpoint pending on this server.', 'err');
          notify('warn', 'Conversion endpoint pending',
            'The server does not expose <span class="mono">/api/convert</span> yet, and this save was opened by path ' +
            '(no browser copy is available for the fallback). Re-open it by upload to convert on this build.');
          return;
        }
        throw new Error(errMsg);
      }
      const ct = res.headers.get('content-type') || '';
      const warnings = headerWarnings(res);
      let blob = null;
      let returned = res.headers.get('x-save-filename') || name;
      if (ct.indexOf('json') !== -1) {
        const json = await res.json();
        const data = json && (json.save_b64 || json.data || json.save);
        if (data) blob = new Blob([base64ToBytes(data)], { type: 'application/octet-stream' });
        (Array.isArray(json && json.warnings) ? json.warnings : (json && json.notes ? [json.notes] : [])).forEach((wm) => warnings.push(String(wm)));
        if (json && json.filename) returned = String(json.filename);
        if (!blob) throw new Error('the conversion response did not contain save bytes');
      } else {
        blob = await res.blob();
      }
      if (!blob.size) throw new Error('the server returned an empty save');
      downloadBlob(blob, returned);
      setStatus('Converted \u2014 downloaded <b>' + esc(returned) + '</b> (' + fmtBytes(blob.size) + ').', 'ok');
      notify('ok', 'Container converted to ' + target.toUpperCase(),
        'Downloaded <span class="mono">' + esc(returned) + '</span> (' + fmtBytes(blob.size) + ').');
      if (warnings.length) notify('warn', 'Conversion warnings', warnings.map(esc).join('<br>'), { timeout: 0 });
      S.caps.convert = true;
      await refreshFromBytes(new Uint8Array(await blob.arrayBuffer()), returned);
      setStatus('Converted and re-read \u2014 now ' + ((saveFormat() || '?').toUpperCase()) + ' container.', 'ok');
    } catch (err) {
      const msg = err && err.message ? err.message : String(err);
      setStatus('Conversion failed: ' + esc(msg), 'err');
      notify('err', 'Conversion failed', esc(msg));
    } finally {
      renderConvertSection();
      renderShell();
    }
  }
  function headerWarnings(res) {
    const out = [];
    ['x-convert-warnings', 'x-save-warnings', 'x-warnings'].forEach((h) => {
      const v = res.headers.get(h);
      if (!v) return;
      String(v).split(/\s*(?:\||;|\n)\s*/).forEach((part) => { if (part.trim()) out.push(part.trim()); });
    });
    return out;
  }
  async function refreshFromBytes(bytes, name) {
    try {
      S.fileB64 = bytesToBase64(bytes);
      S.file = null;
      S.source = { mode: 'upload', path: '', name: name || S.source.name || 'converted.sav' };
      await loadReport();
    } catch (err) {
      notify('warn', 'Converted save could not be re-read',
        'The download succeeded but re-reading the converted bytes failed: ' + esc(err && err.message ? err.message : String(err)));
    }
  }
  function convertedName(target) {
    const base = (S.source.name || (S.file ? S.file.name : '') || 'save').replace(/\.sav$/i, '');
    return base + '-' + target + '.sav';
  }

  function defaultOutputName() {
    const name = S.source.name || (S.file ? S.file.name : '');
    const base = name.replace(/\.sav$/i, '');
    return (base || 'edited') + '-edited.sav';
  }

  // -------------------------------------------------------------- apply flow
  function setApplyStatus(text, cls) {
    const el = $('apply-status');
    if (!el) return;
    el.className = 'apply-status ' + (cls || '');
    el.innerHTML = text;
  }

  function buildV1Headers(b) {
    const h = {};
    const p = b.payload;
    if (p.turn !== undefined) h['X-Turn'] = String(p.turn);
    if (p.year !== undefined) h['X-World-Year'] = String(p.year);
    if (p.season !== undefined) h['X-World-Season'] = String(p.season);
    if (p.target) h['X-Target'] = p.target;
    if (p.factions && p.factions.length) {
      const gold = [], status = [];
      p.factions.forEach((f) => {
        if (f.gold !== undefined) gold.push(f.index + '=' + f.gold);
        if (f.status !== undefined) status.push(f.index + '=' + f.status);
      });
      if (gold.length) h['X-Treasury'] = gold.join(',');
      if (status.length) h['X-Faction-Status'] = status.join(',');
    }
    if (p.settlements && p.settlements.length) {
      const owners = [];
      p.settlements.forEach((s) => { if (s.owner !== undefined) owners.push(s.index + '=' + s.owner); });
      if (owners.length) h['X-Settlement-Owner'] = owners.join(',');
    }
    if (p.characters && p.characters.length) {
      const ages = [], positions = [];
      p.characters.forEach((c) => {
        const key = c.faction + ':' + c.index;
        if (c.age !== undefined) ages.push(key + '=' + c.age);
        if (c.sx !== undefined || c.sy !== undefined) {
          const rec = charRec(charKey(c.faction, c.index));
          const sx = c.sx !== undefined ? c.sx : (rec ? rec.ch.sx : 0);
          const sy = c.sy !== undefined ? c.sy : (rec ? rec.ch.sy : 0);
          positions.push(key + '=' + sx + ',' + sy);
        }
      });
      if (ages.length) h['X-Character-Age'] = ages.join(';');
      if (positions.length) h['X-Character-Pos'] = positions.join(';');
    }
    return h;
  }

  async function applyEdits() {
    if (!S.report) return;
    const b = buildEdits();
    if (b.counts.total === 0) {
      notify('warn', 'Nothing to write', 'No changes are staged yet. Edit a treasury, a character or a settlement first.');
      switchTab('export');
      return;
    }
    if (b.issues.length) {
      notify('err', 'Some staged values are not valid', b.issues.map(esc).join('<br>'));
      switchTab('export');
      return;
    }
    const outName = (($('filename') && $('filename').value || '').trim()) || defaultOutputName();
    setApplyStatus('<span class="spinner"></span>Sealing the chronicle\u2026', 'working');
    $('apply-btn').disabled = true;
    $('apply-top').disabled = true;
    const sum = summarizeEdits();

    try {
      if (S.apiMode === 'v2') {
        const body = { filename: outName, edits: b.payload };
        if (S.fileB64) body.save_b64 = S.fileB64;
        else if (S.source.mode === 'path') body.save_path = S.source.path;
        const dataDir = ($('data-dir').value || '').trim();
        if (dataDir) body.data_dir = dataDir;
        const overlay = (S.data.overlay || []).filter(Boolean);
        if (overlay.length) body.data_dirs = overlay.slice();
        const res = await fetch('/api/apply-json', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(body)
        });
        if (!res.ok) {
          const rawMsg = await errText(res);
          if (S.source.mode === 'path' && S.caps.savePathApply !== false && /save_b64/i.test(rawMsg) && !/save_path/i.test(rawMsg)) {
            S.caps.savePathApply = false;
            throw new Error(rawMsg + ' (this server cannot apply edits to a path-loaded save yet \u2014 upload the file instead)');
          }
          S.caps.savePathApply = S.source.mode === 'path' ? true : S.caps.savePathApply;
          throw new Error(rawMsg);
        }
        const blob = await res.blob();
        const returned = res.headers.get('x-save-filename') || outName;
        if (!blob.size) throw new Error('the server returned an empty save');
        downloadBlob(blob, returned);
        setApplyStatus('Sealed \u2014 downloaded <b>' + esc(returned) + '</b> (' + fmtBytes(blob.size) + ').', 'ok');
        notify('ok', 'The chronicle is sealed',
          'Downloaded <span class="mono">' + esc(returned) + '</span> (' + fmtBytes(blob.size) + ') with ' +
          countWords(b) + '. Keep the original save as a backup.');
      } else {
        // legacy path
        if (sum.v1Supported === 0 && sum.v2only > 0) {
          setApplyStatus('Only v2-only edits are staged; the legacy server cannot write them.', 'err');
          notify('err', 'The legacy API cannot write these edits',
            'Every staged change needs the v2 <span class="mono">/api/apply-json</span> endpoint ' +
            '(traits, ancillaries, buildings, population, level or castle). Nothing was downloaded.');
          return;
        }
        if (sum.v2only > 0) {
          notify('warn', 'Legacy API: partial write',
            sum.v2only + ' staged v2-only change(s) cannot be written by the legacy endpoint and will be omitted. ' +
            'Applying the ' + sum.v1Supported + ' supported change(s) instead.');
        }
        const headers = buildV1Headers(b);
        const rawBody = S.file ? S.file : (S.fileB64 ? base64ToBytes(S.fileB64) : null);
        if (!rawBody) {
          setApplyStatus('This save was opened by path; the legacy API needs the raw file.', 'err');
          notify('err', 'Cannot write this save with the legacy API',
            'The old v1 endpoint needs the raw save bytes; this save was opened by path. Upload the file or use the v2 API.');
          return;
        }
        const res = await fetch('/api/apply', { method: 'POST', headers: headers, body: rawBody });
        if (!res.ok) throw new Error(await errText(res));
        const blob = await res.blob();
        if (!blob.size) throw new Error('the server returned an empty save');
        downloadBlob(blob, outName);
        setApplyStatus('Sealed \u2014 downloaded <b>' + esc(outName) + '</b> (' + fmtBytes(blob.size) + ').', 'ok');
        notify('ok', 'The chronicle is sealed (legacy API)',
          'Downloaded <span class="mono">' + esc(outName) + '</span> (' + fmtBytes(blob.size) + ') with ' +
          sum.v1Supported + ' supported edit(s)' + (sum.v2only ? '; ' + sum.v2only + ' v2-only edit(s) were omitted' : '') + '.');
      }
    } catch (err) {
      // Expected path: the server refuses an edit (400 + {"error"}); show it.
      const msg = err && err.message ? err.message : String(err);
      setApplyStatus('Failed: ' + esc(msg), 'err');
      notify('err', 'The write failed', esc(msg));
    } finally {
      $('apply-btn').disabled = false;
      $('apply-top').disabled = false;
      renderExport();
    }
  }

  function countWords(b) {
    const n = b.counts.total;
    return n + ' staged change' + (n === 1 ? '' : 's');
  }

  // ------------------------------------------------------------------ render
  function renderOverview() {
    const stats = $('ov-stats');
    if (!stats) return;
    const c = cb();
    if (!S.report) {
      stats.innerHTML = ['Turn', 'Year', 'Season', 'Factions', 'Settlements', 'Characters', 'Armies', 'Agents']
        .map((l) => '<div class="stat"><span class="label">' + l + '</span><span class="value">&mdash;</span></div>').join('');
      $('meta').innerHTML = '<dt>Chronicle</dt><dd class="dim">No save loaded</dd>';
      $('integrity').innerHTML = '<div class="int-card"><h5>Awaiting a chronicle</h5><p>Load a <span class="mono">.sav</span> file to read its container and campaign state.</p></div>';
      $('campaign-notice').classList.add('hidden');
      return;
    }
    const checksErrors = S.checks.items.filter((i) => i.severity === 'error').length;
    const checksWarn = S.checks.items.filter((i) => i.severity === 'warning').length;
    const agents = agentRowsSafeCount();
    const checksum = c.checksum || {};
    const statsData = [
      ['Turn', c.turn_number ? c.turn_number.value : '&mdash;', c.turn_number && c.turn_number.value !== undefined ? 'of the chronicle' : ''],
      ['Year', c.year ? esc(formatYear(c.year.value)) : '&mdash;', c.turns_per_year ? c.turns_per_year + ' turns / year' : ''],
      ['Season', c.season ? (c.season.name ? titleCase(c.season.name) : seasonName(c.season.value)) : '&mdash;', ''],
      ['Factions', factions().length, ''],
      ['Settlements', settlements().length, ''],
      ['Characters', S.dv ? S.dv.chars.length : 0, ''],
      ['Armies', S.dv ? S.dv.armies.length : 0, ''],
      ['Agents', agents === null ? '&mdash;' : agents, agents === null ? 'v2 pending' : ''],
      ['Consistency', checksErrors + ' errors', checksWarn + ' warnings']
    ];
    stats.innerHTML = statsData.map((d) =>
      '<div class="stat"><span class="label">' + d[0] + '</span><span class="value' + (String(d[1]).length > 6 ? ' small' : '') + '">' + d[1] +
      '</span>' + (d[2] ? '<span class="foot">' + esc(d[2]) + '</span>' : '') + '</div>').join('');

    // meta
    const r = S.report;
    const rexMeta = c.rex || {};
    const wrStart = numOr(r.world_start, numOr(rexMeta.world_start, NaN));
    const wrEnd = (numOr(r.world_end, 0) > numOr(r.world_start, -1)) ? r.world_end : numOr(rexMeta.world_end, NaN);
    const metaRows = [
      ['File', '<span class="file">' + esc(S.source.name || (S.file ? S.file.name : '') || r.file || '') + '</span>' +
        (S.source.mode === 'path' ? '<span class="sub">' + esc(S.source.path) + '</span>' : '')],
      ['Size', fmtBytes(r.file_size !== undefined ? r.file_size : (S.file ? S.file.size : 0))],
      ['Engine', esc((r.engine || c.engine || 'unknown')) + (r.version ? ' &middot; save ' + esc(r.version) : '')],
      ['Container', (function () {
        const fmt = saveFormat();
        return fmt ? '<span class="format-badge ' + fmt + '">' + fmt.toUpperCase() + '</span>' : '&mdash;';
      })()],
      ['World version', esc(r.world_version !== undefined ? r.world_version : (c.world_version !== undefined ? c.world_version : '\u2014'))],
      ['Edition', (function () {
        let text = esc(r.edition || '\u2014');
        if (r.edition_known === false) {
          text += ' <span class="dim">(class-version set not registered';
          if (r.edition_nearest) {
            text += '; nearest ' + esc(r.edition_nearest);
            if (Array.isArray(r.edition_differences) && r.edition_differences.length) {
              text += ': ' + esc(r.edition_differences.join(', '));
            }
          }
          text += ')</span>';
        }
        return text;
      })()],
      ['World range', (Number.isFinite(wrStart) && Number.isFinite(wrEnd) && wrEnd > wrStart)
        ? (fmtInt(wrStart) + ' &hellip; ' + fmtInt(wrEnd) + ' <span class="dim">(' + fmtBytes(wrEnd - wrStart) + ')</span>')
        : (Number.isFinite(wrStart) ? fmtInt(wrStart) + ' <span class="dim">(payload not parsed for this engine)</span>' : '&mdash;')],
      ['Wrapper', (r.wrapper_size !== undefined) ? (fmtInt(r.wrapper_size) + ' bytes, header v' + esc(r.wrapper_version)) : '&mdash;'],
      ['Campaign parse', c.supported === false ? '<span class="badge" style="color:#8c2c22">unsupported</span>' : '<span class="badge" style="color:#3d5a31">supported</span>'],
      ['Load check', (function () {
        const lc = c.load_check;
        if (!lc) return '&mdash;';
        const parts = [lc.validate_data ? 'data hashing required (not evaluated in Phase 1)' : 'data hashing disabled'];
        parts.push('validate_data=' + (lc.validate_data ? '1' : '0'));
        parts.push('validated_savegame=' + (lc.validated_savegame ? '1' : '0'));
        parts.push('validated_data=' + (lc.validated_data ? '1' : '0'));
        return esc(parts.join('; '));
      })()],
      ['Integrity markers', c.marker_scan_count !== undefined ? fmtInt(c.marker_scan_count) : '&mdash;']
    ];
    $('meta').innerHTML = metaRows.map((row) => '<dt>' + row[0] + '</dt><dd>' + row[1] + '</dd>').join('');

    // date form
    setDateInputs(c);
    const notice = $('campaign-notice');
    if (c.supported === false) {
      notice.classList.remove('hidden');
      notice.className = 'notice error';
      notice.textContent = 'Campaign-state editing is unavailable: ' + (c.reason || 'the offline parser does not understand this payload.');
      $('apply-top').disabled = true;
    } else if (rexReadOnly()) {
      const roCap = editCapability();
      notice.classList.remove('hidden');
      notice.className = 'notice';
      notice.innerHTML = '<b>Read-only save.</b> The server capability flags report ' +
        '<span class="mono">read_only: true</span> for this ' + esc(engineLabel()) +
        ' save, so every editor is disabled and <b>Apply</b> is unavailable; values are shown as recorded in the save.' +
        (roCap.notes ? ' <span class="dim">Server note: ' + esc(withPeriod(roCap.notes)) + '</span>' : '');
      $('apply-top').disabled = true;
    } else if (editCapability().partial) {
      const cap = editCapability();
      notice.classList.remove('hidden');
      notice.className = 'notice info';
      notice.innerHTML = '<b>Partial edit support.</b> The server advertises <span class="mono">edit_scope: ' +
        esc(cap.scope || 'partial') + '</span> for this save' +
        (cap.notes ? ' &mdash; ' + esc(withPeriod(cap.notes)) : '') +
        ' Unsupported edits are refused with a clear server error when you apply.';
    } else {
      notice.classList.add('hidden');
    }

    // integrity
    const int = [];
    const rex = c.rex || null;
    if (checksum && checksum.present === false) {
      int.push('<div class="int-card"><h5>World checksum</h5><p class="dim">This engine does not store a single world checksum.</p>' +
        (rex ? '<p>REX validates its payload with integrity markers instead: <b>' + fmtInt(c.marker_checks) +
          '</b> checked, <b>' + fmtInt(c.marker_failures) + '</b> failures.</p>' : '') + '</div>');
    } else if (checksum && checksum.verified !== undefined) {
      int.push('<div class="int-card"><h5>World checksum ' +
        (checksum.verified ? '<span class="badge" style="color:#3d5a31">verified</span>' : '<span class="badge" style="color:#8c2c22">mismatch</span>') +
        '</h5><p>Stored <span class="mono">' + esc(checksum.stored) + '</span> &middot; computed <span class="mono">' + esc(checksum.computed) + '</span></p>' +
        '<p class="mono">covered ' + fmtInt(checksum.covered_start) + ' &hellip; offset ' + fmtInt(checksum.offset || checksum.checksum_offset) + ' &middot; seed ' + esc(checksum.seed) + '</p></div>');
    }
    if (c.data_checksum && c.data_checksum.present !== false) {
      int.push('<div class="int-card"><h5>Data checksum</h5><p>Stored <span class="mono">' + esc(c.data_checksum.stored) + '</span> at offset <span class="mono">' + fmtInt(c.data_checksum.offset) + '</span></p><p>' +
        (c.data_checksum.simple ? 'Simple mode (rand1 + rand2 + turn).' : 'Rolling validation-data checksum.') + '</p></div>');
    }
    int.push('<div class="int-card"><h5>Integrity markers</h5><p><span class="mono">' + fmtInt(c.marker_scan_count !== undefined ? c.marker_scan_count : c.marker_checks) + '</span> markers found by whole-payload scan' +
      (rex ? ' &middot; <span class="mono">' + fmtInt(c.marker_failures) + '</span> failures' : '') +
      (c.sections ? ' &middot; ' + c.sections.length + ' layout sections' : '') + '</p><p>' +
      (rex ? 'REX markers store only their own start offset; a failure count of 0 means every marker validated.'
        : 'Ownership transfers rebase every marker after the insertion point; the count staying stable is the editor&rsquo;s global self-check.') + '</p></div>');
    if (rex) {
      const sb = rex.settlements_block || {}, mg = rex.managers || {}, wm = rex.world_map || {};
      int.push('<div class="int-card"><h5>REX world evidence</h5><p>Magic <span class="mono">' + esc(rex.file_magic) +
        '</span> &middot; world bytes ' + fmtInt(rex.world_start) + '&ndash;' + fmtInt(rex.world_end) +
        ' &middot; marker bias ' + esc(rex.marker_bias) + '</p><p>REGIONS ' + fmtInt(wm.regions) +
        ' &middot; settlements ' + fmtInt(sb.count) + ' &middot; ports ' + fmtInt(sb.ports) +
        ' &middot; forts ' + fmtInt(sb.forts) + ' &middot; mercenary pools ' + fmtInt(sb.mercenary_pools) + '</p>' +
        '<p>Events ' + fmtInt(mg.events) + ' &middot; resources ' + fmtInt(mg.resources) + ' &middot; roads ' + fmtInt(mg.roads) +
        ' &middot; diplomacy ' + fmtInt(mg.diplomacy_factions) + '</p></div>');
      int.push('<div class="int-card"><h5>REX campaign evidence</h5><p>Players: ' + fmtInt(rex.num_human_players) +
        ' human &middot; turn faction ' + esc(rex.turn_faction_index) + ' &middot; strat ticks ' + fmtInt(rex.strat_tick_count) + '</p>' +
        '<p class="mono">' + esc(rex.file_name || '') + '</p>' +
        '<p>Night battles ' + (rex.night_battles_enabled ? 'on' : 'off') + ' &middot; brigand rate ' + esc(rex.brigand_spawn_rate) +
        ' &middot; pirate rate ' + esc(rex.pirate_spawn_rate) + '</p></div>');
      const tr = c.trailer || null;
      if (tr && tr.tables) {
        int.push('<div class="int-card"><h5>REX trailer tables</h5><p>unit ' + fmtInt(tr.tables.unit) + ' &middot; army ' + fmtInt(tr.tables.army) +
          ' &middot; building ' + fmtInt(tr.tables.building) + ' &middot; character ' + fmtInt(tr.tables.character) +
          ' &middot; settlement ' + fmtInt(tr.tables.settlement) + '</p><p>Trailer ' + fmtBytes(tr.body_bytes) +
          (tr.script_block ? ' &middot; script v' + esc(tr.script_block.version) : '') + '</p></div>');
      }
    }
    const cap = editCapability();
    int.push('<div class="int-card"><h5>Editable surface' +
      (cap.partial ? ' <span class="badge pending">partial</span>' : '') + '</h5><p>' +
      (c.supported === false ? 'Read-only for this save.' : editableSummary()) +
      (cap.partial ? '</p><p>Server edit scope: <b>' + esc(cap.scope || 'partial') + '</b>' +
        (cap.notes ? ' &mdash; ' + esc(cap.notes) : '') : '') + '</p></div>');
    const df = S.features.dataFiles || {};
    const dfOrder = [['traits', 'Traits'], ['ancillaries', 'Ancillaries'], ['buildings', 'Buildings'], ['units', 'Units']];
    if (dfOrder.some((k) => df[k[0]] !== undefined) && !rex) {
      int.push('<div class="int-card"><h5>Data files</h5><p>' + dfOrder.map((k) =>
        '<span style="color:' + (df[k[0]] ? '#3d5a31' : '#8a7a5f') + '">' + k[1] + ' ' + (df[k[0]] ? '&#10003;' : '&#10007;') + '</span>'
      ).join(' &middot; ') + '</p><p>Name tables resolved from the optional game data directory.</p></div>');
    }
    $('integrity').innerHTML = int.join('');

    // warnings
    const warnings = (c.warnings || []).concat(S.report.warnings || []);
    const wp = $('warnings-panel');
    if (warnings.length) {
      wp.classList.remove('hidden');
      $('warnings-list').innerHTML = uniq(warnings).map((w) => '<li>' + esc(w) + '</li>').join('');
    } else {
      wp.classList.add('hidden');
    }
  }

  function editableSummary() {
    if (rexReadOnly()) {
      const cap = editCapability();
      return 'Read-only: the server capability flags report this save as not editable' +
        (cap.notes ? ' (' + withPeriod(cap.notes) + ')' : '') +
        '. Reading, sorting, consistency checks and the JSON report all work; editors stay disabled until the flags change.';
    }
    if (cb().engine === 'rex') {
      return 'REX fixed-width edits: treasury, faction status, turn / year / season, character age / position, ' +
        'existing trait points, unit counts (by slot or name), settlement population / level and building ' +
        'levels / add. Some structural edits are refused by the server (for example owner transfer with a seated ' +
        'governor, castle flags, unsupported removals); the server\u2019s error is shown in the write banner.';
    }
    const bits = ['treasury', 'status', 'settlement owner', 'turn / year / season', 'character age', 'character position'];
    if (S.features.population) bits.push('population');
    if (S.features.traits) bits.push('traits');
    if (S.features.ancillaries) bits.push('ancillaries');
    if (S.features.buildings) bits.push('buildings');
    if (S.features.kinds) bits.push('kind classification');
    if (S.features.serverChecks) bits.push('server consistency checks');
    return bits.join(' &middot; ');
  }
  function agentRowsSafeCount() {
    try { return agentRows().length; } catch (e) { return 0; }
  }

  function setDateInputs(c) {
    const turn = $('turn'), year = $('world-year'), season = $('world-season');
    const ro = !editable();
    if (c.turn_number) { turn.disabled = ro; turn.value = S.edits.turn !== undefined ? S.edits.turn : c.turn_number.value; } else { turn.disabled = true; turn.value = ''; }
    if (c.year) {
      year.disabled = ro;
      year.step = seasonIsRex() ? '1' : '0.5';
      year.value = S.edits.year !== undefined ? S.edits.year : c.year.value;
    } else { year.disabled = true; year.value = ''; }
    const note = $('year-note');
    if (note) {
      const raw = c.year ? c.year.value : undefined;
      const n = numOr(raw, NaN);
      note.textContent = (Number.isFinite(n) && n < 0) ? '= ' + formatYear(n) + ' (stored as ' + n + ')' : '';
    }
    if (c.season) {
      // Rebuild the option list so REX (winter-first) and M2EX (summer-first)
      // season codes are labelled correctly.
      const labels = seasonLabels();
      const wanted = String(S.edits.season !== undefined ? S.edits.season : c.season.value);
      season.innerHTML = labels.map((n, i) => '<option value="' + i + '">' + esc(n) + '</option>').join('');
      if (!$$('option', season).some((o) => o.value === wanted)) {
        const o = document.createElement('option');
        o.value = wanted; o.textContent = 'season ' + wanted;
        season.appendChild(o);
      }
      season.disabled = ro;
      season.value = wanted;
    } else { season.disabled = true; }
    markDateDirty(turn, 'turn');
    markDateDirty(year, 'year');
    markInput(season, c.season && S.edits.season !== undefined && String(S.edits.season) !== String(c.season.value));
    const tpy = $('turns-per-year');
    if (tpy) {
      tpy.disabled = !editable();
      tpy.value = S.edits.turns_per_year !== undefined ? S.edits.turns_per_year
        : (c.turns_per_year !== undefined ? c.turns_per_year : '');
      markInput(tpy, c.turns_per_year !== undefined && S.edits.turns_per_year !== undefined &&
        String(S.edits.turns_per_year) !== String(c.turns_per_year));
    }
  }

  function renderShell() {
    const tabbar = $('tabbar');
    if (tabbar) tabbar.classList.toggle('hidden', !S.report);
    setApiBadge(S.apiMode === 'unknown' ? 'unknown' : S.apiMode === 'error' ? 'error' : 'ready');
    setFormatBadge();
    const hasSource = !!S.file || !!S.fileB64 || (S.source.mode === 'path' && !!S.source.path);
    const name = S.source.name || (S.file ? S.file.name : '');
    if (hasSource && name) {
      const chip = $('file-chip');
      chip.classList.remove('hidden');
      const size = S.report && S.report.file_size !== undefined ? S.report.file_size : (S.file ? S.file.size : 0);
      chip.innerHTML = '<b>' + esc(name) + '</b> &middot; ' + fmtBytes(size) +
        (S.source.mode === 'path' ? ' &middot; local path' : '');
      chip.title = S.source.mode === 'path' ? S.source.path : '';
    }
    const rep = $('reparse');
    if (rep) rep.disabled = !hasSource || S.loading;
    const top = $('apply-top');
    if (top) {
      const sum = S.report ? summarizeEdits() : null;
      top.disabled = !editable() || !sum || sum.b.counts.total === 0;
    }
  }

  function updateDataDirHint() {
    const hint = $('datadir-hint');
    if (!hint) return;
    if (!S.report || S.apiMode !== 'v2') { hint.classList.add('hidden'); return; }
    const df = S.features.dataFiles || {};
    const f = S.features;
    const detected = (S.data.detected || []).length;
    const overlay = (S.data.overlay || []).length;
    const order = [['traits', 'traits', f.traits], ['ancillaries', 'ancillaries', f.ancillaries],
      ['buildings', 'building ids/levels', f.buildings], ['units', 'unit ids/names', f.unitDetails],
      ['factions', 'faction names', df.factions !== undefined]];
    const resolved = order.filter((k) => df[k[0]] === true).map((k) => k[1]);
    const unresolved = order.filter((k) => df[k[0]] !== true && k[2]).map((k) => k[1]);
    if (!unresolved.length && (resolved.length || detected || overlay)) {
      hint.innerHTML = '&#10003; Name tables resolved' +
        (detected ? ' from ' + detected + ' auto-detected folder' + (detected === 1 ? '' : 's') : '') +
        (overlay ? ' (overlay applied)' : '') + ': ' + resolved.join(', ') + '.';
      hint.classList.remove('hidden');
      return;
    }
    if (resolved.length) {
      hint.innerHTML = '&#10003; Resolved: ' + resolved.join(', ') + '.' +
        (unresolved.length ? ' Unresolved: ' + unresolved.join(', ') + '.' : '');
      hint.classList.remove('hidden');
      return;
    }
    if (cb().engine === 'rex') {
      hint.innerHTML = 'REX parser: values are shown as recorded in the save (trait points, building/unit names). ' +
        'Point the desk at a game data folder above (or open the save by path so it auto-detects) to resolve database names.';
      hint.classList.remove('hidden');
      return;
    }
    hint.innerHTML = '<b>Name tables unresolved.</b> Enter the game <span class="mono">data</span> directory above ' +
      '(e.g. <span class="mono">&hellip;\\Medieval II Total War\\data</span>) and press <b>Re-read chronicle</b> to resolve ' +
      unresolved.join(', ') + '.';
    hint.classList.remove('hidden');
  }

  function renderAll() {
    renderShell();
    renderOverview();
    renderFactions();
    renderSettlements();
    renderCharacters();
    renderArmies();
    renderForeign();
    renderAgents();
    renderChecksPanel();
    renderDiplomacy();
    renderMessages();
    renderScript();
    renderArmyWrit();
    renderExport();
    updateTabAlert();
    renderDataPanel();
    updateDataDirHint();
    setFormatBadge();
  }

  const TABLE_RENDER = {
    factions: renderFactions,
    settlements: renderSettlements,
    characters: renderCharacters,
    armies: renderArmies,
    foreign: renderForeign,
    agents: renderAgents,
    checks: renderChecksPanel,
    messages: renderMessages,
    traits: function () { const rec = charRec(S.sel.char); if (rec && S.features.traits) renderTraitTable(rec); },
    ancillaries: function () { const rec = charRec(S.sel.char); if (rec && S.features.ancillaries) renderAncillaryTable(rec); },
    buildings: function () { const rec = settleRec(S.sel.settle); if (rec && S.features.buildings) renderSettleDetail(); }
  };

  function switchTab(name) {
    if (!name) return;
    S.tab = name;
    $$('.tab', $('tabbar') || document).forEach((t) => t.classList.toggle('active', t.dataset.tab === name));
    $$('.tab-page').forEach((p) => p.classList.toggle('active', p.id === 'page-' + name));
    const render = {
      overview: renderOverview, factions: renderFactions, settlements: renderSettlements,
      characters: renderCharacters, armies: renderArmies, foreign: renderForeign, agents: renderAgents,
      checks: renderChecksPanel, diplomacy: renderDiplomacy, messages: renderMessages, script: renderScript,
      export: renderExport
    }[name];
    if (S.report && render) render();
    if (name === 'export') renderExport();
  }

  // ------------------------------------------------------------------ events
  function selectEntity(spec) {
    if (!spec) return;
    const parts = String(spec).split(':');
    if (parts[0] === 'char' && parts.length >= 3) {
      const key = parts[1] + ':' + parts[2];
      if (!charRec(key)) return;
      S.sel.char = key;
      switchTab('characters');
    } else if (parts[0] === 'settle' && parts.length >= 2) {
      const idx = intOr(parts[1], -1);
      if (!settleRec(idx)) return;
      S.sel.settle = idx;
      switchTab('settlements');
    } else if (parts[0] === 'army' && parts.length >= 3) {
      const fi = intOr(parts[1], -1), ai = intOr(parts[2], -1);
      const rec = S.dv ? S.dv.armies.find((a) => a.fi === fi && intOr(a.a.index, -1) === ai) : null;
      if (rec && cb().engine === 'rex') {
        S.sel.army = armyKeyOf(fi, ai);
        switchTab('armies');
        renderArmyWrit();
        return;
      }
      if (rec && rec.a.general !== undefined) {
        const gen = S.dv.charByPointer[rec.a.general];
        if (gen) { S.sel.char = gen.key; switchTab('characters'); return; }
      }
      switchTab('armies');
    } else if (parts[0] === 'faction') {
      switchTab('factions');
    }
  }

  document.addEventListener('click', (e) => {
    const act = e.target.closest('[data-act]');
    if (act) {
      const a = act.dataset.act;
      if (a === 'reveal-check') {
        const row = intOr(act.dataset.row, -1);
        if (S.checks.items[row]) revealCheck(S.checks.items[row]);
        return;
      }
      if (a === 'open-char') { selectEntity('char:' + act.dataset.key); return; }
      if (a === 'use-data-dir') { useDetectedDir(intOr(act.dataset.row, -1)); return; }
      const row = intOr(act.dataset.row, -1);
      const rec = charRec(S.sel.char);
      const srec = settleRec(S.sel.settle);
      if (a.indexOf('trait-') === 0 && rec && S.features.traits) {
        const rows = traitRowsFor(rec.key, rec.ch);
        const r = rows[row];
        if (!r) return;
        if (a === 'trait-remove') r.removed = true;
        if (a === 'trait-restore') r.removed = false;
        afterDetailEdit();
        return;
      }
      if (a.indexOf('ancillary-') === 0 && rec && S.features.ancillaries) {
        const rows = ancillaryRowsFor(rec.key, rec.ch);
        const r = rows[row];
        if (!r) return;
        if (a === 'ancillary-remove') r.removed = true;
        if (a === 'ancillary-restore') r.removed = false;
        afterDetailEdit();
        return;
      }
      if (a === 'open-army') {
        S.sel.army = act.dataset.key;
        renderArmies();
        return;
      }
      if (a.indexOf('unit-') === 0) {
        const arec = selectedArmyRec();
        if (!arec) return;
        const rows = unitRowsFor(arec);
        const r = rows[row];
        if (!r) return;
        if (a === 'unit-remove') r.removed = true;
        if (a === 'unit-restore') r.removed = false;
        afterArmyEdit();
        return;
      }
      if (a.indexOf('building-') === 0 && srec && S.features.buildings) {
        const rows = buildingRowsFor(srec.index, srec);
        const r = rows[row];
        if (!r) return;
        if (a === 'building-remove') r.removed = true;
        if (a === 'building-restore') r.removed = false;
        afterDetailEdit();
        return;
      }
      return;
    }
    const tabBtn = e.target.closest('.tab[data-tab]');
    if (tabBtn) { switchTab(tabBtn.dataset.tab); return; }
    const tr = e.target.closest('tr[data-select]');
    if (tr && !e.target.closest('input,select,button,label,a')) {
      selectEntity(tr.dataset.select);
    }
  });

  // Problems: double-clicking a finding reveals the same target as its button.
  document.addEventListener('dblclick', (e) => {
    const tr = e.target.closest('tr[data-check-row]');
    if (!tr || e.target.closest('button,input,select,label,a')) return;
    const row = intOr(tr.dataset.checkRow, -1);
    if (S.checks.items[row]) revealCheck(S.checks.items[row]);
  });

  function afterDetailEdit() {
    touchExport();
    const rec = charRec(S.sel.char);
    const srec = settleRec(S.sel.settle);
    if (rec) {
      renderCharDetail();
      renderCharacters();
      if (S.flags) { /* no-op */ }
      syncRowDirty('char', rec.key);
    }
    if (srec) {
      renderSettleDetail();
      renderSettlements();
    }
    renderShell();
  }

  // --- edits from the big tables (event delegation)
  document.addEventListener('input', (e) => {
    const t = e.target;
    const bind = t.dataset ? t.dataset.bind : null;
    if (!bind) return;
    if (bind === 'f-gold') {
      const fi = intOr(t.dataset.idx, -1);
      const f = factionByIndex(fi);
      if (!f) return;
      factionEdit(fi).gold = t.value;
      markInput(t, t.value !== '' && String(t.value) !== String(f.treasury.value));
      syncRowDirty('faction', fi);
    } else if (bind === 's-pop') {
      const idx = intOr(t.dataset.idx, -1);
      const s = settleRec(idx);
      if (!s) return;
      settlementEdit(idx).population = t.value;
      markInput(t, t.value !== '' && String(t.value) !== String(popValue(s)));
      syncRowDirty('settle', idx);
    } else if (bind === 'c-age' || bind === 'c-sx' || bind === 'c-sy') {
      const key = t.dataset.key;
      const rec = charRec(key);
      if (!rec) return;
      const field = bind === 'c-age' ? 'age' : bind === 'c-sx' ? 'sx' : 'sy';
      characterEdit(key)[field] = t.value;
      const orig = field === 'age' ? ageValue(rec.ch) : field === 'sx' ? rec.ch.sx : rec.ch.sy;
      markInput(t, t.value !== '' && String(t.value) !== String(orig));
      syncRowDirty('char', key);
    } else if (bind === 't-level' || bind === 't-id' || bind === 't-points' || bind === 'b-level' || bind === 'b-id' || bind === 'a-id' ||
      bind === 'u-count' || bind === 'u-name') {
      detailRowInput(bind, t);
    }
    touchExport();
  });

  document.addEventListener('change', (e) => {
    const t = e.target;
    const bind = t.dataset ? t.dataset.bind : null;
    const staticId = t.id;
    if (staticId === 'se-owner') {
      const s = settleRec(S.sel.settle);
      if (!s) return;
      settlementEdit(s.index).owner = intOr(t.value, -1);
      markInput(t, String(t.value) !== String(s.owner_faction));
      syncRowDirty('settle', s.index);
      renderSettlements();
      touchExport();
      return;
    }
    if (staticId === 'se-castle') {
      const s = settleRec(S.sel.settle);
      if (!s) return;
      settlementEdit(s.index).castle = !!t.checked;
      markInput(t, !!t.checked !== !!s.castle);
      renderSettlements();
      touchExport();
      return;
    }
    if (staticId === 'target') {
      S.edits.target = t.value || 'keep';
      touchExport();
      renderExport();
      return;
    }
    if (staticId === 'world-season') {
      S.edits.season = t.value;
      markDateDirty(t, 'season');
      touchExport();
      return;
    }
    if (bind === 'f-status') {
      const fi = intOr(t.dataset.idx, -1);
      const f = factionByIndex(fi);
      if (!f) return;
      factionEdit(fi).status = t.value;
      markInput(t, String(t.value) !== String(f.status.value));
      syncRowDirty('faction', fi);
      touchExport();
    }
  });


  function detailRowInput(bind, t) {
    const row = intOr(t.dataset.row, -1);
    const rec = charRec(S.sel.char);
    const srec = settleRec(S.sel.settle);
    if (bind === 't-level' || bind === 't-id' || bind === 't-points') {
      if (!rec) return;
      const rows = traitRowsFor(rec.key, rec.ch);
      const r = rows[row];
      if (!r) return;
      if (bind === 't-level') r.level = t.value;
      else if (bind === 't-points') r.points = t.value;
      else r.id = t.value;
      touchExport();
    } else if (bind === 'b-level' || bind === 'b-id') {
      if (!srec) return;
      const rows = buildingRowsFor(srec.index, srec);
      const r = rows[row];
      if (!r) return;
      if (bind === 'b-level') r.level = t.value; else r.id = t.value;
      touchExport();
    } else if (bind === 'a-id') {
      if (!rec) return;
      const rows = ancillaryRowsFor(rec.key, rec.ch);
      const r = rows[row];
      if (!r) return;
      r.id = t.value;
      touchExport();
    } else if (bind === 'u-count' || bind === 'u-name') {
      const arec = selectedArmyRec();
      if (!arec) return;
      const rows = unitRowsFor(arec);
      const r = rows[row];
      if (!r) return;
      if (bind === 'u-count') r.count = t.value; else r.name = t.value;
      touchExport();
    }
  }

  function wireDetailForms() {
    const map = { 'ce-age': 'age', 'ce-sx': 'sx', 'ce-sy': 'sy' };
    Object.keys(map).forEach((id) => {
      const el = $(id);
      if (!el) return;
      el.addEventListener('input', () => {
        const rec = charRec(S.sel.char);
        if (!rec) return;
        const field = map[id];
        characterEdit(rec.key)[field] = el.value;
        const orig = field === 'age' ? ageValue(rec.ch) : field === 'sx' ? rec.ch.sx : rec.ch.sy;
        markInput(el, el.value !== '' && String(el.value) !== String(orig));
        syncRowDirty('char', rec.key);
        touchExport();
      });
    });
    const popEl = $('se-population');
    if (popEl) popEl.addEventListener('input', () => {
      const s = settleRec(S.sel.settle);
      if (!s) return;
      settlementEdit(s.index).population = popEl.value;
      markInput(popEl, popEl.value !== '' && String(popEl.value) !== String(popValue(s)));
      syncRowDirty('settle', s.index);
      touchExport();
    });
    const lvlEl = $('se-level');
    if (lvlEl) lvlEl.addEventListener('input', () => {
      const s = settleRec(S.sel.settle);
      if (!s) return;
      settlementEdit(s.index).level = lvlEl.value;
      markInput(lvlEl, lvlEl.value !== '' && String(lvlEl.value) !== String(s.level));
      syncRowDirty('settle', s.index);
      touchExport();
    });

    const cp = $('char-picker');
    if (cp) cp.addEventListener('change', () => {
      S.sel.char = cp.value;
      renderCharDetail();
      renderCharacters();
    });
    const sp = $('settle-picker');
    if (sp) sp.addEventListener('change', () => {
      S.sel.settle = intOr(sp.value, -1);
      renderSettleDetail();
      renderSettlements();
    });

    const addTrait = $('trait-add-submit');
    if (addTrait) addTrait.addEventListener('click', () => addTraitRow());
    const addAnc = $('ancillary-add-submit');
    if (addAnc) addAnc.addEventListener('click', () => addAncillaryRow());
    const addBld = $('building-add-submit');
    if (addBld) addBld.addEventListener('click', () => addBuildingRow());
    const addUnit = $('unit-add-submit');
    if (addUnit) addUnit.addEventListener('click', () => addUnitRow());
    ['unit-add-name', 'unit-add-count'].forEach((id) => {
      const el = $(id);
      if (el) el.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') addUnitRow(); });
    });
    const traitBtn = $('trait-add-btn');
    if (traitBtn) traitBtn.addEventListener('click', () => { const el = $('trait-add-id'); if (el) el.focus(); });
    const ancBtn = $('ancillary-add-btn');
    if (ancBtn) ancBtn.addEventListener('click', () => { const el = $('ancillary-add-id'); if (el) el.focus(); });
    const bldBtn = $('building-add-btn');
    if (bldBtn) bldBtn.addEventListener('click', () => { const el = $('building-add-id'); if (el) el.focus(); });
    ['trait-add-id', 'trait-add-level'].forEach((id) => {
      const el = $(id);
      if (el) el.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') addTraitRow(); });
    });
    ['ancillary-add-id'].forEach((id) => {
      const el = $(id);
      if (el) el.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') addAncillaryRow(); });
    });
    ['building-add-id', 'building-add-level'].forEach((id) => {
      const el = $(id);
      if (el) el.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') addBuildingRow(); });
    });

    const dateIds = { turn: $('turn'), 'world-year': $('world-year') };
    if (dateIds.turn) dateIds.turn.addEventListener('input', () => {
      S.edits.turn = dateIds.turn.value;
      markDateDirty(dateIds.turn, 'turn');
      touchExport();
    });
    if (dateIds['world-year']) dateIds['world-year'].addEventListener('input', () => {
      S.edits.year = dateIds['world-year'].value;
      markDateDirty(dateIds['world-year'], 'year');
      touchExport();
    });

    const checkBtn = $('check-btn');
    if (checkBtn) checkBtn.addEventListener('click', () => { runChecks(false); });
    const notesToggle = $('check-show-notes');
    if (notesToggle) notesToggle.addEventListener('change', () => renderChecksPanel());
    const applyBtn = $('apply-btn');
    if (applyBtn) applyBtn.addEventListener('click', applyEdits);
    const applyTop = $('apply-top');
    if (applyTop) applyTop.addEventListener('click', applyEdits);
    const discard = $('discard-btn');
    if (discard) discard.addEventListener('click', () => {
      S.edits = emptyEdits();
      S.exportDirty = true;
      renderAll();
      notify('info', 'Staged edits discarded', 'Every input returned to the values read from the save.');
    });
    const fname = $('filename');
    if (fname) fname.addEventListener('input', () => { if (S.tab === 'export') renderExport(); });
    const reparse = $('reparse');
    if (reparse) reparse.addEventListener('click', () => {
      if (!S.file && !S.fileB64 && !(S.source.mode === 'path' && S.source.path)) return;
      loadReport();
    });
    const openPath = $('open-path');
    if (openPath) openPath.addEventListener('click', openByPath);
    const savePathInput = $('save-path');
    if (savePathInput) savePathInput.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') openByPath(); });
    const detectBtn = $('detect-data');
    if (detectBtn) detectBtn.addEventListener('click', detectDataFolders);
    const convertV2 = $('convert-v2');
    if (convertV2) convertV2.addEventListener('click', () => convertSave('v2'));
    const convertV3 = $('convert-v3');
    if (convertV3) convertV3.addEventListener('click', () => convertSave('v3'));
    const overlayBtn = $('apply-overlay');
    if (overlayBtn) overlayBtn.addEventListener('click', applyDetectedOverlay);
    const season = $('world-season');
    if (season) season.addEventListener('change', () => {
      S.edits.season = season.value;
      markDateDirty(season, 'season');
      touchExport();
    });
    const tpy = $('turns-per-year');
    if (tpy) tpy.addEventListener('input', () => {
      S.edits.turns_per_year = tpy.value;
      const orig = cb().turns_per_year;
      markInput(tpy, tpy.value !== '' && String(tpy.value) !== String(orig));
      touchExport();
    });
  }

  function addTraitRow() {
    if (!editable()) return;
    const rec = charRec(S.sel.char);
    if (!rec || !S.features.traits) return;
    const id = intOr(($('trait-add-id') || {}).value, NaN);
    const points = Math.max(0, intOr(($('trait-add-level') || {}).value, 1));
    if (!Number.isFinite(id) || id < 0) {
      notify('warn', 'A trait needs an id', 'Enter the numeric trait id (resolved from the trait database when a data dir is supplied).');
      return;
    }
    const rows = traitRowsFor(rec.key, rec.ch);
    if (rows.some((r) => !r.added && !r.removed && r.origId === id)) {
      notify('warn', 'Trait already present', 'That trait id is already on this character; change its points in the list instead.');
      return;
    }
    rows.push({ id: id, points: points, level: -1, name: '', origId: id, origPoints: -1, origLevel: -1, removed: false, added: true });
    if ($('trait-add-id')) $('trait-add-id').value = '';
    if ($('trait-add-level')) $('trait-add-level').value = '';
    afterDetailEdit();
    notify('info', 'Trait staged', 'Trait id ' + id + ' (' + points + ' points) will be appended when the chronicle is sealed.');
  }
  function addAncillaryRow() {
    if (!editable()) return;
    const rec = charRec(S.sel.char);
    if (!rec || !S.features.ancillaries) return;
    const id = intOr(($('ancillary-add-id') || {}).value, NaN);
    if (!Number.isFinite(id) || id < 0) {
      notify('warn', 'An ancillary needs an id', 'Enter the ancillary id (a whole number) from the ancillaries data file.');
      return;
    }
    const rows = ancillaryRowsFor(rec.key, rec.ch);
    if (rows.some((r) => !r.removed && r.origId === id && !r.added)) {
      notify('warn', 'Ancillary already present', 'That ancillary id is already on this character.');
      return;
    }
    rows.push({ id: id, name: '', origId: id, removed: false, added: true });
    if ($('ancillary-add-id')) $('ancillary-add-id').value = '';
    afterDetailEdit();
    notify('info', 'Ancillary staged', 'Ancillary id ' + id + ' will be appended when the chronicle is sealed.');
  }
  function addBuildingRow() {
    if (!canEditBuildingsNow()) return;
    const srec = settleRec(S.sel.settle);
    if (!srec || !S.features.buildings) return;
    const raw = (($('building-add-id') || {}).value || '').trim();
    const level = Math.max(0, intOr(($('building-add-level') || {}).value, 1));
    if (!raw) {
      notify('warn', 'A building needs a name or id', 'Type the building name as stored in the game data, or its database id.');
      return;
    }
    const asId = /^\d+$/.test(raw) ? intOr(raw, -1) : -1;
    const name = asId >= 0 ? '' : raw;
    const rexBuildings = cb().engine === 'rex';
    if (!rexBuildings && asId < 0) {
      notify('warn', 'M2EX building add needs an id', 'Type the numeric building database id (or resolve a game data directory so ids are shown).');
      return;
    }
    const rows = buildingRowsFor(srec.index, srec);
    if (rows.some((r) => !r.removed && (asId >= 0 ? (r.origId === asId || r.id === asId) : (r.name || '').toLowerCase() === name.toLowerCase()))) {
      notify('warn', 'Building already present', 'Change its level in the list instead of adding it again.');
      return;
    }
    rows.push({
      slot: rows.length, id: asId, name: name, level: level, levelName: '', fortLevel: -1,
      origId: asId, origLevel: -1, origName: '', removed: false, added: true
    });
    if ($('building-add-id')) $('building-add-id').value = '';
    if ($('building-add-level')) $('building-add-level').value = '1';
    afterDetailEdit();
    notify('info', 'Building staged', 'Building ' + (asId >= 0 ? 'id ' + asId : '\u201c' + esc(name) + '\u201d') +
      ' (level ' + level + ') will be added when the chronicle is sealed.');
  }

  // search boxes
  function wireSearch() {
    const pairs = [['faction-search', 'factions', renderFactions], ['settle-search', 'settlements', renderSettlements],
      ['char-search', 'characters', renderCharacters], ['army-search', 'armies', renderArmies]];
    pairs.forEach((p) => {
      const el = $(p[0]);
      if (!el) return;
      el.addEventListener('input', debounce(() => {
        S.filters[p[1]] = el.value;
        p[2]();
      }, 120));
    });
  }

  // P2-10 read views: Problems filters, Script search/jump/paging, Foreign
  // faction picker, Diplomacy/Messages filters and paging. Every handler is
  // optional-safe so a trimmed view can never break the other tabs.
  function wireReadViews() {
    const sev = $('check-severity');
    if (sev) sev.addEventListener('change', () => renderChecksPanel());
    const ct = $('check-text');
    if (ct) ct.addEventListener('input', debounce(() => renderChecksPanel(), 120));
    const cc = $('check-clear');
    if (cc) cc.addEventListener('click', () => {
      if (sev) sev.value = 'all';
      if (ct) ct.value = '';
      renderChecksPanel();
    });

    // Script tab: search, jump-to-line and the line window.
    const sSearch = $('script-search');
    const sCase = $('script-matchcase');
    const sJump = $('script-jump');
    const scriptTop = () => { const v = $('script-view'); if (v) v.scrollTop = 0; };
    const resetScriptWindow = () => {
      S.script.start = 0; S.script.limit = 300; S.script.target = null;
      renderScript(); scriptTop();
    };
    if (sSearch) sSearch.addEventListener('input', debounce(resetScriptWindow, 120));
    if (sCase) sCase.addEventListener('change', resetScriptWindow);
    const sClear = $('script-clear');
    if (sClear) sClear.addEventListener('click', () => {
      if (sSearch) sSearch.value = '';
      if (sCase) sCase.checked = false;
      if (sJump) sJump.value = '';
      resetScriptWindow();
    });
    const jumpToLine = () => {
      const sc = S.report ? scriptInfo() : null;
      const lines = sc ? scriptLinesOf(sc) : null;
      if (!lines) return;
      const no = intOr(sJump ? sJump.value : '', -1);
      if (no < 1 || no > lines.length) {
        notify('warn', 'Jump to line', 'Enter a line number between 1 and ' + fmtInt(lines.length) + '.');
        return;
      }
      if (sSearch) sSearch.value = '';
      S.script.start = no - 1;
      S.script.limit = Math.max(300, intOr(S.script.limit, 300));
      S.script.target = no;
      renderScript();
      scriptTop();
    };
    const sJumpBtn = $('script-jump-btn');
    if (sJumpBtn) sJumpBtn.addEventListener('click', jumpToLine);
    if (sJump) sJump.addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); jumpToLine(); } });
    const sMore = $('script-more');
    if (sMore) sMore.addEventListener('click', () => {
      const v = $('script-view');
      const top = v ? v.scrollTop : 0;
      S.script.limit = Math.min(6000, intOr(S.script.limit, 300) + 300);
      renderScript();
      if (v) v.scrollTop = top;
    });

    // Foreign armies: the faction picker drives the region-ownership join.
    const ff = $('foreign-faction');
    if (ff) ff.addEventListener('change', () => {
      S.foreign.faction = intOr(ff.value, -1);
      renderForeign();
    });

    // Diplomacy: filter the faction rows.
    const ds = $('diplo-search');
    if (ds) ds.addEventListener('input', debounce(() => renderDiplomacy(), 120));
    const dc = $('diplo-clear');
    if (dc) dc.addEventListener('click', () => { if (ds) ds.value = ''; renderDiplomacy(); });

    // Messages: filter by type/text, page through long logs.
    const ms = $('msg-search');
    const mt = $('msg-type');
    const resetMsgWindow = () => {
      S.messages.limit = 200; S.messages.missionLimit = 200;
      renderMessages();
    };
    if (ms) ms.addEventListener('input', debounce(resetMsgWindow, 120));
    if (mt) mt.addEventListener('change', resetMsgWindow);
    const mc = $('msg-clear');
    if (mc) mc.addEventListener('click', () => {
      if (ms) ms.value = '';
      if (mt) mt.value = '';
      resetMsgWindow();
    });
    const mm = $('msg-more');
    if (mm) mm.addEventListener('click', () => {
      S.messages.limit = Math.min(5000, intOr(S.messages.limit, 200) + 200);
      renderMessages();
    });
    const mmm = $('msg-mission-more');
    if (mmm) mmm.addEventListener('click', () => {
      S.messages.missionLimit = Math.min(5000, intOr(S.messages.missionLimit, 200) + 200);
      renderMessages();
    });
  }

  // drag & drop
  function wireDropzone() {
    const zone = $('dropzone');
    if (!zone) return;
    ['dragenter', 'dragover'].forEach((ev) => zone.addEventListener(ev, (e) => {
      e.preventDefault(); e.stopPropagation(); zone.classList.add('dragover');
    }));
    ['dragleave', 'drop'].forEach((ev) => zone.addEventListener(ev, (e) => {
      e.preventDefault(); e.stopPropagation(); zone.classList.remove('dragover');
    }));
    zone.addEventListener('drop', (e) => {
      const f = e.dataTransfer && e.dataTransfer.files && e.dataTransfer.files[0];
      if (f) handleFile(f);
    });
    const input = $('file');
    if (input) input.addEventListener('change', () => {
      const f = input.files && input.files[0];
      if (f) handleFile(f);
    });
  }

  // ------------------------------------------------------------- updates
  async function loadEditorVersion() {
    const el = $('update-version');
    if (!el) return;
    try {
      const res = await fetch('/api/version');
      if (!res.ok) throw new Error('HTTP ' + res.status);
      const data = await res.json();
      el.textContent = data.version || 'unknown';
    } catch (e) {
      el.textContent = 'unknown';
    }
  }

  function updateNotice(text, kind) {
    const box = $('update-notice');
    if (!box) return;
    box.className = 'notice' + (kind ? ' ' + kind : '');
    box.textContent = text || '';
    box.classList.toggle('hidden', !text);
  }

  async function loadUpdatePreferences() {
    const box = $('update-startup-check');
    if (!box) return;
    try {
      const res = await fetch('/api/settings');
      const data = await res.json();
      box.checked = data.auto_update === 'check';
    } catch (e) {
      box.checked = false;
    }
  }

  async function saveUpdatePreference() {
    const box = $('update-startup-check');
    const status = $('update-status');
    if (!box) return;
    const mode = box.checked ? 'check' : 'off';
    try {
      const res = await fetch('/api/settings', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ auto_update: mode })
      });
      const data = await res.json();
      if (!res.ok || !data.ok) throw new Error(data.error || 'could not save setting');
      if (status) status.textContent = box.checked
        ? 'Startup update check enabled. It will run at the next editor start.'
        : 'Startup update check disabled.';
    } catch (e) {
      box.checked = !box.checked;
      if (status) status.textContent = 'Could not save startup update preference.';
      updateNotice('Could not save the startup update preference: ' + e.message, 'error');
    }
  }

  async function loadStartupUpdate() {
    const status = $('update-status');
    const now = $('update-now');
    if (!status) return;
    try {
      const res = await fetch('/api/update/startup');
      const data = await res.json();
      if (!data.ran || !data.check) return;
      const info = data.check;
      if (!info.ok) {
        status.textContent = 'Startup update check failed.';
        updateNotice('Startup update check failed: ' + (info.error || 'unknown error'), 'error');
      } else if (info.available) {
        status.textContent = 'Startup check found update ' + info.latest_version + ' (tag ' + (info.tag || '?') + ').';
        let text = 'A new version is available: ' + info.latest_version + '.';
        if (info.release_url) text += ' ' + info.release_url;
        updateNotice(text, 'info');
        if (now) now.classList.remove('hidden');
      } else {
        status.textContent = 'Startup check: already up to date (latest ' + info.latest_version + ').';
      }
    } catch (e) {
      /* Older server builds have no startup endpoint; leave the panel quiet. */
    }
  }

  async function checkUpdates() {
    const button = $('update-check');
    const now = $('update-now');
    const status = $('update-status');
    if (!button || !status) return;
    button.disabled = true;
    if (now) now.classList.add('hidden');
    status.textContent = 'Checking GitHub Releases\u2026';
    updateNotice('', '');
    try {
      const res = await fetch('/api/update/check');
      const data = await res.json();
      if (!data.ok) throw new Error(data.error || 'update check failed');
      $('update-version').textContent = data.current_version || 'unknown';
      if (data.available) {
        status.textContent = 'Update available: ' + data.latest_version + ' (tag ' + (data.tag || '?' ) + ')';
        let text = 'Release ' + data.latest_version + ' is available.';
        if (data.asset_name) text += ' Platform asset: ' + data.asset_name + '.';
        if (data.release_url) text += ' ' + data.release_url;
        updateNotice(text, 'info');
        if (now) now.classList.remove('hidden');
      } else {
        status.textContent = 'Already up to date (latest ' + data.latest_version + ').';
        updateNotice('', '');
      }
    } catch (e) {
      status.textContent = 'Update check failed.';
      updateNotice('Could not check for updates: ' + e.message, 'error');
    } finally {
      button.disabled = false;
    }
  }

  async function applyUpdate() {
    const now = $('update-now');
    const button = $('update-check');
    const status = $('update-status');
    if (!now || !status) return;
    now.disabled = true;
    if (button) button.disabled = true;
    status.textContent = 'Downloading and verifying update\u2026';
    updateNotice('', '');
    try {
      const res = await fetch('/api/update/apply', { method: 'POST' });
      const data = await res.json();
      if (!data.ok) throw new Error(data.error || 'update failed');
      status.textContent = data.installed ? 'Updated \u2014 restart the editor.' : 'Update downloaded and verified.';
      updateNotice(data.message || '', data.installed || data.restart_required ? 'ok' : 'info');
      now.classList.add('hidden');
    } catch (e) {
      status.textContent = 'Update failed.';
      updateNotice('Could not update: ' + e.message, 'error');
    } finally {
      now.disabled = false;
      if (button) button.disabled = false;
    }
  }

  function init() {
    wireDetailForms();
    wireSearch();
    wireReadViews();
    wireDropzone();
    const badge = $('api-badge-text');
    if (badge) badge.textContent = 'awaiting a chronicle';
    renderOverview();
    renderExport();
    renderDataPanel();
    renderCharsNoop();
    checkUpdatesVersionInit();
  }
  function checkUpdatesVersionInit() {
    loadEditorVersion();
    loadUpdatePreferences();
    loadStartupUpdate();
    const check = $('update-check');
    if (check) check.addEventListener('click', checkUpdates);
    const now = $('update-now');
    if (now) now.addEventListener('click', applyUpdate);
    const startup = $('update-startup-check');
    if (startup) startup.addEventListener('change', saveUpdatePreference);
  }
  function renderCharsNoop() { /* placeholders rendered by renderOverview */ }

  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', init);
  } else {
    init();
  }
})();

</script>
</body>
</html>
)HTML";

}  // namespace

namespace savedit {
    const std::string& web_ui_html() {
        static const std::string html(kHtml);
        return html;
    }
}  // namespace savedit
