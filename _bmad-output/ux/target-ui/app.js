'use strict';

/* Grid Controller — target-state interaction sketch.
   Illustrative only: no audio, no persistence. It exists so the layout and
   the four pad states can be explored in a browser. */

const BANKS = [
  { name: 'Kit 01', pads: [
    { n: 'Kick Deep', l: 3 }, { n: 'Kick Punch', l: 2 }, { n: 'Snare Crack', l: 3 }, { n: 'Snare Rim', l: 1 },
    { n: 'Clap Wide', l: 2 }, { n: 'Hat Closed', l: 3, choke: 'G1' }, { n: 'Hat Open', l: 1, choke: 'G1' }, { n: 'Ride Ping', l: 1 },
    { n: 'Tom Low', l: 1 }, { n: 'Tom High', l: 1 }, { n: 'Perc Wood', l: 1 }, { n: 'Shaker', l: 1 },
    { n: 'Crash Soft', l: 2 }, { n: 'Rim Click', l: 1 }, { n: 'Kick Sub', l: 1 }, null
  ]},
  { name: 'Breaks', pads: [
    { n: 'Break A', l: 2 }, { n: 'Break B', l: 2 }, { n: 'Break C', l: 2 }, { n: 'Fill A', l: 1 },
    { n: 'Fill B', l: 1 }, { n: 'Top Loop', l: 1 }, { n: 'Perc Loop', l: 2 }, { n: 'Vox Chop', l: 1 },
    { n: 'Reverse', l: 1 }, { n: 'Stutter', l: 1 }, { n: 'Half Time', l: 1 }, { n: 'Ghost', l: 1 },
    null, null, null, null
  ]},
  { name: 'Perc', pads: [
    { n: 'Conga Low', l: 1 }, { n: 'Conga High', l: 1 }, { n: 'Bongo', l: 1 }, { n: 'Cowbell', l: 1 },
    { n: 'Clave', l: 1 }, { n: 'Triangle', l: 1 }, { n: 'Tambourine', l: 1 }, { n: 'Cabasa', l: 1 },
    { n: 'Agogo', l: 1 }, { n: 'Guiro', l: 1 }, { n: 'Frame Drum', l: 1 }, { n: 'Bell', l: 1 },
    { n: 'Click', l: 1 }, { n: 'Pop', l: 1 }, { n: 'Tick', l: 1 }, { n: 'Noise', l: 1 }
  ]},
  { name: 'Textures', pads: [
    { n: 'Vinyl Noise', l: 1 }, { n: 'Room Tone', l: 1 }, { n: 'Tape Hiss', l: 1 }, { n: 'Air', l: 1 },
    { n: 'Sub Drone', l: 2 }, { n: 'Riser', l: 1 }, { n: 'Downlifter', l: 1 }, { n: 'Impact', l: 2 },
    { n: 'Metal Hit', l: 1 }, { n: 'Glass', l: 1 }, null, null,
    null, null, null, null
  ]},
  { name: 'Bass', pads: [
    { n: 'C1', l: 1 }, { n: 'D#1', l: 1 }, { n: 'F1', l: 1 }, { n: 'G1', l: 1 },
    { n: 'A#1', l: 1 }, { n: 'C2', l: 1 }, { n: 'D#2', l: 1 }, { n: 'F2', l: 1 },
    { n: 'G2', l: 1 }, { n: 'A#2', l: 1 }, { n: 'C3', l: 1 }, { n: 'D#3', l: 1 },
    { n: 'F3', l: 1 }, { n: 'G3', l: 1 }, { n: 'A#3', l: 1 }, { n: 'C4', l: 1 }
  ]},
  { name: 'Chords', pads: [
    { n: 'Cm9', l: 2 }, { n: 'Fm9', l: 2 }, { n: 'G#maj7', l: 2 }, { n: 'Bbmaj7', l: 2 },
    { n: 'Ebmaj7', l: 2 }, { n: 'Gm7', l: 2 }, { n: 'Cm7', l: 2 }, { n: 'Fm7', l: 2 },
    { n: 'Ab6', l: 2 }, { n: 'Bb6', l: 2 }, { n: 'Cm6', l: 2 }, { n: 'G7sus', l: 2 },
    null, null, null, null
  ]},
  { name: 'Vox', pads: [
    { n: 'Vox Ah', l: 1 }, { n: 'Vox Oh', l: 1 }, { n: 'Vox Eh', l: 1 }, { n: 'Chop 01', l: 1 },
    { n: 'Chop 02', l: 1 }, { n: 'Chop 03', l: 1 }, { n: 'Chop 04', l: 1 }, { n: 'Chop 05', l: 1 },
    { n: 'Chop 06', l: 1 }, { n: 'Chop 07', l: 1 }, { n: 'Chop 08', l: 1 }, { n: 'Breath', l: 1 },
    { n: 'Reverse Vox', l: 1 }, null, null, null
  ]},
  { name: 'FX', pads: [
    { n: 'Zap', l: 1 }, { n: 'Blip', l: 1 }, { n: 'Sweep Up', l: 1 }, { n: 'Sweep Down', l: 1 },
    { n: 'Noise Hit', l: 1 }, { n: 'Impact', l: 1 }, { n: 'Riser', l: 1 }, { n: 'Downlifter', l: 1 },
    { n: 'Reverse', l: 1 }, { n: 'Sub Drop', l: 1 }, { n: 'Metal', l: 1 }, { n: 'Glass', l: 1 },
    { n: 'Air', l: 1 }, { n: 'Click', l: 1 }, { n: 'Thump', l: 1 }, null
  ]}
];

