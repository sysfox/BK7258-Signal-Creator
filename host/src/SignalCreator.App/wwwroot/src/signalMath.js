export const FREQ_MIN_HZ = 1;
export const FREQ_MAX_HZ = 12_500_000;
export const FREQ_STEPS = [1, 10, 100, 1_000, 10_000, 100_000, 1_000_000];
export const STEP_LABELS = ['+1 Hz', '+10 Hz', '+100 Hz', '+1 kHz', '+10 kHz', '+100 kHz', '+1 MHz'];
export const WAVE_NAMES = ['SINE', 'TRIANGLE', 'SQUARE'];
export const WAVE_SHORT = ['SIN', 'TRI', 'SQR'];

export function clampChannel(ch) {
  const freqHz = Math.min(FREQ_MAX_HZ, Math.max(FREQ_MIN_HZ, Math.round(Number(ch.freqHz) || FREQ_MIN_HZ)));
  const phaseDeg = Math.min(359, Math.max(0, Math.round(Number(ch.phaseDeg) || 0)));
  const wave = [0, 1, 2].includes(Number(ch.wave)) ? Number(ch.wave) : 0;
  const gainPct = Math.min(100, Math.max(0, Math.round(Number(ch.gainPct) || 0)));
  return {
    freqHz,
    phaseDeg,
    wave,
    gainPct,
    enabled: Boolean(ch.enabled),
  };
}

export function formatFreqParts(freqHz) {
  const clamped = Math.min(FREQ_MAX_HZ, Math.max(FREQ_MIN_HZ, Math.round(freqHz)));
  const digits = String(clamped).padStart(8, '0');
  let human;
  if (clamped >= 1_000_000) {
    human = `${(clamped / 1_000_000).toFixed(3)} MHz`;
  } else if (clamped >= 1_000) {
    human = `${(clamped / 1_000).toFixed(3)} kHz`;
  } else {
    human = `${clamped} Hz`;
  }
  return { digits, human, value: clamped };
}

export function parseFreqInput(raw) {
  if (typeof raw !== 'string' && typeof raw !== 'number') {
    return null;
  }
  const text = String(raw).trim().toLowerCase().replace(/[,_\s]+/g, '');
  if (!text) {
    return null;
  }

  const match = text.match(/^([+-]?\d+(?:\.\d+)?)(mhz|khz|hz|m|k)?$/);
  if (!match) {
    return null;
  }

  const num = Number.parseFloat(match[1]);
  if (!Number.isFinite(num)) {
    return null;
  }

  const unit = match[2] || 'hz';
  const mult = unit === 'm' || unit === 'mhz'
    ? 1_000_000
    : unit === 'k' || unit === 'khz'
      ? 1_000
      : 1;

  return Math.min(FREQ_MAX_HZ, Math.max(FREQ_MIN_HZ, Math.round(num * mult)));
}

/**
 * Evaluates normalized waveform value in [-1, +1] at cycle phase t in [0, 1).
 */
export function sampleWaveform(wave, t) {
  const u = ((t % 1) + 1) % 1;
  if (wave === 2) {
    return u < 0.5 ? 1 : -1;
  }
  if (wave === 1) {
    if (u < 0.25) return u * 4;
    if (u < 0.75) return 2 - u * 4;
    return u * 4 - 4;
  }
  return Math.sin(u * Math.PI * 2);
}

export function computeCyclesForScope(freqHz) {
  const f = Math.max(1, Number(freqHz) || 1);
  return 1.2 + Math.log10(f) * 0.85;
}
