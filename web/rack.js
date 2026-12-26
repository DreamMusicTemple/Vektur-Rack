{
const $ = s => document.querySelector(s), esc = s => String(s).replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);
const rack = $('#rack'), sheet = $('#sheet'), SIGNAL = ['audio', 'cv', 'gate', 'clock', 'midi'];
// Panel enamel by family: [panel, lettering]
const LOOK = { inst: ['#c8361f', '#fff3df'], drum: ['#e9ae1e', '#221a10'], seq: ['#27549b', '#fbf1df'], play: ['#27549b', '#fbf1df'], fx: ['#17706a', '#fbf1df'], dyn: ['#ebe2cf', '#261f19'], mod: ['#e58aa4', '#2a1319'], macro: ['#e58aa4', '#2a1319'], mix: ['#ebe2cf', '#261f19'], util: ['#74726e', '#fff8ea'], io: ['#74726e', '#fff8ea'], test: ['#4d4843', '#fff8ea'] };
const FAMILY = [['Instruments', /^inst\.(?!impact|samplecore|slice)/], ['Drums and samples', /^inst\.(impact|samplecore|slice)/], ['Sequencers and players', /^(seq|play)\./], ['Effects', /^fx\./], ['Dynamics and mixing', /^(dyn|mix)\./], ['Recording and metering', /^util\.(rec|ana)/], ['Modulation and macros', /^(mod|macro)\./], ['Routing', /^(util\.(?!rec|ana)|io\.)/], ['Engine test devices', /^test\./]];
const look = t => LOOK[/impact|samplecore|slicework/.test(t) ? 'drum' : t.split('.')[0]];
const view = {};  // per device: page, pad, step page, octave, mode
let song, inSong = false;
let v, rear = false, playing = false, octave = 4, selected = 0, list = [], drag = null;
const P = {};  // parameter descriptions by type

const store = (k, x) => { try { if (x) localStorage.setItem(k, JSON.stringify(x)); else return JSON.parse(localStorage.getItem(k)) ?? []; } catch { return []; } };  // your own presets and containers
const params = d => P[d.type] ??= v.params(d.id);
const pos = (p, x) => p.log ? Math.log(x / p.min) / Math.log(p.max / p.min) : (x - p.min) / (p.max - p.min);
const val = (p, t) => { t = Math.min(1, Math.max(0, t)); const x = p.log ? p.min * (p.max / p.min) ** t : p.min + t * (p.max - p.min); return p.step ? Math.round(x) : x; };
const show = (d, p, x) => p.step ? (v.choice(d.id, p.i, Math.round(x)) || Math.round(x)) : `${Math.abs(x) >= 1000 ? (x / 1000).toFixed(1) + 'k' : Math.abs(x) >= 100 ? x.toFixed(0) : Math.abs(x) >= 10 ? x.toFixed(1) : x.toFixed(2)}${p.unit ? ' ' + p.unit : ''}`;

// ---- Which page a control sits on
function page(d, p) {
  let m;
  if (d.type === 'mix.studio64') return p.id < 2000 ? `Ch ${Math.floor(p.id / 20) + 1}` : p.id < 2100 ? 'Buses' : 'Master';
  if (d.type === 'mod.hub') return p.name.startsWith('Hold') ? 'Hold' : p.name.split(' ').slice(0, 2).join(' ');
  if (d.type === 'util.recorder' && (p.id === 0 || p.id === 4)) return null;  // these two are the big buttons
  if ((m = p.name.match(/^(Op|Pad|Zone|Slice|Ch|Lane) (\d+) /))) return `${m[1]} ${m[2]}`;
  if (/^inst\.(vortex|spectra|tessera)$/.test(d.type)) return /^A /.test(p.name) ? 'Osc A' : /^B /.test(p.name) && p.i < 19 ? 'Osc B' : p.i < 19 && p.id < 100 ? 'Mix' : /^(Amp|Filter env|Mod env) /.test(p.name) ? 'Envelopes' : /^LFO/.test(p.name) ? 'LFOs' : /^Mod \d/.test(p.name) ? 'Matrix' : p.id < 107 ? 'Filter' : 'Voice';
  if (d.type === 'play.arp-engine') return /^[AB] step/.test(p.name) ? p.name[0] + ' steps' : /^[AB] /.test(p.name) ? 'Lane ' + p.name[0] : 'Lane A';
  if (d.type === 'mod.curve' && p.id >= 100) return null;
  if (d.type === 'seq.step16' && (m = p.name.match(/^(Note|Velocity) /))) return m[1] === 'Note' ? 'Notes' : 'Velocity';
  if (d.type === 'fx.nebula' && /^Tap/.test(p.name)) return 'Taps';
  if (d.type === 'dyn.triband' && (m = p.name.match(/^(Low|Mid|High) (?!crossover)/))) return m[1];
  if (d.type === 'inst.samplecore') return p.id < 12 ? 'Sample' : p.id < 16 ? 'Filter' : p.id < 24 ? 'Envelopes' : 'Voice';
  if (d.type === 'mod.orbit' && (m = p.name.match(/^LFO (\d) (?!to)/))) return 'LFO ' + m[1];
  return 'Main';
}
const short = (p, g) => p.name.replace(new RegExp(`^${g} `), '').replace(/^(LFO \d|Tap \d|[AB]|Low|Mid|High) (?=\w)/, m => /^LFO|^Tap/.test(m) && !g.startsWith('LFO') ? m : g.startsWith('Osc') || g.startsWith('Lane') || /^(LFO \d|Low|Mid|High)$/.test(g) ? '' : m);

// A NEXUS label with commas in it names the knobs: "Tone, Space, Dirt"
const knobName = (d, p) => d.type === 'macro.nexus' && d.label.includes(',') ? d.label.split(',')[p.id]?.trim() : '';
function control(d, p, g) {
  const x = v.get(d.id, p.id), name = esc(knobName(d, p) || short(p, g).replace(/^./, c => c.toUpperCase())), at = `data-p="${p.id}"`;
  if (p.step && p.min === 0 && p.max === 1) return `<div class="c"><button type="button" class="sw" ${at} aria-pressed="${x > .5}" aria-label="${esc(p.name)}">${x > .5 ? 'On' : 'Off'}</button>${name}</div>`;
  if (p.choices && p.choices.length <= 20) return `<div class="c"><select ${at} aria-label="${esc(p.name)}">${p.choices.map((c, i) => `<option value="${p.min + i}"${p.min + i === Math.round(x) ? ' selected' : ''}>${esc(c || p.min + i)}</option>`).join('')}</select>${name}</div>`;
  const linked = v.links.some(m => m.target === d.id && m.param === p.id);
  return `<div class="c"><div class="knob${linked ? ' link' : ''}" ${at} tabindex="0" role="slider" aria-label="${esc(p.name)}" aria-valuemin="${p.min}" aria-valuemax="${p.max}" aria-valuenow="${x}" aria-valuetext="${esc(show(d, p, x))}" style="--a:${pos(p, x) * 280 - 140}deg"></div><button type="button" class="n" data-more="${p.id}">${name}</button></div>`;
}

