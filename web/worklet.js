// Runs the engine on the audio thread. The page keeps its own copy as the editable model and
// sends this one project text after structural edits, and single values while a control moves.
class VekturProcessor extends AudioWorkletProcessor {
  constructor(o) {
    super();
    const mod = new WebAssembly.Module(o.processorOptions.wasm), imports = {};
    for (const i of WebAssembly.Module.imports(mod)) (imports[i.module] ??= {})[i.name] = () => 8;
    this.x = new WebAssembly.Instance(mod, imports).exports;
    this.x._initialize?.();
    this.e = this.x.vk_create();
    this.x.vk_prepare(this.e, sampleRate);
    for (const t of ['inst.spectra', 'fx.chamber']) this.str(t, p => this.x.vk_remove(this.e, this.x.vk_add(this.e, p)));  // build shared tables before sound starts
    this.buf = this.x.malloc(4 * 256), this.ptr = this.x.malloc(8), this.peak = this.x.malloc(8);
    new Uint32Array(this.x.memory.buffer, this.ptr, 2).set([this.buf, this.buf + 512]);
    this.x.vk_start(this.e);
    this.n = 0, this.watch = [], this.values = this.x.malloc(4 * 80), this.info = this.x.malloc(16), this.caps = this.x.malloc(24 * 64);
    this.port.onmessage = m => this.receive(m.data);
  }
  str(s, use) {
    const b = [];
    for (const ch of s) { const c = ch.codePointAt(0); if (c < 128) b.push(c); else if (c < 2048) b.push(192 | c >> 6, 128 | c & 63); else if (c < 65536) b.push(224 | c >> 12, 128 | c >> 6 & 63, 128 | c & 63); else b.push(240 | c >> 18, 128 | c >> 12 & 63, 128 | c >> 6 & 63, 128 | c & 63); }
    b.push(0);
    const p = this.x.malloc(b.length);
    new Uint8Array(this.x.memory.buffer).set(b, p);
    const r = use(p);
    this.x.free(p);
    return r;
  }
  receive(m) {
    const { x, e } = this;
    if (m.watch) this.watch = m.watch;
    else if (m.song) this.str(m.song, p => x.vk_set_song_text(e, p));
    else if (m.sample) {
      const n = m.sample.left.length, l = x.malloc(4 * n), r = x.malloc(4 * n);
      new Float32Array(x.memory.buffer, l, n).set(m.sample.left), new Float32Array(x.memory.buffer, r, n).set(m.sample.right);
      this.str(m.sample.name, p => x.vk_library_add(e, p, m.sample.rate, l, r, n));
      x.free(l), x.free(r);
    } else if (m.text) this.str(m.text, p => x.vk_open_project_text(e, p));
    else x[m[0]](e, ...m.slice(1));
  }
  process(_, [out]) {
    const { x, e } = this, n = out[0].length;
    if (this.n % 4 === 0) x.vk_pump(e);
    x.vk_render(e, 0, this.ptr, n);
    const a = new Float32Array(x.memory.buffer, this.buf, 256);
    out[0].set(a.subarray(0, n)), (out[1] ?? out[0]).set(a.subarray(128, 128 + n));
    if (this.n % 8 === 0) { const k = x.vk_captured(e, this.caps, 64); if (k) this.port.postMessage({ heard: Array.from(new Float64Array(x.memory.buffer, this.caps, 3 * k)) }); }
    if (++this.n % 12 === 0) {
      x.vk_take_meter(e, this.peak, this.peak + 4);
      const p = new Float32Array(x.memory.buffer, this.peak, 2);
      const live = {};
      for (const d of this.watch) { const k = Math.min(80, x.vk_readouts(e, d, this.values, 80)); live[d] = new Float32Array(x.memory.buffer, this.values, k).slice(); }
      this.port.postMessage([p[0], p[1], x.vk_song_position(e), live]);
      if (!this.take) for (const d of this.watch) if (x.vk_recording(e, d, 0, this.info, this.info + 8)) { this.take = { d, at: 0 }; break; }
    }
    if (this.take) {  // hand a finished take to the page in small pieces, so the sound never waits for it
      const t = this.take, l = x.vk_recording(e, t.d, 0, this.info, this.info + 8), r = x.vk_recording(e, t.d, 1, this.info, this.info + 8);
      const total = new Int32Array(x.memory.buffer, this.info, 1)[0], rate = new Float64Array(x.memory.buffer, this.info + 8, 1)[0], k = Math.min(8192, total - t.at);
      if (!l || k <= 0) this.take = null;
      else {
        const left = new Float32Array(x.memory.buffer, l + 4 * t.at, k).slice(), right = new Float32Array(x.memory.buffer, r + 4 * t.at, k).slice();
        this.port.postMessage({ take: t.d, at: t.at, total, rate, left, right }, [left.buffer, right.buffer]);
        t.at += k;
        if (t.at >= total) x.vk_release_recording(e, t.d), this.take = null;
      }
    }
    return true;
  }
}
registerProcessor('vektur', VekturProcessor);
