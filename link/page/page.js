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
// One of several: [what it gives, what it says]. Null for none of them.
function choose(title, text, all) {
  $('choiceTitle').textContent = title; $('choiceText').textContent = text;
  $('choices').replaceChildren(...[['', 'Cancel'], ...all].map(([v, w]) => { const b = document.createElement('button'); b.value = v; b.textContent = w; if (!v) b.className = 'plain'; return b; }));
  const d = $('choice');
  d.returnValue = '';
  d.showModal();
  return new Promise(done => d.addEventListener('close', () => done(d.returnValue || null), { once: true }));
}
$('boxIn').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); $('box').close('yes'); } });

const day = s => new Date(s.replace(' ', 'T') + 'Z').toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' });
const howBig = n => n < 1000 ? n + ' bytes' : n < 1e6 ? (n / 1024).toFixed(n < 10240 ? 1 : 0) + ' KB' : n < 1e9 ? (n / 1048576).toFixed(1) + ' MB' : (n / 1073741824).toFixed(1) + ' GB';
function howLong(s) { return s < 60 ? Math.max(1, Math.round(s)) + ' s' : s < 3600 ? Math.round(s / 60) + ' min' : (s / 3600).toFixed(1) + ' hours'; }

// ---- how things are

function show() {
  const s = state;
  document.title = s.connected ? 'Psion - Kilobyte Pocket Link' : 'Kilobyte Pocket Link';
  $('status').textContent = !s.connected ? s.online ? `The Psion is using this as a modem, and is connected to ${s.online}` : 'No Psion is connected' : `Connected by ${s.way}. ${howBig(s.info.free * 1024)} free on the card. ${s.info.mains ? 'On the mains' : 'On batteries'}.`;
  $('connect').hidden = s.connected; $('files').hidden = !s.connected;
  $('turned').hidden = !s.turned;
  if (s.turned) $('turned').textContent = `Something at ${s.turned.From} tried to connect at ${new Date(s.turned.When).toLocaleTimeString([], { timeStyle: 'short' })}, ` + (s.turned.Out ? 'and is being kept out for a while, for trying too often without being paired. Pair by WiFi lets it try again, with a new code.' : 'but isn\u2019t paired with this, or had an old code. Pair by WiFi gives you a new one.');
  $('newer').hidden = !s.newer;
  if (s.newer) $('newerHow').textContent = `It\u2019s from ${day(s.newer)}, and the one that\u2019s there is from ${day(s.info.pocket)}.`;
  $('backedWhen').textContent = s.copying ? 'Copying\u2026' : s.backedUp ? `Last backed up ${new Date(s.backedUp).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' })}.` : 'This card hasn\u2019t been backed up here yet.';
  $('putBack').hidden = $('showBackup').hidden = !s.backedUp;
  $('backUp').disabled = $('putBack').disabled = $('update').disabled = !!s.copying;
  $('clock').hidden = !s.connected || Math.abs(s.info.behind) < 60;
  const names = s.ports.includes(s.port) || !s.port ? s.ports : [s.port, ...s.ports];
  if (document.activeElement !== $('port')) {
    $('port').replaceChildren(new Option(names.length ? 'Choose one' : 'There are no ports. Is it plugged in?', ''), ...names.map(n => new Option(n, n, false, n === s.port)));
  }
  if (s.phone && !$('plug').hidden) {
    $('plug').hidden = $('port').hidden = $('portName').hidden = $('staying').hidden = $('hint').hidden = true; $('plugPhone').hidden = false;
    for (const e of document.querySelectorAll('.here')) e.textContent = 'phone';
  }
  $('cable').textContent = s.phone ? !s.usb ? 'No adapter is plugged in.' : s.cable === 'ready' ? `Ready, with the ${s.usb}. Waiting for the Psion.` : s.cable || `Opening the ${s.usb}\u2026` : !s.port ? '' : s.cable === 'ready' ? 'Ready. Waiting for the Psion.' : s.cable || 'Opening it…';
  $('air').hidden = !s.wifi || !!s.air; $('airNote').textContent = !s.wifi ? 'It\u2019s turned off in Settings.' : s.air;
  $('address').textContent = s.address || (s.phone ? 'This phone isn\u2019t on WiFi, and its hotspot is off' : 'This computer isn\u2019t on a network');
  $('code').textContent = s.code; $('code').hidden = !s.code; $('pair').textContent = s.code ? 'Another code' : 'Pair by WiFi';
  $('wifi').checked = s.wifi; $('stay').checked = s.stay; $('saves').textContent = s.saves; $('version').textContent = s.version;
  $('modem').checked = s.modem; $('internet').checked = s.internet; $('outside').hidden = !s.internet;
  $('noBrowser').hidden = s.browser;
  people(s); dates(s);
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

// ---- Psions, the web and email

let shown = '';                                      // these are only drawn again when they've changed
function people(s) {
  if (!webLoaded) loadWeb();
  const now = JSON.stringify([s.psions, s.accounts, s.here]);
  if (now === shown) return;
  shown = now;
  const name = id => (s.psions.find(p => p.ID === id) || { Name: 'A Psion that\u2019s gone' }).Name;
  $('nobody').hidden = !!s.psions.length;
  $('psions').replaceChildren(...s.psions.map(p => {
    const how = p.ID === s.here ? 'Connected' : p.Busy ? 'Here now' : 'Last here ' + new Date(p.Seen).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' });
    return el('div', 'thing', el('div', 'about', el('b', '', p.Name), el('span', 'note', how)), button('Rename', async () => { const n = await box('Rename ' + p.Name, '', 'Rename', p.Name); if (n) await api('name', { ID: p.ID, Name: n }); }, p.Name),
      button('Remove', async () => { if (await box(`Remove ${p.Name}?`, 'Its email accounts and what websites know it by go from here too. Nothing on the Psion does. It\u2019ll need the cable or a code to come back.', 'Remove')) await api('remove', { ID: p.ID }); }, p.Name));
  }));
  $('accounts').replaceChildren(...s.accounts.map(a => el('div', 'thing', el('div', 'about', el('b', '', a.Address), el('span', 'note', (a.Name ? a.Name + ', ' : '') + 'on ' + name(a.Psion))),
    button('Change', () => change(a), a.Address),
    button('Remove', async () => { if (await box(`Remove ${a.Address}?`, 'The mailbox itself isn\u2019t touched.', 'Remove')) await api('maildel', { ID: a.ID }); }, a.Address))));
  $('noPsion').hidden = !!s.psions.length; $('account').hidden = !s.psions.length;
  const f = $('account').elements.Psion, was = f.value;
  f.replaceChildren(...s.psions.map(p => new Option(p.Name, p.ID)));
  f.value = s.psions.some(p => p.ID === was) ? was : (s.here || (s.psions[0] || {}).ID || '');
  f.parentElement.hidden = s.psions.length < 2;
}

const appPassword = a => /@(gmail|googlemail)\.com$/i.test(a) ? 'Google needs an app password here, not your usual one. Make one at myaccount.google.com/apppasswords.' : /@(yahoo|ymail|rocketmail)\.[a-z.]+$|@(aol|aim)\.com$/i.test(a) ? 'Yahoo needs an app password here, not your usual one. Make one on its Account security page.' : /@(outlook|hotmail|live|msn)\.[a-z.]+$/i.test(a) ? 'Microsoft doesn\u2019t let programs like this one sign in with a password, so this may not work.' : '';
$('account').elements.Address.oninput = e => { const s = appPassword(e.target.value.trim()); $('hintMail').textContent = s; $('hintMail').hidden = !s; };
$('account').onsubmit = trying(async e => {
  e.preventDefault();
  const f = $('account'), v = {}, b = f.querySelector('p button');
  for (const x of f.elements) if (x.name) v[x.name] = x.type === 'checkbox' ? x.checked : x.type === 'password' ? x.value : x.value.trim();
  b.disabled = true; $('adding').textContent = 'Signing in\u2026';
  try { say(await api('mailadd', v) + ' is ready. Send and receive on the Psion collects it'); const p = f.elements.Psion.value; f.reset(); f.elements.Psion.value = p; $('hintMail').hidden = true; }
  finally { b.disabled = false; $('adding').textContent = ''; }
});

function change(a) {
  const d = $('accountBox'), f = d.querySelector('form');
  $('accountName').textContent = a.Address; f.elements.Name.value = a.Name; f.elements.Sign.value = a.Sign; f.elements.Password.value = '';
  d.returnValue = '';
  d.addEventListener('close', trying(async () => { if (d.returnValue) await api('mailset', { ID: a.ID, Name: f.elements.Name.value, Sign: f.elements.Sign.value, Password: f.elements.Password.value }); f.elements.Password.value = ''; }), { once: true });
  d.showModal(); f.elements.Name.focus();
}

// The places to look for words, how each is doing, and whether it's to be used.
let off = [], engines = [];
const looks = async (on = false) => {
  let r;
  try { r = await api('looks', { On: on }); } catch { return; }
  const row = (name, ticked, usable, how, bad, change) => {
    const l = document.createElement('li'), a = document.createElement('label'), c = document.createElement('input'), h = document.createElement('span');
    c.type = 'checkbox'; c.checked = ticked && usable; c.disabled = !usable; c.onchange = () => change(c.checked);
    a.append(c, ' ' + name); h.textContent = how; h.className = bad ? 'how bad' : 'how'; l.append(a, h);
    return l;
  };
  const when = (t) => new Date(t).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
  $('places').replaceChildren(...r.places.map((p) => row(p.Name, p.On, p.Can, !p.Can ? (p.ID === 'searxng' ? 'Needs its address, below' : 'Needs a key, below') : !p.On ? '' : p.When.startsWith('0001') ? 'Not asked yet' :
    p.Wrong ? `At ${when(p.When)}: it ${p.Wrong}` : `Answered at ${when(p.When)}, in ${(p.Took / 1000).toFixed(1)} seconds`, p.Wrong && p.On, async (on) => { off = off.filter((x) => x !== p.ID); if (!on) off.push(p.ID); await saveWeb(); looks(); })));
  const all = r.inside || [];
  $('insideBox').hidden = !all.length;
  $('inside').replaceChildren(...all.map((p) => row(p.Name, p.On, true, p.On && p.Wrong ? p.Wrong : '', true, async (on) => { p.On = on; engines = all.filter((x) => x.On).map((x) => x.Name); await saveWeb(); looks(); })));
};
$('tryAll').onclick = async () => { const b = $('tryAll'); b.disabled = true; b.textContent = 'Trying them\u2026'; await looks(true); b.disabled = false; b.textContent = 'Try them all now'; };

let webLoaded = false;                               // what's being typed isn't changed under anyone
function loadWeb() {
  const w = state.web;
  webLoaded = true;
  $('pictures').checked = w.pictures; $('downloads').checked = w.files; $('heavy').checked = w.heavy; $('homePages').checked = w.home; const own = (w.search || '').includes('%s') && !w.search.includes('frogfind.com'); $('search').value = own ? w.search : ''; $('searchWith').value = own ? 'own' : (w.search || '').includes('%s') ? '' : w.search || ''; $('ownSearch').hidden = !own; $('brave').value = w.brave || ''; $('marginalia').value = w.marginalia || ''; $('searxng').value = w.searxng || ''; $('keys').open = !!(w.brave || w.marginalia || w.searxng); $('blocked').value = w.blocked; $('keepFound').checked = !w.afresh; off = w.off || []; engines = w.engines || []; looks();
}
const saveWeb = trying(async () => { await api('web', { Web: { search: $('searchWith').value === 'own' ? $('search').value : $('searchWith').value, brave: $('brave').value, marginalia: $('marginalia').value, searxng: $('searxng').value, off, engines, afresh: !$('keepFound').checked, pictures: $('pictures').checked, files: $('downloads').checked, heavy: $('heavy').checked, home: $('homePages').checked, blocked: $('blocked').value } }); return true; });
$('searchWith').onchange = () => { const v = $('searchWith').value; $('ownSearch').hidden = v !== 'own'; if ((v === 'searxng' || v === 'brave' || v === 'marginalia') && !$(v).value) { $('keys').open = true; $(v).focus(); } };
$('webSave').onclick = async () => { if (await saveWeb()) { say('Saved'); looks(); } };
for (const n of ['pictures', 'downloads', 'heavy', 'homePages', 'keepFound']) $(n).onchange = saveWeb;

function tab(n) {
  if (n === 'webTab' && webLoaded) looks();
  for (const b of $('tabs').children) { const on = b.dataset.tab === n; $(b.dataset.tab).hidden = !on; if (on) b.setAttribute('aria-current', 'page'); else b.removeAttribute('aria-current'); }
}
for (const b of $('tabs').children) b.onclick = () => tab(b.dataset.tab);

// ---- the diary and contacts

let shownDates = '';
function dates(s) {
  const d = s.dates;
  $('datesAuto').checked = d.auto;
  $('datesOld').hidden = !s.connected || s.speaks >= 2;
  const now = JSON.stringify([d, s.psions, s.accounts, s.here, s.tidying]);
  if (now === shownDates) return;
  shownDates = now;
  const mine = s.psions.filter(p => d.accounts.some(a => a.psion === p.ID));
  $('datesAutoLabel').hidden = !mine.length;
  $('dates').replaceChildren(...mine.map(p => {
    const l = d.accounts.filter(a => a.psion === p.ID), how = d.psions[p.ID] || {}, here = p.ID === s.here;
    const b = el('div', 'group', el('h3', '', p.Name));
    const go = button(s.tidying && here ? 'Working\u2026' : 'Sync now', sync, p.Name);
    go.disabled = !here || s.tidying;
    const last = !how.last || how.last.startsWith('0001') ? 'Not done yet' : 'Last done ' + new Date(how.last).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' });
    b.append(el('div', 'thing', el('div', 'about', el('span', 'note', last + (here ? '' : '. Choose Link on the Psion to start'))), go));
    if (how.trouble) b.append(el('p', 'warn', how.trouble + '.'));
    if (how.ask) b.append(el('p', 'warn', how.ask, ' ', button('Yes, delete them', () => sync(true), p.Name)));
    for (const n of how.said || []) b.append(el('p', 'note', n + '.'));
    for (const a of l) {
      b.append(el('div', 'thing', el('div', 'about', el('b', '', a.name)), button('Remove', async () => { if (await box(`Remove ${a.name}?`, 'Nothing\u2019s deleted, online or on the Psion: they just won\u2019t be kept the same.', 'Remove')) await api('datesdel', { ID: a.id }); }, a.name)));
      for (const c of a.collections) {
        const i = el('input'); i.type = 'checkbox'; i.checked = c.on;
        i.onchange = trying(() => api('dateson', { ID: a.id, URL: c.url, On: i.checked }));
        b.append(el('label', 'in', i, ` ${c.name} `, el('span', 'note', (c.card ? 'contacts' : 'calendar') + (c.readOnly ? ', can\u2019t be changed from here' : ''))));
      }
    }
    for (const card of [false, true]) {
      const can = l.flatMap(a => a.collections).filter(c => !!c.card === card && c.on && !c.readOnly);
      if (can.length < 2) continue;
      const pick = el('select');
      pick.replaceChildren(...can.map(c => new Option(c.name, c.url)));
      pick.value = card ? how.contacts : how.entries;
      pick.onchange = trying(() => api('datesinto', { Psion: p.ID, URL: pick.value, Card: card }));
      b.append(el('label', '', card ? 'New contacts from the Psion go in' : 'New entries from the Psion go in', pick));
    }
    return b;
  }));
  $('noPsion2').hidden = !!s.psions.length; $('datesForm').hidden = !s.psions.length;
  const f = $('datesForm').elements, was = f.Psion.value, who = f.ID.value;
  f.Psion.replaceChildren(...s.psions.map(p => new Option(p.Name, p.ID)));
  f.Psion.value = s.psions.some(p => p.ID === was) ? was : (s.here || (s.psions[0] || {}).ID || '');
  f.Psion.parentElement.hidden = s.psions.length < 2;
  const seen = new Set(), again = s.accounts.filter(a => !seen.has(a.Address) && seen.add(a.Address) && !d.accounts.some(x => x.name === a.Address));
  f.ID.replaceChildren(...again.map(a => new Option(`The same as email for ${a.Address}`, a.ID)), new Option('With something else', ''));
  if (again.some(a => a.ID === who)) f.ID.value = who;
  f.ID.parentElement.hidden = !again.length;
  signIn();
}
const sync = trying(async sure => {
  const r = await api('datesnow', { Sure: sure === true });
  const n = (k, w) => `${k} ${k === 1 ? 'change' : 'changes'} ${w}`;
  if (!r.Ask) say(r.Here + r.There ? `Done: ${n(r.Here, 'on the Psion')} and ${n(r.There, 'online')}` : 'Done: they were the same already');
});
function signIn() { $('datesOwn').hidden = !!$('datesForm').elements.ID.value; }
$('datesForm').elements.ID.onchange = signIn;
$('datesForm').elements.Address.oninput = e => { const a = e.target.value.trim(), s = /@(icloud|me|mac)\.com$/i.test(a) ? 'Apple needs an app-specific password here, not your usual one. Make one at account.apple.com.' : /@(outlook|hotmail|live|msn)\./i.test(a) ? 'Microsoft has nothing that this can use, so this won\u2019t work.' : appPassword(a); $('hintDates').textContent = s; $('hintDates').hidden = !s; };
$('datesForm').onsubmit = trying(async e => {
  e.preventDefault();
  const f = $('datesForm'), v = {}, b = f.querySelector('p button');
  for (const x of f.elements) if (x.name) v[x.name] = x.type === 'checkbox' ? x.checked : x.type === 'password' ? x.value : x.value.trim();
  b.disabled = true; $('finding').textContent = 'Looking\u2026';
  try { say('Added ' + await api('datesadd', v)); f.reset(); $('hintDates').hidden = true; shownDates = ''; dates(state); }
  finally { b.disabled = false; $('finding').textContent = ''; }
});
$('datesAuto').onchange = trying(() => api('datesauto', { on: $('datesAuto').checked }));
trying(() => api('zone', { Zone: Intl.DateTimeFormat().resolvedOptions().timeZone }))();       // for the times in calendars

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

// The whole card, and Pocket itself.
const long = async (what, body, signal) => {
  const r = await fetch('/api/' + what, { method: 'POST', signal, body: JSON.stringify(body) }), v = await r.json();
  if (!r.ok) throw new Error(v.error);
  return v;
};
const several = n => n === 1 ? '1 file' : `${n} files`;
$('backUp').onclick = trying(() => working(async signal => {
  const r = await long('backup', {}, signal);
  say(!r.Copied && !r.Gone ? 'Nothing had changed since the last backup' : `Backed up: ${several(r.Copied)} copied${r.Same ? `, and ${several(r.Same)} hadn\u2019t changed` : ''}`);
}));
$('putBack').onclick = trying(async () => {
  const how = await choose('Put the backup back on the card?', 'Nothing on the card is deleted either way.', [['missing', 'Only what\u2019s missing'], ['all', 'Everything, over what\u2019s there']]);
  if (how) await working(async signal => {
    try {
      const r = await long('putback', { Sure: how === 'all' }, signal), kept = (r.Kept || []).length;
      say((r.Copied ? `${several(r.Copied)} put back` : 'Nothing needed putting back') + (kept ? `. ${several(kept)} on the card ${kept === 1 ? 'is' : 'are'} different, and ${kept === 1 ? 'was' : 'were'} left alone` : ''));
    } finally { list(); }
  });
});
$('showBackup').onclick = trying(() => api('saves', { On: true }));
$('update').onclick = trying(async () => {
  if (!await box('Update Pocket on this Psion?', (state.info.mains ? '' : 'It\u2019s on batteries, so be sure that they aren\u2019t nearly flat. ') + 'It takes a few minutes. Your files aren\u2019t touched, and the Pocket that\u2019s there goes on working until the new one has all arrived and been checked.', 'Update it')) return;
  await working(async signal => { await long('update', {}, signal); await box('The new Pocket is on the card', 'To change to it: press the Psion\u2019s reset button, and start Pocket again as usual.', 'OK'); });
});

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
  tab('filesTab');
  const l = [...e.dataTransfer.items].map(i => i.webkitGetAsEntry()).filter(Boolean), out = [];
  for (const x of l) await walk(x, '', out);
  await send(out);
}));

// ---- the rest

$('port').onchange = trying(() => api('serial', { port: $('port').value }));
$('pair').onclick = trying(() => api('code'));
$('clock').onclick = trying(async () => { await api('clock'); say('The Psion\u2019s clock is right now'); });
$('modem').onchange = trying(() => api('modem', { on: $('modem').checked }));
$('internet').onchange = trying(() => api('internet', { on: $('internet').checked }));
$('wifi').onchange = trying(() => api('wifi', { on: $('wifi').checked }));
$('stay').onchange = trying(() => api('stay', { on: $('stay').checked }));
$('reveal').onclick = trying(() => api('saves'));
$('quit').onclick = trying(async () => { await api('quit'); window.close(); });
watch();
