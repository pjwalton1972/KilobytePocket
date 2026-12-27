// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
'use strict';
const $ = id => document.getElementById(id);
let state = {}, folder = '', files = [], stopping = null, busy = false, saidFor = 0;

async function api(what, body, method = 'POST') {
  const r = await fetch('/api/' + what, method === 'GET' ? {} : { method, body: JSON.stringify(body || {}) });
  const v = await r.json().catch(() => ({ error: 'Kilobyte Pocket Link has stopped. Start it again.' }));
  if (!r.ok) throw new Error(v.error);
  return v;
}
function say(s) {
  $('said').textContent = s; $('said').hidden = false;
  clearTimeout(saidFor); saidFor = setTimeout(() => $('said').hidden = true, 6000);
}
const trying = f => async (...a) => { try { return await f(...a); } catch (e) { say(e.message); } };

// A question in a box. What was typed, or true, or null for no.
function box(title, text, yes, typed) {
  $('boxTitle').textContent = title; $('boxText').textContent = text; $('boxText').hidden = !text; $('boxYes').textContent = yes;
  $('boxIn').hidden = typed === undefined; $('boxIn').value = typed || '';
  const d = $('box');
  d.returnValue = '';
  d.showModal();
  if (typed !== undefined) { $('boxIn').focus(); const dot = typed.lastIndexOf('.'); $('boxIn').setSelectionRange(0, dot > 0 ? dot : typed.length); } else $('boxYes').focus();
  return new Promise(done => d.addEventListener('close', () => done(d.returnValue ? typed === undefined ? true : $('boxIn').value.trim() || null : null), { once: true }));
}
$('boxIn').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); $('box').close('yes'); } });

const howBig = n => n < 1000 ? n + ' bytes' : n < 1e6 ? (n / 1024).toFixed(n < 10240 ? 1 : 0) + ' KB' : n < 1e9 ? (n / 1048576).toFixed(1) + ' MB' : (n / 1073741824).toFixed(1) + ' GB';
function howLong(s) { return s < 60 ? Math.max(1, Math.round(s)) + ' s' : s < 3600 ? Math.round(s / 60) + ' min' : (s / 3600).toFixed(1) + ' hours'; }

// ---- how things are

function show() {
  const s = state;
  document.title = s.connected ? 'Psion - Kilobyte Pocket Link' : 'Kilobyte Pocket Link';
  $('status').textContent = !s.connected ? 'No Psion is connected' : `Connected by ${s.way}. ${howBig(s.info.free * 1024)} free on the card. ${s.info.mains ? 'On the mains' : 'On batteries'}.`;
  $('connect').hidden = s.connected; $('files').hidden = !s.connected;
  $('clock').hidden = !s.connected || Math.abs(s.info.behind) < 60;
  const names = s.ports.includes(s.port) || !s.port ? s.ports : [s.port, ...s.ports];
  if (document.activeElement !== $('port')) {
    $('port').replaceChildren(new Option(names.length ? 'Choose one' : 'There are no ports. Is it plugged in?', ''), ...names.map(n => new Option(n, n, false, n === s.port)));
  }
  $('cable').textContent = !s.port ? '' : s.cable === 'ready' ? 'Ready. Waiting for the Psion.' : s.cable || 'Opening it…';
  $('air').hidden = !s.wifi || !!s.air; $('airNote').textContent = !s.wifi ? 'It\u2019s turned off in Settings.' : s.air;
  $('address').textContent = s.address || 'This computer isn\u2019t on a network';
  $('code').textContent = s.code; $('code').hidden = !s.code; $('pair').textContent = s.code ? 'Another code' : 'Pair by WiFi';
  $('wifi').checked = s.wifi; $('stay').checked = s.stay; $('saves').textContent = s.saves; $('version').textContent = s.version;
  $('paired').textContent = s.paired === 1 ? 'One Psion is paired.' : s.paired ? s.paired + ' Psions are paired.' : 'No Psions are paired yet.'; $('forget').hidden = !s.paired;
  const j = s.job;
  $('job').hidden = !j;
  if (j) {
    $('jobName').textContent = j.name;
    $('jobHow').textContent = (j.out ? 'going to the Psion' : 'coming from the Psion') + (j.size ? `, ${howBig(j.done)} of ${howBig(j.size)}` : '') + (j.rate && j.done < j.size ? `, ${howLong((j.size - j.done) / j.rate)} left` : '');
    $('jobBar').value = j.size ? j.done / j.size : 0;
  }
}
async function watch() {
  for (;;) {
    try {
      const was = state.connected;
      state = await api('state?seen=' + (state.seen ?? -1), null, 'GET');
      show();
      if (state.connected && !was) { folder = ''; list(); }
    } catch (e) {
      $('status').textContent = 'Kilobyte Pocket Link has stopped. Start it again.';
      await new Promise(r => setTimeout(r, 2000));
    }
  }
}