// ---- Front panels
function front(d) {
  const w = view[d.id] ??= { step: 0, oct: 3, mode: 'note', pad: 1, lane: 0 }, ps = params(d), pages = [];
  for (const p of ps) { const g = page(d, p); if (g && !pages.includes(g)) pages.push(g); }
  if (d.type === 'inst.impact16') w.page = `Pad ${w.pad}`;
  if (d.type === 'mix.studio64') return desk(d, w, ps);
  if (!pages.includes(w.page)) w.page = pages[0];
  let h = '';
  if (d.type === 'inst.impact16') h += `<div class="pads">${Array.from({ length: 16 }, (_, k) => { const m = ps.find(p => p.id === 100 + k * 10); return `<button type="button" data-pad="${k + 1}" class="${w.pad === k + 1 ? 'sel' : ''}">${k + 1}<br>${esc(show(d, m, v.get(d.id, m.id)))}</button>`; }).join('')}</div>`;
  if (d.type === 'seq.pulse-matrix' || d.type === 'seq.step-forge') h += grid(d, w);
  if (d.type === 'mod.curve') { const c = w.curve ??= 100; h += `<div class="tabs">${['A', 'B', 'C'].map((n, k) => `<button type="button" data-curve="${100 + k * 100}" aria-pressed="${c === 100 + k * 100}">Curve ${n}</button>`).join('')}</div><div class="bars" data-bars="${c}" role="img" aria-label="Drawn curve, sixteen points">${Array.from({ length: 16 }, (_, k) => `<i style="height:${v.get(d.id, c + k) * 100}%"></i>`).join('')}</div>`; }
  if (d.type === 'util.analyser') h += `<div class="spec" data-live="spec" role="img" aria-label="Spectrum, low to high">${'<i></i>'.repeat(48)}</div><div class="scale"><span>25 Hz</span><span>130</span><span>670</span><span>3.5k</span><span>18k</span></div><p class="say" data-live="say">Play something to see it</p>`;
  if (d.type === 'util.recorder') h += `<div class="row rec"><button type="button" data-rec="0" aria-pressed="${v.get(d.id, 0) > .5}">Record</button><button type="button" data-rec="4" aria-pressed="${v.get(d.id, 4) > .5}">Play take</button><span data-live="tape">Ready</span></div><div class="spec thin" data-live="in"><i></i></div>`;
  if (d.type === 'seq.step16') h += `<div class="bars" data-bars="200" role="img" aria-label="Step velocities">${Array.from({ length: 16 }, (_, k) => `<i style="height:${v.get(d.id, 200 + k) * 100}%"></i>`).join('')}</div>`;
  if (pages.length > 1 && d.type !== 'inst.impact16') h += `<div class="tabs">${pages.map(g => `<button type="button" data-page="${g}" aria-pressed="${g === w.page}">${g}</button>`).join('')}</div>`;
  h += `<div class="ctl">${ps.filter(p => page(d, p) === w.page).map(p => control(d, p, w.page)).join('')}</div>`;
  const slots = v.sampleSlots(d.id);
  if (slots.length) h += `<div class="row">${(d.type === 'inst.impact16' ? [w.pad - 1, w.pad + 15] : slots.map((_, i) => i)).map(i => `<button type="button" data-slot="${i}">${slots[i] ? esc(slots[i]) : `Load sample${d.type === 'inst.impact16' ? i > 15 ? ' for the layer' : '' : slots.length > 1 ? ' ' + (i + 1) : ''}`}</button>`).join('')}</div>`;
  return h;
}

// ---- The 64-channel desk: banks of eight, one channel strip open at a time
function desk(d, w, ps) {
  w.ch ??= 1, w.desk ??= 'Channels';
  const bank = Math.floor((w.ch - 1) / 8), g = w.desk === 'Channels' ? `Ch ${w.ch}` : w.desk;
  let h = `<div class="tabs">${['Channels', 'Buses', 'Master'].map(n => `<button type="button" data-desk="${n}" aria-pressed="${n === w.desk}">${n}</button>`).join('')}</div>`;
  if (w.desk === 'Channels') h += `<div class="tabs">${Array.from({ length: 8 }, (_, b) => `<button type="button" data-ch="${b * 8 + 1}" aria-pressed="${b === bank}">${b * 8 + 1}–${b * 8 + 8}</button>`).join('')}</div><div class="strip">${Array.from({ length: 8 }, (_, k) => { const c = bank * 8 + k + 1, mute = v.get(d.id, (c - 1) * 20 + 2) > .5, solo = v.get(d.id, (c - 1) * 20 + 3) > .5; return `<button type="button" data-ch="${c}" class="${c === w.ch ? 'sel' : ''}" aria-label="Channel ${c}${mute ? ', muted' : solo ? ', solo' : ''}"><i data-meter="${c - 1}"></i><span>${c}${mute ? ' M' : solo ? ' S' : ''}</span></button>`; }).join('')}</div>`;
  if (w.desk === 'Master') h += `<div class="strip two"><button type="button" tabindex="-1" aria-hidden="true"><i data-meter="64"></i><span>L</span></button><button type="button" tabindex="-1" aria-hidden="true"><i data-meter="65"></i><span>R</span></button></div>`;
  return h + `<div class="ctl">${ps.filter(p => page(d, p) === g).map(p => control(d, p, g)).join('')}</div>`;
}

