import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import {
  FREQ_MIN_HZ,
  FREQ_MAX_HZ,
  clampChannel,
  formatFreqParts,
  parseFreqInput,
  sampleWaveform,
  computeCyclesForScope,
} from '../../src/SignalCreator.App/wwwroot/src/signalMath.js';

describe('signalMath', () => {
  it('formats frequencies into grouped 8-digit parts with leading ghost count', () => {
    const f1k = formatFreqParts(1_000);
    assert.equal(f1k.digits, '00001000');
    assert.equal(f1k.human, '1.000 kHz');

    const f12m = formatFreqParts(12_500_000);
    assert.equal(f12m.digits, '12500000');
    assert.equal(f12m.human, '12.500 MHz');
  });

  it('parses human frequency expressions with Hz, kHz, MHz suffixes and clamps', () => {
    assert.equal(parseFreqInput('250k'), 250_000);
    assert.equal(parseFreqInput('1.5 MHz'), 1_500_000);
    assert.equal(parseFreqInput('0'), FREQ_MIN_HZ);
    assert.equal(parseFreqInput('99M'), FREQ_MAX_HZ);
    assert.equal(parseFreqInput('not-a-number'), null);
  });

  it('samples sine, triangle, and square waveforms accurately at key phases', () => {
    assert.ok(Math.abs(sampleWaveform(0, 0) - 0) < 1e-6);
    assert.ok(Math.abs(sampleWaveform(0, 0.25) - 1) < 1e-6);
    assert.ok(Math.abs(sampleWaveform(1, 0.25) - 1) < 1e-6);
    assert.ok(Math.abs(sampleWaveform(1, 0.75) - -1) < 1e-6);
    assert.equal(sampleWaveform(2, 0.1), 1);
    assert.equal(sampleWaveform(2, 0.6), -1);
  });

  it('clamps out-of-range channel fields and preserves monotonic scope cycles', () => {
    const clamped = clampChannel({ freqHz: 50_000_000, phaseDeg: 400, wave: 9, gainPct: 120, enabled: true });
    assert.equal(clamped.freqHz, FREQ_MAX_HZ);
    assert.equal(clamped.phaseDeg, 359);
    assert.equal(clamped.wave, 0);
    assert.equal(clamped.gainPct, 100);

    assert.ok(computeCyclesForScope(1_000_000) > computeCyclesForScope(1_000));
    assert.ok(computeCyclesForScope(1_000) > computeCyclesForScope(1));
  });
});