const LIB = [
  { n: 'Kick Deep', m: '0.6 s · 48 kHz' }, { n: 'Kick Punch', m: '0.3 s · 48 kHz' },
  { n: 'Snare Crack', m: '0.5 s · 48 kHz' }, { n: 'Clap Wide', m: '0.8 s · 48 kHz' },
  { n: 'Hat Closed', m: '0.2 s · 48 kHz' }, { n: 'Perc Wood', m: '0.4 s · 48 kHz' },
  { n: 'Vox Ah', m: '1.2 s · 44.1 kHz' }, { n: 'Bass C1', m: '2.0 s · 48 kHz' }
];

const TIERS = [
  { v: 50, name: 'Soft', band: 0 },
  { v: 90, name: 'Medium', band: 1 },
  { v: 120, name: 'Hard', band: 2 }
];

const padNo = i => String(i + 1).padStart(2, '0');

/* ---------------- program inspector ---------------- */
const ENV = [
  '<path d="M2 18 L11 3 L21 9 L35 7 L47 14 L62 18" fill="none" stroke="#4dd4c6" stroke-width="1.2"/>',
  '<path d="M2 18 L9 7 L18 11 L30 9 L44 15 L62 18" fill="none" stroke="#6aa9ff" stroke-width="1.2"/>',
  '<path d="M2 18 L14 4 L26 12 L40 10 L52 15 L62 18" fill="none" stroke="#ffb454" stroke-width="1.2"/>'
];
const LAYER_ROLES = [
  ['Body', '1–63', '0.0 dB · C · 0 st · LP 12k'],
  ['Mid', '64–95', '-2.6 dB · R6 · +2 st · HP 90'],
  ['Top', '96–127', '-5.0 dB · L4 · +5 st · HP 240']
];

function buildInspector(box) {
  box.innerHTML = `
    <div class="panel-head">
      <div><span class="eyebrow">Program</span><h3><span data-selnum>06</span> · <span data-selname>Hat Closed</span></h3></div>
      <button class="chip accent" type="button">Audition</button>
    </div>
    <div class="layer-summary"><span data-selmeta>3 layers · 1.0 s · 48 kHz</span><span class="chip" data-selchoke>Choke G1</span></div>
    <div class="layers">
      ${LAYER_ROLES.map((r, i) => `
        <div class="layer" data-layer="${i}">
          <span class="lyr-i">${i + 1}</span>
          <div class="lyr-main">
            <div class="lyr-name">${r[0]} <span>band ${r[1]}</span></div>
            <div class="lyr-params">${r[2]}</div>
          </div>
          <svg class="lyr-env" viewBox="0 0 64 20" aria-hidden="true">${ENV[i]}</svg>
        </div>`).join('')}
      <div class="layer add">+ Add layer</div>
    </div>
    <div class="bandblock">
      <div class="bandhead"><span>Velocity bands · notes by tier</span><span data-bandlabel>Capture · Hard</span></div>
      <div class="bandstrip">
        <span class="band soft">1–63</span><span class="band med">64–95</span><span class="band hard">96–127</span>
        <i class="bandmarker" data-bandmarker style="left:83.3%"></i>
      </div>
    </div>
    <div class="bandblock">
      <div class="bandhead"><span>Key zones · note mode</span><span>C1–C4 · 3 zones</span></div>
      <div class="zonestrip">
        <span class="zone z1" style="width:34%">C1–A#2</span><span class="zone z2" style="width:33%">B2–F3</span><span class="zone z3" style="width:33%">F#3–C4</span>
      </div>
    </div>
    <div class="groups">
      <span class="group accent">Choke <b data-selchokegroup>G1 — Hats</b></span>
      <span class="group">Mute <b>—</b></span>
      <span class="group">Out <b>Master</b></span>
    </div>
    <div class="samplecard">
      <div class="sc-head"><span>Source</span><span data-selsource>Hat Closed · 48 kHz</span></div>
      <svg class="sc-wave" viewBox="0 0 220 32" preserveAspectRatio="none" aria-hidden="true"><path d="M2 16 L6 16 L8 9 L10 23 L12 13 L15 19 L18 11 L21 24 L24 15 L27 18 L30 13 L34 21 L38 16 L44 16 L60 17 L90 16 L140 16 L200 16 L218 16" fill="none" stroke="#4dd4c6" stroke-width="1.2" opacity=".8"/></svg>
      <div class="loopbar"><i style="left:12%;width:64%"></i><b style="left:12%"></b><b style="left:76%"></b></div>
      <div class="sc-stats"><span>Peak <b>-3.1 dB</b></span><span>Length <b>0.24 s</b></span><span>Loop <b>12% → 76%</b></span></div>
    </div>
    <div class="padfooter"><span class="chip">One-shot</span><span class="chip">Poly 1</span><span class="chip">Out Master</span><span class="chip">Priority normal</span></div>`;
}