// ---- Step grids. Values per step: PULSE-MATRIX note, velocity, tie, curve; STEP-FORGE note, velocity, chance, ratchets, modulation
const cell = (d, w, s) => d.type === 'seq.step-forge' ? (w.lane * 32 + s) * 5 : ((v.get(d.id, 0) - 1) * 32 + s) * 4;
const NOTE = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
function grid(d, w) {
  const forge = d.type === 'seq.step-forge', steps = v.get(d.id, forge ? w.lane * 10 : 2);
  if (w.step >= steps) w.step = 0;
  if (!w.seen) { w.seen = 1; for (let s = 0; s < steps; s++) if (v.data(d.id, cell(d, w, s) + 1) > 0) { w.oct = Math.max(0, Math.floor(v.data(d.id, cell(d, w, s)) / 12) - 1); break; } }
  const n = Math.min(16, steps - w.step), modes = forge ? [['note', 'Notes'], ['ratchet', 'Ratchet'], ['chance', 'Chance']] : [['note', 'Notes'], ['tie', 'Tie']];
  let h = forge ? `<div class="tabs">${[0, 1, 2, 3].map(l => `<button type="button" data-lane="${l}" aria-pressed="${w.lane === l}">Lane ${l + 1}</button>`).join('')}</div>` : '';
  h += `<div class="grid" style="grid-template-columns:repeat(${n},1fr)">`;
  for (let r = 11; r >= 0; r--) for (let s = w.step; s < w.step + n; s++) {
    const at = cell(d, w, s), note = (w.oct + 1) * 12 + r, on = v.data(d.id, at + 1) > 0 && Math.round(v.data(d.id, at)) === note, extra = v.data(d.id, at + (forge ? 3 : 2)), high = Math.round(v.data(d.id, at)) - (w.oct + 1) * 12, away = v.data(d.id, at + 1) > 0 ? r === 11 && high > 11 ? '▴' : r === 0 && high < 0 ? '▾' : '' : '';  // notes outside this octave
    h += `<button type="button" data-step="${s}" data-note="${note}" class="${on ? 'on' : ''}${on && extra > 0 ? ' tie' : ''}${NOTE[r].includes('#') ? ' b' : ''}" aria-label="Step ${s + 1}, ${NOTE[r]}${w.oct}${on ? ', on' : ''}">${on && forge && extra > 0 ? extra + 1 : away}</button>`;
  }
  h += `</div><div class="row"><button type="button" data-oct="-1" aria-label="Lower octave">▼</button><span>C${w.oct}</span><button type="button" data-oct="1" aria-label="Higher octave">▲</button>${modes.map(m => `<button type="button" data-mode="${m[0]}" aria-pressed="${w.mode === m[0]}">${m[1]}</button>`).join('')}${steps > 16 ? `<button type="button" data-steps="${w.step ? 0 : 16}">Steps ${w.step ? '1–16' : '17–32'}</button>` : ''}</div>`;
  return h;
}

// ---- Rear panels
const color = s => `var(--${SIGNAL[s]})`;
function back(d) {
  const row = p => { const c = v.wires.find(c => p.output ? c.from === d.id && c.out === p.i : c.to === d.id && c.in === p.i); return `<button type="button" class="sock${p.output ? ' o' : ''}" data-jack="${d.id}/${p.output ? 1 : 0}/${p.i}" aria-label="${p.output ? 'Output' : 'Input'} ${esc(p.name)}, ${SIGNAL[p.signal]}${c ? ', patched' : ''}"><span class="jack" style="--s:${color(p.signal)}"></span><span>${esc(p.name)}</span></button>`; };
  return `<div class="socks"><div>${v.ports(d.id, false).map(row).join('')}</div><div>${v.ports(d.id, true).map(row).join('')}</div></div>`;
}

function unit(d) {
  const [c, t] = look(d.type);
  const g = d.group && v.group(d.group);
  if (g && !g.open && !rear) {  // folded container: only its named or linked knobs show
    const used = params(d).filter(p => p.id < 8 ? knobName(d, p) || v.links.some(m => m.source === d.id && m.output === p.id) : v.links.some(m => m.source === d.id && m.output === p.id));
    return `<section class="unit slim" data-d="${d.id}" style="--c:${c};--t:${t}"><div class="face"><div class="ctl">${(used.length ? used : params(d)).map(p => control(d, p, 'Main')).join('')}</div></div></section>`;
  }
  return `<section class="unit${selected === d.id ? ' sel' : ''}${d.on ? '' : ' off'}" data-d="${d.id}" style="--c:${c};--t:${t}"><div class="${rear ? 'rear' : 'face'}"><div class="top">${d.can && !rear ? `<button type="button" class="pow" data-on="1" aria-pressed="${d.on}" aria-label="${esc(d.name)} on"></button>` : ''}<h2>${esc(d.name)}</h2><em>${esc(d.label || view[d.id]?.preset || '')}</em>${rear || !params(d).length ? '' : '<button type="button" class="pre" data-presets="1">Presets</button>'}<button type="button" data-menu="1" aria-label="${esc(d.name)} menu">⋯</button></div>${rear ? back(d) : front(d)}</div></section>`;
}
function draw() {
  v.links = v.macros(), v.wires = v.cables(), list = v.devices();
  const seen = new Set();
  rack.innerHTML = list.map(d => {
    if (!d.group) return unit(d);
    if (seen.has(d.group)) return '';
    seen.add(d.group);
    const g = v.group(d.group), all = list.filter(x => x.group === g.id), shown = g.open || rear ? all : all.filter(x => x.type === 'macro.nexus');
    return `<section class="box" data-g="${g.id}"><div class="boxtop"><button type="button" data-fold="${g.id}" aria-expanded="${g.open || rear}"${rear ? ' disabled' : ''}>${g.open || rear ? '▾' : '▸'} ${esc(g.name)}<small>${all.length} devices</small></button><button type="button" data-play="${g.id}" aria-pressed="${all.some(x => x.id === selected)}">Play</button><button type="button" data-box="${g.id}" aria-label="${esc(g.name)} menu">⋯</button></div>${shown.map(unit).join('') || '<p class="say">Open it and add a NEXUS to have knobs here.</p>'}</section>`;
  }).join('') + (rear ? '<svg id="cables" aria-hidden="true"></svg>' : '');
  $('#tempo').value = Math.round(v.x.vk_tempo(v.e)), song?.stale();
  if (rear) cables();
  v.watch(list.filter(d => /^(util\.(ana|rec)|mix\.studio64)/.test(d.type)).map(d => d.id));
  keep();
}
const one = id => { const d = list.find(d => d.id === id), old = rack.querySelector(`[data-d="${id}"]`); if (d && old) old.outerHTML = unit(d); };
function keep() { clearTimeout(keep.t); keep.t = setTimeout(() => { try { localStorage.setItem('vektur-rack', v.text()); } catch {} }, 600); }

