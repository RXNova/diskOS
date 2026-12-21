/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The page addmusic.c serves. Self-contained: a phone on this Wi-Fi may have no other network. */
#ifndef DISKOS_ADDMUSIC_PAGE_H
#define DISKOS_ADDMUSIC_PAGE_H
static const char AM_PAGE[] = R"html(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'">
<title>Add music to your Disc</title>
<style>
  :root { color-scheme: dark; --accent: #35b8c8; --card: #17181b; --line: #34363c; --soft: #a4a6ae; }
  * { box-sizing: border-box; }
  body { margin: 0 auto; max-width: 34rem; padding: 2rem 1rem 3rem; background: #0b0b0d; color: #f1f1f3; font: 16px/1.5 system-ui, sans-serif; }
  h1 { font-size: 1.5rem; margin: 0 0 .25rem; }
  p { margin: 0 0 1rem; color: var(--soft); }
  [hidden] { display: none !important; }
  input[inputmode] { width: 100%; font: 600 2rem/1.2 ui-monospace, monospace; letter-spacing: .3em; text-align: center; padding: .8rem;
                     border-radius: 14px; border: 1px solid var(--line); background: var(--card); color: inherit; }
  button { font: 600 1rem system-ui, sans-serif; width: 100%; min-height: 48px; margin-top: .75rem; border: 0; border-radius: 24px;
           background: var(--accent); color: #041214; cursor: pointer; }
  button.quiet { background: #2a2c31; color: inherit; }
  :focus-visible { outline: 3px solid #fff; outline-offset: 2px; }
  #drop { border: 2px dashed var(--line); border-radius: 20px; padding: 1.5rem 1rem; text-align: center; }
  #drop.over { border-color: var(--accent); background: #10262a; }
  #drop p { margin: 0; }
  #bar { height: 8px; border-radius: 4px; background: #2a2c31; overflow: hidden; margin: 1.25rem 0 .5rem; }
  #bar i { display: block; height: 100%; width: 0; background: var(--accent); }
  #status { color: inherit; min-height: 1.5em; }
  #error { color: #ffb4a8; }
  ul { list-style: none; margin: 1rem 0 0; padding: 0; }
  li { display: flex; gap: .75rem; padding: .5rem 0; border-top: 1px solid var(--line); }
  li span:first-child { flex: 1; min-width: 0; overflow-wrap: anywhere; }
  li span:last-child { color: var(--soft); text-align: right; }
  li.bad span:last-child { color: #ffb4a8; }
</style>
<h1>Add music to your Disc</h1>
<form id="join">
  <p>Type the 6-digit code shown on the Disc.</p>
  <input id="code" inputmode="numeric" autocomplete="off" maxlength="7" aria-label="Code shown on the Disc" required>
  <button>Continue</button>
</form>
<main id="main" hidden>
  <p>Songs go into the Music folder on the card. Nothing already there is changed.</p>
  <div id="drop">
    <p id="hint">Drop songs or album folders here</p>
    <button id="files" type="button">Choose songs</button>
    <button id="folder" type="button" class="quiet">Choose a folder</button>
  </div>
  <div id="work" hidden><div id="bar" role="progressbar" aria-label="Progress" aria-valuemin="0" aria-valuemax="100"><i></i></div>
    <p id="status" role="status"></p></div>
  <button id="again" type="button" class="quiet" hidden>Try the failed files again</button>
  <ul id="list"></ul>
</main>
<p id="error" role="alert"></p>
<input id="pick" type="file" multiple hidden>
<input id="pickdir" type="file" webkitdirectory hidden>
<script>
const $ = id => document.getElementById(id);
const GOOD = /\.(mp3|flac|wav|m4a|m4b|aac|ogg|oga|opus|ape|aiff?|wma|dsf|dff|dts|iso|cue|lrc|jpe?g|png|m3u8?)$/i;
const WHY = {
  exists: 'Already on the Disc', type: 'Not a music file', empty: 'Empty file', name: 'Name not possible on the card',
  full: 'Not enough space', big: 'Too big for this card (4 GB limit)', card: "The Disc couldn't write to its card", net: 'Connection lost',
};
let token = '', queue = [], failed = [], running = false, sent = 0, total = 0, place = 0, added = 0, there = 0;
const size = n => n >= 1e9 ? (n / 1e9).toFixed(1) + ' GB' : n >= 1e6 ? (n / 1e6).toFixed(n < 1e7 ? 1 : 0) + ' MB' : Math.ceil(n / 1e3) + ' KB';
const wait = ms => new Promise(done => setTimeout(done, ms));
const files = n => n + (n === 1 ? ' file' : ' files');

async function join(code) {
  $('error').textContent = '';
  try {
    const reply = await fetch('/login', { method: 'POST', headers: { 'X-Code': code } });
    if (!reply.ok) { $('error').textContent = "That code doesn't match. Check the Disc: it may show a new one."; $('code').select(); return; }
    token = await reply.text();
    $('join').hidden = true; $('main').hidden = false;
    run();
  } catch { $('error').textContent = "Can't reach the Disc. Is Add Music still open on it?"; }
}
function leave(message) {
  token = '';
  $('main').hidden = true; $('join').hidden = false; $('code').value = '';
  $('error').textContent = message;
}
$('join').onsubmit = e => { e.preventDefault(); join($('code').value.replace(/\D/g, '')); };
// the QR code carries the code after the #, which never leaves the browser
function link() {
  const code = location.hash.slice(1);
  history.replaceState(null, '', '/');
  if (/^\d{6}$/.test(code) && !token) join(code);
}
onhashchange = link;

// newest first; a long list keeps its last 200 lines
function row(name, text, bad) {
  const li = document.createElement('li');
  for (const t of [name, text]) li.append(Object.assign(document.createElement('span'), { textContent: t }));
  li.className = bad ? 'bad' : '';
  $('list').prepend(li);
  if ($('list').children.length > 200) $('list').lastChild.remove();
}
function progress(now, name) {
  const percent = total ? Math.floor((sent + now) * 100 / total) : 0;
  $('bar').firstChild.style.width = percent + '%';
  $('bar').setAttribute('aria-valuenow', percent);
  $('status').textContent = `${place} of ${place + queue.length}: ${name} (${size(sent + now)} of ${size(total)})`;
}
function put(job) {
  return new Promise(done => {
    const x = new XMLHttpRequest();
    const q = `p=${encodeURIComponent(job.path)}&i=${place}&n=${place + queue.length}&b=${sent}&t=${total}`;
    x.open('PUT', '/file?' + q);
    x.setRequestHeader('X-Token', token);
    x.upload.onprogress = e => progress(e.loaded, job.file.name);
    x.onload = () => done(x.status === 200 ? '' : x.responseText);
    x.onerror = x.onabort = () => done('net');
    x.send(job.file);
  });
}
async function ask(url, method = 'GET') {
  try { const r = await fetch(url, { method, headers: { 'X-Token': token } }); return r.ok ? '' : await r.text(); } catch { return 'net'; }
}
async function send(job) {
  for (let tries = 0; ; ) {
    let no = await ask(`/check?p=${encodeURIComponent(job.path)}&s=${job.file.size}`);
    if (!no) no = await put(job);
    if (no === 'busy') { $('status').textContent = 'Waiting: the Disc is receiving from someone else'; await wait(2000); continue; }
    if (no !== 'net' || ++tries === 4) return no;
    $('status').textContent = 'Connection lost. Trying again...';
    await wait(1500 * tries);
  }
}
async function run() {
  if (running || !token || !queue.length) return;
  running = true;
  $('work').hidden = false; $('again').hidden = true;
  while (queue.length && token) {
    const job = queue.shift();
    place++;
    progress(0, job.file.name);
    const no = await send(job);
    if (no === 'token' || (no === 'net' && await ask('/check?p=x.mp3&s=1') === 'net')) {
      queue.unshift(job); place--;
      leave('The Disc has stopped receiving. Open Add Music on it again and type the new code to go on with the remaining ' + files(queue.length) + '.');
      break;
    }
    sent += job.file.size;
    if (!no) { added++; row(job.path, 'Added'); }
    else if (no === 'exists') { there++; row(job.path, WHY.exists); }
    else { failed.push(job); row(job.path, WHY[no] || 'Failed', true); }
  }
  running = false;
  if (!token) return;
  ask('/done', 'POST');
  progress(0, '');
  $('status').textContent = [files(added) + ' added', there && there + ' already there', failed.length && failed.length + ' failed'].filter(Boolean).join(', ')
    + (added ? '. The Disc is updating its library.' : '.');
  $('again').hidden = !failed.length;
  sent = total = place = added = there = 0;
}
function add(jobs) {
  $('error').textContent = '';
  const good = jobs.filter(j => GOOD.test(j.path) && !/(^|\/)\./.test(j.path));
  const other = jobs.length - good.length;
  if (other) row(files(other), 'Skipped: not music', false);
  for (const j of good) { j.path = j.path.normalize('NFC'); total += j.file.size; }
  queue.push(...good);
  run();
}
$('files').onclick = () => $('pick').click();
$('folder').onclick = () => $('pickdir').click();
if (!('webkitdirectory' in $('pickdir')) || /iPhone|Android/.test(navigator.userAgent)) $('folder').hidden = true;
if (matchMedia('(pointer: coarse)').matches) $('hint').textContent = 'Keep this page open while songs are sent';
for (const input of [$('pick'), $('pickdir')]) input.onchange = () => {
  add([...input.files].map(file => ({ file, path: file.webkitRelativePath || file.name })));
  input.value = '';
};
$('again').onclick = () => { const jobs = failed; failed = []; add(jobs); };

async function walk(entry, out) {
  const path = entry.fullPath.replace(/^\//, '');
  try {
    if (entry.isFile) out.push({ path, file: await new Promise((yes, no) => entry.file(yes, no)) });
    else {
      const reader = entry.createReader();
      for (let some; (some = await new Promise((yes, no) => reader.readEntries(yes, no))).length; ) for (const e of some) await walk(e, out);
    }
  } catch { row(path, "Couldn't be read", true); }
}
for (const type of ['dragover', 'dragenter']) addEventListener(type, e => { e.preventDefault(); $('drop').classList.add('over'); });
addEventListener('dragleave', e => { if (!e.relatedTarget) $('drop').classList.remove('over'); });
addEventListener('drop', async e => {
  e.preventDefault();
  $('drop').classList.remove('over');
  if (!token) return;
  const entries = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean), out = [];
  for (const entry of entries) await walk(entry, out);
  out.sort((a, b) => a.path.localeCompare(b.path, undefined, { numeric: true }));
  add(out);
});
addEventListener('beforeunload', e => { if (running) e.preventDefault(); });
link();
</script>
)html";
#endif