/* ---------------- pad view ---------------- */
class PadView {
  constructor(root) {
    this.root = root;
    this.ws = root.closest('[data-workspace]');
    this.banks = JSON.parse(JSON.stringify(BANKS));
    this.bank = 0;
    this.mode = 'play';
    this.tier = 90;
    this.sel = 5;
    this.muted = new Set([11]);
    this.assignFor = null;
    this.timers = new Map();

    this.grid = root.querySelector('[data-padgrid]');
    this.bankRow = root.querySelector('[data-bankrow]');
    this.modeRow = root.querySelector('[data-moderow]');
    this.tierRow = root.querySelector('[data-tierrow]');
    this.pane = root.querySelector('[data-assignpane]');
    this.assignHead = root.querySelector('[data-assignhead]');
    this.assignList = root.querySelector('[data-assignlist]');
    this.cells = [];

    this.buildBankRow();
    this.buildModeRow();
    this.buildTierRow();
    this.buildGrid();
    this.buildAssign();
    this.root.querySelector('[data-assignclose]').addEventListener('click', () => this.closeAssign());
    this.render();
  }

  pads() { return this.banks[this.bank].pads; }
  pad() { return this.pads()[this.sel] || null; }
  tierObj() { return TIERS.find(t => t.v === this.tier); }

  buildBankRow() {
    for (let i = 0; i < 8; i++) {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'bankbtn';
      b.textContent = String(i + 1).padStart(2, '0');
      b.title = BANKS[i].name;
      b.addEventListener('click', () => {
        this.bank = i;
        const first = this.banks[i].pads.findIndex(Boolean);
        this.sel = first < 0 ? 0 : first;
        this.closeAssign();
        this.render();
      });
      this.bankRow.appendChild(b);
    }
  }