// ---- Cables
const curve = (a, b) => { const sag = 30 + Math.hypot(b[0] - a[0], b[1] - a[1]) * .16; return `M${a}C${a[0]},${a[1] + sag} ${b[0]},${b[1] + sag} ${b}`; };
function spot(id, out, i) { const j = rack.querySelector(`[data-jack="${id}/${out}/${i}"] .jack`); if (!j) return null; const r = j.getBoundingClientRect(), o = rack.getBoundingClientRect(); return [Math.round(r.left - o.left + r.width / 2), Math.round(r.top - o.top + r.height / 2)]; }
function cables(extra) {
  const svg = $('#cables');
  if (!svg) return;
  svg.innerHTML = v.wires.map(c => { const a = spot(c.from, 1, c.out), b = spot(c.to, 0, c.in); if (!a || !b) return ''; const quiet = selected && c.from !== selected && c.to !== selected ? ' q' : '', sig = v.ports(c.from, true)[c.out].signal, d = curve(a, b); return `<path class="s${quiet}" d="${d}"/><path class="${quiet}" d="${d}" stroke="${color(sig)}"${c.loop ? ' stroke-dasharray="2 12"' : ''}/>`; }).join('') + (extra ? `<path d="${curve(extra.a, extra.b)}" stroke="${extra.c}"/>` : '');
}
const jack = el => { const s = el?.closest?.('[data-jack]'); if (!s) return null; const [d, o, i] = s.dataset.jack.split('/').map(Number); return { ...v.ports(d, !!o)[i], el: s }; };
const wireAt = j => v.wires.find(c => j.output ? c.from === j.device && c.out === j.i : c.to === j.device && c.in === j.i);
const fits = (a, b) => a.output !== b.output && !(a.output ? v.x.vk_check(v.e, a.device, a.i, b.device, b.i) : v.x.vk_check(v.e, b.device, b.i, a.device, a.i));
function join(a, b) {
  const [o, i] = a.output ? [a, b] : [b, a];
  const problem = v.edit((x, e) => v.read(x.vk_connect(e, o.device, o.i, i.device, i.i, 0)));
  if (problem) { v.x.vk_undo(v.e); ask('Not patched', `<p>${esc(problem)}.</p>`); }
  draw();
}
const nameOf = id => { const d = list.find(d => d.id === id); return d ? d.label ? `${d.name}, ${d.label}` : d.name : ''; };
function patchSheet(j) {
  const w = wireAt(j);
  if (w) {
    const far = j.output ? v.ports(w.to, false)[w.in] : v.ports(w.from, true)[w.out];
    return ask(`${j.name}`, `<p>Patched ${j.output ? 'to' : 'from'} ${esc(nameOf(far.device))}: ${esc(far.name)}.${w.loop ? ' This cable closes a loop, so it runs 1.3 ms late.' : ''}</p><button value="pull" class="d">Unplug</button>`, r => { if (r === 'pull') v.edit((x, e) => x.vk_disconnect(e, w.id)), draw(); });
  }
  const all = list.flatMap(d => v.ports(d.id, !j.output)).filter(p => fits(j, p));
  ask(`${j.output ? 'Send' : 'Feed'} ${j.name}`, `<p>${esc(nameOf(j.device))}. ${j.output ? 'Choose where it goes.' : 'Choose what feeds it.'}</p>${all.map((p, k) => `<button value="${k}"><span class="key" style="background:${color(p.signal)}"></span>${esc(nameOf(p.device))}: ${esc(p.name)}</button>`).join('') || '<p>Nothing free fits this socket. Unplug something, or add a splitter from Routing.</p>'}`, r => { if (r !== '') join(j, all[+r]); });
}

