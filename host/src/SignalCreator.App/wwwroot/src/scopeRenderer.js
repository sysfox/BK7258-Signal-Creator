import { computeCyclesForScope, sampleWaveform } from './signalMath.js';

const CH1_COLOR = '#38BDF8';
const CH2_COLOR = '#FBBF24';

export class ScopeRenderer {
  #canvas;
  #ctx;
  #pointer = null;
  #phaseDrift = 0;
  #lastTs = 0;
  #rafId = 0;
  #state = null;
  #options = {
    viewMode: 'dual', // 'dual' | 'ch1' | 'ch2' | 'xy'
    animated: !window.matchMedia('(prefers-reduced-motion: reduce)').matches,
  };

  constructor(canvas) {
    this.#canvas = canvas;
    this.#ctx = canvas.getContext('2d');

    canvas.addEventListener('pointermove', (ev) => {
      const rect = canvas.getBoundingClientRect();
      this.#pointer = {
        x: ev.clientX - rect.left,
        y: ev.clientY - rect.top,
        w: rect.width,
        h: rect.height,
      };
      if (!this.#options.animated) {
        this.drawOnce();
      }
    });

    canvas.addEventListener('pointerleave', () => {
      this.#pointer = null;
      if (!this.#options.animated) {
        this.drawOnce();
      }
    });
  }

  setState(state) {
    this.#state = state;
    if (!this.#options.animated) {
      this.drawOnce();
    }
  }

  setOptions(partial) {
    this.#options = { ...this.#options, ...partial };
    if (this.#options.animated) {
      this.start();
    } else {
      this.stop();
      this.drawOnce();
    }
  }

  start() {
    if (this.#rafId) {
      return;
    }
    this.#lastTs = performance.now();
    const tick = (now) => {
      const dt = Math.min(0.05, Math.max(0, (now - this.#lastTs) / 1000));
      this.#lastTs = now;
      if (this.#options.animated) {
        this.#phaseDrift = (this.#phaseDrift + dt * 0.45) % 1;
      }
      this.drawOnce();
      if (this.#options.animated) {
        this.#rafId = requestAnimationFrame(tick);
      } else {
        this.#rafId = 0;
      }
    };
    this.#rafId = requestAnimationFrame(tick);
  }

  stop() {
    if (this.#rafId) {
      cancelAnimationFrame(this.#rafId);
      this.#rafId = 0;
    }
  }

  drawOnce() {
    const canvas = this.#canvas;
    const ctx = this.#ctx;
    const rect = canvas.getBoundingClientRect();
    if (rect.width <= 0 || rect.height <= 0) {
      return;
    }

    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const targetW = Math.round(rect.width * dpr);
    const targetH = Math.round(rect.height * dpr);
    if (canvas.width !== targetW || canvas.height !== targetH) {
      canvas.width = targetW;
      canvas.height = targetH;
    }

    ctx.save();
    ctx.scale(dpr, dpr);
    const w = rect.width;
    const h = rect.height;

    this.#drawBackgroundAndGrid(ctx, w, h);

    if (!this.#state) {
      this.#drawCenterBanner(ctx, w, h, 'CONNECT DEVICE OR VIRTUAL SIM', '#7E91B3');
      ctx.restore();
      return;
    }

    const { ch1, ch2, activeChannel } = this.#state;
    const mode = this.#options.viewMode;

    if (mode === 'xy') {
      this.#drawLissajous(ctx, w, h, ch1, ch2);
    } else {
      const drawCh1 = mode === 'dual' || mode === 'ch1';
      const drawCh2 = mode === 'dual' || mode === 'ch2';

      if (activeChannel === 0) {
        if (drawCh2 && ch2.enabled) this.#drawTrace(ctx, w, h, ch2, CH2_COLOR, false);
        if (drawCh1 && ch1.enabled) this.#drawTrace(ctx, w, h, ch1, CH1_COLOR, true);
      } else {
        if (drawCh1 && ch1.enabled) this.#drawTrace(ctx, w, h, ch1, CH1_COLOR, false);
        if (drawCh2 && ch2.enabled) this.#drawTrace(ctx, w, h, ch2, CH2_COLOR, true);
      }

      const anyVisible = (drawCh1 && ch1.enabled) || (drawCh2 && ch2.enabled);
      if (!anyVisible) {
        this.#drawCenterBanner(ctx, w, h, 'OUTPUT MUTED — STANDBY', '#64748B');
      }
    }

    this.#drawCrosshair(ctx, w, h);
    ctx.restore();
  }

  #drawBackgroundAndGrid(ctx, w, h) {
    const grad = ctx.createLinearGradient(0, 0, 0, h);
    grad.addColorStop(0, '#070B12');
    grad.addColorStop(1, '#09101C');
    ctx.fillStyle = grad;
    ctx.fillRect(0, 0, w, h);

    // Dashed 10x6 graticule
    ctx.save();
    ctx.strokeStyle = 'rgba(38, 53, 84, 0.55)';
    ctx.lineWidth = 1;
    ctx.setLineDash([3, 4]);

    const cols = 10;
    const rows = 6;
    for (let i = 1; i < cols; i++) {
      const x = Math.round((w * i) / cols) + 0.5;
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, h);
      ctx.stroke();
    }
    for (let j = 1; j < rows; j++) {
      if (j === rows / 2) continue;
      const y = Math.round((h * j) / rows) + 0.5;
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    }

    // Center axis
    ctx.setLineDash([]);
    ctx.strokeStyle = 'rgba(56, 74, 108, 0.85)';
    const midY = Math.round(h / 2) + 0.5;
    const midX = Math.round(w / 2) + 0.5;
    ctx.beginPath();
    ctx.moveTo(0, midY);
    ctx.lineTo(w, midY);
    ctx.moveTo(midX, 0);
    ctx.lineTo(midX, h);
    ctx.stroke();

    // Subtle center ticks
    ctx.strokeStyle = 'rgba(126, 145, 179, 0.35)';
    for (let i = 1; i < 40; i++) {
      const tx = (w * i) / 40;
      ctx.beginPath();
      ctx.moveTo(tx, midY - 2.5);
      ctx.lineTo(tx, midY + 2.5);
      ctx.stroke();
    }
    ctx.restore();
  }

  #drawTrace(ctx, w, h, ch, color, primary) {
    const midY = h / 2;
    const maxAmp = h * 0.41;
    const amp = 8 + (ch.gainPct / 100) * (maxAmp - 8);
    const cycles = computeCyclesForScope(ch.freqHz);
    const phaseOffset = ch.phaseDeg / 360 + (this.#options.animated ? this.#phaseDrift : 0);

    const stepPx = 1.5;
    const pts = [];
    for (let x = 0; x <= w; x += stepPx) {
      const t = (x / w) * cycles + phaseOffset;
      const y = midY - sampleWaveform(ch.wave, t) * amp;
      pts.push([x, y]);
    }

    if (pts.length < 2) return;

    ctx.save();
    if (primary) {
      // Soft gradient fill under waveform
      const fillGrad = ctx.createLinearGradient(0, midY - amp, 0, midY + amp);
      fillGrad.addColorStop(0, `${color}28`);
      fillGrad.addColorStop(0.5, `${color}05`);
      fillGrad.addColorStop(1, `${color}28`);

      ctx.beginPath();
      ctx.moveTo(pts[0][0], midY);
      for (const [x, y] of pts) ctx.lineTo(x, y);
      ctx.lineTo(pts[pts.length - 1][0], midY);
      ctx.closePath();
      ctx.fillStyle = fillGrad;
      ctx.fill();
    }

    // Main phosphor trace
    ctx.beginPath();
    ctx.moveTo(pts[0][0], pts[0][1]);
    for (let i = 1; i < pts.length; i++) {
      ctx.lineTo(pts[i][0], pts[i][1]);
    }
    ctx.lineJoin = 'round';
    ctx.lineCap = 'round';
    ctx.strokeStyle = color;
    ctx.globalAlpha = primary ? 1 : 0.45;
    ctx.lineWidth = primary ? 2.4 : 1.5;
    if (primary) {
      ctx.shadowColor = color;
      ctx.shadowBlur = 10;
    }
    ctx.stroke();
    ctx.restore();
  }

  #drawLissajous(ctx, w, h, ch1, ch2) {
    if (!ch1.enabled || !ch2.enabled) {
      this.#drawCenterBanner(ctx, w, h, 'XY MODE REQUIRES BOTH CHANNELS ON', '#7E91B3');
      return;
    }

    const cx = w / 2;
    const cy = h / 2;
    const rx = (w * 0.36) * (0.15 + 0.85 * (ch1.gainPct / 100));
    const ry = (h * 0.38) * (0.15 + 0.85 * (ch2.gainPct / 100));
    const ratio = Math.min(8, Math.max(0.125, ch2.freqHz / Math.max(1, ch1.freqHz)));
    const samples = 900;
    const periods = 4;

    ctx.save();
    ctx.beginPath();
    for (let i = 0; i <= samples; i++) {
      const u = (i / samples) * periods + (this.#options.animated ? this.#phaseDrift * 0.5 : 0);
      const vx = sampleWaveform(ch1.wave, u + ch1.phaseDeg / 360);
      const vy = sampleWaveform(ch2.wave, u * ratio + ch2.phaseDeg / 360);
      const px = cx + vx * rx;
      const py = cy - vy * ry;
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    }
    ctx.strokeStyle = '#38BDF8';
    ctx.lineWidth = 2;
    ctx.shadowColor = '#38BDF8';
    ctx.shadowBlur = 12;
    ctx.stroke();
    ctx.restore();
  }

  #drawCenterBanner(ctx, w, h, text, color) {
    ctx.save();
    ctx.fillStyle = 'rgba(15, 22, 36, 0.88)';
    ctx.strokeStyle = '#263554';
    const boxW = Math.min(w - 40, 290);
    const boxH = 34;
    const bx = (w - boxW) / 2;
    const by = (h - boxH) / 2;
    ctx.beginPath();
    ctx.roundRect(bx, by, boxW, boxH, 8);
    ctx.fill();
    ctx.stroke();

    ctx.fillStyle = color;
    ctx.font = '600 12px "JetBrains Mono", "Cascadia Code", Consolas, monospace';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(text, w / 2, h / 2);
    ctx.restore();
  }

  #drawCrosshair(ctx, w, h) {
    const p = this.#pointer;
    if (!p) return;

    ctx.save();
    ctx.strokeStyle = 'rgba(241, 245, 249, 0.25)';
    ctx.lineWidth = 1;
    ctx.setLineDash([2, 3]);
    ctx.beginPath();
    ctx.moveTo(p.x, 0);
    ctx.lineTo(p.x, h);
    ctx.moveTo(0, p.y);
    ctx.lineTo(w, p.y);
    ctx.stroke();

    const normY = (((h / 2 - p.y) / (h * 0.41)) * 100).toFixed(0);
    const phasePct = ((p.x / w) * 360).toFixed(0);
    const label = `${phasePct}° · ${Number(normY) >= 0 ? '+' : ''}${normY}% FS`;

    ctx.setLineDash([]);
    ctx.font = '600 11px "Cascadia Code", Consolas, monospace';
    const textW = ctx.measureText(label).width + 14;
    const lx = Math.min(w - textW - 8, p.x + 10);
    const ly = Math.max(8, p.y - 28);

    ctx.fillStyle = 'rgba(15, 22, 36, 0.92)';
    ctx.strokeStyle = '#263554';
    ctx.beginPath();
    ctx.roundRect(lx, ly, textW, 22, 5);
    ctx.fill();
    ctx.stroke();

    ctx.fillStyle = '#F1F5F9';
    ctx.textBaseline = 'middle';
    ctx.fillText(label, lx + 7, ly + 11);
    ctx.restore();
  }
}
