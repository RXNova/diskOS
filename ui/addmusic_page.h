/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The page addmusic.c serves. Self-contained: a phone on this Wi-Fi may have no other network. It does the grouping,
 * sorting, searching and picture scaling, so the Disc only hands out rows and files. */
#ifndef DISKOS_ADDMUSIC_PAGE_H
#define DISKOS_ADDMUSIC_PAGE_H
#if __has_include("addmusic_photo.h")
#include "addmusic_photo.h"      /* optional and never committed: a <style> that sets --player to a photo */
#endif
#ifndef AM_PHOTO
#define AM_PHOTO ""
#endif
static const char AM_PAGE[] = R"html(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; img-src blob: data:">
<title>Music on your Disc</title>
<style>
  :root { color-scheme: light dark; --bg: #e6e9ec; --sheet: #f7f8f9; --ink: #1b2026; --soft: #56606b; --line: #ccd2d8; --press: #dbe0e5;
          --accent: #3b3fc4; --on: #fff; --bad: #a92b1c; }
  @media (prefers-color-scheme: dark) { :root { --bg: #20252b; --sheet: #2a3038; --ink: #eef1f4; --soft: #a9b3be; --line: #3d4650; --press: #37404a;
          --accent: #a9b0ff; --on: #14173f; --bad: #ffab9e; } }
  * { box-sizing: border-box; }
  [hidden] { display: none !important; }
  body { margin: 0; background: var(--bg); color: var(--ink); font: 16px/1.45 system-ui, sans-serif; padding-bottom: 9rem; }
  h1, h2, p { margin: 0; }
  h1 { font-size: 1.6rem; line-height: 1.2; letter-spacing: -.02em; }
  h2 { font-size: 1.6rem; line-height: 1.2; letter-spacing: -.02em; overflow-wrap: anywhere; }
  .soft { color: var(--soft); }
  button, input, select { font: inherit; color: inherit; }
  button { min-height: 44px; padding: 0 1rem; border: 1px solid var(--line); border-radius: 22px; background: var(--sheet); cursor: pointer; }
  button:hover { background: var(--press); }
  button.main { background: var(--accent); border-color: var(--accent); color: var(--on); font-weight: 600; }
  button.plain { border: 0; background: none; padding: 0; text-align: left; border-radius: 6px; }
  button:disabled { opacity: .5; cursor: default; }
  :focus-visible { outline: 3px solid var(--accent); outline-offset: 2px; }
  input[type=text], input[type=search] { min-height: 44px; padding: 0 1rem; border: 1px solid var(--line); border-radius: 22px; background: var(--sheet); width: 100%; }
  input[type=checkbox] { width: 20px; height: 20px; margin: 0; accent-color: var(--accent); }
  .wrap { max-width: 72rem; margin: 0 auto; padding: 0 1.25rem; }

  #join { max-width: 22rem; margin: 12vh auto 0; padding: 0 1.25rem; display: grid; gap: 1rem; justify-items: center; text-align: center; }
  #join .disc { width: 9rem; }
  #code { font: 600 2rem/1.2 ui-monospace, monospace; letter-spacing: .25em; text-align: center; padding: .7rem; }
  #join button { width: 100%; }
  #error { color: var(--bad); }

  header.wrap { display: flex; flex-wrap: wrap; gap: .75rem 1.5rem; align-items: center; padding-top: 1.5rem; padding-bottom: .75rem; }
  header h1 { flex: 1 1 auto; }
  #space { flex: 0 1 15rem; font-size: .875rem; }
  #space i { display: block; height: 6px; border-radius: 3px; background: var(--line); overflow: hidden; margin-top: .3rem; }
  #space b { display: block; height: 100%; background: var(--accent); }
  nav { position: sticky; top: 0; z-index: 2; background: var(--bg); border-bottom: 1px solid var(--line); }
  nav .wrap { display: flex; flex-wrap: wrap; gap: 0 1.5rem; align-items: center; }
  #tabs { display: flex; gap: 1.4rem; overflow-x: auto; scrollbar-width: none; flex: 1 1 auto; max-width: 100%; }
  #tabs button { border: 0; border-bottom: 3px solid transparent; border-radius: 0; background: none; padding: .7rem 0 .55rem; white-space: nowrap; color: var(--soft); }
  #tabs button[aria-current=page] { color: var(--ink); border-color: var(--accent); font-weight: 600; }
  #search { flex: 1 1 12rem; max-width: 20rem; margin: .4rem 0; }
  #view { padding-top: 1.5rem; }

  /* covers are discs; without one, the player itself: drawn here, or a photo from addmusic_photo.h */
  :root { --player: url("data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'><linearGradient id='m' x2='1' y2='1'><stop stop-color='%23cbe6e2'/><stop offset='.45' stop-color='%23a9cfca'/><stop offset='1' stop-color='%2386b0ab'/></linearGradient><path fill='url(%23m)' d='M0 0h100v100H0z'/><circle cx='50' cy='50' r='42' fill='%230b0b0c' stroke='%2386b0ab' stroke-width='.6'/><circle cx='50' cy='50' r='34' fill='%23000'/><g transform='translate(4 2.7) scale(.0142)' fill='none' stroke='%232c3b3a' stroke-linecap='round' stroke-linejoin='round'><path stroke-width='85' d='M487 157 480 412 368 358M538 820 546 564 662 616'/><path stroke-width='106' d='M836 471 587 460 670 316M182 508 435 518 352 656'/></g></svg>"); }
  .disc { display: block; aspect-ratio: 1; border-radius: 6.6%; position: relative; overflow: hidden; background: var(--player) center / 100.8%; }
  .disc.cover { border-radius: 50%; background: none; }
  .disc img { position: absolute; inset: 0; width: 100%; height: 100%; object-fit: cover; }
  .disc.cover::after { content: ""; position: absolute; inset: 41%; border-radius: 50%; background: var(--bg); box-shadow: 0 0 0 5px rgb(255 255 255 / .35); }
  .disc.cover.small::after { box-shadow: none; }
  .grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(9.5rem, 1fr)); gap: 1.75rem 1.5rem; }
  .grid button { border: 0; background: none; padding: 0; border-radius: 12px; text-align: center; min-width: 0; }
  .grid button:hover .cover { transform: rotate(14deg); }
  .grid .disc { transition: transform .35s ease-out; }
  .grid strong, .grid span.soft { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .grid strong { margin-top: .7rem; font-weight: 600; }
  .top { display: flex; flex-wrap: wrap; gap: 1rem 1.75rem; align-items: center; margin-bottom: 1.5rem; }
  .top .disc { width: 11rem; flex: none; }
  .top > div { flex: 1 1 16rem; }
  .actions { display: flex; flex-wrap: wrap; gap: .5rem; margin-top: 1rem; }
  .crumbs { display: flex; flex-wrap: wrap; align-items: center; gap: .1rem .4rem; }
  .crumbs button { color: var(--accent); }

  .rows { list-style: none; margin: 0; padding: 0; }
  .rows li { display: flex; align-items: center; gap: .9rem; min-height: 3.4rem; padding: .3rem .25rem; border-bottom: 1px solid var(--line); }
  .rows .disc { width: 2.5rem; flex: none; }
  .rows .text { flex: 1; min-width: 0; }
  .rows .text > * { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; max-width: 100%; }
  .rows .soft, .rows .end { font-size: .875rem; }
  .rows button.plain.name { min-height: 0; width: 100%; font-weight: 600; }
  .rows .no { width: 1.6rem; text-align: right; color: var(--soft); font-variant-numeric: tabular-nums; }
  .rows .end { color: var(--soft); font-variant-numeric: tabular-nums; white-space: nowrap; }
  .rows label { display: grid; place-items: center; width: 44px; height: 44px; margin: 0 -.7rem 0 -.6rem; cursor: pointer; }
  .rows li.on { background: var(--press); }
  .grip { touch-action: none; cursor: grab; width: 44px; padding: 0; border: 0; background: none; color: var(--soft); }
  li.held { background: var(--sheet); position: relative; z-index: 1; box-shadow: 0 4px 14px rgb(0 0 0 / .25); }
  .note { padding: 2.5rem 0; color: var(--soft); max-width: 34rem; }
  .note button { margin-top: 1rem; }

  #dock { position: fixed; inset: auto 0 0; z-index: 3; padding: 0 .75rem .75rem; display: grid; gap: .5rem; justify-items: center; pointer-events: none; }
  #dock > div { pointer-events: auto; width: 100%; max-width: 46rem; background: var(--sheet); border: 1px solid var(--line); border-radius: 18px; padding: .75rem 1rem; box-shadow: 0 6px 24px rgb(0 0 0 / .22); }
  #picked { display: flex; flex-wrap: wrap; align-items: center; gap: .5rem; }
  #picked span { flex: 1 1 6rem; }
  #toast { display: flex; align-items: center; gap: 1rem; }
  #toast p { flex: 1; overflow-wrap: anywhere; }
  .bar { height: 6px; border-radius: 3px; background: var(--line); overflow: hidden; margin: .5rem 0 0; }
  .bar i { display: block; height: 100%; width: 0; background: var(--accent); }
  #sendlist { max-height: 12rem; overflow: auto; font-size: .875rem; }
  #sendlist li { min-height: 0; } #sendlist .bad { color: var(--bad); }
  #work .row { display: flex; gap: .5rem; align-items: center; } #work .row p { flex: 1; min-width: 0; overflow-wrap: anywhere; }
  body.over::after { content: attr(data-drop); position: fixed; inset: .75rem; z-index: 9; display: grid; place-items: center; border: 3px dashed var(--accent); border-radius: 24px;
                     background: color-mix(in srgb, var(--bg) 88%, transparent); font-size: 1.4rem; font-weight: 600; text-align: center; padding: 1rem; }

  dialog { width: min(28rem, calc(100vw - 2rem)); max-height: 85vh; border: 0; border-radius: 22px; padding: 1.5rem; background: var(--sheet); color: var(--ink); }
  dialog::backdrop { background: rgb(10 14 18 / .55); }
  dialog h2 { font-size: 1.25rem; margin-bottom: .75rem; }
  dialog .rows { max-height: 45vh; overflow: auto; margin-top: .75rem; }
  dialog .rows button.plain { width: 100%; min-height: 3rem; }
  dialog p + input, dialog p + p { margin-top: .75rem; }
  dialog .actions { justify-content: flex-end; margin-top: 1.25rem; }
  dialog .warn { color: var(--bad); min-height: 1.4em; }
  @media (max-width: 34rem) { .grid { grid-template-columns: repeat(2, 1fr); } .top .disc { width: 8rem; } .hide { display: none; } #search { max-width: none; flex-basis: 100%; }
    header.wrap { padding-top: 1rem; } header h1 { font-size: 1.3rem; } #space { order: 1; flex-basis: 100%; }
    #picked { flex-wrap: nowrap; overflow-x: auto; padding: .5rem .75rem; } #picked span { flex: none; } #picked button { flex: none; padding: 0 .8rem; } }
  @media (prefers-reduced-motion: reduce) { .grid .disc { transition: none; } .grid button:hover .cover { transform: none; } }
</style>
)html" AM_PHOTO R"html(<form id="join">
  <span class="disc"></span>
  <h1>Music on your Disc</h1>
  <p class="soft">Type the 6-digit code shown on the Disc.</p>
  <input id="code" type="text" inputmode="numeric" autocomplete="off" maxlength="7" aria-label="Code shown on the Disc" required>
  <button class="main">Connect</button>
  <p id="error" role="alert"></p>
</form>
<div id="app" hidden>
  <header class="wrap">
    <h1>Music on your Disc</h1>
    <div id="space"><span></span><i><b></b></i></div>
    <button id="add" class="main" type="button">Add music</button>
  </header>
  <nav><div class="wrap"><div id="tabs"></div><input id="search" type="search" placeholder="Search" aria-label="Search songs, albums and artists"></div></nav>
  <main id="view" class="wrap"></main>
</div>
<div id="dock">
  <div id="toast" role="status" hidden></div>
  <div id="work" hidden><div class="row"><p></p><button type="button" id="again" hidden>Try again</button><button type="button" id="closework" hidden>Close</button></div>
    <div class="bar" role="progressbar" aria-label="Progress" aria-valuemin="0" aria-valuemax="100"><i></i></div><ul id="sendlist" class="rows"></ul></div>
  <div id="picked" hidden></div>
</div>
<input id="pick" type="file" multiple hidden><input id="pickdir" type="file" webkitdirectory hidden><input id="pickcover" type="file" accept="image/*" hidden>
<script>
const $ = id => document.getElementById(id);
const h = (tag, props = {}, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) k.startsWith('on') || k in e && k !== 'list' ? e[k] = v : e.setAttribute(k, v);
  e.append(...kids.flat().filter(k => k != null && k !== false));
  return e;
};
const button = (text, onclick, kind = '') => h('button', { type: 'button', className: kind, onclick }, text);
const GOOD = /\.(mp3|flac|wav|m4a|m4b|aac|ogg|oga|opus|ape|aiff?|wma|dsf|dff|dts|iso|cue|lrc|jpe?g|png|m3u8?)$/i;
const COVER = /^(cover|folder|albumart)\.(jpe?g|png|bmp)$/i;
const WHY = {
  exists: 'The name is already taken there', type: "The Disc doesn't take this kind of file", empty: 'The file is empty', name: 'That name is not possible on the card',
  full: 'Not enough space on the card', big: 'Too big for this card (4 GB limit)', card: "The Disc can't use its card right now", net: 'Connection lost',
  gone: 'It is no longer there', busy: 'The Disc is busy. Try again in a moment', scan: 'The Disc is still updating its library. Try again in a moment',
  cue: 'This song belongs to a cue sheet. Move its whole folder instead', refused: 'Not allowed on the Disc', failed: "The Disc couldn't do that",
};
const wait = ms => new Promise(done => setTimeout(done, ms));
const many = (n, one) => `${n} ${n === 1 ? one : one + 's'}`;
const size = n => n >= 1e9 ? (n / 1e9).toFixed(1) + ' GB' : n >= 1e6 ? (n / 1e6).toFixed(n < 1e7 ? 1 : 0) + ' MB' : Math.ceil(n / 1e3) + ' KB';
const time = ms => { const s = Math.round(ms / 1000), m = Math.floor(s / 60); return ms ? m >= 60 ? `${Math.floor(m / 60)} h ${m % 60} min` : `${m}:${String(s % 60).padStart(2, '0')}` : ''; };
const leaf = p => p.slice(p.lastIndexOf('/') + 1), parent = p => p.includes('/') ? p.slice(0, p.lastIndexOf('/')) : '';
const join = (dir, name) => dir ? dir + '/' + name : name;
const beneath = (p, dir) => p === dir || p.startsWith(dir + '/');
const order = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' }).compare;

/* ---- talking to the Disc ---- */
let token = '';
async function call(url, method = 'GET') {                     // -> { no: word } or { is: answer }
  try {
    const r = await fetch(url, { method, headers: { 'X-Token': token } });
    if (r.ok) return { is: /json/.test(r.headers.get('content-type')) ? await r.json() : await r.text() };
    const no = await r.text();
    if (no === 'token') lost();
    return { no };
  } catch { return { no: 'net' }; }
}
const query = o => Object.keys(o).length ? '?' + Object.entries(o).map(([k, v]) => k + '=' + encodeURIComponent(v)).join('&') : '';
async function read(what, q = {}) {
  for (let i = 0; ; i++) {
    const r = await call('/api/' + what + query(q));
    if (!r.no || i === 4 || !['net', 'busy', 'card'].includes(r.no) || !token) return r;
    await wait(700 * (i + 1));
  }
}
// a change may have to wait: for the owner's tap on the Disc, or for its library scan
async function change(what, q = {}) {
  for (let i = 0; ; ) {
    const r = await call('/api/' + what + query(q), 'POST');
    if (r.no === 'ask') { if (!await permission()) return { no: 'refused' }; continue; }
    if ((r.no === 'busy' || r.no === 'scan') && ++i < 60) { if (i === 2) toast('Waiting for the Disc to finish updating its library'); await wait(1500); continue; }
    if (!r.no && /^(move|trash\/(add|back))$/.test(what)) soon();
    return r;
  }
}
let asking;
function permission() {
  return asking ??= (async () => {
    let stop = false;
    const d = dialog('Allow changes on the Disc', [h('p', {}, 'Look at the Disc and tap Allow. It asks once, until Music Manager is closed there.')], [button('Cancel', () => { stop = true; d.close(); })]);
    d.oncancel = () => { stop = true; };
    let yes = false;
    await call('/api/allow', 'POST');
    while (!stop && token) {
      const r = await call('/api/state');
      if (r.is?.allowed) { yes = true; break; }
      if (r.is && !r.is.asking) break;
      await wait(500);
    }
    if (d.open) d.close();
    asking = null;
    return yes;
  })();
}
function lost(message = 'The Disc has stopped sharing. Open Music Manager on it again and type the new code.') {
  if (!token) return;
  token = '';
  closeAll();
  $('app').hidden = true; $('join').hidden = false; $('code').value = '';
  $('error').textContent = queue.length ? message + ` ${many(queue.length, 'file')} will then be sent.` : message;
}
async function connect(code) {
  $('error').textContent = '';
  try {
    const reply = await fetch('/login', { method: 'POST', headers: { 'X-Code': code } });
    if (!reply.ok) { $('error').textContent = "That code doesn't match. Check the Disc: it may show a new one."; $('code').select(); return; }
    token = await reply.text();
    $('join').hidden = true; $('app').hidden = false;
    send(); go(at.view, at.arg);
    await load();
  } catch { $('error').textContent = "Can't reach the Disc. Is Music Manager still open on it?"; }
}
$('join').onsubmit = e => { e.preventDefault(); connect($('code').value.replace(/\D/g, '')); };
// the QR code carries the code after the #, which never leaves the browser
function link() {
  const code = location.hash.slice(1);
  if (!code) return;
  history.replaceState(null, '', '/');
  if (/^\d{6}$/.test(code) && !token) connect(code);
}
onhashchange = link;

/* ---- the library ---- */
let songs = [], albums = [], artists = [], loaded = false;
async function space() {
  const r = await call('/api/state'); if (r.no || !r.is.size) return r.is;
  $('space').firstChild.textContent = `${size(r.is.free)} free of ${size(r.is.size)}`;
  $('space').querySelector('b').style.width = 100 - r.is.free * 100 / r.is.size + '%';
  return r.is;
}
async function load() {
  const all = []; space();
  for (let after = 0; ;) {
    const r = await read('songs', { after });
    if (r.no) { if (token) toast(WHY[r.no] || WHY.failed, 'Try again', load); break; }
    for (const [id, path, title, artist, album, by, disc, track, ms, year, cue] of r.is.songs) all.push({ id, path, title: title.trim() || leaf(path), artist: artist.trim(), album: album.trim(), by: by.trim(), disc, track, ms, year, cue });
    if (!(after = r.is.next)) { loaded = true; break; }
    if (!loaded) { songs = all; group(); show(); }
  }
  if (!loaded) return;
  songs = all; group(); show();
}
function group() {
  const found = new Map(), people = new Map();
  for (const s of songs) {
    if (s.album) {
      const place = parent(s.path).replace(/\/(cd|disc|disk) ?\d+$/i, '');
      const key = s.album.toLowerCase() + '\n' + (s.by.toLowerCase() || '/' + place);
      if (!found.has(key)) found.set(key, { key, name: s.album, by: s.by, year: '', songs: [] });
      const a = found.get(key); a.songs.push(s); a.year ||= s.year;
    }
    const who = s.by || s.artist;
    if (who) { const k = who.toLowerCase(); if (!people.has(k)) people.set(k, { key: k, name: who, songs: [] }); people.get(k).songs.push(s); }
  }
  for (const a of found.values()) {
    a.songs.sort((x, y) => x.disc - y.disc || order(parent(x.path), parent(y.path)) || x.track - y.track || order(x.path, y.path));
    a.by ||= a.songs.every(s => s.artist === a.songs[0].artist) ? a.songs[0].artist : 'Various artists';
  }
  albums = [...found.values()].sort((a, b) => order(a.name, b.name));
  artists = [...people.values()].sort((a, b) => order(a.name, b.name));
  songs.sort((a, b) => order(a.title, b.title));
}
// after a change the Disc scans its card; read the library again once it has
let expecting = 0;
async function soon() {
  if (expecting++) { expecting = 2; return; }
  do {
    expecting = 1;
    let seen = false;
    for (let i = 0; i < 400 && token && expecting === 1; i++) {
      await wait(i < 20 ? 1000 : 3000);
      const s = (await call('/api/state')).is;
      if (s?.scanning) seen = true; else if (s && (seen || i > 20)) break;
    }
  } while (token && expecting > 1);
  expecting = 0;
  if (token) await load();
}
function forget(path) { songs = songs.filter(s => !beneath(s.path, path)); group(); }
function moved(from, to) { for (const s of songs) if (beneath(s.path, from)) s.path = to + s.path.slice(from.length); group(); }

/* ---- covers: at most three at a time, when they come into sight ---- */
const covers = new Map(), waiting = []; let fetching = 0;
function picture(path) {
  if (!covers.has(path)) covers.set(path, new Promise(done => { waiting.push({ path, done }); fetchCovers(); }));
  return covers.get(path);
}
async function fetchCovers() {
  while (fetching < 3 && waiting.length) {
    const { path, done } = waiting.shift(); fetching++;
    (async () => {
      let url = '';
      try { const r = await fetch('/api/cover' + query({ p: path }), { headers: { 'X-Token': token } }); if (r.ok) url = URL.createObjectURL(await r.blob()); else if (r.status !== 404) covers.delete(path); } catch { covers.delete(path); }
      fetching--; done(url); fetchCovers();
    })();
  }
}
const sight = new IntersectionObserver(seen => { for (const e of seen) if (e.isIntersecting) { sight.unobserve(e.target); e.target.wake(); } }, { rootMargin: '300px' });
function disc(path, small) {
  const e = h('span', { className: small ? 'disc small' : 'disc' });
  if (path) { e.wake = async () => { const url = await picture(path); if (url) { e.append(h('img', { src: url, alt: '' })); e.classList.add('cover'); } }; sight.observe(e); }
  return e;
}
// long lists grow while scrolling
function fill(list, items, make, some = 120) {
  let n = 0; const end = h('div');
  const more = () => { list.append(...items.slice(n, n += some).map(make)); if (n < items.length) sight.observe(end); else end.remove(); };
  end.wake = more; more();
  return [list, n < items.length && end];
}

/* ---- views ---- */
const TABS = { albums: 'Albums', artists: 'Artists', songs: 'Songs', folders: 'Folders', playlists: 'Playlists', trash: 'Trash' };
let at = { view: 'albums', arg: '' }, picked = new Map(), turn = 0;
const PARENT = { album: 'albums', artist: 'artists', playlist: 'playlists' };
for (const [id, name] of Object.entries(TABS)) $('tabs').append(h('button', { type: 'button', id: 'tab-' + id, onclick: () => { $('search').value = ''; go(id, id === 'folders' ? 'Music' : ''); } }, name));
function go(view, arg = '') { at = { view, arg }; clear(); scrollTo(0, 0); show(); }
async function show() {
  const mine = ++turn, word = $('search').value.trim().toLowerCase();
  for (const id in TABS) id === (PARENT[at.view] || at.view) ? $('tab-' + id).setAttribute('aria-current', 'page') : $('tab-' + id).removeAttribute('aria-current');
  const kids = await (word ? results(word) : VIEWS[at.view](at.arg));
  if (mine === turn) { $('view').replaceChildren(...[kids].flat().filter(Boolean)); mark(); }
}
let typing; $('search').oninput = () => { clearTimeout(typing); typing = setTimeout(() => { clear(); show(); }, 150); };
const note = (text, ...more) => h('div', { className: 'note' }, h('p', {}, text), ...more);
const empty = () => loaded ? note('No music yet. Drop album folders anywhere on this page, or choose files.', button('Add music', addDialog, 'main')) : note('Reading the library from the Disc…');
const albumCard = a => h('button', { type: 'button', title: a.name, onclick: () => { $('search').value = ''; go('album', a.key); } }, disc(a.songs[0].path), h('strong', {}, a.name), h('span', { className: 'soft' }, a.by));
const grid = list => fill(h('div', { className: 'grid' }), list, albumCard, 60);
function tick(item) {
  return h('label', {}, h('input', { type: 'checkbox', checked: picked.has(item.key), 'aria-label': 'Select ' + item.name, onchange: e => { e.target.checked ? picked.set(item.key, item) : picked.delete(item.key); mark(); } }));
}
const pick = s => ({ key: 'song' + s.id, name: s.title, path: s.path, ids: [s.id], song: true });
function songRow(s, opts = {}) {
  const item = pick(s);
  return h('li', { 'data-key': item.key }, tick(item), opts.no && h('span', { className: 'no' }, s.track || ''), opts.no ? null : disc(s.path, true),
    h('span', { className: 'text' }, h('span', {}, s.title), h('span', { className: 'soft' }, opts.no ? (s.artist !== opts.by ? s.artist : '') : [s.artist, s.album].filter(Boolean).join(', '))), h('span', { className: 'end' }, time(s.ms)));
}
const rows = (list, make) => fill(h('ul', { className: 'rows' }), list, make);
function results(word) {
  const words = word.split(/\s+/), hit = text => { text = text.toLowerCase(); return words.every(w => text.includes(w)); };
  const a = albums.filter(x => hit(x.name + ' ' + x.by)), s = songs.filter(x => hit(x.title + ' ' + x.artist + ' ' + x.album));
  return a.length + s.length ? [a.length && grid(a), a.length && h('br'), ...rows(s, songRow)].flat() : note(`Nothing on the Disc matches "${$('search').value.trim()}".`);
}
const total = list => time(list.reduce((n, s) => n + s.ms, 0));
const VIEWS = {
  albums: () => albums.length ? grid(albums) : songs.length ? note('None of your songs name an album. You find them under Songs and Folders.') : empty(),
  songs: () => songs.length ? rows(songs, songRow) : empty(),
  artists: () => artists.length ? rows(artists, a => h('li', {}, disc(a.songs[0].path, true), h('span', { className: 'text' }, button(a.name, () => go('artist', a.key), 'plain name')), h('span', { className: 'end' }, many(a.songs.length, 'song')))) : empty(),
  artist(key) {
    const a = artists.find(x => x.key === key); if (!a) return go('artists');
    const own = albums.filter(x => x.songs.some(s => a.songs.includes(s))), rest = a.songs.filter(s => !s.album);
    return [h('div', { className: 'top' }, h('div', {}, h('h2', {}, a.name), h('p', { className: 'soft' }, many(own.length, 'album') + ', ' + many(a.songs.length, 'song')))), ...grid(own), h('br'), ...rows(rest, songRow)];
  },
  album(key) {
    const a = albums.find(x => x.key === key); if (!a) return go('albums');
    return [h('div', { className: 'top' }, disc(a.songs[0].path), h('div', {}, h('h2', {}, a.name), h('p', { className: 'soft' }, [a.by, a.year, many(a.songs.length, 'song'), total(a.songs)].filter(Boolean).join(', ')),
      h('div', { className: 'actions' }, button('Add to playlist', () => toPlaylist(a.songs.map(s => s.id))), button('Download', () => download(a.songs.map(s => s.path))), button('Change cover', () => coverDialog(a)), button('Move to Trash', () => trashAlbum(a))))),
      ...rows(a.songs, s => songRow(s, { no: true, by: a.by }))];
  },
  async folders(path) {
    const files = []; let missing = false;
    for (let o = 0; ;) { const r = await read('dir', { p: path, o }); if (r.no) { missing = r.no; break; } files.push(...r.is.files); if (!(o = r.is.next)) break; }
    if (missing === 'gone' && path && path !== 'Music') return go('folders', parent(path)), [];
    const crumbs = h('div', { className: 'crumbs' }, button('Card', () => go('folders'), 'plain'));
    path.split('/').filter(Boolean).forEach((part, i, all) => crumbs.append('/', button(part, () => go('folders', all.slice(0, i + 1).join('/')), 'plain')));
    files.sort((a, b) => (a[0] !== 0) - (b[0] !== 0) || order(a[1], b[1]));
    const known = new Map(); for (const s of songs) known.set(s.path, [...known.get(s.path) || [], s]);
    return [h('div', { className: 'top' }, h('div', {}, crumbs, h('div', { className: 'actions' }, button('New folder', () => newFolder(path)), button('Add music here', addDialog)))),
      files.length ? rows(files, ([kind, name, bytes]) => {
        const p = join(path, name), own = known.get(p) || [], item = { key: 'file' + p, name, path: p, folder: !kind, ids: own.map(s => s.id) };
        return h('li', { 'data-key': item.key }, tick(item), h('span', { className: 'text' }, kind ? h('span', {}, name) : button(name, () => go('folders', p), 'plain name'), own.length === 1 && h('span', { className: 'soft' }, [own[0].title, own[0].artist].filter(Boolean).join(', '))), h('span', { className: 'end' }, kind ? size(bytes) : 'Folder'));
      }) : note(missing && missing !== 'gone' ? WHY[missing] || WHY.failed : 'This folder is empty.')].flat();
  },
  async playlists() {
    const r = await read('playlists'); if (r.no) return note(WHY[r.no] || WHY.failed);
    const make = button('New playlist', async () => { const id = await newPlaylist(); if (id) go('playlist', id); }, r.is.length ? '' : 'main');
    if (!r.is.length) return note('No playlists yet. Make one, then add songs from any album.', make);
    return [h('div', { className: 'actions', style: 'margin: 0 0 1rem' }, make), ...rows(r.is, ([id, name, n, ms]) => h('li', {}, h('span', { className: 'text' }, button(name, () => go('playlist', id), 'plain name')), h('span', { className: 'end' }, many(n, 'song') + (ms ? ', ' + time(ms) : ''))))];
  },
  async playlist(id) {
    const [all, own] = [await read('playlists'), await read('playlist', { id })], me = all.is?.find(p => p[0] === +id);
    if (all.no || own.no || !me) return go('playlists'), [];
    const list = h('ul', { className: 'rows' });
    list.append(...own.is.map(([row, path, title, artist, ms]) => {
      const li = h('li', { 'data-row': row }, h('button', { type: 'button', className: 'grip', 'aria-label': `Move ${title}. Use the arrow keys`, title: 'Drag to move' }, '⠿'), disc(path, true),
        h('span', { className: 'text' }, h('span', {}, title), h('span', { className: 'soft' }, artist)), h('span', { className: 'end hide' }, time(ms)),
        h('button', { type: 'button', 'aria-label': 'Remove ' + title, onclick: async () => { const r = await change('playlist/remove', { id, row: li.dataset.row }); if (r.no) toast(WHY[r.no]); show(); } }, 'Remove'));
      return li;
    }));
    sortable(list, id);
    return [h('div', { className: 'top' }, h('div', {}, h('h2', {}, me[1]), h('p', { className: 'soft' }, many(me[2], 'song') + (me[3] ? ', ' + time(me[3]) : '')),
      h('div', { className: 'actions' }, button('Rename', async () => { if (await ask('Rename playlist', me[1], name => change('playlist/name', { id, name }), 'Rename')) show(); }),
        button('Delete playlist', async () => { if (await sure(`Delete "${me[1]}"?`, 'The songs stay on the Disc. The playlist cannot be brought back.', 'Delete playlist')) { const r = await change('playlist/delete', { id }); r.no ? toast(WHY[r.no]) : (go('playlists'), toast('Playlist deleted')); } })))),
      own.is.length ? list : note('This playlist is empty. Open an album or select songs, then choose Add to playlist.', button('Go to albums', () => go('albums')))];
  },
  async trash() {
    const r = await read('trash'); if (r.no) return note(WHY[r.no] || WHY.failed);
    if (!r.is.length) return note('Trash is empty. What you move here can be put back until you empty it.');
    r.is.sort((a, b) => b[0].padStart(20, 0) < a[0].padStart(20, 0) ? -1 : 1);
    return [h('div', { className: 'top' }, h('div', {}, h('p', {}, 'These still take space on the card until you empty Trash.'),
      h('div', { className: 'actions' }, button('Empty Trash', async () => {
        if (!await sure('Empty Trash?', `${many(r.is.length, 'item')} will be deleted for good.`, 'Delete for good')) return;
        await each(r.is, x => change('trash/drop', { id: x[0] }), x => leaf(x[1]), 'Deleting'); show(); space();
      })))), ...rows(r.is, ([id, path, file, bytes]) => h('li', {}, h('span', { className: 'text' }, h('strong', {}, leaf(path)), h('span', { className: 'soft' }, 'From ' + (parent(path) || 'the card'))), h('span', { className: 'end hide' }, file ? size(bytes) : 'Folder'),
        button('Put back', async () => { const x = await change('trash/back', { id }); toast(x.no === 'exists' ? 'Something else has that name now. Rename it first' : x.no ? WHY[x.no] : `Put back in ${parent(path) || 'the card'}`); if (!x.no) { covers.clear(); load(); } show(); })))];
  },
};

/* ---- selection ---- */
function clear() { picked.clear(); mark(); }
function mark() {
  for (const li of document.querySelectorAll('li[data-key]')) { const on = picked.has(li.dataset.key); li.classList.toggle('on', on); li.querySelector('input').checked = on; }
  const all = [...picked.values()], one = all.length === 1 && all[0], ids = all.flatMap(i => i.ids);
  $('picked').hidden = !all.length;
  if (!all.length) return;
  const files = all.filter(i => !i.folder), paths = [...new Set(all.map(i => i.path))];
  $('picked').replaceChildren(h('span', {}, `${all.length} selected`), ids.length && !all.some(i => i.folder) ? button('Add to playlist', () => toPlaylist(ids)) : '', files.length === all.length ? button('Download', () => download(paths)) : '',
    one ? button('Rename', () => rename(one)) : '', button('Move', () => moveTo(paths)), button('Move to Trash', () => trash(paths)), button('Clear selection', clear));
}

/* ---- dialogs ---- */
function dialog(title, body, actions) {
  const d = h('dialog', {}, h('h2', {}, title), ...body, actions.length ? h('div', { className: 'actions' }, ...actions) : '');
  d.addEventListener('close', () => d.remove());
  document.body.append(d); d.showModal();
  return d;
}
const closeAll = () => document.querySelectorAll('dialog').forEach(d => d.close());
function sure(title, text, yes) {
  return new Promise(done => { const d = dialog(title, [h('p', {}, text)], [button('Cancel', () => d.close()), button(yes, () => { done(true); d.close(); }, 'main')]); d.onclose = () => done(false); });
}
// asks for a name until `act` takes it; the answer of `act`, or undefined
function ask(title, value, act, yes) {
  return new Promise(done => {
    const input = h('input', { type: 'text', value, 'aria-label': title, maxLength: 120 }), warn = h('p', { className: 'warn', role: 'alert' }), ok = h('button', { className: 'main' }, yes);
    const form = h('form', { onsubmit: async e => {
      e.preventDefault(); const name = input.value.trim(); if (!name) return;
      ok.disabled = true; const r = await act(name); ok.disabled = false;
      if (!token) return;
      if (r.no) { warn.textContent = WHY[r.no] || WHY.failed; input.focus(); return; }
      done(r); d.close();
    } }, input, warn, h('div', { className: 'actions' }, button('Cancel', () => d.close()), ok));
    const d = dialog(title, [form], []);
    d.onclose = () => done(); input.select();
  });
}
let hush;
function toast(text, action, act) {
  clearTimeout(hush); $('toast').hidden = false;
  $('toast').replaceChildren(h('p', {}, text || WHY.failed), action ? button(action, () => { $('toast').hidden = true; act(); }) : '');
  hush = setTimeout(() => { $('toast').hidden = true; }, action ? 10000 : 5000);
}
// one request per item, with progress; what failed is named
async function each(items, act, name, doing) {
  let bad = [];
  for (let i = 0; i < items.length && token; i++) {
    if (items.length > 3) work(`${doing} ${i + 1} of ${items.length}`, i * 100 / items.length);
    const r = await act(items[i]);
    if (r.no) bad.push([name(items[i]), r.no]);
    if (r.no === 'refused' || r.no === 'net') { break; }
  }
  if (items.length > 3 && !running) $('work').hidden = true;
  if (bad.length) toast(bad.length === 1 ? `${bad[0][0]}: ${WHY[bad[0][1]] || WHY.failed}` : `${bad.length} of ${items.length} failed. ${WHY[bad[0][1]] || WHY.failed}`);
  return !bad.length;
}

/* ---- changing things ---- */
async function trash(paths) {
  const ids = [];
  const ok = await each(paths, async p => { const r = await change('trash/add', { p }); if (!r.no) { ids.push(r.is); forget(p); } return r; }, leaf, 'Moving to Trash');
  clear(); show(); space();
  if (ok) toast(`${paths.length === 1 ? leaf(paths[0]) : many(paths.length, 'item')} moved to Trash`, 'Undo', async () => { await each(ids, id => change('trash/back', { id }), () => 'Undo', 'Putting back'); covers.clear(); await load(); });
}
// a folder that holds nothing but this album goes as a whole, with its cover
async function trashAlbum(a) {
  const own = new Set(a.songs.map(s => s.path)), out = [];
  for (const dir of new Set([...own].map(parent))) {
    const inside = [...own].filter(p => parent(p) === dir), r = dir && dir !== 'Music' ? await read('dir', { p: dir, o: 0 }) : { no: 'x' };
    const whole = !r.no && !r.is.next && r.is.files.every(f => f[0] !== 0 && (f[0] !== 2 || own.has(join(dir, f[1]))));
    out.push(...whole ? [dir] : inside);
  }
  await trash(out);
}
async function rename(item) {
  const name = leaf(item.path), dot = item.folder ? -1 : name.lastIndexOf('.'), end = dot > 0 ? name.slice(dot) : '';
  const r = await ask(item.folder ? 'Rename folder' : 'Rename file', end ? name.slice(0, dot) : name, async to => {
    const path = join(parent(item.path), to.normalize('NFC') + end), x = await change('move', { p: item.path, to: path });
    if (!x.no) moved(item.path, path);
    return x;
  }, 'Rename');
  if (r) { clear(); show(); toast('Renamed. Titles come from the song files, so those stay the same'); }
}
async function newFolder(path) {
  if (await ask('New folder', '', name => change('mkdir', { p: join(path, name.normalize('NFC')) }), 'Create')) show();
}
function moveTo(paths) {
  const list = h('ul', { className: 'rows' }), where = h('p', { className: 'soft' }); let here = parent(paths[0]);
  const open = async path => {
    here = path; where.textContent = path || 'Card'; list.replaceChildren();
    const files = []; for (let o = 0; ;) { const r = await read('dir', { p: path, o }); if (r.no) break; files.push(...r.is.files); if (!(o = r.is.next)) break; }
    if (here !== path) return;
    if (path) list.append(h('li', {}, button('Up one folder', () => open(parent(path)), 'plain')));
    list.append(...files.filter(f => !f[0] && !paths.includes(join(path, f[1]))).sort((a, b) => order(a[1], b[1])).map(f => h('li', {}, button(f[1], () => open(join(path, f[1])), 'plain'))));
  };
  const d = dialog(paths.length === 1 ? `Move ${leaf(paths[0])}` : `Move ${many(paths.length, 'item')}`, [where, list], [button('New folder', async () => { let to = here; await ask('New folder', '', async name => { const p = join(here, name.normalize('NFC')), r = await change('mkdir', { p }); if (!r.no) to = p; return r; }, 'Create'); open(to); }),
    button('Cancel', () => d.close()), button('Move here', async () => {
      d.close();
      const to = here, some = paths.filter(p => parent(p) !== to);
      const ok = await each(some, async p => { const path = join(to, leaf(p)), r = await change('move', { p, to: path }); if (!r.no) moved(p, path); return r; }, leaf, 'Moving');
      clear(); show(); if (ok && some.length) toast(`Moved to ${to || 'the card'}`);
    }, 'main')]);
  open(here);
}
async function newPlaylist() { const r = await ask('New playlist', '', name => change('playlist/new', { name }), 'Create'); return r && r.is; }
async function toPlaylist(ids) {
  const r = await read('playlists'); if (r.no) return toast(WHY[r.no]);
  const put = async (id, name) => {
    let added = 0; closeAll();
    for (let i = 0; i < ids.length; i += 100) { const x = await change('playlist/add', { id, songs: ids.slice(i, i + 100).join(',') }); if (x.no) return toast(WHY[x.no]); added += +x.is; }
    clear(); toast(added ? `${many(added, 'song')} added to ${name}` : `Already in ${name}`, 'Open', () => go('playlist', id));
  };
  const fresh = async () => { let name; const x = await ask('New playlist', '', n => change('playlist/new', { name: name = n }), 'Create'); if (x) put(x.is, name); };
  if (!r.is.length) return fresh();
  const d = dialog(`Add ${many(ids.length, 'song')} to`, [h('ul', { className: 'rows' }, r.is.map(([id, name, n]) => h('li', {}, button(name, () => put(id, name), 'plain'), h('span', { className: 'end' }, many(n, 'song')))))], [button('Cancel', () => d.close()), button('New playlist', fresh, 'main')]);
}
// drag by the grip with mouse, finger or pen; or the arrow keys on it
function sortable(list, id) {
  const place = async li => {
    const to = [...list.children].indexOf(li), r = await change('playlist/move', { id, row: li.dataset.row, to });
    if (r.no) toast(WHY[r.no]);
    const now = await read('playlist', { id }); if (now.no || now.is.length !== list.children.length) return show();
    [...list.children].forEach((e, i) => { e.dataset.row = now.is[i][0]; });       // places keep their row, songs change theirs
    if (r.no) show();
  };
  let busy = Promise.resolve(); const later = li => { busy = busy.then(() => place(li)); };
  list.onkeydown = e => {
    const li = e.target.closest('.grip')?.parentNode, next = e.key === 'ArrowUp' ? li?.previousSibling : e.key === 'ArrowDown' ? li?.nextSibling : null;
    if (!li || !next) return;
    e.preventDefault(); e.key === 'ArrowUp' ? next.before(li) : next.after(li); e.target.focus(); later(li);
  };
  list.onpointerdown = e => {
    const grip = e.target.closest('.grip'); if (!grip || e.button) return;
    const li = grip.parentNode, from = [...list.children].indexOf(li); let y = e.clientY, scroll;
    e.preventDefault(); grip.focus(); list.setPointerCapture(e.pointerId); li.classList.add('held');
    const settle = () => {
      for (;;) {
        const box = li.getBoundingClientRect(), up = li.previousSibling, down = li.nextSibling;
        if (up && y < box.top - 1 && y < up.getBoundingClientRect().bottom - box.height / 3) up.before(li);
        else if (down && y > box.bottom + 1 && y > down.getBoundingClientRect().top + box.height / 3) down.after(li);
        else break;
      }
    };
    scroll = setInterval(() => { const edge = y < 110 ? y - 110 : y > innerHeight - 90 ? y - innerHeight + 90 : 0; if (edge) { scrollBy(0, edge / 5); settle(); } }, 16);
    list.onpointermove = m => { y = m.clientY; settle(); };
    list.onpointerup = list.onpointercancel = () => { clearInterval(scroll); li.classList.remove('held'); list.onpointermove = list.onpointerup = list.onpointercancel = null; if ([...list.children].indexOf(li) !== from) later(li); };
  };
}
async function coverDialog(a) {
  const dirs = [...new Set(a.songs.map(s => parent(s.path)))]; let old = 0;
  for (const p of dirs) { const r = await read('dir', { p, o: 0 }); if (!r.no) old += r.is.files.filter(f => COVER.test(f[1])).length; }
  const inside = !old && await picture(a.songs[0].path);
  const shared = dirs.some(d => !d || d === 'Music' || songs.some(s => parent(s.path) === d && !a.songs.includes(s)));
  const d = dialog('Change cover', [h('p', {}, inside ? 'These songs carry their own cover inside the files, and the Disc shows that one first. A new cover is saved in the folder but may not appear.' : 'The picture is saved as cover.jpg next to the songs. A cover already there moves to Trash.'),
    shared && h('p', {}, 'Other songs in the same folder without a cover of their own will show it too.')].filter(Boolean),
    [button('Cancel', () => d.close()), button('Choose a picture', () => { d.close(); $('pickcover').onchange = e => { const f = e.target.files[0]; if (f) setCover(a, dirs, f, inside); e.target.value = ''; }; $('pickcover').click(); }, 'main')]);
}
async function setCover(a, dirs, file, inside) {
  let blob;
  try {
    const pic = await createImageBitmap(file), k = Math.min(1, 1000 / Math.max(pic.width, pic.height)), c = h('canvas', { width: Math.max(1, Math.round(pic.width * k)), height: Math.max(1, Math.round(pic.height * k)) }), g = c.getContext('2d');
    g.fillStyle = '#fff'; g.fillRect(0, 0, c.width, c.height); g.drawImage(pic, 0, 0, c.width, c.height);
    blob = await new Promise(done => c.toBlob(done, 'image/jpeg', .9));
  } catch { return toast("This browser can't open that picture. Try a JPEG or PNG"); }
  for (const dir of dirs) {
    const r = await read('dir', { p: dir, o: 0 }); if (r.no) return toast(WHY[r.no]);
    for (const f of r.is.files) if (COVER.test(f[1])) { const x = await change('trash/add', { p: join(dir, f[1]) }); if (x.no) return toast(WHY[x.no]); }
    const no = await put({ path: 'cover.jpg', dir, file: blob }, 1, 1, 0, blob.size); if (no) return toast(WHY[no]);
  }
  call('/done', 'POST'); soon();
  if (!inside) { const url = URL.createObjectURL(blob); for (const s of a.songs) covers.set(s.path, Promise.resolve(url)); }
  show(); toast('Cover saved');
}
async function download(paths) {
  const big = [];
  await each(paths, async p => {
    const t = await call('/api/ticket' + query({ p }), 'POST'); if (t.no) return t;
    const save = href => h('a', { href, download: leaf(p) }).click();
    try {
      const r = await fetch('/get/' + t.is); if (!r.ok) return { no: 'gone' };
      if (+r.headers.get('content-length') > 6e8) { r.body.cancel(); const again = await call('/api/ticket' + query({ p }), 'POST'); if (again.no) return again; save('/get/' + again.is); return {}; }   // too big to hold: the browser saves it by itself
      const url = URL.createObjectURL(await r.blob()); save(url); setTimeout(() => URL.revokeObjectURL(url), 60000);
      return {};
    } catch { return { no: 'net' }; }
  }, leaf, 'Downloading');
}

/* ---- sending files ---- */
let queue = [], failed = [], running = false, sent = 0, bytes = 0, place = 0, added = 0, there = 0;
function work(text, percent) {
  $('work').hidden = false; $('work').querySelector('p').textContent = text;
  const bar = $('work').querySelector('.bar'); bar.firstChild.style.width = percent + '%'; bar.setAttribute('aria-valuenow', Math.floor(percent));
}
function row(name, text, bad) {                                    // newest first; the last 200
  const list = $('sendlist');
  list.prepend(h('li', {}, h('span', { className: 'text' }, h('span', {}, name)), h('span', { className: bad ? 'end bad' : 'end' }, text)));
  if (list.children.length > 200) list.lastChild.remove();
}
const progress = (now, name) => work(`${place} of ${place + queue.length}: ${name} (${size(sent + now)} of ${size(bytes)})`, bytes ? (sent + now) * 100 / bytes : 0);
const target = job => query({ p: job.path, ...job.dir == null ? {} : { d: job.dir } });
function put(job, i, n, b, t, moving) {
  return new Promise(done => {
    const x = new XMLHttpRequest();
    x.open('PUT', '/file' + target(job) + `&i=${i}&n=${n}&b=${b}&t=${t}`);
    x.setRequestHeader('X-Token', token);
    if (moving) x.upload.onprogress = e => moving(e.loaded);
    x.onload = () => done(x.status === 200 ? '' : x.responseText);
    x.onerror = x.onabort = () => done('net');
    x.send(job.file);
  });
}
async function sendOne(job) {
  for (let tries = 0; ;) {
    let { no } = await call('/check' + target(job) + '&s=' + job.file.size);
    if (!no) no = await put(job, place, place + queue.length, sent, bytes, now => progress(now, leaf(job.path)));
    if (no === 'busy') { work('Waiting: the Disc is receiving from someone else', 0); await wait(2000); continue; }
    if (no !== 'net' || ++tries === 4) return no;
    work('Connection lost. Trying again…', 0); await wait(1500 * tries);
  }
}
async function send() {
  if (running || !token || !queue.length) return;
  running = true; $('again').hidden = $('closework').hidden = true;
  while (queue.length && token) {
    const job = queue.shift();
    place++; progress(0, leaf(job.path));
    const no = await sendOne(job);
    if (no === 'token' || (no === 'net' && (await call('/api/state')).no === 'net') || !token) { queue.unshift(job); place--; lost(); break; }
    sent += job.file.size;
    if (!no) { added++; row(job.path, 'Added'); }
    else if (no === 'exists') { there++; row(job.path, 'Already on the Disc'); }
    else { failed.push(job); row(job.path, WHY[no] || WHY.failed, true); }
  }
  running = false;
  if (!token) { $('work').hidden = true; return; }
  call('/done', 'POST');
  work([many(added, 'file') + ' added', there && there + ' already there', failed.length && failed.length + ' failed'].filter(Boolean).join(', ') + (added ? '. The Disc is updating its library.' : '.'), 100);
  $('again').hidden = !failed.length; $('closework').hidden = false;
  if (added) soon();
  if (at.view === 'folders') show();
  sent = bytes = place = added = there = 0; space();
}
$('closework').onclick = () => { $('work').hidden = true; $('sendlist').replaceChildren(); failed = []; };
$('again').onclick = () => { const jobs = failed; failed = []; queueUp(jobs, true); };
function queueUp(jobs, again) {
  const good = jobs.filter(j => GOOD.test(j.path) && !/(^|\/)\./.test(j.path)), other = jobs.length - good.length;
  const dir = at.view === 'folders' && !$('search').value.trim() ? at.arg : null;
  if (other) { row(many(other, 'file'), 'Skipped: not music'); if (!good.length && !running) { work('Nothing to send: none of these are music files', 0); $('closework').hidden = false; } }
  for (const j of good) { if (!again) { j.path = j.path.normalize('NFC'); j.dir = dir; } bytes += j.file.size; }
  queue.push(...good); send();
}
const goal = () => at.view === 'folders' && !$('search').value.trim() ? at.arg || 'the card' : 'Music';
function addDialog() {
  const phone = /iPhone|iPad|Android/.test(navigator.userAgent);
  const d = dialog('Add music', [h('p', {}, `Songs go into ${goal()}. Nothing already there is replaced.`), h('p', { className: 'soft' }, phone ? 'Keep this page open while songs are sent.' : 'You can also drop songs or album folders anywhere on this page.')],
    [button('Cancel', () => d.close()), !phone && button('Choose a folder', () => { d.close(); $('pickdir').click(); }), button('Choose songs', () => { d.close(); $('pick').click(); }, 'main')].filter(Boolean));
}
$('add').onclick = addDialog;
for (const input of [$('pick'), $('pickdir')]) input.onchange = () => { queueUp([...input.files].map(file => ({ file, path: file.webkitRelativePath || file.name }))); input.value = ''; };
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
for (const type of ['dragover', 'dragenter']) addEventListener(type, e => { e.preventDefault(); if (token) { document.body.dataset.drop = 'Drop to add to ' + goal(); document.body.classList.add('over'); } });
addEventListener('dragleave', e => { if (!e.relatedTarget) document.body.classList.remove('over'); });
addEventListener('drop', async e => {
  e.preventDefault(); document.body.classList.remove('over');
  if (!token) return;
  const entries = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean), out = [];
  for (const entry of entries) await walk(entry, out);
  queueUp(out.sort((a, b) => order(a.path, b.path)));
});
addEventListener('beforeunload', e => { if (running) e.preventDefault(); });
link();
</script>
)html";
#endif