  buildModeRow() {
    [['play', 'Play'], ['mute', 'Mute'], ['assign', 'Assign'], ['note', 'Note']].forEach(([mode, label]) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'modebtn';
      b.dataset.mode = mode;
      b.textContent = label;
      b.addEventListener('click', () => {
        this.mode = mode;
        if (mode !== 'assign') this.closeAssign();
        this.note({
          play: 'Play mode — touches audition and select',
          mute: 'Mute mode — tap a pad to mute or unmute it',
          assign: 'Assign mode — tap a pad, then choose a sample',
          note: 'Note mode — melodic banks play chromatically'
        }[mode]);
        this.render();
      });
      this.modeRow.appendChild(b);
    });
  }

  buildTierRow() {
    const lab = document.createElement('span');
    lab.className = 'tierlabel';
    lab.textContent = 'Capture';
    this.tierRow.appendChild(lab);
    TIERS.forEach(t => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'tierbtn';
      b.dataset.tier = t.v;
      b.innerHTML = `${t.name}<b>${t.v}</b>`;
      b.addEventListener('click', () => {
        this.tier = t.v;
        this.note(`${t.name} ${t.v} — applies to hits captured after the change`);
        this.render();
      });
      this.tierRow.appendChild(b);
    });
  }

  buildGrid() {
    for (let i = 0; i < 16; i++) {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'pad';
      b.dataset.pad = i;
      b.innerHTML = '<span class="padnum"></span><span class="padname"></span><span class="padlayers"></span><i class="pmute">M</i>';
      b.addEventListener('click', () => this.onPad(i));
      this.grid.appendChild(b);
      this.cells.push(b);
    }
  }

  buildAssign() {
    LIB.forEach((item, i) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.dataset.lib = i;
      b.innerHTML = `${item.n}<span>${item.m}</span>`;
      b.addEventListener('click', () => this.assign(i));
      this.assignList.appendChild(b);
    });
  }

  openAssign(i) {
    this.assignFor = i;
    this.assignHead.textContent = `Assign to pad ${padNo(i)}`;
    this.pane.hidden = false;
  }

  closeAssign() {
    this.assignFor = null;
    if (this.pane) this.pane.hidden = true;
  }

  assign(i) {
    const item = LIB[i];
    const pad = this.pads()[this.assignFor] || { n: item.n, l: 1 };
    pad.n = item.n;
    pad.l = item.l || 1;
    this.pads()[this.assignFor] = pad;
    this.sel = this.assignFor;
    const no = padNo(this.sel);
    this.closeAssign();
    this.render();
    this.note(`${item.n} assigned to pad ${no} — one undoable command`);
  }

  onPad(i) {
    const p = this.pads()[i];
    const id = this.bank * 16 + i;
    this.sel = i;

    if (this.mode === 'mute') {
      if (this.muted.has(id)) { this.muted.delete(id); this.note(`Pad ${padNo(i)} unmuted`); }
      else { this.muted.add(id); this.note(`Pad ${padNo(i)} muted — triggers drop and the voice cuts at the next buffer`); }
      this.render();
      return;
    }

    if (this.mode === 'assign') {
      this.openAssign(i);
      this.render();
      return;
    }

    if (!p) this.note(`Pad ${padNo(i)} is unassigned — tap Assign to fill it`);
    else if (this.muted.has(id)) this.note(`${p.n} is muted — the engine drops the hit`);
    else {
      this.flash(i);
      this.note(`${p.n} · ${this.tierObj().name} ${this.tier}`);
    }
    this.render();
  }

  flash(i) {
    const cell = this.cells[i];
    cell.classList.remove('playing');
    void cell.offsetWidth;
    cell.classList.add('playing');
    clearTimeout(this.timers.get(i));
    this.timers.set(i, setTimeout(() => cell.classList.remove('playing'), 280));
  }

  note(msg) {
    const n = this.root.querySelector('[data-note]') || this.ws.querySelector('[data-note]');
    if (!n) return;
    n.textContent = msg;
    clearTimeout(this._noteTimer);
    this._noteTimer = setTimeout(() => {
      n.textContent = 'Tap a pad · selection follows the last touch';
    }, 3200);
  }

  render() {
    const p = this.pad();
    const no = padNo(this.sel);

    this.root.querySelectorAll('[data-bankname]').forEach(el => {
      el.textContent = `Bank ${this.bank + 1} — ${this.banks[this.bank].name}`;
    });
    [...this.bankRow.children].forEach((b, i) => b.classList.toggle('active', i === this.bank));
    [...this.modeRow.children].forEach(b => b.classList.toggle('active', b.dataset.mode === this.mode));
    [...this.tierRow.querySelectorAll('.tierbtn')].forEach(b => b.classList.toggle('active', Number(b.dataset.tier) === this.tier));

    this.pads().forEach((pad, i) => {
      const cell = this.cells[i];
      const id = this.bank * 16 + i;
      const muted = this.muted.has(id);
      cell.classList.toggle('unassigned', !pad);
      cell.classList.toggle('selected', i === this.sel);
      cell.classList.toggle('muted', muted);
      cell.querySelector('.padnum').textContent = padNo(i);
      cell.querySelector('.padname').textContent = pad ? pad.n : 'Empty';
      cell.querySelector('.padlayers').textContent = pad ? (pad.l > 1 ? pad.l + 'L' : '') : '+';
      cell.title = pad ? `${pad.n} · pad ${padNo(i)}` : 'Unassigned — Assign mode fills it';
      cell.setAttribute('aria-label', pad ? `${pad.n}, pad ${padNo(i)}${muted ? ', muted' : ''}` : `Pad ${padNo(i)}, unassigned`);
    });

    const capMain = this.root.querySelector('[data-caption-main]');
    const capSub = this.root.querySelector('[data-caption-sub]');
    if (capMain) capMain.textContent = `Pad ${no} · ${p ? p.n : 'unassigned'}`;
    if (capSub) {
      if (!p) capSub.textContent = 'Assign a sample to play';
      else {
        const bits = [`${p.l} layer${p.l > 1 ? 's' : ''}`];
        if (p.choke) bits.push(`choke ${p.choke}`);
        if (this.muted.has(this.bank * 16 + this.sel)) bits.push('muted');
        capSub.textContent = bits.join(' · ');
      }
    }

    this.ws.querySelectorAll('[data-inspector]').forEach(ins => {
      ins.querySelector('[data-selnum]').textContent = no;
      ins.querySelector('[data-selname]').textContent = p ? p.n : 'Unassigned';
      ins.querySelector('[data-selsource]').textContent = p ? `${p.n} · 48 kHz` : 'No source';
      ins.querySelector('[data-selmeta]').textContent = p ? `${p.l} layer${p.l > 1 ? 's' : ''} · 1.0 s · 48 kHz` : 'No sample assigned';
      ins.querySelector('[data-selchoke]').textContent = p && p.choke ? `Choke ${p.choke}` : 'No choke';
      ins.querySelector('[data-selchokegroup]').textContent = p && p.choke ? `${p.choke} — Hats` : '—';
      ins.querySelectorAll('[data-layer]').forEach((row, i) => row.classList.toggle('off', i >= (p ? p.l : 0)));
      const t = this.tierObj();
      ins.querySelector('[data-bandlabel]').textContent = `Notes · ${t.name}`;
      ins.querySelector('[data-bandmarker]').style.left = `${(t.band * 33.3 + 16.6).toFixed(1)}%`;
    });

    const peekName = this.root.querySelector('[data-peekname]');
    if (peekName) {
      peekName.textContent = p ? p.n : 'Unassigned';
      const peekMeta = this.root.querySelector('[data-peekmeta]');
      if (peekMeta) {
        peekMeta.textContent = p
          ? `${p.l} layer${p.l > 1 ? 's' : ''}${p.choke ? ' · choke ' + p.choke : ''} · 1.0 s`
          : 'No sample assigned';
      }
    }
  }
}

