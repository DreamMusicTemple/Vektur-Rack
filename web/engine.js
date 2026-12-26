// The page's side of the engine: the editable model, and the link to the audio thread.
class Vektur {
  static async open() {
    const v = new Vektur(), text = atob(VEKTUR_WASM);
    v.wasm = Uint8Array.from(text, c => c.charCodeAt(0));
    const mod = await WebAssembly.compile(v.wasm), imports = {};
    for (const i of WebAssembly.Module.imports(mod)) (imports[i.module] ??= {})[i.name] = () => 8;
    v.x = (await WebAssembly.instantiate(mod, imports)).exports;
    v.x._initialize?.();
    v.e = v.x.vk_create();
    v.x.vk_prepare(v.e, 48000);
    v.tmp = v.x.malloc(64), v.sent = new Set(), v.meter = [0, 0], v.beat = 0;
    v.types = Array.from({ length: v.x.vk_type_count(v.e) }, (_, i) => ({ id: v.read(v.x.vk_type_id(v.e, i)), name: v.read(v.x.vk_type_name(v.e, i)) }));
    return v;
  }
  read(p) { if (!p) return ''; const m = new Uint8Array(this.x.memory.buffer); let q = p; while (m[q]) q++; return new TextDecoder().decode(m.subarray(p, q)); }
  put(s) { const b = new TextEncoder().encode(s + '\0'), p = this.x.malloc(b.length); new Uint8Array(this.x.memory.buffer).set(b, p); return p; }
  withText(s, use) { const p = this.put(s), r = use(p); this.x.free(p); return r; }
  // ---- Reading the rack
  devices() {
    const { x, e } = this;
    return Array.from({ length: x.vk_device_count(e) }, (_, i) => {
      const id = x.vk_device_at(e, i);
      return { id, type: this.read(x.vk_device_type(e, id)), name: this.read(x.vk_device_name(e, id)), label: this.read(x.vk_label(e, id)), group: x.vk_group_of(e, id), on: !!x.vk_is_on(e, id), can: !!x.vk_can_switch(e, id) };
    });
  }
  params(id) {
    const { x, e, tmp } = this;
    return Array.from({ length: x.vk_param_count(e, id) }, (_, i) => {
      x.vk_param_at(e, id, i, tmp);
      const u = new Uint32Array(x.memory.buffer, tmp, 7), f = new Float32Array(x.memory.buffer, tmp, 7);
      const p = { i, id: u[0], name: this.read(u[1]), unit: this.read(u[2]), min: f[3], max: f[4], def: f[5], log: u[6] === 1, step: u[6] === 2 };
      if (p.step && p.max - p.min < 40) {
        const c = Array.from({ length: p.max - p.min + 1 }, (_, k) => this.read(x.vk_choice_name(e, id, i, p.min + k)));
        if (c.some(Boolean)) p.choices = c;
      }
      if (p.step && !p.choices && this.read(x.vk_choice_name(e, id, i, 60))) p.named = true;
      return p;
    });
  }
  choice(id, i, v) { return this.read(this.x.vk_choice_name(this.e, id, i, v)); }
  ports(id, output) {
    const { x, e, tmp } = this;
    return Array.from({ length: x.vk_port_count(e, id, output) }, (_, i) => { x.vk_port_at(e, id, output, i, tmp); const u = new Uint32Array(x.memory.buffer, tmp, 2); return { device: id, i, output, name: this.read(u[0]), signal: u[1] }; });
  }
  cables() {
    const { x, e, tmp } = this;
    return Array.from({ length: x.vk_cable_count(e) }, (_, i) => { x.vk_cable_at(e, i, tmp); const u = new Uint32Array(x.memory.buffer, tmp, 6); return { id: u[0], from: u[1], to: u[2], out: u[3], in: u[4], loop: !!(u[5] & 255) }; });
  }
  macros() {
    const { x, e, tmp } = this;
    return Array.from({ length: x.vk_macro_count(e) }, (_, i) => { x.vk_macro_at(e, i, tmp); const u = new Uint32Array(x.memory.buffer, tmp, 7); return { id: u[0], source: u[1], target: u[2], output: u[3], param: u[4] }; });
  }
  get(id, p) { return this.x.vk_get_param(this.e, id, p); }
  data(id, i) { return this.x.vk_get_data(this.e, id, i); }
  sampleSlots(id) { return Array.from({ length: this.x.vk_sample_slots(this.e, id) }, (_, i) => this.read(this.x.vk_sample_name(this.e, id, i))); }
  group(id) { return { id, name: this.read(this.x.vk_group_name(this.e, id)), open: !!this.x.vk_group_open(this.e, id) }; }
  presets(id) { const { x, e } = this; return Array.from({ length: x.vk_preset_count(e, id) }, (_, i) => ({ i, name: this.read(x.vk_preset_name(e, id, i)), kind: this.read(x.vk_preset_kind(e, id, i)) })); }
  // ---- Values for meters and displays, from whichever engine is sounding
  watch(ids) { this.watching = ids; if (this.node?.port) this.node.port.postMessage({ watch: ids }); }
  values(id) {
    if (this.node?.port) return this.live_?.[id];
    const { x, e } = this, p = this.vals ??= x.malloc(320), n = Math.min(80, x.vk_readouts(e, id, p, 80));
    return new Float32Array(x.memory.buffer, p, n).slice();
  }
  piece(m) {  // a take arriving from the audio thread
    if (!m.at) this.taking = { left: new Float32Array(m.total), right: new Float32Array(m.total) };
    const t = this.taking;
    t.left.set(m.left, m.at), t.right.set(m.right, m.at);
    if (m.at + m.left.length >= m.total) this.store(m.take, 0, 'Take', m.rate, t.left, t.right), this.taking = null, this.onTake?.(m.take);
  }
  pollTakes() { if (this.simple) for (const id of this.watching ?? []) if (this.x.vk_keep_recording(this.e, id)) this.onTake?.(id); }
  // ---- Live values: both engines at once
  both(name, ...a) { this.x[name](this.e, ...a); if (this.node?.port) this.node.port.postMessage([name, ...a]); }
  set(id, p, v) { this.both('vk_set_param', id, p, v); }
  setData(id, i, v) { this.both('vk_set_data', id, i, v); }
  live(name, ...a) { if (this.node?.port) this.node.port.postMessage([name, ...a]); else this.x[name](this.e, ...a); }
  note(n, on) { this.live('vk_send_midi', on ? 0x90 : 0x80, n, on ? 100 : 0); }
  play(id, n, on) { this.live('vk_play', id, on ? 0x90 : 0x80, n, on ? 100 : 0); }
  // ---- Structural edits
  text() { return this.read(this.x.vk_project_text(this.e)); }
  edit(change) { this.x.vk_checkpoint(this.e); const r = change(this.x, this.e); this.sync(); return r; }
  sync() {
    const { x, e } = this;
    x.vk_commit(e);
    if (!this.node?.port) return;
    for (let i = 0, n = x.vk_library_count(e); i < n; i++) {
      const file = this.read(x.vk_library_file(e, i));
      if (this.sent.has(file)) continue;
      this.sent.add(file);
      const l = x.vk_library_audio(e, i, 0, this.tmp, this.tmp + 8), r = x.vk_library_audio(e, i, 1, 0, 0), frames = new Uint32Array(x.memory.buffer, this.tmp, 1)[0], rate = new Float64Array(x.memory.buffer, this.tmp + 8, 1)[0];
      this.node.port.postMessage({ sample: { name: this.read(x.vk_library_name(e, i)), rate, left: new Float32Array(x.memory.buffer, l, frames).slice(), right: new Float32Array(x.memory.buffer, r, frames).slice() } });
    }
    this.node.port.postMessage({ text: this.text() });
  }
  load(text) {
    if (text.includes('.wav')) this.x.vk_library_add_factory(this.e);
    const error = this.withText(text, p => this.read(this.x.vk_open_project_text(this.e, p)));
    if (!error) this.sync();
    return error;
  }
  setSample(id, slot, name, audio) {
    this.store(id, slot, name, audio.sampleRate, audio.getChannelData(0), audio.getChannelData(audio.numberOfChannels > 1 ? 1 : 0));
  }
  store(id, slot, name, rate, left, right) {
    const { x, e } = this, n = left.length, l = x.malloc(4 * n), r = x.malloc(4 * n);
    new Float32Array(x.memory.buffer, l, n).set(left), new Float32Array(x.memory.buffer, r, n).set(right);
    this.withText(name, p => x.vk_set_sample(e, id, slot, p, rate, l, r, n));
    x.free(l), x.free(r), this.sync();
  }
  // ---- The song
  song() { return JSON.parse(this.read(this.x.vk_song_text(this.e))); }
  setSong(s) { this.x.vk_checkpoint(this.e), this.withText(JSON.stringify(s), p => this.x.vk_set_song_text(this.e, p)), this.sendSong(); }
  sendSong(quiet) {  // quiet: a lane whose knob is being held, so the hand wins over the curve
    if (!this.node?.port) return;
    const s = this.song();
    for (const l of s.lanes) if (quiet?.has(l.device + '/' + l.param)) l.off = true;
    this.node.port.postMessage({ song: JSON.stringify(s) });
  }
  heard() {  // live notes captured since last asked: position, note, velocity
    if (this.simple) { const { x, e } = this, p = this.caps ??= x.malloc(1536), n = x.vk_captured(e, p, 64); return Array.from(new Float64Array(x.memory.buffer, p, 3 * n)); }
    const h = this.heard_ ?? []; this.heard_ = []; return h;
  }
  async bounce(from, to, tail, progress) {  // renders on a copy of the engine, a little at a time so the page stays alive
    const { x, e } = this, rate = 48000, total = Number(x.vk_bounce_begin(e, rate, from, to, tail)), n = 8192, l = x.malloc(4 * n), r = x.malloc(4 * n), out = new DataView(new ArrayBuffer(44 + total * 4));
    const word = (at, s) => [...s].forEach((c, i) => out.setUint8(at + i, c.charCodeAt(0)));
    word(0, 'RIFF'), out.setUint32(4, 36 + total * 4, true), word(8, 'WAVEfmt '), out.setUint32(16, 16, true), out.setUint16(20, 1, true), out.setUint16(22, 2, true), out.setUint32(24, rate, true), out.setUint32(28, rate * 4, true), out.setUint16(32, 4, true), out.setUint16(34, 16, true), word(36, 'data'), out.setUint32(40, total * 4, true);
    let at = 0, peak = 0;
    for (let k; (k = x.vk_bounce_next(e, l, r, n)) > 0;) {
      const a = new Float32Array(x.memory.buffer, l, k), b = new Float32Array(x.memory.buffer, r, k);
      for (let i = 0; i < k; i++, at++) { peak = Math.max(peak, Math.abs(a[i]), Math.abs(b[i])); out.setInt16(44 + at * 4, Math.max(-1, Math.min(1, a[i])) * 32767, true), out.setInt16(46 + at * 4, Math.max(-1, Math.min(1, b[i])) * 32767, true); }
      if (progress(at / total) === false) break;
      await new Promise(f => setTimeout(f));
    }
    x.vk_bounce_end(e), x.free(l), x.free(r);
    return at < total ? null : { blob: new Blob([out], { type: 'audio/wav' }), peak };
  }
  // ---- Audio
  async start() {
    if (this.ctx) return this.ctx.resume();
    const ctx = this.ctx = new (window.AudioContext || window.webkitAudioContext)({ latencyHint: 'interactive' });
    const waking = ctx.resume();
    try {
      await ctx.audioWorklet.addModule('worklet.js');
      this.node = new AudioWorkletNode(ctx, 'vektur', { numberOfInputs: 0, outputChannelCount: [2], processorOptions: { wasm: this.wasm } });
      this.node.port.onmessage = m => { if (m.data.take) return this.piece(m.data); if (m.data.heard) return void (this.heard_ ??= []).push(...m.data.heard); this.live_ = m.data[3], this.meter = [Math.max(m.data[0], this.meter[0]), Math.max(m.data[1], this.meter[1])], this.beat = m.data[2]; };
      this.sync(), this.watch(this.watching ?? []);
    } catch (err) {  // no worklet here: render on the page itself
      const { x, e } = this, size = 1024, a = x.malloc(8 * size), p = x.malloc(8);
      new Uint32Array(x.memory.buffer, p, 2).set([a, a + 4 * size]);
      x.vk_prepare(e, ctx.sampleRate), x.vk_start(e), x.vk_commit(e);
      this.node = ctx.createScriptProcessor(size, 0, 2);
      this.node.onaudioprocess = ev => {
        x.vk_pump(e), x.vk_render(e, 0, p, size);
        const f = new Float32Array(x.memory.buffer, a, 2 * size);
        ev.outputBuffer.getChannelData(0).set(f.subarray(0, size)), ev.outputBuffer.getChannelData(1).set(f.subarray(size));
        x.vk_take_meter(e, this.tmp, this.tmp + 4);
        const m = new Float32Array(x.memory.buffer, this.tmp, 2);
        this.meter = [Math.max(m[0], this.meter[0]), Math.max(m[1], this.meter[1])], this.beat = x.vk_song_position(e);
      };
      this.simple = true;
    }
    this.node.connect(ctx.destination);
    return waking;
  }
}