// ---- Sheets
function ask(title, body, done) {
  sheet.firstElementChild.innerHTML = `<h3>${esc(title)}</h3>${body}<button value="" class="x">Close</button>`;
  sheet.returnValue = '', sheet.onclose = () => done?.(sheet.returnValue);
  sheet.showModal();
  return sheet.firstElementChild;
}
sheet.addEventListener('click', e => { if (e.target === sheet) sheet.close(''); });
function addSheet() {
  const mine = store('vektur-containers'), ready = Array.from({ length: v.x.vk_combo_count() }, (_, i) => `<button value="c${i}">${esc(v.read(v.x.vk_combo_name(i)))}<small>${esc(v.read(v.x.vk_combo_note(i)))}</small></button>`).join('');
  ask('Add to the rack', `<h4>Ready-made containers</h4>${ready}${mine.length ? `<h4>Your containers</h4>${mine.map((m, i) => `<button value="o${i}">${esc(m.name)}</button>`).join('')}` : ''}` + FAMILY.map(([n, re]) => `<h4>${n}</h4>${v.types.filter(t => re.test(t.id)).map(t => `<button value="${t.id}"><span class="key" style="background:${look(t.id)[0]}"></span>${esc(t.name)}</button>`).join('')}`).join(''), type => {
    if (!type) return;
    if (/^[co]\d+$/.test(type)) return addBox(type[0] === 'c' ? +type.slice(1) : mine[+type.slice(1)].text);
    const id = v.edit((x, e) => v.withText(type, p => x.vk_add(e, p)));
    if (!id) return ask('Already in the rack', '<p>There can only be one of these.</p>');
    if (/^inst/.test(type)) wireUp(id, id, [id]);
    else list = v.devices();
    v.sync(), selected = id, draw(), rack.querySelector(`[data-d="${id}"]`).scrollIntoView({ behavior: 'smooth', block: 'center' });
  });
}
// Wire the usual way: a free keyboard output into the first device, the last one into a mixer or the output
function wireUp(first, last, own) {
  list = v.devices(), v.wires = v.cables();
  const inlet = v.ports(first, false).find(p => p.signal === 4), others = list.filter(d => !own.includes(d.id)), midi = inlet && others.flatMap(d => /^io\.midi/.test(d.type) ? v.ports(d.id, true) : []).find(p => !wireAt(p));
  if (midi) v.x.vk_connect(v.e, midi.device, midi.i, first, inlet.i, 0);
  const main = v.ports(last, true).find(p => p.signal === 0), room = main && others.filter(d => /^(mix|io\.audio-out|util\.mixer)/.test(d.type)).sort((a, b) => (b.type[0] === 'm') - (a.type[0] === 'm')).flatMap(d => v.ports(d.id, false)).find(p => fits(main, p));
  if (room) v.x.vk_connect(v.e, last, main.i, room.device, room.i, 0);
}
function addBox(what) {
  const before = new Set(list.map(d => d.id));
  if (typeof what === 'string' && what.includes('.wav')) v.x.vk_library_add_factory(v.e);
  const bad = v.edit((x, e) => typeof what === 'number' ? (x.vk_insert_combo(e, what), '') : v.withText(what, p => v.read(x.vk_insert_text(e, p))));
  if (bad) return ask('Could not add that', `<p>${esc(bad)}.</p>`);
  const own = v.devices().map(d => d.id).filter(id => !before.has(id));
  if (!own.length) return draw();
  const loose = (id, out) => { const c = v.cables(); return v.ports(id, out).some(p => (out ? p.signal === 0 : p.signal === 4) && !c.some(w => out ? w.from === id : w.to === id)); };
  const first = own.find(id => loose(id, false)) ?? own[0], last = [...own].reverse().find(id => loose(id, true)) ?? own.at(-1);
  wireUp(first, last, own), v.sync(), selected = first, draw(), rack.querySelector(`[data-g="${v.x.vk_group_of(v.e, first)}"]`)?.scrollIntoView({ behavior: 'smooth', block: 'center' });
}
function boxSheet(id) {
  const g = v.group(id), own = list.filter(d => d.group === id);
  let name = g.name;
  const f = ask('Container', `<input id="lab" value="${esc(g.name)}" aria-label="Container name" maxlength="40"><button value="save">Save to your containers<small>Find it under Add. Samples you loaded are not included.</small></button><button value="free">Take the devices out of the container</button><button value="del" class="d">Remove it and its ${own.length} devices</button>`, r => {
    if (name && name !== g.name) v.edit((x, e) => v.withText(name, p => x.vk_rename_group(e, id, p)));
    if (r === 'save') store('vektur-containers', [...store('vektur-containers').filter(m => m.name !== name), { name, text: v.read(v.x.vk_group_text(v.e, id)) }]);
    if (r === 'free') v.edit((x, e) => own.forEach(d => x.vk_set_group(e, d.id, 0)));
    if (r === 'del') v.edit((x, e) => own.forEach(d => x.vk_remove(e, d.id))), selected = 0;
    draw();
  });
  f.querySelector('#lab').oninput = e => name = e.target.value;
}
function presetSheet(d) {
  const all = v.presets(d.id), kinds = [...new Set(all.map(p => p.kind))], mine = store('vektur-presets'), own = mine.map((m, i) => ({ ...m, i })).filter(m => m.type === d.type);
  let name = '';
  const f = ask(`${d.name} presets`, `${kinds.map(k => `<h4>${esc(k)}</h4><div class="two">${all.filter(p => p.kind === k).map(p => `<button value="f${p.i}">${esc(p.name)}</button>`).join('')}</div>`).join('') || (own.length ? '' : '<p>No factory presets for this one. Save your own settings here.</p>')}${own.length ? `<h4>Yours</h4>${own.map(m => `<div class="mine"><button value="m${m.i}">${esc(m.name)}</button><button value="x${m.i}" aria-label="Delete ${esc(m.name)}">Delete</button></div>`).join('')}` : ''}<h4>Save these settings</h4><input id="pn" placeholder="Preset name" aria-label="Preset name" maxlength="40"><button value="save">Save in this browser</button>`, r => {
    const i = +r.slice(1), w = view[d.id] ??= {};
    if (r === 'save') { if (name.trim()) store('vektur-presets', [...mine.filter(m => m.type !== d.type || m.name !== name.trim()), { type: d.type, name: name.trim(), text: v.read(v.x.vk_device_text(v.e, d.id)) }]), w.preset = name.trim(), one(d.id); return; }
    if (r[0] === 'x') return store('vektur-presets', mine.filter((_, k) => k !== i)), presetSheet(d);
    if (r[0] === 'f') v.edit((x, e) => x.vk_apply_preset(e, d.id, i)), w.preset = all[i].name;
    if (r[0] === 'm') { const bad = v.edit((x, e) => v.withText(mine[i].text, p => v.read(x.vk_apply_device_text(e, d.id, p)))); if (bad) return ask('Could not use that preset', `<p>${esc(bad)}.</p>`); w.preset = mine[i].name; }
    if (r) w.seen = 0, draw();
  });
  f.querySelector('#pn').oninput = e => name = e.target.value;
}
function rackSheet() {
  const n = v.x.vk_template_count(), f = ask('Racks', `${Array.from({ length: n }, (_, i) => `<button value="t${i}">${esc(v.read(v.x.vk_template_name(i)))}<small>${esc(v.read(v.x.vk_template_note(i)))}</small></button>`).join('')}<h4>Your rack as text</h4><p>It saves in this browser by itself. Copy the text to keep or share a rack; samples you loaded are not in it.</p><textarea id="proj" aria-label="Rack text"></textarea><div class="two"><button type="button" id="copy">Copy</button><button value="open">Open this text</button></div>`, r => {
    if (r[0] === 't') { v.x.vk_checkpoint(v.e), v.x.vk_open_template(v.e, +r.slice(1)), v.sync(), selected = 0; for (const k in view) delete view[k]; draw(), scrollTo(0, 0); }
    if (r === 'open') { v.x.vk_checkpoint(v.e); const bad = v.load(text); if (bad) ask('Could not open that', `<p>${esc(bad)}.</p>`); else draw(); }
  });
  let text = f.querySelector('#proj').value = v.text();
  f.querySelector('#proj').oninput = e => text = e.target.value;
  f.querySelector('#copy').onclick = async e => { try { await navigator.clipboard.writeText(text); e.target.textContent = 'Copied'; } catch { f.querySelector('#proj').select(); e.target.textContent = 'Select and copy'; } };
}
function menuSheet(d) {
  const boxes = [...new Set(list.map(x => x.group).filter(Boolean))], i = list.findIndex(x => x.id === d.id), f = ask(d.name, `<input id="lab" value="${esc(d.label)}" placeholder="Name on the panel" aria-label="Name on the panel" maxlength="40">${d.type === 'macro.nexus' ? '<p>Separate names with commas to name the knobs, like Tone, Space, Dirt.</p>' : ''}<select id="grp" aria-label="Container"><option value="0">Not in a container</option>${boxes.map(g => `<option value="${g}"${g === d.group ? ' selected' : ''}>In ${esc(v.group(g).name)}</option>`).join('')}<option value="new">In a new container</option></select><button value="sel">${selected === d.id ? 'Deselect' : 'Select'}<small>Shows its cables, and the keyboard plays it</small></button><div class="two"><button value="up"${i ? '' : ' disabled'}>Move up</button><button value="dn"${i < list.length - 1 ? '' : ' disabled'}>Move down</button></div><button value="def">Reset all controls</button><button value="del" class="d">Remove from rack</button>`, r => {
    if (label !== d.label) v.edit((x, e) => v.withText(label, p => x.vk_set_label(e, d.id, p)));
    const to = f.querySelector('#grp').value;
    if (to !== String(d.group)) v.edit((x, e) => x.vk_set_group(e, d.id, to === 'new' ? v.withText('Container', p => x.vk_add_group(e, p)) : +to));
    if (r === 'sel') selected = selected === d.id ? 0 : d.id;
    if (r === 'up' || r === 'dn') v.edit((x, e) => x.vk_move(e, d.id, i + (r === 'up' ? -1 : 1)));
    if (r === 'def') v.edit((x, e) => params(d).forEach(p => x.vk_set_param(e, d.id, p.id, p.def)));
    if (r === 'del') v.edit((x, e) => x.vk_remove(e, d.id)), selected = 0;
    draw();
  });
  let label = d.label;
  f.querySelector('#lab').oninput = e => label = e.target.value;
}
function valueSheet(d, p) {
  const sources = list.filter(x => x.type === 'macro.nexus' && x.id !== d.id).flatMap(x => v.ports(x.id, true)), now = v.links.find(m => m.target === d.id && m.param === p.id);
  const f = ask(p.name, `<p id="now">${esc(show(d, p, v.get(d.id, p.id)))}</p><input type="range" min="0" max="1" step="any" value="${pos(p, v.get(d.id, p.id))}" aria-label="${esc(p.name)}"><button value="def">Reset to ${esc(show(d, p, p.def))}</button>${sources.length ? `<h4>Macro control</h4><select id="mac" aria-label="Macro control"><option value="">None</option>${sources.map((s, k) => `<option value="${k}"${now && now.source === s.device && now.output === s.i ? ' selected' : ''}>${esc(nameOf(s.device))}: ${esc(s.name)}</option>`).join('')}</select>` : '<p>Add NEXUS Macros to move several controls with one knob.</p>'}<button value="auto">Automate in the song<small>Draw how it moves over time</small></button>`, r => {
    if (r === 'auto') return song.automate(d.id, p.id), showSong(true);
    if (r === 'def') v.x.vk_checkpoint(v.e), v.set(d.id, p.id, p.def);
    const m = f.querySelector('#mac');
    if (m) { const was = now ? sources.findIndex(s => s.device === now.source && s.i === now.output) : -1, to = m.value === '' ? -1 : +m.value; if (was !== to) v.edit((x, e) => { if (now) x.vk_remove_macro(e, now.id); if (to >= 0) x.vk_add_macro(e, sources[to].device, sources[to].i, d.id, p.id, 0, 1); }); }
    draw();
  });
  let first = true;
  f.querySelector('[type=range]').oninput = e => { if (first) v.x.vk_checkpoint(v.e), first = false; const x = val(p, +e.target.value); v.set(d.id, p.id, x), f.querySelector('#now').textContent = show(d, p, x); };
}