/* ---------------- sequence patterns ---------------- */
const SEQPAT = {
  Kick: [122, 0, 0, 0, 0, 0, 112, 0, 0, 0, 0, 0, 122, 0, 0, 0],
  Snare: [0, 0, 0, 0, 118, 0, 0, 0, 0, 0, 0, 0, 124, 0, 0, 0],
  Hats: [92, 0, 78, 0, 90, 0, 84, 96, 88, 0, 76, 0, 90, 0, 80, 110],
  Perc: [0, 0, 0, 0, 0, 104, 0, 0, 0, 0, 98, 0, 0, 0, 0, 86],
  Bass: [116, 0, 0, 100, 0, 0, 112, 0, 0, 108, 0, 0, 116, 0, 0, 94],
  Vox: [0, 0, 0, 0, 0, 0, 0, 0, 112, 0, 0, 0, 0, 0, 0, 0]
};
const SEQMETA = {
  Perc: { 3: { p: 45 } },
  Snare: { 11: { p: 70 } },
  Hats: { 15: { r: 3 } }
};
const TRACKCOLORS = {
  Kick: '#ffb454', Snare: '#ff8f6b', Hats: '#ffd27a', Perc: '#9be5b4', Bass: '#6aa9ff', Chords: '#b48cff', Vox: '#ff9ecb', FX: '#7fe0d8'
};

function initSequencers() {
  document.querySelectorAll('[data-steps]').forEach(grid => {
    const tracks = grid.dataset.tracks.split(',');
    const velrow = grid.parentElement.querySelector('[data-velrow]');
    const velTrack = velrow ? (velrow.dataset.track || tracks[0]) : null;

    tracks.forEach(name => {
      const label = document.createElement('div');
      label.className = 'steprowlabel';
      label.innerHTML = `<i style="background:${TRACKCOLORS[name] || '#8d9bab'}"></i>${name}`;
      grid.appendChild(label);
      const pat = SEQPAT[name] || SEQPAT.Kick;
      for (let s = 0; s < 16; s++) {
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'step';
        b.dataset.step = s;
        if (s % 4 === 0) b.classList.add('beat');
        if (pat[s] > 0) b.classList.add('on');
        const meta = (SEQMETA[name] || {})[s];
        if (meta && meta.p) {
          const pr = document.createElement('i');
          pr.className = 'prob';
          pr.textContent = meta.p;
          b.appendChild(pr);
        }
        if (meta && meta.r) {
          const r = document.createElement('span');
          r.className = 'ratchet';
          r.innerHTML = '<i></i><i></i><i></i>';
          b.appendChild(r);
        }
        grid.appendChild(b);
      }
    });

    if (!velrow) return;
    const lab = document.createElement('div');
    lab.className = 'vlabel';
    lab.textContent = velTrack;
    velrow.appendChild(lab);
    const pat = SEQPAT[velTrack] || SEQPAT.Kick;
    pat.forEach((v, s) => {
      const bar = document.createElement('div');
      bar.className = 'velbar' + (v > 0 ? '' : ' off');
      bar.dataset.step = s;
      bar.style.height = Math.max(2, Math.round(v / 127 * 28)) + 'px';
      velrow.appendChild(bar);
    });
  });
}