// ---- files

const PICTURES = { folder: 'M2 5h8l2 2h10v13H2z', file: 'M5 2h9l5 5v15H5zM14 3v5h4z' };
function picture(kind) {
  const s = document.createElementNS('http://www.w3.org/2000/svg', 'svg'), p = document.createElementNS('http://www.w3.org/2000/svg', 'path');
  s.setAttribute('viewBox', '0 0 24 24'); s.setAttribute('aria-hidden', 'true'); p.setAttribute('d', PICTURES[kind]); s.append(p);
  return s;
}
function el(name, className, ...inside) { const e = document.createElement(name); if (className) e.className = className; e.append(...inside); return e; }
function button(label, f, about) { const b = el('button', 'plain', label); if (about) b.setAttribute('aria-label', label + ' ' + about); b.onclick = trying(f); return b; }
const inside = n => folder ? folder + '/' + n : n;

const list = trying(async () => {
  const here = folder;
  const got = await api('list?path=' + encodeURIComponent(here), null, 'GET').catch(e => { if (here) { folder = ''; list(); } throw e; });
  if (here !== folder) return;
  files = got;
  const steps = folder ? folder.split('/') : [];
  $('where').replaceChildren(...['The card', ...steps].map((n, i) => { const b = el('button', '', n); b.onclick = () => { folder = steps.slice(0, i).join('/'); list(); }; return el('li', '', b); }));
  $('list').replaceChildren(...files.map(f => {
    let name = f.name;
    if (f.folder) { name = el('button', '', f.name); name.onclick = () => { folder = inside(f.name); list(); }; }
    const row = el('div', f.folder ? 'file' : 'file plainFile', picture(f.folder ? 'folder' : 'file'), el('span', 'name', name),
      el('span', 'num', f.folder ? '' : howBig(f.size)), el('span', 'when', f.when.startsWith('0001') ? '' : new Date(f.when).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' })),
      el('span', 'does', button('Save', () => save(f), f.name), button('Rename', () => rename(f), f.name), button('Delete', () => gone(f), f.name)));
    row.children[1].title = f.name;
    return row;
  }));
  if (!files.length) $('list').append(el('p', 'empty', 'There\u2019s nothing in here.'));
});

async function working(f) {
  if (busy) { say('Something\u2019s still being copied'); return; }
  busy = true;
  stopping = new AbortController();
  try { return await f(stopping.signal); }
  catch (e) { if (e.name === 'AbortError') say('Stopped'); else throw e; }
  finally { busy = false; stopping = null; }
}
$('stop').onclick = () => stopping && stopping.abort();

const save = f => working(async signal => {
  const r = await fetch('/api/save', { method: 'POST', signal, body: JSON.stringify({ path: inside(f.name), folder: f.folder }) }), v = await r.json();
  if (!r.ok) throw new Error(v.error);
  say(`${v} is in ${state.saves}`);
});
async function rename(f) {
  const n = await box('Rename ' + f.name, '', 'Rename', f.name);
  if (n && n !== f.name) { await api('rename', { path: inside(f.name), to: n }); list(); }
}
async function gone(f) {
  if (await box(`Delete ${f.name}?`, f.folder ? 'Everything in it goes too. It can\u2019t be undone.' : 'It can\u2019t be undone.', 'Delete')) { await api('delete', { path: inside(f.name), folder: f.folder }).finally(list); }
}
$('fresh').onclick = trying(async () => { const n = await box('New folder', '', 'Make it', ''); if (n) { await api('folder', { path: inside(n) }); list(); } });

// all: [where it goes, below this folder, and the file]
const send = all => working(async signal => {
  if (!all.length) return;
  const base = folder, have = new Map(files.map(f => [f.name.toLowerCase(), f]));
  const there = all.filter(([p]) => !p.includes('/') && have.has(p.toLowerCase()));
  if (there.length && !await box(there.length === 1 ? `Replace ${there[0][0]}?` : `Replace ${there.length} files?`, 'There\u2019s one with that name on the card already.', 'Replace')) all = all.filter(x => !there.includes(x));
  const made = new Set([...have.values()].filter(f => f.folder).map(f => f.name.toLowerCase()));
  let sent = 0;
  try {
    for (const [i, [p, file]] of all.entries()) {
      const steps = p.split('/');
      for (let k = 1; k < steps.length; k++) {
        const d = steps.slice(0, k).join('/');
        if (made.has(d.toLowerCase())) continue;
        made.add(d.toLowerCase());
        await api('folder', { path: (base ? base + '/' : '') + d }).catch(() => {});       // it may be there already
      }
      const q = new URLSearchParams({ path: (base ? base + '/' : '') + p, when: file.lastModified, last: i === all.length - 1 ? 'yes' : '' });
      const r = await fetch('/api/put?' + q, { method: 'PUT', body: file, signal }), v = await r.json();
      if (!r.ok) throw new Error(`${file.name}: ${v.error}`);
      sent++;
    }
    if (sent) say(sent === 1 ? `${all[0][1].name} is on the Psion` : `${sent} files are on the Psion`);
  } finally { list(); }
});
$('up').onclick = () => $('pick').click();
$('pick').onchange = trying(async () => { const l = [...$('pick').files].map(f => [f.name, f]); $('pick').value = ''; await send(l); });

async function walk(e, at, out) {
  if (e.isFile) { out.push([at + e.name, await new Promise((y, n) => e.file(y, n))]); return; }
  const r = e.createReader();
  for (let l; (l = await new Promise((y, n) => r.readEntries(y, n))).length;) for (const x of l) if (!x.name.startsWith('.')) await walk(x, at + e.name + '/', out);
}
addEventListener('dragover', e => { e.preventDefault(); if (state.connected) $('list').classList.add('over'); });
addEventListener('dragleave', e => { if (!e.relatedTarget) $('list').classList.remove('over'); });
addEventListener('drop', trying(async e => {
  e.preventDefault(); $('list').classList.remove('over');
  if (!state.connected) return;
  const l = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry()).filter(Boolean), out = [];
  for (const x of l) await walk(x, '', out);
  await send(out);
}));

// ---- the rest

$('port').onchange = trying(() => api('serial', { port: $('port').value }));
$('pair').onclick = trying(() => api('code'));
$('clock').onclick = trying(async () => { await api('clock'); say('The Psion\u2019s clock is right now'); });
$('settings').onclick = () => { $('options').hidden = !$('options').hidden; $('settings').setAttribute('aria-expanded', !$('options').hidden); if (!$('options').hidden) $('options').scrollIntoView({ behavior: 'smooth' }); };
$('wifi').onchange = trying(() => api('wifi', { on: $('wifi').checked }));
$('stay').onchange = trying(() => api('stay', { on: $('stay').checked }));
$('reveal').onclick = trying(() => api('saves'));
$('forget').onclick = trying(async () => { if (await box('Forget every Psion?', 'Each one has to be connected by cable, or paired with a code, before it can use WiFi again.', 'Forget them')) await api('forget'); });
$('quit').onclick = trying(async () => { await api('quit'); window.close(); });
watch();