// ---- Touch and mouse
const host = el => { const u = el.closest?.('.unit'); return u && list.find(d => d.id === +u.dataset.d); };
function turn(k, d, p, x) {
  song.touch(d.id, p.id, pos(p, x)), v.set(d.id, p.id, x), k.style.setProperty('--a', pos(p, x) * 280 - 140 + 'deg'), k.setAttribute('aria-valuenow', x), k.setAttribute('aria-valuetext', show(d, p, x));
  const n = k.nextElementSibling; n.dataset.name ??= n.textContent, n.textContent = show(d, p, x);
  clearTimeout(k.t), k.t = setTimeout(() => n.textContent = n.dataset.name, 900), keep();
}
rack.addEventListener('pointerdown', e => {
  const d = host(e.target), k = e.target.closest('.knob'), b = e.target.closest('.bars'), pad = e.target.closest('[data-pad]'), j = e.target.closest('.jack') && jack(e.target);
  if (k) {
    const p = params(d).find(p => p.id === +k.dataset.p);
    v.x.vk_checkpoint(v.e), k.setPointerCapture(e.pointerId), drag = { k, d, p, y: e.clientY, x: e.clientX, t: pos(p, v.get(d.id, p.id)) }, e.preventDefault(), k.focus({ preventScroll: true });
    const now = performance.now();
    if (now - (k.last ?? 0) < 320) turn(k, d, p, p.def), drag = null;
    k.last = now;
  } else if (b) v.x.vk_checkpoint(v.e), b.setPointerCapture(e.pointerId), drag = { b, d }, bars(e);
  else if (pad) { const w = view[d.id], n = +pad.dataset.pad; audition(d, n); if (w.pad !== n) w.pad = n, one(d.id); }
  else if (j) drag = { j, x: e.clientX, y: e.clientY }, e.target.closest('.jack').setPointerCapture(e.pointerId);
});
function bars(e) {
  const r = drag.b.getBoundingClientRect(), k = Math.min(15, Math.max(0, Math.floor((e.clientX - r.left) / r.width * 16))), x = Math.min(1, Math.max(0, 1 - (e.clientY - r.top - 4) / (r.height - 8)));
  v.set(drag.d.id, +drag.b.dataset.bars + k, x < .04 ? 0 : x), drag.b.children[k].style.height = x * 100 + '%', keep();
}
rack.addEventListener('pointermove', e => {
  if (!drag) return;
  if (drag.k) { const fine = e.shiftKey ? .15 : 1; drag.t = Math.min(1, Math.max(0, drag.t + ((drag.y - e.clientY) + (e.clientX - drag.x)) / 190 * fine)), drag.y = e.clientY, drag.x = e.clientX, turn(drag.k, drag.d, drag.p, val(drag.p, drag.t)); }
  else if (drag.b) bars(e);
  else if (drag.j && (drag.on || Math.hypot(e.clientX - drag.x, e.clientY - drag.y) > 9)) {
    if (!drag.on) { drag.on = true, rack.classList.add('dim'), drag.j.el.classList.add('armed'); for (const s of rack.querySelectorAll('[data-jack]')) s.classList.toggle('can', fits(drag.j, jack(s))); }
    const o = rack.getBoundingClientRect();
    cables({ a: spot(drag.j.device, +drag.j.output, drag.j.i), b: [e.clientX - o.left, e.clientY - o.top], c: color(drag.j.signal) });
    if (e.clientY < 130) scrollBy(0, -9); else if (e.clientY > innerHeight - 160) scrollBy(0, 9);
  }
});
const drop = e => {
  if (drag?.j) {
    const from = drag.j, on = drag.on;
    rack.classList.remove('dim'), drag = null;
    if (!on) return;  // a plain tap: the click handler opens the sheet
    const to = e.type === 'pointerup' && jack(document.elementFromPoint(e.clientX, e.clientY));
    if (to && fits(from, to)) join(from, to); else draw();
    drop.done = performance.now();
  }
  drag = null;
};
rack.addEventListener('pointerup', drop), rack.addEventListener('pointercancel', drop);
rack.addEventListener('keydown', e => {
  const k = e.target.closest('.knob'), s = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[e.key];
  if (!k || !s) return;
  const d = host(k), p = params(d).find(p => p.id === +k.dataset.p);
  e.preventDefault(), turn(k, d, p, val(p, pos(p, v.get(d.id, p.id)) + s * (p.step ? 1 / (p.max - p.min) : .02)));
});
rack.addEventListener('change', e => { const d = host(e.target); if (e.target.matches('select[data-p]')) v.x.vk_checkpoint(v.e), v.set(d.id, +e.target.dataset.p, +e.target.value), one(d.id), keep(); });
rack.addEventListener('click', e => {
  const d = host(e.target), t = e.target.closest('button');
  if (t?.dataset.fold) { const g = +t.dataset.fold; v.both('vk_set_group_open', g, v.group(g).open ? 0 : 1); return draw(); }
  if (t?.dataset.box) return boxSheet(+t.dataset.box);
  if (t?.dataset.play) { const own = list.filter(x => x.group === +t.dataset.play), was = own.some(x => x.id === selected); selected = was ? 0 : (own.find(x => /^macro\.key/.test(x.type)) ?? own.find(x => /^play/.test(x.type)) ?? own.find(x => /^inst/.test(x.type)))?.id ?? 0; return draw(); }
  if (!d || !t) return;
  const w = view[d.id], s = t.dataset;
  if (s.on) v.x.vk_checkpoint(v.e), v.both('vk_set_on', d.id, d.on ? 0 : 1), d.on = !d.on, one(d.id), keep();
  else if (s.presets) presetSheet(d);
  else if (s.curve) w.curve = +s.curve, one(d.id);
  else if (s.desk) w.desk = s.desk, one(d.id);
  else if (s.ch) w.ch = +s.ch, one(d.id);
  else if (s.rec) press(d, +s.rec);
  else if (s.menu) menuSheet(d);
  else if (s.jack) { if (performance.now() - (drop.done ?? 0) > 400) patchSheet(jack(t)); }
  else if (s.more) valueSheet(d, params(d).find(p => p.id === +s.more));
  else if (t.className === 'sw') { v.x.vk_checkpoint(v.e); const x = v.get(d.id, +s.p) > .5 ? 0 : 1; v.set(d.id, +s.p, x), t.setAttribute('aria-pressed', !!x), t.textContent = x ? 'On' : 'Off', keep(); }
  else if (s.page) w.page = s.page, one(d.id);
  else if (s.lane) w.lane = +s.lane, w.seen = 0, w.page = `Lane ${w.lane + 1}`, one(d.id);
  else if (s.oct) w.oct = Math.min(8, Math.max(-1, w.oct + +s.oct)), one(d.id);
  else if (s.mode) w.mode = s.mode, one(d.id);
  else if (s.steps) w.step = +s.steps, one(d.id);
  else if (s.step) tapStep(d, w, +s.step, +s.note);
  else if (s.slot) loadSample(d, +s.slot);
});
function tapStep(d, w, step, note) {
  const at = cell(d, w, step), forge = d.type === 'seq.step-forge', on = v.data(d.id, at + 1) > 0 && Math.round(v.data(d.id, at)) === note;
  v.x.vk_checkpoint(v.e);
  if (w.mode === 'note' || !on) { if (on) v.setData(d.id, at + 1, 0); else v.setData(d.id, at, note), v.setData(d.id, at + 1, step % 4 ? .7 : 1); }
  else if (w.mode === 'tie') v.setData(d.id, at + 2, v.data(d.id, at + 2) > .5 ? 0 : 1);
  else if (w.mode === 'ratchet') v.setData(d.id, at + 3, (v.data(d.id, at + 3) + 1) % 4);
  else if (forge) { const c = [0, -.25, -.5, -.75], k = (c.indexOf(Math.round(v.data(d.id, at + 2) * 4) / 4) + 1) % 4; v.setData(d.id, at + 2, c[k]), ask('Step chance', `<p>Step ${step + 1} now plays ${100 + c[k] * 100}% of the time.</p>`); }
  one(d.id), keep();
}
// Recorder buttons. Recording ends by itself when a length is set; the take then lands in the sample slot.
async function press(d, p) {
  await v.start();
  const on = v.get(d.id, p) > .5;
  if (p === 0 && !on) v.set(d.id, 4, 0);
  if (p === 4 && !on && !v.sampleSlots(d.id)[0]) return ask('Nothing recorded yet', '<p>Patch a sound into the recorder and press Record first.</p>');
  v.set(d.id, p, on ? 0 : 1), one(d.id);
}
function live() {
  for (const el of rack.querySelectorAll('[data-live],[data-meter]')) {
    const d = host(el), x = d && v.values(d.id), k = el.dataset;
    if (!x) continue;
    if (k.meter) el.style.transform = `scaleY(${Math.min(1, Math.sqrt(x[+k.meter]))})`;
    else if (k.live === 'spec') for (let i = 0; i < 48; i++) el.children[i].style.transform = `scaleY(${Math.max(.01, Math.min(1, (x[i] + 84) / 84))})`;
    else if (k.live === 'say') { if (x[48] > -80) el.textContent = `Loudness ${x[50].toFixed(0)} dB, stereo match ${Math.round(x[49] * 100)}%`; }
    else if (k.live === 'tape') el.textContent = ['Ready', 'Waiting for the next bar', `Recording ${x[1].toFixed(1)} s`, `Playing ${x[1].toFixed(1)} s`][Math.round(x[0])];
    else if (k.live === 'in') el.firstChild.style.transform = `scaleX(${Math.min(1, Math.sqrt(x[2]))})`;
  }
}
async function audition(d, pad) { await v.start(); v.play(d.id, 35 + pad, true), setTimeout(() => v.play(d.id, 35 + pad, false), 120); }
// The keyboard plays the highlighted device if it takes notes, otherwise the rack's MIDI input.
const target = () => { const d = list.find(d => d.id === selected); return d && /^(inst|play|macro\.key)/.test(d.type) ? d.id : 0; };
const note = (n, on, to) => to ? v.play(to, n, on) : v.note(n, on);
function loadSample(d, slot) {
  const name = v.sampleSlots(d.id)[slot], f = ask(`Sample ${slot + 1}`, `<p>${name ? esc(name) : 'Empty'}</p><input type="file" id="file" accept="audio/*" aria-label="Choose an audio file">${name ? '<button value="clear" class="d">Remove sample</button>' : ''}<p id="msg"></p>`, r => { if (r === 'clear') v.edit((x, e) => x.vk_clear_sample(e, d.id, slot)), draw(); });
  f.querySelector('#file').onchange = async e => {
    const file = e.target.files[0], msg = f.querySelector('#msg');
    if (!file) return;
    msg.textContent = 'Reading…';
    try {
      const ctx = new (window.OfflineAudioContext || window.webkitOfflineAudioContext)(2, 1, 48000), audio = await ctx.decodeAudioData(await file.arrayBuffer());
      if (audio.duration > 120) return msg.textContent = 'Please use a file under two minutes.';
      v.x.vk_checkpoint(v.e), v.setSample(d.id, slot, file.name.replace(/\.\w+$/, '').slice(0, 40), audio);
      if (d.type === 'inst.impact16') slot < 16 ? v.set(d.id, 100 + slot * 10, 10) : v.set(d.id, 302 + (slot - 16) * 10, 11);
      sheet.close(''), draw();
    } catch { msg.textContent = 'This browser cannot read that file.'; }
  };
}