/* ---------------- mixer ---------------- */
const MIX = [
  { n: 'Kick', c: '#ffb454', lvl: 76, pan: 'C', ins: 'EQ · Comp', a: 12, b: 0, c2: 0, d: 6 },
  { n: 'Snare', c: '#ff8f6b', lvl: 70, pan: 'R8', ins: 'EQ · Comp', a: 8, b: 0, c2: 0, d: 0 },
  { n: 'Hats', c: '#ffd27a', lvl: 58, pan: 'L12', ins: 'EQ', a: 4, b: 0, c2: 8, d: 0 },
  { n: 'Perc', c: '#9be5b4', lvl: 52, pan: 'R22', ins: 'EQ', a: 6, b: 12, c2: 0, d: 0 },
  { n: 'Bass', c: '#6aa9ff', lvl: 66, pan: 'C', ins: 'Comp · Saturate', a: 0, b: 0, c2: 0, d: 0 },
  { n: 'Chords', c: '#b48cff', lvl: 60, pan: 'L6', ins: 'Chorus · Reverb', a: 0, b: 34, c2: 18, d: 0 },
  { n: 'Vox', c: '#ff9ecb', lvl: 62, pan: 'R4', ins: 'EQ · Comp', a: 0, b: 28, c2: 0, d: 14 },
  { n: 'FX', c: '#7fe0d8', lvl: 44, pan: 'C', ins: 'Filter', a: 10, b: 18, c2: 0, d: 8 }
];
const MASTER = { n: 'Master', c: '#ffb454', lvl: 72, pan: 'C', ins: 'Limiter · EQ', a: 0, b: 0, c2: 0, d: 0 };

function initMixers() {
  document.querySelectorAll('[data-mixer]').forEach(mix => {
    if (mix.dataset.layout === 'rows') {
      mix.innerHTML = [...MIX, MASTER].map(t => `
        <div class="mixrow${t === MASTER ? ' master' : ''}">
          <div class="mrname"><i style="background:${t.c}"></i>${t.n}<span class="mrins">${t.ins}</span></div>
          <div class="mrfader"><span style="width:${t.lvl}%"></span></div>
          <div class="mrpan">${t.pan}</div>
          <div class="mrbtns"><b>M</b><b>S</b></div>
        </div>`).join('');
    } else {
      mix.innerHTML = [...MIX, MASTER].map(t => `
        <div class="strip${t === MASTER ? ' master' : ''}">
          <div class="sname"><i style="background:${t.c}"></i>${t.n}</div>
          <div class="sins">${t.ins}</div>
          <div class="span">${t.pan}</div>
          <div class="fader"><i class="fill" style="height:${t.lvl}%"></i><span class="knob" style="bottom:${t.lvl}%"></span></div>
          <div class="ssends">A ${t.a} · B ${t.b} · C ${t.c2} · D ${t.d}</div>
          <div class="sbtns"><b>M</b><b>S</b></div>
        </div>`).join('');
    }
  });
}

/* ---------------- session clip grid ---------------- */
const CLIPS = {
  Kick: ['Verse A', 'Verse B', null, 'Drop 01', null, null],
  Snare: [null, 'Hook A', null, null, 'Fill 01', null],
  Hats: ['Top A', null, 'Top B', null, null, 'Fill 02'],
  Perc: [null, null, 'Perc A', null, 'Perc B', null],
  Bass: ['Bass A', null, 'Bass B', 'Bass C', null, null],
  Chords: [null, 'Pads A', null, 'Pads B', null, null],
  Vox: [null, null, 'Chop A', null, 'Chop B', null],
  FX: [null, 'Riser', null, 'Downlift', null, null]
};

function initSessions() {
  document.querySelectorAll('[data-session]').forEach(box => {
    const compact = box.closest('[data-workspace="fold"]');
    box.innerHTML = MIX.map((t, ti) => {
      const cells = CLIPS[t.n].map((name, si) => {
        if (!name) return `<span class="slot empty"></span>`;
        const state = (t.n === 'Kick' && si === 0) ? ' playing' : (t.n === 'Snare' && si === 1 ? ' queued' : '');
        const follow = (t.n === 'Kick' && si === 0) ? '<i class="follow">next: B</i>' : '';
        return `<span class="slot clip${state}" style="--c:${t.c}">${name}${follow}</span>`;
      }).join('');
      return `<div class="sessrow"><span class="sname"><i style="background:${t.c}"></i>${t.n}</span><div class="slots">${cells}</div></div>`;
    }).join('');
  });
}

/* ---------------- arrangement timeline ---------------- */
const REGIONS = [
  { t: 'Kick', s: 0, l: 8 }, { t: 'Snare', s: 0, l: 8 }, { t: 'Hats', s: 0, l: 8 },
  { t: 'Perc', s: 4, l: 8 }, { t: 'Bass', s: 0, l: 12 }, { t: 'Chords', s: 2, l: 12 },
  { t: 'Vox', s: 8, l: 8 }, { t: 'FX', s: 12, l: 4 }
];

