// The song: tracks of clips, a piano roll for the chosen clip, automation lanes and recording.
// Positions are in quarter notes. Every change goes to the engine as a whole song and comes back tidied.
const GRIDS = [[1, '1/4'], [.5, '1/8'], [1 / 3, '1/8 T'], [.25, '1/16'], [1 / 6, '1/16 T'], [.125, '1/32']];
class SongView {
  constructor(app) {
    Object.assign(this, { app, v: app.v, el: document.querySelector('#song'), cursor: 0, zoom: 24, nzoom: 72, grid: .25, clip: 0, track: 0, note: null, lane: null, point: -1, caret: null, take: null, click: false, last: .25 });
    this.s = this.v.song();
    const on = (t, f) => this.el.addEventListener(t, f);
    on('click', e => this.tap(e)), on('pointerdown', e => this.down(e)), on('pointermove', e => this.move(e)), on('pointerup', e => this.up(e)), on('pointercancel', e => this.up(e)), on('change', e => this.change(e));
  }
  // ---- Data
  open() { this.s = this.v.song(); if (!this.find(this.clip)) this.clip = 0, this.note = null; if (!this.s.tracks.some(t => t.id === this.track)) this.track = this.s.tracks[0]?.id ?? 0; this.render(); }
  stale() { if (!this.drag) this.s = this.v.song(); }
  save(change) { change?.(this.s), this.v.setSong(this.s), this.open(), this.app.keep(); }
  find(id) { for (const t of this.s.tracks) for (const c of t.clips) if (c.id === id) return c; return null; }
  newId() { return 1 + Math.max(0, ...this.s.tracks.flatMap(t => [t.id, ...t.clips.map(c => c.id)])); }
  length() { return Math.max(0, ...this.s.tracks.flatMap(t => t.clips.map(c => c.at + c.length)), ...this.s.lanes.flatMap(l => l.points.map(p => p[0]))); }
  players() { return this.app.list().filter(d => d.type !== 'test.synth' && this.v.ports(d.id, false).some(p => p.signal === 4)); }
  param(l) { const d = this.app.list().find(d => d.id === l.device); return d && [d, this.app.params(d).find(p => p.id === l.param)]; }
  at(l, x) { const p = l.points, step = this.param(l)?.[1]?.step; let k = p.findIndex(q => q[0] > x); if (k < 0) k = p.length; if (!k) return p[0]?.[1] ?? 0; const a = p[k - 1], b = p[k]; return !b || step || b[0] <= a[0] ? a[1] : a[1] + (x - a[0]) / (b[0] - a[0]) * (b[1] - a[1]); }