// ---- Keyboard
const board = $('#board'), held = new Map();
function keys() {
  const n = board.clientWidth > 620 ? 15 : 10, w = 100 / n, white = [0, 2, 4, 5, 7, 9, 11];
  board.innerHTML = Array.from({ length: n }, (_, i) => { const note = white[i % 7] + 12 * Math.floor(i / 7); return `<b data-n="${note}" style="left:${i * w}%;width:${w}%"></b>${[0, 1, 3, 4, 5].includes(i % 7) && i < n - 1 ? `<b class="k" data-n="${note + 1}" style="left:${(i + .68) * w}%;width:${w * .64}%"></b>` : ''}`; }).join('');
}
function touch(e) {
  const k = document.elementFromPoint(e.clientX, e.clientY)?.closest?.('#board b'), n = k ? +k.dataset.n + 12 * (octave + 1) : -1, was = held.get(e.pointerId);
  if (was?.n === n) return;
  if (was?.k) note(was.n, false, was.to), was.k.classList.remove('on');
  const to = target();
  if (k) note(n, true, to), k.classList.add('on');
  held.set(e.pointerId, { n, k, to });
}
board.addEventListener('pointerdown', async e => { e.preventDefault(); if (!v) return; held.set(e.pointerId, { n: -1 }); if (v.ctx?.state === 'running') return touch(e); await v.start(); if (held.has(e.pointerId)) touch(e); });
addEventListener('pointermove', e => { if (held.has(e.pointerId)) touch(e); });
for (const t of ['pointerup', 'pointercancel']) addEventListener(t, e => { const h = held.get(e.pointerId); if (h?.k) note(h.n, false, h.to), h.k.classList.remove('on'); held.delete(e.pointerId); });
$('#up').onclick = () => octave = Math.min(7, octave + 1), $('#down').onclick = () => octave = Math.max(0, octave - 1);
const TYPE = 'awsedftgyhujkolp', typed = new Map();
addEventListener('keydown', e => { if (!v || e.repeat || e.metaKey || e.ctrlKey || sheet.open || /INPUT|SELECT|TEXTAREA/.test(e.target.tagName)) return; const i = TYPE.indexOf(e.key); if (e.key === ' ' && e.target === document.body) e.preventDefault(), $('#play').click(); if (i >= 0) { const n = i + 12 * (octave + 1), to = target(); typed.set(i, { n, to }), v.start().then(() => note(n, true, to)); } });
addEventListener('keyup', e => { const i = TYPE.indexOf(e.key), t = typed.get(i); if (t) note(t.n, false, t.to), typed.delete(i); });