function initArrange() {
  document.querySelectorAll('[data-arrange]').forEach(box => {
    const ruler = Array.from({ length: 16 }, (_, b) =>
      `<span class="bar${b % 4 === 0 ? ' beat' : ''}" style="left:${b / 16 * 100}%"></span>`).join('');
    const bars = Array.from({ length: 16 }, (_, b) =>
      `<span class="barnum" style="left:${(b + 0.5) / 16 * 100}%">${b + 1}</span>`).join('');
    const lanes = REGIONS.map((r, i) => {
      const c = TRACKCOLORS[r.t] || '#8d9bab';
      const seg = `<span class="region" style="left:${r.s / 16 * 100}%;width:${r.l / 16 * 100}%;background:${c}"></span>`;
      return `<div class="alane"><span class="alabel">${r.t}</span><div class="aline">${seg}</div></div>`;
    }).join('');
    box.innerHTML = `
      <div class="aruler"><div class="abar">${ruler}</div><div class="abarnums">${bars}</div></div>
      <div class="aloop" style="left:0;width:75%"><i></i></div>
      <div class="aplay" style="left:${5 / 16 * 100}%"></div>
      ${lanes}`;
  });
}

/* ---------------- library ---------------- */
const LIBROWS = [
  { n: 'Kick Deep', m: '0.6 s · 48 kHz', tags: ['Kick'], src: 'Import' },
  { n: 'Kick Punch', m: '0.3 s · 48 kHz', tags: ['Kick'], src: 'Import' },
  { n: 'Snare Crack', m: '0.5 s · 48 kHz', tags: ['Snare'], src: 'Import' },
  { n: 'Clap Wide', m: '0.8 s · 48 kHz', tags: ['Snare'], src: 'Import' },
  { n: 'Hat Closed', m: '0.2 s · 48 kHz', tags: ['Hat'], src: 'Import' },
  { n: 'Top Loop 118', m: '2 bars · 48 kHz', tags: ['Loop'], src: 'Import' },
  { n: 'Vox Ah', m: '1.2 s · 44.1 kHz', tags: ['Vox'], src: 'Import' },
  { n: 'Room Take 01', m: '30 s · 48 kHz', tags: ['Mic'], src: 'Recorded' },
  { n: 'Bass C1', m: '2.0 s · 48 kHz', tags: ['Bass'], src: 'Import' }
];

function initLibraries() {
  document.querySelectorAll('[data-library]').forEach(list => {
    const compact = !!list.closest('[data-workspace="fold"]');
    const draw = q => {
      const rows = LIBROWS.filter(r => !q || (r.n + ' ' + r.tags.join(' ')).toLowerCase().includes(q));
      list.innerHTML = rows.map(r => `
        <div class="librow">
          <span class="lr-dot" style="background:${r.src === 'Recorded' ? 'var(--danger)' : '#5d7a99'}"></span>
          <div class="lr-main"><b>${r.n}</b><span>${r.m}${r.src === 'Recorded' ? ' · mic take' : ''}</span></div>
          <span class="lr-tags">${r.tags.map(t => `<i>${t}</i>`).join('')}</span>
          <b class="lr-play" title="Audition within 200 ms of tap">▶</b>
        </div>`).join('') || '<div class="librow"><div class="lr-main"><b>No matches</b></div></div>';
    };
    const search = list.parentElement.querySelector('[data-libsearch]');
    if (search) search.addEventListener('input', () => draw(search.value.trim().toLowerCase()));
    draw('');
  });
}

/* ---------------- Bluetooth state demo (CAP-15) ---------------- */
function initBluetoothDemo() {
  const btn = document.getElementById('btdemo');
  let on = false;
  if (!btn) return;
  btn.addEventListener('click', () => {
    on = !on;
    btn.classList.toggle('warn', on);
    document.body.classList.toggle('bt-demo', on);
    document.querySelectorAll('[data-latchip]').forEach(el => {
      if (on) {
        if (!el.dataset.base) el.dataset.base = el.textContent;
        el.textContent = 'Bluetooth · ~200 ms';
        el.classList.add('warn');
      } else {
        if (el.dataset.base) el.textContent = el.dataset.base;
        el.classList.remove('warn');
      }
    });
    document.querySelectorAll('[data-btwarn]').forEach(el => { el.hidden = !on; });
  });
}

/* ---------------- quantise / count-in popover ---------------- */
function initQPop() {
  document.querySelectorAll('[data-qbtn]').forEach(btn => {
    const pop = btn.closest('[data-workspace]')?.querySelector('[data-qpop]');
    if (!pop) return;
    btn.addEventListener('click', e => { e.stopPropagation(); pop.hidden = !pop.hidden; });
    document.addEventListener('click', e => { if (!pop.hidden && !pop.contains(e.target)) pop.hidden = true; });
    pop.querySelectorAll('.qp-chips b').forEach(b => b.addEventListener('click', () => {
      b.parentElement.querySelectorAll('b').forEach(o => o.classList.remove('on'));
      b.classList.add('on');
    }));
  });
}

