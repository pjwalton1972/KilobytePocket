// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs in the page, and boils it down to what a Psion can show: text with a few marks in it, and lists of its links,
// boxes and pictures. Marks: \n\x01K starts a block of kind K; \x02nnn a link, to \x03; \x04 to \x05 is bold; \x06nnn is
// box n and \x07nnn picture n. nnn is a number, six bits to a letter, from "0".
(whole) => {
  const kept = window.__pocket = {fields: [], pics: []};
  const links = [], linkAt = new Map(), fields = [], pics = [];
  let out = '', pending = 'p', space = false, link = -1, bold = false, linkOut = -1, boldOut = false, started = false;
  const MOST = 600000;
  const num = n => String.fromCharCode(48 + (n >> 12 & 63), 48 + (n >> 6 & 63), 48 + (n & 63));
  const clean = s => String(s || '').replace(/[\x00-\x1f\x7f-\x9f]+/g, ' ').replace(/\s+/g, ' ').trim();
  const mark = () => {
    if (pending) {
      if (linkOut >= 0) out += '\x03';
      if (boldOut) out += '\x05';
      linkOut = -1; boldOut = false; space = false;
      out += (started ? '\n' : '') + '\x01' + pending;
      pending = ''; started = true;
    }
    if (space) { if (linkOut >= 0 && linkOut !== link) { out += '\x03'; linkOut = -1; } out += ' '; space = false; }
    if (linkOut !== link) { if (linkOut >= 0) out += '\x03'; if (link >= 0) out += '\x02' + num(link); linkOut = link; }
    if (boldOut !== bold) { out += bold ? '\x04' : '\x05'; boldOut = bold; }
  };
  const say = (s, pre) => {
    if (out.length > MOST) return;
    if (pre) {
      s.replace(/\r/g, '').split('\n').forEach((l, i) => {
        if (i) pending = 'c';
        l = l.replace(/\t/g, '    ').replace(/[\x00-\x1f\x7f-\x9f]/g, '');
        if (l.trim()) { mark(); out += l; }
      });
      return;
    }
    s = s.replace(/[\x00-\x1f\x7f-\x9f\u200b-\u200f\u2028-\u202e\u2060\ufeff\xad]+/g, m => /[\s\u2028]/.test(m) ? ' ' : '');
    if (!s) return;
    const lead = /^[^\S\xa0]/.test(s), trail = /[^\S\xa0]$/.test(s);
    s = s.trim().replace(/\s+/g, ' ');
    if (lead) space = !pending;
    if (!s) return;
    mark();
    out += s;
    space = trail;
  };
  const hidden = (el, st) => {
    if (st.display === 'none' || st.visibility === 'hidden' || st.visibility === 'collapse' || el.getAttribute('aria-hidden') === 'true') return true;
    if (st.display === 'contents') return false;
    if ((st.position === 'absolute' || st.overflow === 'hidden') && el.clientWidth <= 1 && el.clientHeight <= 1 && el.offsetWidth <= 1) return true;     // for screen readers alone
    return st.clip === 'rect(0px, 0px, 0px, 0px)' || st.clipPath === 'inset(50%)';
  };
  const words = el => (el.innerText || '').replace(/\s+/g, ' ').length;

  // What the page is about, if it says; otherwise all of it but what goes round it.
  let root = document.body;
  if (!root) return JSON.stringify({title: clean(document.title), url: location.href, links, fields, pics, body: ''});
  if (!whole) {
    const all = words(root);
    let best = null, most = 0;
    for (const el of document.querySelectorAll('main,[role=main],article')) { const n = words(el); if (n > most) { most = n; best = el; } }
    if (best && most > 250 && most > all * 0.25) root = best;
  }
  const SKIP = new Set(['SCRIPT', 'STYLE', 'NOSCRIPT', 'TEMPLATE', 'CANVAS', 'VIDEO', 'AUDIO', 'IFRAME', 'OBJECT', 'EMBED', 'HEAD', 'DATALIST', 'MAP']);
  const AROUND = new Set(['NAV', 'FOOTER', 'ASIDE']);
  const BLOCK = /^(block|flex|grid|table|table-row|table-caption|list-item|flow-root|-webkit-box)$/;

  const field = (el, kind, more) => {
    const f = Object.assign({kind, value: '', hint: clean(el.getAttribute('aria-label') || el.placeholder || el.title || '').slice(0, 60)}, more);
    kept.fields.push(el); fields.push(f);
    const was = link; link = -1;
    if (!pending) space = true;
    mark(); out += '\x06' + num(fields.length - 1);
    link = was; space = true;
  };
  const input = el => {
    if (el.disabled) return;
    const t = (el.type || 'text').toLowerCase();
    if (el.tagName === 'SELECT') {
      const o = [...el.options].slice(0, 300);
      if (o.length) field(el, 's', {value: String(Math.max(0, el.selectedIndex)), options: o.map(x => clean(x.text).slice(0, 60))});
    } else if (el.tagName === 'TEXTAREA') field(el, 't', {value: clean(el.value)});
    else if (t === 'checkbox' || t === 'radio') field(el, t === 'radio' ? 'r' : 'c', {value: el.checked ? '1' : '0', group: t === 'radio' ? el.name : ''});
    else if (t === 'submit' || t === 'button' || t === 'reset' || t === 'image') field(el, 'b', {value: clean(el.value || el.alt || el.title || 'Go').slice(0, 40)});
    else if (t === 'password') { say(' (a password box) '); }
    else if (!['hidden', 'file', 'range', 'color'].includes(t)) field(el, 't', {value: clean(el.value)});
  };
  const picture = el => {
    const r = el.getBoundingClientRect(), alt = clean(el.alt || el.getAttribute('aria-label')).slice(0, 200);
    if (r.width >= 60 && r.height >= 40 && pics.length < 60) {
      kept.pics.push(el); pics.push({alt, w: Math.round(r.width), h: Math.round(r.height)});
      const was = pending || 'p'; pending = 'i'; mark(); out += '\x07' + num(pics.length - 1); pending = was === 'i' ? 'p' : was;
    } else if (alt && link >= 0) say(alt);
  };

  const walk = (node, kind, pre, depth) => {
    if (out.length > MOST || depth > 200) return;
    if (node.nodeType === 3) { say(node.data, pre); return; }
    if (node.nodeType !== 1) return;
    const el = node, tag = el.tagName.toUpperCase();
    if (SKIP.has(tag)) return;
    if (tag === 'BR') { if (!pending) pending = 'n'; return; }
    if (tag === 'WBR' || (tag === 'DIALOG' && !(whole && el.open))) return;
    const st = getComputedStyle(el);
    if (hidden(el, st)) return;
    if (!whole && el !== root) {
      if (AROUND.has(tag) || el.getAttribute('role') === 'navigation' || el.getAttribute('role') === 'dialog') return;
      if (tag === 'HEADER' && !root.closest('header') && root === document.body && !el.querySelector('h1')) return;
      if ((st.position === 'fixed' || st.position === 'sticky') && !el.contains(root) && words(el) < 3000 && !el.querySelector('article,main')) return;
    }
    if (tag === 'IMG' || tag === 'SVG') { if (tag === 'IMG') picture(el); return; }
    if (tag === 'HR') { pending = 'h'; mark(); pending = kind; return; }
    if (tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA') { input(el); return; }
    const press = tag === 'BUTTON' || (el.getAttribute('role') === 'button' && !el.href);
    if (press) { const v = clean(el.innerText || el.getAttribute('aria-label') || el.title).slice(0, 40); if (v && !el.disabled) field(el, 'b', {value: v}); return; }

    const block = BLOCK.test(st.display);
    let k = kind;
    if (/^H[1-6]$/.test(tag)) k = String(Math.min(3, +tag[1]));
    else if (tag === 'LI' || st.display === 'list-item') { let d = 0; for (let p = el.parentElement; p; p = p.parentElement) if (/^(UL|OL)$/.test(p.tagName)) d++; k = String.fromCharCode(96 + Math.min(4, Math.max(1, d))).toUpperCase(); }
    else if (tag === 'BLOCKQUOTE') k = 'q';
    else if (block && /^[A-D]$/.test(kind) && !pending) k = 'n';                 // the rest of a list's item
    if (block) pending = pending && /^[A-D]$/.test(pending) && !/^[A-D1-3]$/.test(k) ? pending : k;
    else if (/^(inline-block|inline-flex|table-cell)$/.test(st.display)) { if (tag === 'TD' || tag === 'TH') { if (!pending) { space = false; mark(); out += '   '; } } else space = !pending; }
    if (tag === 'LI' && el.parentElement && el.parentElement.tagName === 'OL' && st.listStyleType !== 'none') {
      const n = [...el.parentElement.children].filter(x => x.tagName === 'LI').indexOf(el) + (el.parentElement.start || 1);
      pending = k; say(n + '. ');
      space = true;
    }
    const wasLink = link, wasBold = bold;
    if (tag === 'A' && el.href && /^https?:/.test(el.href)) {
      const to = el.href, here = location.href.split('#')[0];
      if (!(to.includes('#') && to.split('#')[0] === here)) {
        if (!linkAt.has(to)) { linkAt.set(to, links.length); links.push(to); }
        link = linkAt.get(to);
      }
    }
    bold = !/^[1-3]$/.test(k) && (parseInt(st.fontWeight) || 400) >= 600;
    const p = /^pre/.test(st.whiteSpace) && st.whiteSpace !== 'pre-line' && (tag === 'PRE' || pre || !!el.closest('pre'));
    if (p && !pre) pending = 'c';
    const gap = /flex|grid/.test(st.display);
    const kids = el.shadowRoot ? el.shadowRoot.childNodes : tag === 'SLOT' ? el.assignedNodes() : el.childNodes;
    for (const c of kids) { walk(c, k, p, depth + 1); if (gap && !pending) space = true; }
    link = wasLink; bold = wasBold;
    if (block) pending = kind === k && /^[A-D]$/.test(k) ? 'n' : /^[1-3A-D]$/.test(kind) ? 'n' : kind;
  };
  walk(root, 'p', false, 0);
  if (linkOut >= 0) out += '\x03';
  return JSON.stringify({title: clean(document.title), url: location.href, links, fields, pics, body: out});
}
