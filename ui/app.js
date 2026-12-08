/* ==========================================================================
   Sector Workstation - Embedded Touchscreen Controller (app.js)
   JUCE 8 WKWebView Bridge + 30 Hz Non-Jitter DOM Updater
   ========================================================================== */

(() => {
  "use strict";

  const MIN_MIDI = 21; // A0
  const MAX_MIDI = 108; // C8
  const WHITE_KEY_COUNT = 52;
  const PAD_RING_RADIUS = 23;
  const PAD_RING_CIRC = 2 * Math.PI * PAD_RING_RADIUS;

  const STRIP_COLORS = [
    "#F59E0B", // 1: Amber (Grand Piano)
    "#06B6D4", // 2: Cyan (Electric Keys)
    "#A855F7", // 3: Purple (Strings)
    "#F97316", // 4: Orange (Organ)
    "#10B981", // 5: Emerald (Synth Bass)
    "#EC4899", // 6: Pink (Sparkle Synth)
    "#3B82F6", // 7: Blue (Vocals / Mic)
    "#EF4444"  // 8: Red (Guitar)
  ];

  const DEFAULT_STRIP_DEFS = [
    { name: "Grand Piano", pluginName: "Salamander Grand", icon: "piano", gain: 0.85, armed: true, monitoring: true, minNote: 21, maxNote: 108 },
    { name: "Electric Keys", pluginName: "Vintage Rhodes MK1", icon: "keys", gain: 0.78, armed: false, monitoring: false, minNote: 36, maxNote: 96 },
    { name: "Lush Strings", pluginName: "Chamber Ensemble", icon: "strings", gain: 0.72, armed: false, monitoring: false, minNote: 48, maxNote: 108 },
    { name: "Drawbar Organ", pluginName: "Tonewheel B3", icon: "organ", gain: 0.75, armed: false, monitoring: false, minNote: 36, maxNote: 96 },
    { name: "Synth Bass", pluginName: "Analog Sub Bass", icon: "bass", gain: 0.82, armed: false, monitoring: false, minNote: 21, maxNote: 59 },
    { name: "Sparkle Synth", pluginName: "Poly Star Pad", icon: "sparkle", gain: 0.70, armed: false, monitoring: false, minNote: 60, maxNote: 108 },
    { name: "Lead Vocal", pluginName: "Studio Mic Chain", icon: "mic", gain: 0.80, armed: false, monitoring: false, minNote: 21, maxNote: 108 },
    { name: "Clean Guitar", pluginName: "Twin Amp Clean", icon: "guitar", gain: 0.78, armed: false, monitoring: false, minNote: 40, maxNote: 88 }
  ];

  const ICON_SVGS = {
    piano: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="4" width="18" height="16" rx="2"/><path d="M9 4v10M15 4v10M7 14v6M12 14v6M17 14v6"/><rect x="7.5" y="4" width="3" height="9" fill="currentColor"/><rect x="13.5" y="4" width="3" height="9" fill="currentColor"/></svg>`,
    keys: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><rect x="2.5" y="6" width="19" height="12" rx="2"/><path d="M2.5 11h19M7 11v7M12 11v7M17 11v7"/><circle cx="6.5" cy="8.5" r="0.8" fill="currentColor"/><circle cx="17.5" cy="8.5" r="0.8" fill="currentColor"/></svg>`,
    strings: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><path d="M18.5 3.5l2 2-9.5 9.5c.8 1.8.4 4.1-1.3 5.4-1.8 1.4-4.5 1.1-5.9-.7-1.4-1.8-1.1-4.5.7-5.9 1.3-1.1 3.2-1.2 4.6-.4l9.4-9.9z"/><path d="M4 20l16-16"/></svg>`,
    organ: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="4" width="18" height="16" rx="2"/><path d="M7 4v8M10.5 4v10M14 4v7M17.5 4v11M3 16h18"/><circle cx="7" cy="12" r="1.2" fill="currentColor"/><circle cx="10.5" cy="14" r="1.2" fill="currentColor"/><circle cx="14" cy="11" r="1.2" fill="currentColor"/><circle cx="17.5" cy="15" r="1.2" fill="currentColor"/></svg>`,
    bass: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><path d="M3 15c2.5-6 5.5 6 8 0s5.5 6 8 0"/><path d="M5 7h14"/><circle cx="7" cy="7" r="1.3" fill="currentColor"/><circle cx="17" cy="7" r="1.3" fill="currentColor"/></svg>`,
    sparkle: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3l2.2 5.8L20 11l-5.8 2.2L12 19l-2.2-5.8L4 11l5.8-2.2L12 3z"/><path d="M19 4v3M17.5 5.5h3M5 17v3M3.5 18.5h3"/></svg>`,
    mic: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><rect x="9" y="3" width="6" height="11" rx="3"/><path d="M5 11a7 7 0 0 0 14 0"/><path d="M12 18v3M8 21h8"/></svg>`,
    guitar: `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"><path d="M19.5 3.5l1 1-6.2 6.2c1.2 1.8 1 4.3-.6 5.9-1.7 1.7-4.5 1.9-6.3.3-1.4-1.2-2.7-.2-3.4.5-.8.8-.8 2.1 0 2.9s2.1.8 2.9 0c.7-.7 1.7-2 .5-3.4"/><circle cx="11.2" cy="13.8" r="1.4"/></svg>`
  };

  const NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
  const BLACK_PITCH_CLASSES = new Set([1, 3, 6, 8, 10]);

  function midiToName(midi) {
    const n = Math.max(0, Math.min(127, Math.round(midi)));
    const oct = Math.floor(n / 12) - 1;
    return `${NOTE_NAMES[n % 12]}${oct}`;
  }

  function clamp(val, min, max) {
    return Math.min(max, Math.max(min, val));
  }

  function hexToGlow(hex, alpha = 0.36) {
    const clean = (hex || "#22D3EE").replace("#", "");
    if (clean.length !== 6) return `rgba(34, 211, 238, ${alpha})`;
    const r = parseInt(clean.slice(0, 2), 16);
    const g = parseInt(clean.slice(2, 4), 16);
    const b = parseInt(clean.slice(4, 6), 16);
    return `rgba(${r}, ${g}, ${b}, ${alpha})`;
  }

  // =========================================================================
  // C++ <-> JS Bridge Contract
  // =========================================================================

  function sendAction(action, payload = {}) {
    const msg = { action, ...payload };
    if (window.__JUCE__ && window.__JUCE__.backend && typeof window.__JUCE__.backend.emitEvent === "function") {
      window.__JUCE__.backend.emitEvent("sectorAction", msg);
    }
  }

  // =========================================================================
  // Local / Preview State & Drag Guard
  // =========================================================================

  function createDefaultState() {
    return {
      audioConnected: true,
      audioDevice: "COREAUDIO",
      midiConnected: true,
      midiDevice: "KEYLAB READY",
      lcdLine1: "SECTOR READY    ",
      lcdLine2: "CH1: GRAND PIANO",
      bpm: 110,
      currentBeat: 0,
      isPlaying: false,
      isRecording: false,
      isLooping: true,
      metronomeEnabled: false,
      multiLayer: false,
      activeScene: "grand_piano",
      masterGain: 0.85,
      masterPeakL: 0,
      masterPeakR: 0,
      selectedBars: 4,
      activeNotes: [],
      strips: DEFAULT_STRIP_DEFS.map((def, idx) => ({
        index: idx,
        name: def.name,
        pluginName: def.pluginName,
        icon: def.icon,
        color: STRIP_COLORS[idx],
        gain: def.gain,
        peakL: 0,
        peakR: 0,
        muted: false,
        solo: false,
        armed: def.armed,
        monitoring: def.monitoring,
        minNote: def.minNote,
        maxNote: def.maxNote,
        octaveTranspose: 0
      })),
      pads: Array.from({ length: 16 }, (_, idx) => ({
        index: idx,
        isMidi: idx < 8,
        state: "empty",
        progress: 0,
        bars: 4,
        hasContent: false
      }))
    };
  }

  let currentState = createDefaultState();
  let activeDrag = null; // { type: "stripGain", stripIndex } | { type: "masterGain" } | { type: "splitHandle", stripIndex, side }
  const tapTimestamps = [];
  const localPressedNotes = new Set();
  const pointerNotes = new Map(); // pointerId -> midiNote

  // =========================================================================
  // Cached DOM References (Zero-rebuild 30 Hz updates)
  // =========================================================================

  const dom = {};
  const stripRefs = [];
  const padRefs = [];
  const keyEls = {};
  const noteBounds = {}; // midi -> { leftPct, rightPct, widthPct, isBlack }
  const zoneBarRefs = [];

  function cacheStaticDom() {
    dom.pillAudio = document.getElementById("pill-audio");
    dom.pillAudioText = document.getElementById("pill-audio-text");
    dom.pillMidi = document.getElementById("pill-midi");
    dom.pillMidiText = document.getElementById("pill-midi-text");
    dom.lcdLine1 = document.getElementById("lcd-line-1");
    dom.lcdLine2 = document.getElementById("lcd-line-2");

    dom.btnTap = document.getElementById("btn-tap-tempo");
    dom.btnBpmDec = document.getElementById("btn-bpm-dec");
    dom.btnBpmInc = document.getElementById("btn-bpm-inc");
    dom.bpmValue = document.getElementById("bpm-value");
    dom.beatDots = Array.from(document.querySelectorAll("#beat-dots .beat-dot"));
    dom.btnMetronome = document.getElementById("btn-metronome");

    dom.sceneButtons = Array.from(document.querySelectorAll(".btn-scene"));
    dom.btnPlay = document.getElementById("btn-play");
    dom.btnStop = document.getElementById("btn-stop");
    dom.btnRec = document.getElementById("btn-rec");
    dom.btnLoop = document.getElementById("btn-loop");
    dom.btnMultiLayer = document.getElementById("btn-multilayer");
    dom.btnSaveRig = document.getElementById("btn-save-rig");
    dom.btnExportStems = document.getElementById("btn-export-stems");
    dom.btnPanic = document.getElementById("btn-panic");

    dom.stripsGrid = document.getElementById("strips-grid");
    dom.padsGrid = document.getElementById("pads-grid");
    dom.barButtons = Array.from(document.querySelectorAll("#bar-selector .btn-bar"));

    dom.masterFader = document.getElementById("master-fader");
    dom.masterFaderFill = document.getElementById("master-fader-fill");
    dom.masterFaderThumb = document.getElementById("master-fader-thumb");
    dom.masterGainText = document.getElementById("master-gain-text");
    dom.masterMeterL = document.getElementById("master-meter-l");
    dom.masterMeterR = document.getElementById("master-meter-r");

    dom.splitZonesLane = document.getElementById("split-zones-lane");
    dom.pianoKeys = document.getElementById("piano-keys");
    dom.zonesSummary = document.getElementById("active-zones-summary");
  }

  // =========================================================================
  // One-Time DOM Construction: 8 Strip Tiles, 16 Loop Pads, 88 Keys
  // =========================================================================

  function buildStripTiles() {
    const frag = document.createDocumentFragment();
    for (let i = 0; i < 8; i++) {
      const def = DEFAULT_STRIP_DEFS[i];
      const color = STRIP_COLORS[i];

      const tile = document.createElement("article");
      tile.className = "strip-tile";
      tile.style.setProperty("--strip-color", color);
      tile.style.setProperty("--strip-glow", hexToGlow(color, 0.36));

      tile.innerHTML = `
        <div class="strip-header" role="button" tabindex="0" title="Click to arm/select Strip ${i + 1}">
          <span class="strip-num-badge">${i + 1}</span>
          <span class="strip-icon-box">${ICON_SVGS[def.icon] || ICON_SVGS.piano}</span>
          <div class="strip-titles">
            <div class="strip-name">${def.name}</div>
            <div class="strip-plugin">${def.pluginName}</div>
          </div>
        </div>

        <div class="strip-meter-box" aria-hidden="true">
          <div class="meter-track"><div class="meter-fill meter-l"></div></div>
          <div class="meter-track"><div class="meter-fill meter-r"></div></div>
        </div>

        <div class="strip-fader-row">
          <div class="tactile-fader strip-fader" role="slider" tabindex="0" aria-label="Strip ${i + 1} Volume" aria-valuemin="0" aria-valuemax="100" aria-valuenow="80">
            <div class="fader-track">
              <div class="fader-fill"></div>
            </div>
            <div class="fader-thumb"><span class="thumb-grip"></span></div>
          </div>
          <span class="strip-gain-val">80%</span>
        </div>

        <div class="strip-controls-row">
          <button class="btn-arm" type="button" aria-pressed="false">ARM</button>
          <button class="btn-mon" type="button" aria-pressed="false">MON</button>
          <button class="btn-ms btn-mute" type="button" aria-pressed="false" title="Mute">M</button>
          <button class="btn-ms btn-solo" type="button" aria-pressed="false" title="Solo">S</button>
        </div>

        <button class="btn-tweak" type="button" title="Open Instrument Window">
          <svg class="icon-sm" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
            <line x1="4" y1="21" x2="4" y2="14"/><line x1="4" y1="10" x2="4" y2="3"/>
            <line x1="12" y1="21" x2="12" y2="12"/><line x1="12" y1="8" x2="12" y2="3"/>
            <line x1="20" y1="21" x2="20" y2="16"/><line x1="20" y1="12" x2="20" y2="3"/>
            <line x1="1" y1="14" x2="7" y2="14"/><line x1="9" y1="8" x2="15" y2="8"/><line x1="17" y1="16" x2="23" y2="16"/>
          </svg>
          <span>Tweak Sound</span>
        </button>
      `;

      const headerEl = tile.querySelector(".strip-header");
      const iconBoxEl = tile.querySelector(".strip-icon-box");
      const nameEl = tile.querySelector(".strip-name");
      const pluginEl = tile.querySelector(".strip-plugin");
      const meterLEl = tile.querySelector(".meter-l");
      const meterREl = tile.querySelector(".meter-r");
      const faderEl = tile.querySelector(".strip-fader");
      const faderFillEl = tile.querySelector(".fader-fill");
      const faderThumbEl = tile.querySelector(".fader-thumb");
      const gainValEl = tile.querySelector(".strip-gain-val");
      const armBtn = tile.querySelector(".btn-arm");
      const monBtn = tile.querySelector(".btn-mon");
      const muteBtn = tile.querySelector(".btn-mute");
      const soloBtn = tile.querySelector(".btn-solo");
      const tweakBtn = tile.querySelector(".btn-tweak");

      // Header click selects/arms this strip cleanly
      headerEl.addEventListener("click", () => {
        const st = currentState.strips[i];
        const nextArmed = !st.armed;
        st.armed = nextArmed;
        if (!currentState.multiLayer && nextArmed) {
          currentState.strips.forEach((s, idx) => {
            if (idx !== i) s.armed = false;
          });
        }
        renderStripsAndZones();
        sendAction("setStripArmed", { strip: i, value: nextArmed });
      });

      headerEl.addEventListener("keydown", (e) => {
        if (e.key === "Enter" || e.key === " ") {
          e.preventDefault();
          headerEl.click();
        }
      });

      armBtn.addEventListener("click", () => {
        const st = currentState.strips[i];
        const nextArmed = !st.armed;
        st.armed = nextArmed;
        if (!currentState.multiLayer && nextArmed) {
          currentState.strips.forEach((s, idx) => {
            if (idx !== i) s.armed = false;
          });
        }
        renderStripsAndZones();
        sendAction("setStripArmed", { strip: i, value: nextArmed });
      });

      monBtn.addEventListener("click", () => {
        const st = currentState.strips[i];
        st.monitoring = !st.monitoring;
        monBtn.classList.toggle("is-active", st.monitoring);
        monBtn.setAttribute("aria-pressed", String(st.monitoring));
        sendAction("setStripMonitoring", { strip: i, value: st.monitoring });
      });

      muteBtn.addEventListener("click", () => {
        const st = currentState.strips[i];
        st.muted = !st.muted;
        tile.classList.toggle("is-muted", st.muted);
        muteBtn.classList.toggle("is-active", st.muted);
        muteBtn.setAttribute("aria-pressed", String(st.muted));
        sendAction("setStripMute", { strip: i, value: st.muted });
      });

      soloBtn.addEventListener("click", () => {
        const st = currentState.strips[i];
        st.solo = !st.solo;
        soloBtn.classList.toggle("is-active", st.solo);
        soloBtn.setAttribute("aria-pressed", String(st.solo));
        sendAction("setStripSolo", { strip: i, value: st.solo });
      });

      tweakBtn.addEventListener("click", () => {
        openTweakModal(i);
      });

      attachFaderDrag(faderEl, {
        getValue: () => currentState.strips[i].gain,
        onStart: () => {
          activeDrag = { type: "stripGain", stripIndex: i };
        },
        onChange: (val) => {
          currentState.strips[i].gain = val;
          updateFaderVisual(faderEl, faderFillEl, faderThumbEl, gainValEl, val);
          sendAction("setStripGain", { strip: i, value: Number(val.toFixed(4)) });
        },
        onEnd: () => {
          activeDrag = null;
        }
      });

      stripRefs.push({
        index: i,
        tile,
        iconBoxEl,
        nameEl,
        pluginEl,
        meterLEl,
        meterREl,
        faderEl,
        faderFillEl,
        faderThumbEl,
        gainValEl,
        armBtn,
        monBtn,
        muteBtn,
        soloBtn,
        lastIcon: def.icon
      });

      frag.appendChild(tile);
    }
    dom.stripsGrid.appendChild(frag);
  }

  function buildLoopPads() {
    const frag = document.createDocumentFragment();
    for (let i = 0; i < 16; i++) {
      const isMidi = i < 8;
      const padEl = document.createElement("div");
      padEl.className = `loop-pad state-empty ${isMidi ? "is-midi-pad" : "is-audio-pad"}`;
      padEl.setAttribute("role", "button");
      padEl.setAttribute("tabindex", "0");
      padEl.setAttribute("aria-label", `Loop Pad ${i + 1} ${isMidi ? "MIDI" : "Audio"}`);

      padEl.innerHTML = `
        <svg class="pad-ring-svg" viewBox="0 0 56 56" aria-hidden="true">
          <circle class="pad-ring-bg" cx="28" cy="28" r="${PAD_RING_RADIUS}" />
          <circle class="pad-ring-fg" cx="28" cy="28" r="${PAD_RING_RADIUS}"
            stroke-dasharray="${PAD_RING_CIRC.toFixed(2)}"
            stroke-dashoffset="${PAD_RING_CIRC.toFixed(2)}" />
        </svg>
        <div class="pad-center">
          <span class="pad-num">${i + 1}</span>
          <span class="pad-type">${isMidi ? "MIDI" : "AUD"}</span>
        </div>
        <button class="pad-clear-btn" type="button" title="Clear Pad ${i + 1}" aria-label="Clear Pad ${i + 1}">x</button>
      `;

      const ringFgEl = padEl.querySelector(".pad-ring-fg");
      const typeEl = padEl.querySelector(".pad-type");
      const clearBtn = padEl.querySelector(".pad-clear-btn");

      padEl.addEventListener("click", (e) => {
        if (e.target === clearBtn) return;
        // Optimistic toggle preview if disconnected from JUCE
        const p = currentState.pads[i];
        if (!hasJuceBackend()) {
          if (p.state === "empty") {
            p.state = "recording";
            p.hasContent = true;
            p.progress = 0.25;
          } else if (p.state === "recording") {
            p.state = "playing";
            p.progress = 0.5;
          } else if (p.state === "playing") {
            p.state = "muted";
          } else {
            p.state = "playing";
          }
          renderPad(i);
        }
        sendAction("triggerPad", { pad: i });
      });

      padEl.addEventListener("keydown", (e) => {
        if (e.key === "Enter" || e.key === " ") {
          e.preventDefault();
          padEl.click();
        }
      });

      clearBtn.addEventListener("click", (e) => {
        e.stopPropagation();
        const p = currentState.pads[i];
        p.state = "empty";
        p.progress = 0;
        p.hasContent = false;
        renderPad(i);
        sendAction("clearPad", { pad: i });
      });

      padRefs.push({
        index: i,
        padEl,
        ringFgEl,
        typeEl,
        clearBtn
      });

      frag.appendChild(padEl);
    }
    dom.padsGrid.appendChild(frag);
  }

  function buildPiano88() {
    const whiteFrag = document.createDocumentFragment();
    const blackFrag = document.createDocumentFragment();

    let whiteIndex = 0;
    const whiteWidthPct = 100 / WHITE_KEY_COUNT;
    const blackWidthPct = whiteWidthPct * 0.62;

    for (let midi = MIN_MIDI; midi <= MAX_MIDI; midi++) {
      const pc = midi % 12;
      const isBlack = BLACK_PITCH_CLASSES.has(pc);

      if (!isBlack) {
        const leftPct = whiteIndex * whiteWidthPct;
        const rightPct = leftPct + whiteWidthPct;
        noteBounds[midi] = { leftPct, rightPct, widthPct: whiteWidthPct, isBlack: false };

        const keyEl = document.createElement("div");
        keyEl.className = "piano-key white-key";
        if (midi === 60) keyEl.classList.add("is-middle-c");
        keyEl.dataset.note = String(midi);
        keyEl.style.left = `${leftPct.toFixed(4)}%`;
        keyEl.style.width = `${whiteWidthPct.toFixed(4)}%`;

        if (pc === 0 || midi === MIN_MIDI) {
          const lbl = document.createElement("span");
          lbl.className = "key-label";
          lbl.textContent = midiToName(midi);
          keyEl.appendChild(lbl);
        }

        keyEls[midi] = keyEl;
        whiteFrag.appendChild(keyEl);
        whiteIndex++;
      } else {
        // Black key centered over boundary between previous white key and next white key
        const centerPct = whiteIndex * whiteWidthPct;
        const leftPct = centerPct - blackWidthPct / 2;
        const rightPct = leftPct + blackWidthPct;
        noteBounds[midi] = { leftPct, rightPct, widthPct: blackWidthPct, isBlack: true };

        const keyEl = document.createElement("div");
        keyEl.className = "piano-key black-key";
        keyEl.dataset.note = String(midi);
        keyEl.style.left = `${leftPct.toFixed(4)}%`;
        keyEl.style.width = `${blackWidthPct.toFixed(4)}%`;

        keyEls[midi] = keyEl;
        blackFrag.appendChild(keyEl);
      }
    }

    dom.pianoKeys.appendChild(whiteFrag);
    dom.pianoKeys.appendChild(blackFrag);

    // Build reusable split-zone bar elements for all 8 strips
    const zoneFrag = document.createDocumentFragment();
    for (let i = 0; i < 8; i++) {
      const color = STRIP_COLORS[i];
      const bar = document.createElement("div");
      bar.className = "split-zone-bar";
      bar.style.setProperty("--zone-color", color);
      bar.style.display = "none";

      const leftHandle = document.createElement("div");
      leftHandle.className = "split-handle is-left";
      leftHandle.title = `Drag to set Strip ${i + 1} low note`;

      const label = document.createElement("span");
      label.className = "split-zone-label";

      const rightHandle = document.createElement("div");
      rightHandle.className = "split-handle is-right";
      rightHandle.title = `Drag to set Strip ${i + 1} high note`;

      bar.appendChild(leftHandle);
      bar.appendChild(label);
      bar.appendChild(rightHandle);

      attachSplitHandleDrag(leftHandle, i, "left");
      attachSplitHandleDrag(rightHandle, i, "right");

      zoneBarRefs.push({ bar, label, leftHandle, rightHandle });
      zoneFrag.appendChild(bar);
    }
    dom.splitZonesLane.appendChild(zoneFrag);

    setupPianoPointerPlay();
  }

  // =========================================================================
  // Pointer Interactions: Tactile Faders, Split Handles, 88-Key Play
  // =========================================================================

  function updateFaderVisual(faderEl, fillEl, thumbEl, valEl, value, unitSuffix = "%") {
    const clamped = clamp(Number(value) || 0, 0, 1);
    const pct = clamped * 100;
    fillEl.style.width = `${pct.toFixed(1)}%`;
    thumbEl.style.left = `${pct.toFixed(1)}%`;
    const rounded = Math.round(pct);
    faderEl.setAttribute("aria-valuenow", String(rounded));
    if (valEl) valEl.textContent = `${rounded}${unitSuffix}`;
  }

  function attachFaderDrag(faderEl, { getValue, onStart, onChange, onEnd }) {
    const computeFromClientX = (clientX) => {
      const rect = faderEl.getBoundingClientRect();
      if (rect.width <= 0) return getValue();
      return clamp((clientX - rect.left) / rect.width, 0, 1);
    };

    faderEl.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      faderEl.setPointerCapture(e.pointerId);
      if (onStart) onStart();
      onChange(computeFromClientX(e.clientX));
    });

    faderEl.addEventListener("pointermove", (e) => {
      if (!faderEl.hasPointerCapture(e.pointerId)) return;
      onChange(computeFromClientX(e.clientX));
    });

    const finish = (e) => {
      if (faderEl.hasPointerCapture(e.pointerId)) {
        faderEl.releasePointerCapture(e.pointerId);
      }
      if (onEnd) onEnd();
    };

    faderEl.addEventListener("pointerup", finish);
    faderEl.addEventListener("pointercancel", finish);

    faderEl.addEventListener("keydown", (e) => {
      const cur = getValue();
      let next = null;
      if (e.key === "ArrowRight" || e.key === "ArrowUp") next = clamp(cur + 0.05, 0, 1);
      if (e.key === "ArrowLeft" || e.key === "ArrowDown") next = clamp(cur - 0.05, 0, 1);
      if (next !== null) {
        e.preventDefault();
        onChange(next);
      }
    });
  }

  function clientXToMidiNote(clientX) {
    const rect = dom.pianoKeys.getBoundingClientRect();
    if (rect.width <= 0) return 60;
    const pct = clamp(((clientX - rect.left) / rect.width) * 100, 0, 99.999);
    // Prefer matching black key if within center portion, otherwise white key
    let bestMidi = MIN_MIDI;
    let bestDist = Infinity;
    for (let midi = MIN_MIDI; midi <= MAX_MIDI; midi++) {
      const b = noteBounds[midi];
      const center = (b.leftPct + b.rightPct) * 0.5;
      const dist = Math.abs(pct - center);
      if (dist < bestDist) {
        bestDist = dist;
        bestMidi = midi;
      }
    }
    return bestMidi;
  }

  function attachSplitHandleDrag(handleEl, stripIndex, side) {
    let lastSentMin = -1;
    let lastSentMax = -1;

    handleEl.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      e.stopPropagation();
      handleEl.setPointerCapture(e.pointerId);
      activeDrag = { type: "splitHandle", stripIndex, side };
      const st = currentState.strips[stripIndex];
      lastSentMin = st.minNote;
      lastSentMax = st.maxNote;
    });

    handleEl.addEventListener("pointermove", (e) => {
      if (!handleEl.hasPointerCapture(e.pointerId)) return;
      const midi = clientXToMidiNote(e.clientX);
      const st = currentState.strips[stripIndex];
      if (side === "left") {
        st.minNote = clamp(midi, MIN_MIDI, st.maxNote);
      } else {
        st.maxNote = clamp(midi, st.minNote, MAX_MIDI);
      }

      if (st.minNote !== lastSentMin || st.maxNote !== lastSentMax) {
        lastSentMin = st.minNote;
        lastSentMax = st.maxNote;
        renderSplitZones();
        sendAction("setStripKeyZone", {
          strip: stripIndex,
          minNote: st.minNote,
          maxNote: st.maxNote,
          octaveTranspose: st.octaveTranspose || 0
        });
      }
    });

    const finish = (e) => {
      if (handleEl.hasPointerCapture(e.pointerId)) {
        handleEl.releasePointerCapture(e.pointerId);
      }
      activeDrag = null;
    };

    handleEl.addEventListener("pointerup", finish);
    handleEl.addEventListener("pointercancel", finish);
  }

  function setupPianoPointerPlay() {
    const triggerNoteOn = (note) => {
      if (localPressedNotes.has(note)) return;
      localPressedNotes.add(note);
      refreshPianoKeyHighlight(note);
      sendAction("virtualKey", { note, velocity: 105, isNoteOn: true });
    };

    const triggerNoteOff = (note) => {
      if (!localPressedNotes.has(note)) return;
      // Only turn off if no other pointer is still holding this exact note
      for (const held of pointerNotes.values()) {
        if (held === note) return;
      }
      localPressedNotes.delete(note);
      refreshPianoKeyHighlight(note);
      sendAction("virtualKey", { note, velocity: 0, isNoteOn: false });
    };

    const getNoteFromPoint = (clientX, clientY) => {
      const el = document.elementFromPoint(clientX, clientY);
      const keyEl = el ? el.closest(".piano-key") : null;
      if (!keyEl) return null;
      const note = Number(keyEl.dataset.note);
      return Number.isFinite(note) ? note : null;
    };

    dom.pianoKeys.addEventListener("pointerdown", (e) => {
      const keyEl = e.target.closest(".piano-key");
      if (!keyEl) return;
      e.preventDefault();
      const note = Number(keyEl.dataset.note);
      if (!Number.isFinite(note)) return;

      dom.pianoKeys.setPointerCapture(e.pointerId);
      pointerNotes.set(e.pointerId, note);
      triggerNoteOn(note);
    });

    dom.pianoKeys.addEventListener("pointermove", (e) => {
      if (!pointerNotes.has(e.pointerId)) return;
      const prevNote = pointerNotes.get(e.pointerId);
      const nextNote = getNoteFromPoint(e.clientX, e.clientY);
      if (nextNote === null || nextNote === prevNote) return;

      pointerNotes.set(e.pointerId, nextNote);
      triggerNoteOff(prevNote);
      triggerNoteOn(nextNote);
    });

    const releasePointer = (e) => {
      if (!pointerNotes.has(e.pointerId)) return;
      const note = pointerNotes.get(e.pointerId);
      pointerNotes.delete(e.pointerId);
      if (dom.pianoKeys.hasPointerCapture(e.pointerId)) {
        dom.pianoKeys.releasePointerCapture(e.pointerId);
      }
      triggerNoteOff(note);
    };

    dom.pianoKeys.addEventListener("pointerup", releasePointer);
    dom.pianoKeys.addEventListener("pointercancel", releasePointer);
    dom.pianoKeys.addEventListener("pointerleave", (e) => {
      if (!dom.pianoKeys.hasPointerCapture(e.pointerId)) {
        releasePointer(e);
      }
    });
  }

  // =========================================================================
  // Header, Transport, Master & Bar Controls Binding
  // =========================================================================

  function bindHeaderAndPanelControls() {
    // Tap Tempo
    dom.btnTap.addEventListener("click", () => {
      const now = performance.now();
      if (tapTimestamps.length > 0 && now - tapTimestamps[tapTimestamps.length - 1] > 2200) {
        tapTimestamps.length = 0;
      }
      tapTimestamps.push(now);
      if (tapTimestamps.length > 6) tapTimestamps.shift();

      dom.btnTap.classList.add("is-tapped");
      setTimeout(() => dom.btnTap.classList.remove("is-tapped"), 110);

      if (tapTimestamps.length >= 2) {
        let total = 0;
        for (let i = 1; i < tapTimestamps.length; i++) {
          total += tapTimestamps[i] - tapTimestamps[i - 1];
        }
        const avgMs = total / (tapTimestamps.length - 1);
        const bpm = clamp(Math.round(60000 / avgMs), 40, 240);
        currentState.bpm = bpm;
        dom.bpmValue.textContent = String(bpm);
        sendAction("setBpm", { value: bpm });
      }
    });

    const stepBpm = (delta) => {
      const next = clamp(Math.round(currentState.bpm + delta), 40, 240);
      currentState.bpm = next;
      dom.bpmValue.textContent = String(next);
      sendAction("setBpm", { value: next });
    };

    dom.btnBpmDec.addEventListener("click", () => stepBpm(-1));
    dom.btnBpmInc.addEventListener("click", () => stepBpm(1));

    // Metronome Click
    dom.btnMetronome.addEventListener("click", () => {
      currentState.metronomeEnabled = !currentState.metronomeEnabled;
      dom.btnMetronome.classList.toggle("is-active", currentState.metronomeEnabled);
      dom.btnMetronome.setAttribute("aria-pressed", String(currentState.metronomeEnabled));
      sendAction("setMetronome", { value: currentState.metronomeEnabled });
    });

    // 4 Quick Scenes
    dom.sceneButtons.forEach((btn) => {
      btn.addEventListener("click", () => {
        const sceneId = btn.dataset.scene;
        currentState.activeScene = sceneId;
        dom.sceneButtons.forEach((b) => b.classList.toggle("is-active", b.dataset.scene === sceneId));
        applyPreviewSceneFallback(sceneId);
        sendAction("applyQuickScene", { sceneId });
      });
    });

    // Transport Controls
    dom.btnPlay.addEventListener("click", () => {
      currentState.isPlaying = true;
      renderHeader();
      sendAction("transportPlay", {});
    });

    dom.btnStop.addEventListener("click", () => {
      currentState.isPlaying = false;
      currentState.isRecording = false;
      renderHeader();
      sendAction("transportStop", {});
    });

    dom.btnRec.addEventListener("click", () => {
      currentState.isRecording = !currentState.isRecording;
      if (currentState.isRecording) currentState.isPlaying = true;
      renderHeader();
      sendAction("transportRecord", {});
    });

    dom.btnLoop.addEventListener("click", () => {
      currentState.isLooping = !currentState.isLooping;
      dom.btnLoop.classList.toggle("is-active", currentState.isLooping);
      dom.btnLoop.setAttribute("aria-pressed", String(currentState.isLooping));
      sendAction("setLoopEnabled", { value: currentState.isLooping });
    });

    dom.btnMultiLayer.addEventListener("click", () => {
      currentState.multiLayer = !currentState.multiLayer;
      dom.btnMultiLayer.classList.toggle("is-active", currentState.multiLayer);
      dom.btnMultiLayer.setAttribute("aria-pressed", String(currentState.multiLayer));
      sendAction("setMultiLayer", { value: currentState.multiLayer });
    });

    dom.btnSaveRig.addEventListener("click", () => {
      sendAction("saveRig", {});
    });

    dom.btnExportStems.addEventListener("click", () => {
      sendAction("exportStems", {});
    });

    dom.btnPanic.addEventListener("click", () => {
      dom.btnPanic.classList.add("is-flash");
      setTimeout(() => dom.btnPanic.classList.remove("is-flash"), 180);
      currentState.isPlaying = false;
      currentState.isRecording = false;
      localPressedNotes.clear();
      pointerNotes.clear();
      currentState.activeNotes = [];
      renderHeader();
      renderActiveKeys();
      sendAction("panic", {});
    });

    // Bar Length Selector
    dom.barButtons.forEach((btn) => {
      btn.addEventListener("click", () => {
        const bars = Number(btn.dataset.bars);
        currentState.selectedBars = bars;
        dom.barButtons.forEach((b) => b.classList.toggle("is-active", Number(b.dataset.bars) === bars));
        sendAction("setPadBars", { pad: -1, bars });
      });
    });

    // Master Fader (Fader 9)
    attachFaderDrag(dom.masterFader, {
      getValue: () => currentState.masterGain,
      onStart: () => {
        activeDrag = { type: "masterGain" };
      },
      onChange: (val) => {
        currentState.masterGain = val;
        updateFaderVisual(dom.masterFader, dom.masterFaderFill, dom.masterFaderThumb, dom.masterGainText, val);
        sendAction("setMasterGain", { value: Number(val.toFixed(4)) });
      },
      onEnd: () => {
        activeDrag = null;
      }
    });
  }

  function applyPreviewSceneFallback(sceneId) {
    if (hasJuceBackend()) return;
    const armOnly = (indices, zones) => {
      currentState.strips.forEach((s, i) => {
        s.armed = indices.includes(i);
        s.monitoring = s.armed;
        if (zones && zones[i]) {
          s.minNote = zones[i][0];
          s.maxNote = zones[i][1];
        } else {
          s.minNote = MIN_MIDI;
          s.maxNote = MAX_MIDI;
        }
      });
    };

    if (sceneId === "grand_piano") {
      currentState.multiLayer = false;
      armOnly([0], { 0: [21, 108] });
      currentState.lcdLine2 = "SCENE: GRAND PIANO";
    } else if (sceneId === "piano_strings") {
      currentState.multiLayer = true;
      armOnly([0, 2], { 0: [21, 108], 2: [48, 108] });
      currentState.lcdLine2 = "SCENE: PNO+STRINGS";
    } else if (sceneId === "funk_band") {
      currentState.multiLayer = true;
      armOnly([1, 4], { 1: [60, 108], 4: [21, 59] });
      currentState.lcdLine2 = "SCENE: FUNK BAND  ";
    } else if (sceneId === "guitar_vocal_jam") {
      currentState.multiLayer = true;
      armOnly([6, 7], { 6: [21, 108], 7: [40, 88] });
      currentState.lcdLine2 = "SCENE: GTR + VOCAL";
    }
    renderHeader();
    renderStripsAndZones();
  }

  // =========================================================================
  // Fast In-Place Renderers (30 Hz Safe)
  // =========================================================================

  let backendActiveNoteSet = new Set();

  function renderHeader() {
    const audioOk = currentState.audioConnected !== false;
    dom.pillAudio.className = `hw-pill ${audioOk ? "is-ok" : "is-warn"}`;
    dom.pillAudioText.textContent = `AUDIO: ${(currentState.audioDevice || (audioOk ? "READY" : "OFFLINE")).toUpperCase()}`;

    const midiOk = currentState.midiConnected !== false;
    dom.pillMidi.className = `hw-pill ${midiOk ? "is-ok" : "is-warn"}`;
    dom.pillMidiText.textContent = `KEYLAB: ${(currentState.midiDevice || (midiOk ? "READY" : "SEARCHING")).toUpperCase()}`;

    dom.lcdLine1.textContent = currentState.lcdLine1 || "SECTOR READY";
    dom.lcdLine2.textContent = currentState.lcdLine2 || "READY TO PLAY";

    dom.bpmValue.textContent = String(Math.round(currentState.bpm || 110));

    const showBeat = currentState.isPlaying || currentState.isRecording || currentState.metronomeEnabled;
    const activeBeat = ((Math.floor(currentState.currentBeat || 0) % 4) + 4) % 4;
    dom.beatDots.forEach((dot, idx) => {
      dot.classList.toggle("is-lit", showBeat && idx === activeBeat);
    });

    dom.btnMetronome.classList.toggle("is-active", Boolean(currentState.metronomeEnabled));
    dom.btnMetronome.setAttribute("aria-pressed", String(Boolean(currentState.metronomeEnabled)));

    dom.sceneButtons.forEach((btn) => {
      btn.classList.toggle("is-active", btn.dataset.scene === currentState.activeScene);
    });

    dom.btnPlay.classList.toggle("is-active", Boolean(currentState.isPlaying));
    dom.btnRec.classList.toggle("is-active", Boolean(currentState.isRecording));
    dom.btnLoop.classList.toggle("is-active", Boolean(currentState.isLooping));
    dom.btnLoop.setAttribute("aria-pressed", String(Boolean(currentState.isLooping)));
    dom.btnMultiLayer.classList.toggle("is-active", Boolean(currentState.multiLayer));
    dom.btnMultiLayer.setAttribute("aria-pressed", String(Boolean(currentState.multiLayer)));
  }

  function renderStripsAndZones() {
    for (let i = 0; i < 8; i++) {
      const st = currentState.strips[i];
      const ref = stripRefs[i];
      if (!st || !ref) continue;

      const color = st.color || STRIP_COLORS[i];
      ref.tile.style.setProperty("--strip-color", color);
      ref.tile.style.setProperty("--strip-glow", hexToGlow(color, 0.36));

      ref.tile.classList.toggle("is-armed", Boolean(st.armed));
      ref.tile.classList.toggle("is-muted", Boolean(st.muted));

      if (ref.nameEl.textContent !== st.name) ref.nameEl.textContent = st.name;
      if (ref.pluginEl.textContent !== st.pluginName) ref.pluginEl.textContent = st.pluginName;

      if (st.icon && st.icon !== ref.lastIcon && ICON_SVGS[st.icon]) {
        ref.iconBoxEl.innerHTML = ICON_SVGS[st.icon];
        ref.lastIcon = st.icon;
      }

      const peakL = clamp(st.peakL || 0, 0, 1);
      const peakR = clamp(st.peakR || 0, 0, 1);
      ref.meterLEl.style.transform = `scaleX(${peakL.toFixed(3)})`;
      ref.meterREl.style.transform = `scaleX(${peakR.toFixed(3)})`;

      const isDraggingThisGain = activeDrag && activeDrag.type === "stripGain" && activeDrag.stripIndex === i;
      if (!isDraggingThisGain) {
        updateFaderVisual(ref.faderEl, ref.faderFillEl, ref.faderThumbEl, ref.gainValEl, st.gain);
      }

      ref.armBtn.classList.toggle("is-active", Boolean(st.armed));
      ref.armBtn.setAttribute("aria-pressed", String(Boolean(st.armed)));

      ref.monBtn.classList.toggle("is-active", Boolean(st.monitoring));
      ref.monBtn.setAttribute("aria-pressed", String(Boolean(st.monitoring)));

      ref.muteBtn.classList.toggle("is-active", Boolean(st.muted));
      ref.muteBtn.setAttribute("aria-pressed", String(Boolean(st.muted)));

      ref.soloBtn.classList.toggle("is-active", Boolean(st.solo));
      ref.soloBtn.setAttribute("aria-pressed", String(Boolean(st.solo)));
    }

    renderSplitZones();
  }

  function renderSplitZones() {
    const armedStrips = currentState.strips.filter((s) => s.armed);
    const armedCount = armedStrips.length;
    const summaryFragments = [];

    for (let i = 0; i < 8; i++) {
      const st = currentState.strips[i];
      const zRef = zoneBarRefs[i];
      if (!st || !zRef) continue;

      if (!st.armed) {
        zRef.bar.style.display = "none";
        continue;
      }

      const minN = clamp(Math.round(st.minNote ?? MIN_MIDI), MIN_MIDI, MAX_MIDI);
      const maxN = clamp(Math.round(st.maxNote ?? MAX_MIDI), minN, MAX_MIDI);
      const leftPct = noteBounds[minN].leftPct;
      const rightPct = noteBounds[maxN].rightPct;
      const widthPct = Math.max(1.2, rightPct - leftPct);

      const armedOrder = armedStrips.indexOf(st);
      const color = st.color || STRIP_COLORS[i];

      zRef.bar.style.display = "flex";
      zRef.bar.style.setProperty("--zone-color", color);
      zRef.bar.style.left = `${leftPct.toFixed(3)}%`;
      zRef.bar.style.width = `${widthPct.toFixed(3)}%`;

      // If multiple instruments are armed, split lane vertically so all handles remain easy to grab
      if (armedCount > 1) {
        const sliceH = Math.max(8, Math.floor(20 / armedCount));
        const topPx = 2 + armedOrder * sliceH;
        zRef.bar.style.top = `${topPx}px`;
        zRef.bar.style.bottom = "auto";
        zRef.bar.style.height = `${sliceH}px`;
      } else {
        zRef.bar.style.top = "2px";
        zRef.bar.style.bottom = "2px";
        zRef.bar.style.height = "auto";
      }

      const rangeText = `${st.name} (${midiToName(minN)}-${midiToName(maxN)})`;
      if (zRef.label.textContent !== rangeText) {
        zRef.label.textContent = rangeText;
      }

      summaryFragments.push(
        `<span class="zone-pill" style="--zone-color:${color}"><span class="zone-pill-dot"></span>${st.name}: ${midiToName(minN)}-${midiToName(maxN)}</span>`
      );
    }

    const summaryHtml = summaryFragments.length > 0
      ? summaryFragments.join("")
      : `<span class="zone-pill" style="--zone-color:#64748B">Tap ARM on any sound tile to play</span>`;
    if (dom.zonesSummary.dataset.lastHtml !== summaryHtml) {
      dom.zonesSummary.dataset.lastHtml = summaryHtml;
      dom.zonesSummary.innerHTML = summaryHtml;
    }
  }

  function renderPad(i) {
    const p = currentState.pads[i];
    const ref = padRefs[i];
    if (!p || !ref) return;

    const st = normalizePadState(p.state);
    const hasContent = Boolean(p.hasContent) || st !== "empty";

    ref.padEl.classList.remove("state-empty", "state-recording", "state-countin", "state-playing", "state-overdub", "state-muted");
    ref.padEl.classList.add(`state-${st}`);
    ref.padEl.classList.toggle("has-content", hasContent);

    const progress = clamp(Number(p.progress) || 0, 0, 1);
    const dashOffset = PAD_RING_CIRC * (1 - progress);
    ref.ringFgEl.style.strokeDashoffset = dashOffset.toFixed(2);
  }

  function renderPadsAndMaster() {
    for (let i = 0; i < 16; i++) {
      renderPad(i);
    }

    const selectedBars = Number(currentState.selectedBars || 4);
    dom.barButtons.forEach((btn) => {
      btn.classList.toggle("is-active", Number(btn.dataset.bars) === selectedBars);
    });

    if (!(activeDrag && activeDrag.type === "masterGain")) {
      updateFaderVisual(dom.masterFader, dom.masterFaderFill, dom.masterFaderThumb, dom.masterGainText, currentState.masterGain);
    }

    const mL = clamp(currentState.masterPeakL || 0, 0, 1);
    const mR = clamp(currentState.masterPeakR || 0, 0, 1);
    dom.masterMeterL.style.transform = `scaleX(${mL.toFixed(3)})`;
    dom.masterMeterR.style.transform = `scaleX(${mR.toFixed(3)})`;
  }

  function refreshPianoKeyHighlight(note) {
    const keyEl = keyEls[note];
    if (!keyEl) return;
    const isActive = backendActiveNoteSet.has(note) || localPressedNotes.has(note);
    keyEl.classList.toggle("is-active", isActive);
  }

  function renderActiveKeys() {
    const nextBackendSet = new Set();
    const raw = currentState.activeNotes;

    if (Array.isArray(raw)) {
      for (const item of raw) {
        const note = typeof item === "number" ? item : Number(item && item.note);
        if (Number.isFinite(note) && note >= MIN_MIDI && note <= MAX_MIDI) {
          nextBackendSet.add(Math.round(note));
        }
      }
    } else if (raw && typeof raw === "object") {
      for (const [k, v] of Object.entries(raw)) {
        const note = Number(k);
        if (v && Number.isFinite(note) && note >= MIN_MIDI && note <= MAX_MIDI) {
          nextBackendSet.add(Math.round(note));
        }
      }
    }

    backendActiveNoteSet = nextBackendSet;

    for (let midi = MIN_MIDI; midi <= MAX_MIDI; midi++) {
      const keyEl = keyEls[midi];
      if (!keyEl) continue;
      const shouldLight = backendActiveNoteSet.has(midi) || localPressedNotes.has(midi);
      if (keyEl.classList.contains("is-active") !== shouldLight) {
        keyEl.classList.toggle("is-active", shouldLight);
      }
    }
  }

  function renderAll() {
    renderHeader();
    renderStripsAndZones();
    renderPadsAndMaster();
    renderActiveKeys();
  }

  // =========================================================================
  // Incoming C++ State Normalization
  // =========================================================================

  function normalizePadState(rawState) {
    if (typeof rawState === "number") {
      switch (rawState) {
        case 1: return "countin";
        case 2: return "recording";
        case 3: return "playing";
        case 4: return "overdub";
        case 5: return "muted";
        default: return "empty";
      }
    }
    const s = String(rawState || "empty").toLowerCase();
    if (s === "countin" || s === "countingin" || s === "count_in" || s === "armed") return "countin";
    if (s === "recording" || s === "rec") return "recording";
    if (s === "playing" || s === "play") return "playing";
    if (s === "overdub" || s === "overdubbing" || s === "dub") return "overdub";
    if (s === "muted" || s === "mute" || s === "stopped" || s === "paused") return "muted";
    return "empty";
  }

  function mergeIncomingState(incoming) {
    if (!incoming || typeof incoming !== "object") return;

    if (typeof incoming.audioConnected === "boolean") currentState.audioConnected = incoming.audioConnected;
    if (incoming.audioDevice !== undefined) {
      currentState.audioDevice = String(incoming.audioDevice);
      currentState.audioConnected = currentState.audioDevice.length > 0 && currentState.audioDevice !== "No Audio Device";
    }
    if (typeof incoming.midiConnected === "boolean") currentState.midiConnected = incoming.midiConnected;
    if (typeof incoming.keylabConnected === "boolean") currentState.midiConnected = incoming.keylabConnected;
    if (incoming.midiDevice !== undefined) currentState.midiDevice = String(incoming.midiDevice);
    if (incoming.midiPort !== undefined) {
      currentState.midiDevice = String(incoming.midiPort);
      currentState.midiConnected = currentState.midiDevice.length > 0 && currentState.midiDevice !== "Not Connected";
    }

    if (incoming.lcdLine1 !== undefined) currentState.lcdLine1 = String(incoming.lcdLine1);
    if (incoming.lcdLine2 !== undefined) currentState.lcdLine2 = String(incoming.lcdLine2);
    if (incoming.lcd) {
      if (incoming.lcd.line1 !== undefined) currentState.lcdLine1 = String(incoming.lcd.line1);
      if (incoming.lcd.line2 !== undefined) currentState.lcdLine2 = String(incoming.lcd.line2);
    }

    if (typeof incoming.bpm === "number") currentState.bpm = incoming.bpm;
    if (typeof incoming.currentBeat === "number") currentState.currentBeat = incoming.currentBeat;
    if (typeof incoming.isPlaying === "boolean") currentState.isPlaying = incoming.isPlaying;
    if (typeof incoming.isRecording === "boolean") currentState.isRecording = incoming.isRecording;
    if (typeof incoming.isLooping === "boolean") currentState.isLooping = incoming.isLooping;
    if (typeof incoming.loopEnabled === "boolean") currentState.isLooping = incoming.loopEnabled;
    if (typeof incoming.metronomeEnabled === "boolean") currentState.metronomeEnabled = incoming.metronomeEnabled;
    if (typeof incoming.metronome === "boolean") currentState.metronomeEnabled = incoming.metronome;
    if (typeof incoming.multiLayer === "boolean") currentState.multiLayer = incoming.multiLayer;
    if (typeof incoming.multiLayerEnabled === "boolean") currentState.multiLayer = incoming.multiLayerEnabled;
    if (typeof incoming.multiLayerMode === "boolean") currentState.multiLayer = incoming.multiLayerMode;
    if (incoming.activeScene !== undefined) currentState.activeScene = incoming.activeScene;
    if (incoming.currentScene !== undefined) currentState.activeScene = incoming.currentScene;

    if (typeof incoming.masterGain === "number") currentState.masterGain = incoming.masterGain;
    if (typeof incoming.masterPeakL === "number") currentState.masterPeakL = incoming.masterPeakL;
    if (typeof incoming.masterPeakR === "number") currentState.masterPeakR = incoming.masterPeakR;
    if (incoming.master) {
      if (typeof incoming.master.gain === "number") currentState.masterGain = incoming.master.gain;
      if (typeof incoming.master.peakL === "number") currentState.masterPeakL = incoming.master.peakL;
      if (typeof incoming.master.peakR === "number") currentState.masterPeakR = incoming.master.peakR;
    }

    if (typeof incoming.selectedBars === "number") currentState.selectedBars = incoming.selectedBars;
    if (typeof incoming.padBars === "number") currentState.selectedBars = incoming.padBars;

    if (incoming.activeNotes !== undefined) {
      currentState.activeNotes = incoming.activeNotes;
    }

    if (Array.isArray(incoming.strips)) {
      for (let i = 0; i < Math.min(8, incoming.strips.length); i++) {
        const inc = incoming.strips[i];
        const dst = currentState.strips[i];
        if (!inc || !dst) continue;

        if (inc.name !== undefined) dst.name = String(inc.name);
        else if (inc.label !== undefined) dst.name = String(inc.label);

        if (inc.pluginName !== undefined) dst.pluginName = String(inc.pluginName);
        else if (inc.instrumentName !== undefined) dst.pluginName = String(inc.instrumentName);
        else if (inc.plugin !== undefined) dst.pluginName = String(inc.plugin);

        if (inc.insert1 !== undefined) dst.insert1 = String(inc.insert1);
        if (inc.insert2 !== undefined) dst.insert2 = String(inc.insert2);

        if (inc.icon !== undefined) dst.icon = String(inc.icon);
        if (inc.color !== undefined) dst.color = String(inc.color);
        else if (inc.colorHex !== undefined) dst.color = String(inc.colorHex);

        const draggingGain = activeDrag && activeDrag.type === "stripGain" && activeDrag.stripIndex === i;
        if (!draggingGain) {
          if (typeof inc.gain === "number") dst.gain = inc.gain;
          else if (typeof inc.volume === "number") dst.gain = inc.volume;
        }

        if (typeof inc.peakL === "number") dst.peakL = inc.peakL;
        else if (typeof inc.levelL === "number") dst.peakL = inc.levelL;
        else if (typeof inc.peak === "number") dst.peakL = inc.peak;

        if (typeof inc.peakR === "number") dst.peakR = inc.peakR;
        else if (typeof inc.levelR === "number") dst.peakR = inc.levelR;
        else if (typeof inc.peak === "number") dst.peakR = inc.peak;

        if (typeof inc.muted === "boolean") dst.muted = inc.muted;
        else if (typeof inc.isMuted === "boolean") dst.muted = inc.isMuted;

        if (typeof inc.solo === "boolean") dst.solo = inc.solo;
        else if (typeof inc.soloed === "boolean") dst.solo = inc.soloed;
        else if (typeof inc.isSolo === "boolean") dst.solo = inc.isSolo;

        if (typeof inc.armed === "boolean") dst.armed = inc.armed;
        else if (typeof inc.isArmed === "boolean") dst.armed = inc.isArmed;

        if (typeof inc.monitoring === "boolean") dst.monitoring = inc.monitoring;
        else if (typeof inc.isMonitoring === "boolean") dst.monitoring = inc.isMonitoring;

        const draggingZone = activeDrag && activeDrag.type === "splitHandle" && activeDrag.stripIndex === i;
        if (!draggingZone) {
          if (typeof inc.minNote === "number") dst.minNote = inc.minNote;
          if (typeof inc.maxNote === "number") dst.maxNote = inc.maxNote;
        }
        if (typeof inc.octaveTranspose === "number") dst.octaveTranspose = inc.octaveTranspose;
      }
    }

    if (Array.isArray(incoming.pads)) {
      for (let i = 0; i < Math.min(16, incoming.pads.length); i++) {
        const inc = incoming.pads[i];
        const dst = currentState.pads[i];
        if (!inc || !dst) continue;

        if (inc.state !== undefined) dst.state = inc.state;
        else if (inc.status !== undefined) dst.state = inc.status;

        if (typeof inc.progress === "number") dst.progress = inc.progress;
        else if (typeof inc.playhead === "number") dst.progress = inc.playhead;

        if (typeof inc.bars === "number") dst.bars = inc.bars;
        if (typeof inc.hasContent === "boolean") dst.hasContent = inc.hasContent;
        else if (typeof inc.isEmpty === "boolean") dst.hasContent = !inc.isEmpty;
      }
    }
  }

  function hasJuceBackend() {
    return Boolean(window.__JUCE__ && window.__JUCE__.backend && typeof window.__JUCE__.backend.emitEvent === "function");
  }

  // =========================================================================
  // TWEAK & REMAP PLUGIN MODAL (AU & VST3 Picker + Native Plugin GUI Launcher)
  // =========================================================================
  let availablePlugins = [];
  const tweakModalState = {
    open: false,
    stripIndex: 0,
    insertSlot: -1, // -1 for instrument strips (0..5), 0 or 1 for audio input strips (6..7)
    formatFilter: "ALL",
    query: ""
  };

  function getTweakEls() {
    return {
      backdrop: document.getElementById("tweak-modal"),
      dialog: document.querySelector(".tweak-dialog"),
      badge: document.getElementById("tweak-strip-badge"),
      title: document.getElementById("tweak-modal-title"),
      closeBtn: document.getElementById("tweak-close-btn"),
      doneBtn: document.getElementById("tweak-done-btn"),
      nameInput: document.getElementById("tweak-strip-name-input"),
      renameBtn: document.getElementById("tweak-rename-btn"),
      slotTabs: document.getElementById("tweak-slot-tabs"),
      currentPlugin: document.getElementById("tweak-current-plugin"),
      openGuiBtn: document.getElementById("tweak-open-gui-btn"),
      clearBtn: document.getElementById("tweak-clear-plugin-btn"),
      searchInput: document.getElementById("tweak-search-input"),
      pluginCount: document.getElementById("tweak-plugin-count"),
      pluginList: document.getElementById("tweak-plugin-list")
    };
  }

  function getCurrentMappedPluginName(stripIndex, insertSlot) {
    const st = currentState.strips[stripIndex];
    if (!st) return "";
    if (stripIndex < 6) {
      return st.pluginName || "";
    }
    return insertSlot === 1 ? (st.insert2 || "") : (st.insert1 || "");
  }

  function openTweakModal(stripIndex) {
    tweakModalState.open = true;
    tweakModalState.stripIndex = stripIndex;
    tweakModalState.insertSlot = stripIndex < 6 ? -1 : 0;
    tweakModalState.query = "";
    tweakModalState.formatFilter = "ALL";

    const els = getTweakEls();
    if (!els.backdrop) return;
    const st = currentState.strips[stripIndex];
    const color = (st && (st.color || st.colorHex)) || STRIP_COLORS[stripIndex] || "#F59E0B";

    els.dialog.style.setProperty("--tweak-accent", color);
    els.badge.textContent = "STRIP " + (stripIndex + 1);
    els.title.textContent = "Tweak & Remap: " + (st ? st.name : "Strip " + (stripIndex + 1));
    els.nameInput.value = st ? st.name : "";
    els.searchInput.value = "";
    els.slotTabs.hidden = stripIndex < 6;

    els.slotTabs.querySelectorAll(".tweak-slot-tab").forEach((btn) => {
      btn.classList.toggle("is-active", Number(btn.dataset.slot) === tweakModalState.insertSlot);
    });
    document.querySelectorAll(".tweak-fmt-btn").forEach((btn) => {
      btn.classList.toggle("is-active", btn.dataset.fmt === "ALL");
    });

    els.backdrop.hidden = false;
    els.backdrop.setAttribute("aria-hidden", "false");

    if (availablePlugins.length === 0) {
      sendAction("requestPlugins");
    }
    renderTweakModalContent();
    setTimeout(() => els.searchInput && els.searchInput.focus(), 20);
  }

  function closeTweakModal() {
    tweakModalState.open = false;
    const els = getTweakEls();
    if (!els.backdrop) return;
    els.backdrop.hidden = true;
    els.backdrop.setAttribute("aria-hidden", "true");
  }

  function renderTweakModalContent() {
    if (!tweakModalState.open) return;
    const els = getTweakEls();
    if (!els.pluginList) return;

    const currentName = getCurrentMappedPluginName(tweakModalState.stripIndex, tweakModalState.insertSlot);
    const emptyLabel = tweakModalState.stripIndex < 6 ? "Built-in Synth (No External Plugin)" : "Dry / Bypassed (No Insert FX)";
    els.currentPlugin.textContent = currentName || emptyLabel;
    els.openGuiBtn.disabled = !currentName;
    els.openGuiBtn.style.opacity = currentName ? "1" : "0.45";

    const q = tweakModalState.query.trim().toLowerCase();
    const fmt = tweakModalState.formatFilter;
    const filtered = availablePlugins.filter((p) => {
      if (fmt !== "ALL" && p.format !== fmt) return false;
      if (q && !p.name.toLowerCase().includes(q)) return false;
      return true;
    });

    els.pluginCount.textContent = filtered.length + " plugin" + (filtered.length === 1 ? "" : "s");
    els.pluginList.innerHTML = "";

    if (filtered.length === 0) {
      const emptyRow = document.createElement("div");
      emptyRow.className = "tweak-plugin-row";
      emptyRow.textContent = availablePlugins.length === 0
        ? "Loading installed AU & VST3 plugins..."
        : "No plugins match your search.";
      els.pluginList.appendChild(emptyRow);
      return;
    }

    const frag = document.createDocumentFragment();
    for (const p of filtered) {
      const row = document.createElement("div");
      row.className = "tweak-plugin-row" + (p.name === currentName ? " is-selected" : "");
      row.setAttribute("role", "listitem");

      const info = document.createElement("div");
      info.className = "tweak-plugin-row-info";

      const pill = document.createElement("span");
      pill.className = "tweak-fmt-pill " + (p.format === "VST3" ? "vst3" : "au");
      pill.textContent = p.format;

      const nameEl = document.createElement("span");
      nameEl.className = "tweak-plugin-row-name";
      nameEl.textContent = p.name;

      info.appendChild(pill);
      info.appendChild(nameEl);

      const actions = document.createElement("div");
      actions.className = "tweak-plugin-row-actions";

      const assignBtn = document.createElement("button");
      assignBtn.type = "button";
      assignBtn.className = "tweak-row-btn";
      assignBtn.textContent = p.name === currentName ? "Reload" : "Assign";
      assignBtn.addEventListener("click", () => {
        sendAction("assignStripPlugin", {
          strip: tweakModalState.stripIndex,
          insertSlot: tweakModalState.insertSlot,
          pluginName: p.name,
          format: p.format,
          openEditor: false,
          autoSave: true
        });
      });

      const openBtn = document.createElement("button");
      openBtn.type = "button";
      openBtn.className = "tweak-row-btn open";
      openBtn.textContent = "Load & Open GUI";
      openBtn.addEventListener("click", () => {
        sendAction("assignStripPlugin", {
          strip: tweakModalState.stripIndex,
          insertSlot: tweakModalState.insertSlot,
          pluginName: p.name,
          format: p.format,
          openEditor: true,
          autoSave: true
        });
      });

      actions.appendChild(assignBtn);
      actions.appendChild(openBtn);
      row.appendChild(info);
      row.appendChild(actions);
      frag.appendChild(row);
    }
    els.pluginList.appendChild(frag);
  }

  function bindTweakModalControls() {
    const els = getTweakEls();
    if (!els.backdrop) return;

    els.closeBtn.addEventListener("click", closeTweakModal);
    els.doneBtn.addEventListener("click", closeTweakModal);
    els.backdrop.addEventListener("click", (ev) => {
      if (ev.target === els.backdrop) closeTweakModal();
    });
    window.addEventListener("keydown", (ev) => {
      if (ev.key === "Escape" && tweakModalState.open) closeTweakModal();
    });

    els.renameBtn.addEventListener("click", () => {
      const nextName = els.nameInput.value.trim();
      if (!nextName) return;
      sendAction("renameStrip", { strip: tweakModalState.stripIndex, name: nextName });
      els.title.textContent = "Tweak & Remap: " + nextName;
    });

    els.slotTabs.querySelectorAll(".tweak-slot-tab").forEach((btn) => {
      btn.addEventListener("click", () => {
        tweakModalState.insertSlot = Number(btn.dataset.slot);
        els.slotTabs.querySelectorAll(".tweak-slot-tab").forEach((b) => {
          b.classList.toggle("is-active", b === btn);
        });
        renderTweakModalContent();
      });
    });

    els.openGuiBtn.addEventListener("click", () => {
      sendAction("openPluginEditor", {
        strip: tweakModalState.stripIndex,
        insertSlot: tweakModalState.insertSlot
      });
    });

    els.clearBtn.addEventListener("click", () => {
      sendAction("assignStripPlugin", {
        strip: tweakModalState.stripIndex,
        insertSlot: tweakModalState.insertSlot,
        pluginName: "",
        format: "",
        openEditor: false,
        autoSave: true
      });
    });

    els.searchInput.addEventListener("input", () => {
      tweakModalState.query = els.searchInput.value;
      renderTweakModalContent();
    });

    document.querySelectorAll(".tweak-fmt-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        tweakModalState.formatFilter = btn.dataset.fmt || "ALL";
        document.querySelectorAll(".tweak-fmt-btn").forEach((b) => {
          b.classList.toggle("is-active", b === btn);
        });
        renderTweakModalContent();
      });
    });
  }

  window.onSectorPlugins = (payload) => {
    if (payload && Array.isArray(payload.plugins)) {
      availablePlugins = payload.plugins;
      if (tweakModalState.open) {
        renderTweakModalContent();
      }
    }
  };

  window.onSectorState = (state) => {
    mergeIncomingState(state);
    renderAll();
    if (tweakModalState.open) {
      const els = getTweakEls();
      const currentName = getCurrentMappedPluginName(tweakModalState.stripIndex, tweakModalState.insertSlot);
      const emptyLabel = tweakModalState.stripIndex < 6 ? "Built-in Synth (No External Plugin)" : "Dry / Bypassed (No Insert FX)";
      if (els.currentPlugin && els.currentPlugin.textContent !== (currentName || emptyLabel)) {
        renderTweakModalContent();
      }
    }
  };

  if (window.__JUCE__ && window.__JUCE__.backend && typeof window.__JUCE__.backend.addEventListener === "function") {
    window.__JUCE__.backend.addEventListener("sectorState", (state) => {
      window.onSectorState(state);
    });
    window.__JUCE__.backend.addEventListener("sectorPlugins", (payload) => {
      window.onSectorPlugins(payload);
    });
  }

  document.addEventListener("DOMContentLoaded", () => {
    cacheStaticDom();
    buildStripTiles();
    buildLoopPads();
    buildPiano88();
    bindHeaderAndPanelControls();
    bindTweakModalControls();
    renderAll();
    sendAction("requestInit");
    sendAction("requestPlugins");
  });
})();