function initTransport() {
  document.querySelectorAll('[data-workspace]').forEach(ws => {
    const play = ws.querySelector('[data-play]');
    if (play) play.addEventListener('click', () => {
      const on = ws.classList.toggle('is-playing');
      play.classList.toggle('active', on);
      play.setAttribute('aria-pressed', on);
    });
    const stop = ws.querySelector('[data-stop]');
    if (stop) stop.addEventListener('click', () => {
      ws.classList.remove('is-playing');
      if (play) { play.classList.remove('active'); play.setAttribute('aria-pressed', 'false'); }
      ws.querySelectorAll('.playhead').forEach(el => el.classList.remove('playhead'));
      ws.querySelectorAll('[data-pos]').forEach(el => el.textContent = '005.1.1');
    });
    ws.querySelectorAll('[data-rec]').forEach(b => b.addEventListener('click', () => {
      if (document.body.classList.contains('bt-demo')) return;
      b.classList.toggle('active');
    }));
    ws.querySelectorAll('[data-metc]').forEach(b => b.addEventListener('click', () => b.classList.toggle('active')));
  });

  document.querySelectorAll('.rail button:not([data-goto])').forEach(b => b.addEventListener('click', () => {
    document.querySelectorAll('.rail button').forEach(o => o.classList.remove('active'));
    b.classList.add('active');
  }));
}

function initPanes() {
  document.querySelectorAll('[data-goto-pane]').forEach(btn => btn.addEventListener('click', () => {
    const ws = btn.closest('[data-workspace]');
    ws.querySelectorAll('[data-pane]').forEach(p => { p.hidden = p.dataset.pane !== btn.dataset.gotoPane; });
    ws.querySelectorAll('[data-goto-pane]').forEach(b => b.classList.toggle('active', b === btn));
    const more = ws.querySelector('[data-more]');
    const extra = ['session', 'arrange', 'library'].includes(btn.dataset.gotoPane);
    if (more) more.classList.toggle('active', extra);
  }));
  document.querySelectorAll('[data-open-pane]').forEach(btn => btn.addEventListener('click', () => {
    const ws = btn.closest('[data-workspace]');
    const nav = ws.querySelector(`[data-goto-pane="${btn.dataset.openPane}"]`);
    if (nav) nav.click();
  }));
  document.querySelectorAll('[data-more]').forEach(more => more.addEventListener('click', () => {
    const ws = more.closest('[data-workspace]');
    const tabs = ws.querySelector('[data-extratabs]');
    if (tabs) tabs.hidden = !tabs.hidden;
  }));
}
/* ---------------- tablet jump tabs ---------------- */
function initTabletTabs() {
  const scroll = document.querySelector('.tablet .tscroll');
  if (!scroll) return;
  const btns = [...scroll.parentElement.querySelectorAll('[data-jump]')];
  const panes = [...scroll.querySelectorAll('[data-tpane]')];
  btns.forEach(btn => btn.addEventListener('click', () => {
    btns.forEach(b => b.classList.toggle('active', b === btn));
    panes.forEach(p => { p.hidden = p.dataset.tpane !== btn.dataset.jump; });
    scroll.scrollTop = 0;
  }));
}

/* ---------------- Windows bottom tab bar → pane switching (same model as Fold7) ---------------- */
function initRail() {
  const frame = document.querySelector('.win-frame');
  if (!frame) return;
  const ws = frame.querySelector('[data-workspace]');
  const btns = [...frame.querySelectorAll('.wtab button[data-wpane]')];
  const panes = [...ws.querySelectorAll('[data-wpane]')];
  btns.forEach(btn => btn.addEventListener('click', () => {
    btns.forEach(b => b.classList.toggle('active', b === btn));
    panes.forEach(p => { p.hidden = p.dataset.wpane !== btn.dataset.wpane; });
    ws.scrollTop = 0;
  }));
}

function initPlayhead() {
  let step = 0;
  setInterval(() => {
    step = (step + 1) % 16;
    document.querySelectorAll('[data-workspace].is-playing').forEach(ws => {
      ws.querySelectorAll('.step, .velbar').forEach(el => {
        el.classList.toggle('playhead', Number(el.dataset.step) === step);
      });
      ws.querySelectorAll('[data-pos]').forEach(el => { el.textContent = `005.1.${step + 1}`; });
    });
  }, 118);
}

document.querySelectorAll('[data-inspector]').forEach(buildInspector);
document.querySelectorAll('.padview').forEach(root => new PadView(root));
initSequencers();
initMixers();
initTransport();
initPanes();
initRail();
initTabletTabs();
initSessions();
initArrange();
initLibraries();
initBluetoothDemo();
initQPop();
initPlayhead();