  // ---- Drawing
  render() {
    if (!this.app.visible()) return;
    const { s, zoom: z } = this, { esc } = this.app, bars = Math.max(16, Math.ceil(this.length() / 4) + 8), old = this.el.querySelector('.time')?.scrollLeft ?? 0, roll = this.el.querySelector('.roll'), was = roll && [roll.scrollLeft, roll.scrollTop, roll.dataset.clip];
    const every = z < 8 ? 8 : z < 16 ? 4 : z < 30 ? 2 : 1;
    let h = `<div class="bar"><button type="button" class="go" data-do="rec" aria-pressed="${!!this.take}">${this.take ? 'Stop' : 'Record'}</button><button type="button" data-do="loop" aria-pressed="${!!s.loop[0]}">Loop</button><button type="button" data-do="click" aria-pressed="${this.click}">Click</button><span class="where" role="timer" aria-label="Song position">1.1</span><span class="end"><button type="button" data-do="out" aria-label="Zoom out">−</button> <button type="button" data-do="in" aria-label="Zoom in">+</button></span></div>`;
    h += `<div class="time" style="--w:${104 + bars * 4 * z}px;--bar:${4 * z}px;--beat:${z}px"><div><div class="line ruler"><div class="head"></div><div class="lane" data-ruler="1" aria-label="Song position. Tap to move, drag to set the loop">${Array.from({ length: Math.ceil(bars / every) }, (_, k) => `<b style="left:${k * every * 4 * z}px">${k * every + 1}</b>`).join('')}<span class="loop${s.loop[0] ? ' on' : ''}" style="left:${s.loop[1] * z}px;width:${(s.loop[2] - s.loop[1]) * z}px"></span></div></div>`;
    for (const t of s.tracks) {
      const d = this.app.list().find(d => d.id === t.device), [c, ink] = d ? this.app.look(d.type) : ['#5b5048', '#f6efe2'];
      h += `<div class="line${t.id === this.track ? ' sel' : ''}" data-t="${t.id}" style="--c:${c};--t:${ink}"><div class="head"><button type="button" data-do="track">${esc(t.name || (d ? this.app.name(d.id) : 'No instrument'))}</button><span><button type="button" data-do="mute" aria-pressed="${!!t.mute}" aria-label="Mute">M</button><button type="button" data-do="solo" aria-pressed="${!!t.solo}" aria-label="Solo">S</button></span></div><div class="lane" data-lane="1">${t.clips.map(c => this.clipHtml(c)).join('')}${this.caret?.t === t.id ? `<button type="button" class="plus" data-do="newclip" style="left:${this.caret.at * z}px;width:${4 * z}px" aria-label="New clip in bar ${this.caret.at / 4 + 1}">+</button>` : ''}</div></div>`;
    }
    s.lanes.forEach((l, k) => {
      const q = this.param(l), sel = this.lane === k, step = q?.[1]?.step, pts = l.points, path = pts.flatMap((p, i) => step && i ? [[p[0], pts[i - 1][1]], p] : [p]);
      if (pts.length) path.unshift([0, pts[0][1]]), path.push([bars * 4, pts.at(-1)[1]]);
      h += `<div class="line${sel ? ' sel' : ''}" data-l="${k}"><div class="head"><button type="button" data-do="lane">${esc(q?.[1]?.name ?? 'Missing control')}</button><button type="button" data-do="laneon" aria-pressed="${!l.off}" style="min-height:30px;padding:0 8px;font-size:14px">${l.off ? 'Off' : 'On'}</button></div><div class="lane${l.off ? ' off' : ''}" data-curve="1"><svg viewBox="0 0 ${bars * 4} 1" preserveAspectRatio="none" aria-hidden="true"><polyline points="${path.map(p => `${p[0]},${.92 - p[1] * .84}`).join(' ')}"/></svg>${sel ? pts.map((p, i) => `<button type="button" class="pt${i === this.point ? ' sel' : ''}" data-pt="${i}" aria-label="Point at bar ${(p[0] / 4 + 1).toFixed(2)}, ${Math.round(p[1] * 100)}%" style="left:${p[0] * z}px;top:${(.92 - p[1] * .84) * 100}%"></button>`).join('') : ''}</div></div>`;
    });
    h += `<i class="head-line"></i></div></div><div class="bar"><button type="button" data-do="addtrack">Add track</button><button type="button" data-do="addlane">Automate a knob</button>${this.length() ? '<button type="button" data-do="export">Save as audio</button>' : ''}</div>`;
    const c = this.find(this.clip);
    if (this.point >= 0 && s.lanes[this.lane]?.points[this.point]) h += '<div class="bar"><button type="button" data-do="delpt">Delete point</button></div>';
    if (c) h += this.rollHtml(c);
    else h += `<p class="tip">${s.tracks.length ? 'Tap a clip to edit its notes. Tap an empty bar, then +, to make a new one. Drag along the bar numbers to set the loop.' : 'Choose an instrument in the rack, press Record and play the keyboard. Or add a track and draw the notes yourself.'}</p>`;
    this.el.innerHTML = h;
    this.el.querySelector('.time').scrollLeft = old;
    const now = this.el.querySelector('.roll');
    if (now && was?.[2] === String(c.id)) now.scrollLeft = was[0], now.scrollTop = was[1];
    else if (now) { const n = c.notes.map(n => n[2]), mid = n.length ? (Math.min(...n) + Math.max(...n)) / 2 : 60; now.scrollTop = (127 - mid) * 18 - now.clientHeight / 2; }
    this.place(this.app.playing() ? this.v.beat : this.cursor);
  }
  clipHtml(c) {
    const n = c.notes, turn = c.repeat || c.length, lo = Math.min(...n.map(n => n[2])) - 2, hi = Math.max(...n.map(n => n[2])) + 2, bits = [];
    for (let r = 0; r < c.length && bits.length < 600; r += turn) for (const x of n) if (x[0] < turn && r + x[0] < c.length) bits.push(`<rect x="${r + x[0]}" y="${(hi - x[2]) / (hi - lo)}" width="${Math.min(x[1], c.length - r - x[0]) * .92}" height="${.8 / (hi - lo)}"/>`);
    const sel = c.id === this.clip;
    return `<button type="button" class="clip${sel ? ' sel' : ''}" data-clip="${c.id}" style="left:${c.at * this.zoom}px;width:${c.length * this.zoom}px" aria-label="Clip, bar ${c.at / 4 + 1}, ${c.length / 4} bars, ${n.length} notes"><em>${this.app.esc(c.name)}${c.repeat ? ' ↻' : ''}</em><svg viewBox="0 0 ${c.length} 1" preserveAspectRatio="none" fill="currentColor" aria-hidden="true">${bits.join('')}</svg>${sel ? '<span class="grip" data-grip="1"></span>' : ''}</button>`;
  }
  rollHtml(c) {
    const z = this.nzoom, len = c.repeat || c.length, t = this.s.tracks.find(t => t.clips.includes(c)), d = this.app.list().find(d => d.id === t.device), color = d ? this.app.look(d.type)[0] : '#b9ac9b', n = this.note === null ? null : c.notes[this.note], black = [1, 3, 6, 8, 10];
    const rows = Array.from({ length: 12 }, (_, k) => { const key = ((127 - k) % 12); return `${black.includes(key) ? '#1d1916' : '#2a2420'} ${k * 18}px ${k * 18 + 17}px,#0e0c0b ${k * 18 + 17}px ${k * 18 + 18}px`; }).join(',');
    let h = `<h3>${this.app.esc(c.name || 'Clip')}, bar ${+(c.at / 4 + 1).toFixed(2)}</h3><div class="bar"><button type="button" data-do="copy">Copy after</button><button type="button" data-do="split">Split</button><button type="button" data-do="repeat" aria-pressed="${!!c.repeat}">Repeat</button><button type="button" data-do="down">Octave −</button><button type="button" data-do="upp">Octave +</button><button type="button" data-do="clipname">Rename</button><button type="button" data-do="delclip">Delete clip</button></div>`;
    h += `<div class="bar"><label>Grid <select data-grid="1">${GRIDS.map(g => `<option value="${g[0]}"${g[0] === this.grid ? ' selected' : ''}>${g[1]}</option>`).join('')}</select></label><button type="button" data-do="quant">Quantise</button>${n ? `<label>Force <input type="range" data-vel="1" min="0.01" max="1" step="0.01" value="${n[3]}" aria-label="How hard the note is played"></label><button type="button" data-do="delnote">Delete note</button>` : ''}<span class="end"><button type="button" data-do="nout" aria-label="Zoom notes out">−</button> <button type="button" data-do="nin" aria-label="Zoom notes in">+</button></span></div>`;
    h += `<div class="roll" data-clip="${c.id}" style="--w:${38 + len * z}px;--c:${color}"><div><div class="keysx" aria-hidden="true">${Array.from({ length: 128 }, (_, k) => black.includes(k % 12) ? `<i style="top:${(127 - k) * 18}px"></i>` : k % 12 ? '' : `<b style="top:${(127 - k) * 18}px">C${k / 12 - 1}</b>`).join('')}</div><div class="field" data-field="1" style="background:repeating-linear-gradient(90deg,#8b7f74 0 1px,#0000 1px ${4 * z}px),repeating-linear-gradient(90deg,#574c44 0 1px,#0000 1px ${z}px),repeating-linear-gradient(90deg,#39312c 0 1px,#0000 1px ${this.grid * z}px),repeating-linear-gradient(${rows})">`;
    h += c.notes.map((n, i) => n[0] < len ? `<button type="button" class="nt${i === this.note ? ' sel' : ''}" data-n="${i}" aria-label="${this.key(n[2])}, beat ${(n[0] + 1).toFixed(2)}" style="left:${n[0] * z}px;width:${Math.max(6, n[1] * z - 1)}px;top:${(127 - n[2]) * 18}px;--o:${.45 + n[3] * .55}">${i === this.note ? '<span class="grip" data-grip="1"></span>' : ''}</button>` : '').join('');
    return h + '</div></div></div><p class="tip">Tap a space to add a note. Tap a note to choose it, then drag it, stretch its yellow edge or change its force.</p>';
  }
  key(n) { return ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'][n % 12] + (Math.floor(n / 12) - 1); }
  place(x) {
    const l = this.el.querySelector('.head-line'), w = this.el.querySelector('.where');
    if (!l) return;
    l.style.transform = `translateX(${x * this.zoom}px)`;
    const text = `${Math.floor(x / 4) + 1}.${Math.floor(x % 4) + 1}`;
    if (w.textContent !== text) w.textContent = text;
  }

  // ---- Touch
  beat(e, el, z) { return (e.clientX - el.getBoundingClientRect().left) / z; }
  down(e) {
    const { zoom: z } = this, ruler = e.target.closest('[data-ruler]'), clip = e.target.closest('.clip.sel'), note = e.target.closest('.nt.sel'), pt = e.target.closest('.pt.sel'), grip = !!e.target.closest('.grip');
    const grab = (el, d) => { el.setPointerCapture(e.pointerId), this.drag = { x: e.clientX, y: e.clientY, el, grip, ...d }; };
    if (ruler) grab(ruler, { kind: 'ruler', from: this.beat(e, ruler, z) });
    else if (clip) grab(clip, { kind: 'clip', c: this.find(+clip.dataset.clip) });
    else if (note) grab(note, { kind: 'note', n: this.find(this.clip).notes[+note.dataset.n] });
    else if (pt) grab(pt, { kind: 'pt', p: this.s.lanes[this.lane].points[+pt.dataset.pt] });
  }
  move(e) {
    const d = this.drag;
    if (!d) return;
    const dx = e.clientX - d.x, dy = e.clientY - d.y, z = this.zoom;
    if (!d.on && Math.hypot(dx, dy) < 7) return;
    d.on = true;
    const snap = (x, g) => Math.round(x / g) * g, coarse = z < 12 ? 4 : 1;
    if (d.kind === 'ruler') { const b = this.beat(e, d.el, z), a = Math.max(0, snap(Math.min(d.from, b), coarse)), o = Math.max(a + coarse, snap(Math.max(d.from, b), coarse)), l = d.el.querySelector('.loop'); d.loop = [1, a, o], l.className = 'loop on', l.style.left = a * z + 'px', l.style.width = (o - a) * z + 'px'; }
    if (d.kind === 'clip') { if (d.grip) d.to = { length: Math.max(coarse, snap(d.c.length + dx / z, coarse)) }, d.el.style.width = d.to.length * z + 'px'; else d.to = { at: Math.max(0, snap(d.c.at + dx / z, coarse)) }, d.el.style.left = d.to.at * z + 'px'; }
    if (d.kind === 'note') {
      const nz = this.nzoom, g = this.grid;
      if (d.grip) d.to = [d.n[0], Math.max(g / 2, snap(d.n[1] + dx / nz, g / 2)), d.n[2], d.n[3]], d.el.style.width = d.to[1] * nz - 1 + 'px';
      else { const key = Math.min(127, Math.max(0, d.n[2] - Math.round(dy / 18))); if (key !== (d.to?.[2] ?? d.n[2])) this.hear(key); d.to = [Math.max(0, snap(d.n[0] + dx / nz, g)), d.n[1], key, d.n[3]], d.el.style.left = d.to[0] * nz + 'px', d.el.style.top = (127 - key) * 18 + 'px'; }
    }
    if (d.kind === 'pt') { const h = d.el.parentElement.clientHeight; d.to = [Math.max(0, snap(d.p[0] + dx / z, .25)), Math.min(1, Math.max(0, d.p[1] - dy / h / .84))], d.el.style.left = d.to[0] * z + 'px', d.el.style.top = (.92 - d.to[1] * .84) * 100 + '%'; }
  }
  up(e) {
    const d = this.drag;
    this.drag = null;
    if (!d) return;
    if (!d.on) { if (d.kind === 'ruler' && e.type === 'pointerup') this.locate(Math.max(0, Math.floor(d.from))); return; }
    this.quiet = performance.now();
    if (e.type !== 'pointerup') return this.render();
    if (d.loop) return this.save(s => s.loop = d.loop);
    if (!d.to) return;
    if (d.kind === 'clip') this.save(() => Object.assign(d.c, d.to));
    if (d.kind === 'note') { this.last = d.to[1]; this.save(() => d.n.splice(0, 4, ...d.to)); this.pick(d.to); }
    if (d.kind === 'pt') { this.save(() => d.p.splice(0, 2, ...d.to)); this.point = this.s.lanes[this.lane].points.findIndex(p => Math.abs(p[0] - d.to[0]) < 1e-3 && Math.abs(p[1] - d.to[1]) < 1e-3); this.render(); }
  }
  pick(n) { const c = this.find(this.clip); this.note = c.notes.findIndex(m => Math.abs(m[0] - n[0]) < 1e-3 && m[2] === n[2]); if (this.note < 0) this.note = null; this.render(); }
  locate(x) { this.cursor = x, this.v.live('vk_locate', x), this.place(x); }
  hear(key) { const t = this.s.tracks.find(t => t.id === this.track); if (!t?.device) return; this.v.start().then(() => { this.v.play(t.device, key, true), setTimeout(() => this.v.play(t.device, key, false), 160); }); }
  choose(t) { this.track = t.id; if (t.device) this.app.select(t.device); }

  tap(e) {
    if (performance.now() - (this.quiet ?? 0) < 50) return;
    const line = e.target.closest('.line'), t = line?.dataset.t && this.s.tracks.find(t => t.id === +line.dataset.t), what = e.target.closest('[data-do]')?.dataset.do, clip = e.target.closest('.clip'), note = e.target.closest('.nt'), field = e.target.closest('[data-field]'), curve = e.target.closest('[data-curve]'), pt = e.target.closest('.pt'), c = this.find(this.clip);
    if (what) return this.act(what, t, line, c);
    if (clip) { this.clip = +clip.dataset.clip, this.note = null, this.caret = null, this.lane = null, this.point = -1, this.choose(t); return this.render(); }
    if (note) { this.note = +note.dataset.n, this.hear(c.notes[this.note][2]), this.last = c.notes[this.note][1]; return this.render(); }
    if (field) {
      const r = field.getBoundingClientRect(), at = Math.floor((e.clientX - r.left) / this.nzoom / this.grid + 1e-6) * this.grid, key = 127 - Math.floor((e.clientY - r.top) / 18), n = [at, this.last, key, .8];
      if (at >= (c.repeat || c.length)) return;
      this.hear(key), this.save(() => c.notes.push(n)); return this.pick(n);
    }
    if (pt) { this.point = +pt.dataset.pt; return this.render(); }
    if (curve) {
      const k = +line.dataset.l;
      if (this.lane !== k) return this.lane = k, this.point = -1, this.clip = 0, this.render();
      const r = curve.getBoundingClientRect(), p = [Math.max(0, Math.round((e.clientX - r.left) / this.zoom * 4) / 4), Math.min(1, Math.max(0, (.92 - (e.clientY - r.top) / r.height) / .84))];
      this.save(s => s.lanes[k].points.push(p)), this.point = this.s.lanes[k].points.findIndex(q => Math.abs(q[0] - p[0]) < 1e-3 && Math.abs(q[1] - p[1]) < 1e-3); return this.render();
    }
    if (t && e.target.closest('[data-lane]')) { this.choose(t), this.caret = { t: t.id, at: Math.floor(this.beat(e, e.target.closest('[data-lane]'), this.zoom) / 4) * 4 }; this.render(); }
  }
  change(e) {
    if (e.target.dataset.grid) this.grid = +e.target.value, this.last = this.grid, this.render();
    if (e.target.dataset.vel) { const n = this.find(this.clip).notes[this.note], to = +e.target.value; this.save(() => n[3] = to), this.hear(n[2]); }
  }
  act(what, t, line, c) {
    const s = this.s, { ask, esc } = this.app, k = line?.dataset.l === undefined ? -1 : +line.dataset.l;
    const zoom = f => { const el = this.el.querySelector('.time'), mid = (el.scrollLeft + 100) / this.zoom; this.zoom = Math.min(96, Math.max(6, this.zoom * f)), this.render(), this.el.querySelector('.time').scrollLeft = mid * this.zoom - 100; };
    const engine = f => { this.v.x.vk_checkpoint(this.v.e); const r = f(this.v.x, this.v.e); this.v.sendSong(), this.open(), this.app.keep(); return r; };
    switch (what) {
      case 'rec': return this.record();
      case 'loop': return this.save(() => s.loop[0] = s.loop[0] ? 0 : 1);
      case 'click': return this.click = !this.click, this.v.live('vk_set_click', this.click ? 1 : 0), this.render();
      case 'in': return zoom(1.6);
      case 'out': return zoom(1 / 1.6);
      case 'nin': case 'nout': return this.nzoom = Math.min(260, Math.max(24, this.nzoom * (what === 'nin' ? 1.5 : 1 / 1.5))), this.render();
      case 'mute': return this.save(() => t.mute = !t.mute);
      case 'solo': return this.save(() => t.solo = !t.solo);
      case 'track': return this.choose(t), this.trackSheet(t);
      case 'addtrack': return this.trackSheet(null);
      case 'newclip': { const id = this.newId(), at = this.caret.at; this.caret = null, this.save(() => t.clips.push({ id, at, length: 4, repeat: 0, name: '', notes: [] })), this.clip = id; return this.render(); }
      case 'copy': { const id = this.newId(), own = s.tracks.find(t => t.clips.includes(c)); this.save(() => own.clips.push({ ...structuredClone(c), id, at: c.at + c.length })), this.clip = id; return this.render(); }
      case 'split': { const x = this.app.playing() ? Math.round(this.v.beat) : this.cursor, at = x > c.at && x < c.at + c.length ? x : c.at + Math.max(1, Math.round(c.length / 2)); this.note = null; return engine((x, e) => x.vk_split_clip(e, c.id, at)); }
      case 'repeat': return this.save(() => c.repeat = c.repeat ? 0 : c.length);
      case 'down': case 'upp': return this.note = null, engine((x, e) => x.vk_transpose_clip(e, c.id, what === 'upp' ? 12 : -12));
      case 'quant': return this.note = null, engine((x, e) => x.vk_quantise_clip(e, c.id, this.grid, 1));
      case 'delclip': return this.save(() => s.tracks.forEach(t => t.clips = t.clips.filter(x => x !== c)));
      case 'delnote': { const n = this.note; this.note = null; return this.save(() => c.notes.splice(n, 1)); }
      case 'delpt': { const l = s.lanes[this.lane], p = this.point; this.point = -1; return this.save(() => l.points.splice(p, 1)); }
      case 'laneon': return this.save(() => s.lanes[k].off = !s.lanes[k].off);
      case 'lane': { const q = this.param(s.lanes[k]); return ask(q ? `${this.app.name(q[0].id)}: ${q[1].name}` : 'Automation', '<button value="clear">Clear the curve</button><button value="del" class="d">Remove this automation</button>', r => { if (r === 'clear') this.save(() => s.lanes[k].points = [[0, this.v.x.vk_position_of(this.v.e, s.lanes[k].device, s.lanes[k].param, this.v.get(s.lanes[k].device, s.lanes[k].param))]]); if (r === 'del') this.lane = null, this.point = -1, this.save(() => s.lanes.splice(k, 1)); }); }
      case 'addlane': return this.laneSheet();
      case 'clipname': { let name = c.name; ask('Clip name', `<input id="cn" value="${esc(name)}" maxlength="40" aria-label="Clip name"><button value="ok">Save</button>`, r => { if (r) this.save(() => c.name = name); }).querySelector('#cn').oninput = e => name = e.target.value; return; }
      case 'export': return this.exportSheet();
    }
  }
  trackSheet(t) {
    const { ask, esc, name } = this.app, all = this.players(), now = t?.device ?? this.app.selected(), label = t?.name ?? '';
    let text = label;
    const f = ask(t ? 'Track' : 'New track', `<h4>Instrument</h4><select id="ti" aria-label="Instrument">${t && !t.device ? '<option value="0">None</option>' : ''}${all.map(d => `<option value="${d.id}"${d.id === now ? ' selected' : ''}>${esc(name(d.id))}</option>`).join('')}</select><input id="tn" value="${esc(label)}" placeholder="Track name" aria-label="Track name" maxlength="40"><button value="ok">${t ? 'Save' : 'Add track'}</button>${t ? '<button value="del" class="d">Delete track</button>' : ''}${all.length ? '' : '<p>Add an instrument to the rack first.</p>'}`, r => {
      const device = +f.querySelector('#ti').value || 0;
      if (r === 'ok' && t) this.save(() => Object.assign(t, { device, name: text.trim() }));
      if (r === 'ok' && !t && device) this.addTrack(device, text.trim());
      if (r === 'del') this.save(s => s.tracks.splice(s.tracks.indexOf(t), 1));
    });
    f.querySelector('#tn').oninput = e => text = e.target.value;
  }
  addTrack(device, name = '') { const id = this.newId(); this.save(s => s.tracks.push({ id, device, name, clips: [] })), this.choose(this.s.tracks.find(t => t.id === id)), this.render(); return id; }
  laneSheet() {
    const { ask, esc, name, params } = this.app, all = this.app.list().filter(d => params(d).length);
    const fill = id => params(all.find(d => d.id === id)).map(p => `<option value="${p.id}">${esc(p.name)}</option>`).join(''), first = all.find(d => d.id === this.app.selected()) ?? all[0];
    const f = ask('Automate a knob', `<select id="ld" aria-label="Device">${all.map(d => `<option value="${d.id}"${d === first ? ' selected' : ''}>${esc(name(d.id))}</option>`).join('')}</select><select id="lp" aria-label="Control">${fill(first.id)}</select><button value="ok">Add</button><p>You can also press Record and turn any knob while the song plays.</p>`, r => { if (r) this.automate(+f.querySelector('#ld').value, +f.querySelector('#lp').value); });
    f.querySelector('#ld').onchange = e => f.querySelector('#lp').innerHTML = fill(+e.target.value);
  }
  automate(device, param) {
    let k = this.s.lanes.findIndex(l => l.device === device && l.param === param);
    if (k < 0) this.save(s => s.lanes.push({ device, param, points: [[0, this.v.x.vk_position_of(this.v.e, device, param, this.v.get(device, param))]] })), k = this.s.lanes.findIndex(l => l.device === device && l.param === param);
    this.lane = k, this.clip = 0, this.render();
  }

  // ---- Recording. Notes come back from the audio thread with their exact position; knobs are noted as they move.
  async record() {
    if (this.take) return this.app.run(false);
    if (this.app.playing()) await this.app.run(false);
    let t = this.s.tracks.find(t => t.id === this.track);
    if (!t?.device) {
      const d = this.players().find(d => d.id === this.app.selected()) ?? this.players()[0];
      if (!d) return this.app.ask('Nothing to record', '<p>Add an instrument to the rack first.</p>');
      t = this.s.tracks.find(t => t.device === d.id) ?? this.s.tracks.find(x => x.id === this.addTrack(d.id));
    }
    this.choose(t), await this.v.start(), this.v.heard();
    this.take = { track: t.id, moves: new Map(), quiet: new Set() }, this.v.x.vk_take_begin(this.v.e), this.v.live('vk_set_recording', 1);
    await this.app.run(true, 4), this.render();
  }
  touch(device, param, x) {
    const k = this.take;
    if (!k || !this.app.playing()) return;
    const id = device + '/' + param;
    if (!k.moves.has(id)) k.moves.set(id, [[]]), k.quiet.add(id), this.v.sendSong(k.quiet);
    const runs = k.moves.get(id), now = this.v.beat;
    if (runs.at(-1).at(-1)?.[0] > now + .05) runs.push([]);  // went round the loop
    runs.at(-1).push([now, x]);
  }
  collect() { const { x, e } = this.v, h = this.v.heard(); for (let k = 0; k < h.length; k += 3) x.vk_take_note(e, h[k], h[k + 1], h[k + 2]); }
  stopped() {
    const k = this.take, end = this.v.beat;
    if (!k) return this.place(this.cursor);
    this.take = null, this.v.live('vk_set_recording', 0);
    setTimeout(() => {  // the last notes are still on their way from the audio thread
      const { x, e } = this.v;
      this.collect(), x.vk_checkpoint(e);
      const id = x.vk_take_finish(e, k.track, end);
      for (const [key, runs] of k.moves) for (const r of runs) {
        if (!r.length) continue;
        const [d, p] = key.split('/').map(Number), at = x.malloc(16 * r.length);
        new Float64Array(x.memory.buffer, at, 2 * r.length).set(r.flat()), x.vk_write_automation(e, d, p, at, r.length), x.free(at);
      }
      if (!id && !k.moves.size) x.vk_undo(e);
      this.v.sendSong();
      if (id) this.clip = id, this.note = null;
      this.open(), this.app.keep();
    }, 150);
  }
  tick(playing) {
    if (this.take) this.collect();
    if (!playing) return;
    const now = this.v.beat;
    if (this.app.visible() && !this.drag) {
      this.place(now);
      const t = this.el.querySelector('.time'), x = now * this.zoom - t.scrollLeft;
      if (x > t.clientWidth - 150 || x < 0) t.scrollLeft = Math.max(0, now * this.zoom - 20);
    }
    if ((this.beatN = (this.beatN ?? 0) + 1) % 3) return;
    for (const l of this.s.lanes) {  // knobs follow their curves
      if (l.off || !l.points.length || this.take?.quiet.has(l.device + '/' + l.param)) continue;
      const q = this.param(l), x = this.at(l, now);
      if (q?.[1]) this.v.x.vk_set_param(this.v.e, l.device, l.param, this.v.x.vk_value_at(this.v.e, l.device, l.param, x)), this.app.knob(l.device, q[1], x);
    }
  }
  exportSheet() {
    const end = Math.ceil(this.length() / 4) * 4, secs = end * 60 / this.v.x.vk_tempo(this.v.e);
    if (secs > 900) return this.app.ask('Too long', '<p>Songs up to 15 minutes can be saved here.</p>');
    let going = true, url;
    const f = this.app.ask('Save as audio', '<p id="ep">Rendering…</p><div id="eo"></div>', () => { going = false; if (url) setTimeout(() => URL.revokeObjectURL(url), 60000); }), say = t => f.querySelector('#ep').textContent = t;
    this.v.bounce(0, end, 4, p => (going && say(`Rendering ${Math.round(p * 100)}%`), going)).then(r => {
      if (!r || !going) return;
      url = URL.createObjectURL(r.blob);
      say(`Ready: ${Math.floor(secs / 60)}:${String(Math.round(secs % 60)).padStart(2, '0')}, stereo WAV, ${(r.blob.size / 1e6).toFixed(0)} MB.${r.peak > 1 ? ' It is too loud and clips: turn down the output, or add PEAKGUARD at the end.' : ''}`);
      f.querySelector('#eo').innerHTML = `<audio controls src="${url}" style="width:100%"></audio><p style="margin:8px 0"><a href="${url}" download="Vektur song.wav" style="color:var(--hot);display:inline-block;padding:12px 0">Download the file</a></p>`;
    });
  }
}