// ---- Header
async function run(on, countIn = 0) {
  await v.start(), playing = on;
  if (on) v.live('vk_locate', song.cursor), v.live('vk_set_count_in', countIn);
  v.live('vk_set_playing', on ? 1 : 0);
  if (!on) song.stopped(), v.live('vk_locate', song.cursor);
  $('#play').textContent = on ? 'Stop' : 'Play', $('#play').setAttribute('aria-pressed', on);
}
function showSong(on) { inSong = on, $('#song').hidden = !on, rack.hidden = on, $('#tosong').setAttribute('aria-pressed', on); if (on) song.open(); else draw(); scrollTo(0, 0); }
$('#tosong').onclick = () => showSong(!inSong);
$('#play').onclick = () => run(!playing);
const tempo = t => { t = Math.min(300, Math.max(20, t || 120)), v.both('vk_set_tempo', t), $('#tempo').value = Math.round(t), keep(); };
$('#tempo').onchange = e => tempo(+e.target.value), $('#slower').onclick = () => tempo(+$('#tempo').value - 2), $('#faster').onclick = () => tempo(+$('#tempo').value + 2);
$('#flip').onclick = e => { if (inSong) return showSong(false); rack.classList.add('turn'); setTimeout(() => { rear = !rear, e.target.textContent = rear ? 'Front' : 'Rear', e.target.setAttribute('aria-pressed', rear), draw(), rack.classList.remove('turn'), setTimeout(() => rear && cables(), 200); }, 160); };
for (const [b, f] of [['undo', 'vk_undo'], ['redo', 'vk_redo']]) $('#' + b).onclick = () => { if (v.x[f](v.e)) v.sync(), draw(), song.open(); };
$('#add').onclick = () => { if (inSong) showSong(false); addSheet(); }, $('#racks').onclick = rackSheet;
addEventListener('resize', () => { keys(); if (rear && v) cables(); });

let lastStep = -1;
function tick() {
  const [l, r] = v.meter, m = $('#meter').children;
  m[0].style.transform = `scaleX(${Math.min(1, Math.sqrt(l))})`, m[1].style.transform = `scaleX(${Math.min(1, Math.sqrt(r))})`, v.meter = [l * .86, r * .86];
  const at = Math.floor(v.beat * 8 + 1e-4);
  if (playing && at !== lastStep && !rear) {
    lastStep = at;
    for (const g of rack.querySelectorAll('.grid')) {
      const d = host(g), w = view[d.id], forge = d.type === 'seq.step-forge', DIV = [16, 8, 4, 2, 1.5, 1, .75, 2 / 3, .5, .375, 1 / 3, .25, 1 / 6, .125], steps = v.get(d.id, forge ? w.lane * 10 : 2), s = Math.floor(v.beat / DIV[v.get(d.id, forge ? w.lane * 10 + 1 : 1)] + 1e-4) % steps;
      g.querySelectorAll('.now').forEach(c => c.classList.remove('now')), g.querySelectorAll(`[data-step="${s}"]`).forEach(c => c.classList.add('now'));
    }
  }
  live(), song.tick(playing), v.pollTakes(), requestAnimationFrame(tick);
}

async function boot(saved) {
  v = window.vektur = await Vektur.open();
  let text = saved?.text;
  if (!text) try { text = localStorage.getItem('vektur-rack'); } catch {}
  if (!text || v.load(text)) v.x.vk_open_template(v.e, 0), v.sync();
  v.onTake = id => { v.set(id, 0, 0), one(id), keep(); };
  song = window.song = new SongView({ v, ask, esc, look, keep, run, params, pos, show, list: () => list, name: nameOf, select: id => selected = id, selected: () => selected, playing: () => playing, visible: () => inSong,
    knob: (id, p, at) => { const k = rack.hidden ? null : rack.querySelector(`[data-d="${id}"] .knob[data-p="${p.id}"]`); if (k && drag?.k !== k) k.style.setProperty('--a', at * 280 - 140 + 'deg'); } });
  keys(), draw(), song.open(), tick();
}
const hot = window.claude?.hot;
hot?.snapshot(() => ({ text: v?.text() }));
const begin = d => boot(d).catch(err => { rack.innerHTML = `<p id="wait">The rack could not start in this browser. It needs a recent version with WebAssembly.</p>`; console.error(err); });
hot?.ready ? hot.ready(begin) : begin(hot?.data);
}
