import { HostBridgeClient } from './bridge.js';
import { ScopeRenderer } from './scopeRenderer.js';
import {
  FREQ_STEPS,
  STEP_LABELS,
  WAVE_NAMES,
  clampChannel,
  formatFreqParts,
  parseFreqInput,
} from './signalMath.js';

const CHANNEL_MASK_WAVE = 1 << 0;
const CHANNEL_MASK_FREQ = 1 << 1;
const CHANNEL_MASK_PHASE = 1 << 2;
const CHANNEL_MASK_GAIN = 1 << 3;
const CHANNEL_MASK_ENABLED = 1 << 4;

const bridge = new HostBridgeClient();
const scope = new ScopeRenderer(document.getElementById('scope-canvas'));

const state = {
  devices: [],
  isConnected: false,
  isVirtual: false,
  activeDeviceId: null,
  deviceInfo: null,
  lastRttMs: 0,
  stats: { txFrames: 0, rxFrames: 0, crcErrors: 0, droppedBytes: 0 },
  device: null,
  presets: [],
  packetLogs: [],
  sweepRunning: false,
  activeStepIdx: 3,
};

const el = {
  portSelect: document.getElementById('port-select'),
  btnRefreshPorts: document.getElementById('btn-refresh-ports'),
  btnConnect: document.getElementById('btn-connect'),
  btnPing: document.getElementById('btn-ping'),
  connBadge: document.getElementById('conn-badge'),
  btnSimKnob: document.getElementById('btn-sim-knob'),
  btnAllOn: document.getElementById('btn-all-on'),
  btnAllOff: document.getElementById('btn-all-off'),
  btnResetDefaults: document.getElementById('btn-reset-defaults'),
  btnScopeAnim: document.getElementById('btn-scope-anim'),
  scopeTelemetry: document.getElementById('scope-telemetry'),
  channelGrid: document.getElementById('channel-grid'),
  presetList: document.getElementById('preset-list'),
  btnOpenSavePreset: document.getElementById('btn-open-save-preset'),
  presetDialog: document.getElementById('preset-dialog'),
  presetForm: document.getElementById('preset-form'),
  presetNameInput: document.getElementById('preset-name-input'),
  presetDescInput: document.getElementById('preset-desc-input'),
  btnCancelPreset: document.getElementById('btn-cancel-preset'),
  btnStartSweep: document.getElementById('btn-start-sweep'),
  btnStopSweep: document.getElementById('btn-stop-sweep'),
  sweepProgress: document.getElementById('sweep-progress'),
  sweepStatusText: document.getElementById('sweep-status-text'),
  protoStats: document.getElementById('proto-stats'),
  packetList: document.getElementById('packet-list'),
  btnClearLogs: document.getElementById('btn-clear-logs'),
  liveStatus: document.getElementById('live-status'),
  errorBanner: document.getElementById('error-banner'),
  deviceMeta: document.getElementById('device-meta'),
};

function announce(message) {
  el.liveStatus.textContent = message;
}

function showError(err) {
  const msg = err instanceof Error ? err.message : String(err || '');
  if (!msg) {
    el.errorBanner.hidden = true;
    el.errorBanner.textContent = '';
    return;
  }
  el.errorBanner.textContent = msg;
  el.errorBanner.hidden = false;
}

function clearError() {
  showError('');
}

function renderDevices() {
  const prev = el.portSelect.value;
  el.portSelect.innerHTML = '';
  for (const d of state.devices) {
    const opt = document.createElement('option');
    opt.value = d.deviceId;
    opt.textContent = d.displayName;
    el.portSelect.appendChild(opt);
  }
  if (state.activeDeviceId) {
    el.portSelect.value = state.activeDeviceId;
  } else if (prev && state.devices.some((d) => d.deviceId === prev)) {
    el.portSelect.value = prev;
  }
}

function renderConnectionUi() {
  const connected = state.isConnected;
  el.btnConnect.textContent = connected ? '断开连接' : '连接设备';
  el.btnConnect.classList.toggle('btn-primary', !connected);
  el.btnConnect.classList.toggle('btn-danger', connected);

  el.portSelect.disabled = connected;
  el.btnRefreshPorts.disabled = connected;
  el.btnPing.disabled = !connected;
  el.btnAllOn.disabled = !connected;
  el.btnAllOff.disabled = !connected;
  el.btnResetDefaults.disabled = !connected;
  el.btnOpenSavePreset.disabled = !connected;
  el.btnStartSweep.disabled = !connected || state.sweepRunning;
  el.btnStopSweep.disabled = !connected || !state.sweepRunning;
  el.btnSimKnob.hidden = !(connected && state.isVirtual);

  el.connBadge.classList.toggle('is-online', connected && !state.isVirtual);
  el.connBadge.classList.toggle('is-sim', connected && state.isVirtual);
  const badgeText = connected ? (state.isVirtual ? 'VIRTUAL SIM' : 'BLE GATT LINK') : 'OFFLINE';
  el.connBadge.querySelector('span:last-child').textContent = badgeText;

  const model = state.deviceInfo?.model || '—';
  const rtt = connected ? `${state.lastRttMs.toFixed(1)} ms` : '—';
  el.deviceMeta.textContent = `MODEL: ${model} · RTT: ${rtt}`;
  el.protoStats.textContent = `TX ${state.stats.txFrames} · RX ${state.stats.rxFrames} · CRC ERR ${state.stats.crcErrors}`;
}

function waveSvg(wave) {
  if (wave === 1) {
    return '<svg aria-hidden="true" width="16" height="12" viewBox="0 0 16 12" fill="none" stroke="currentColor" stroke-width="1.6"><path d="M1 9 L5 2 L11 10 L15 3"/></svg>';
  }
  if (wave === 2) {
    return '<svg aria-hidden="true" width="16" height="12" viewBox="0 0 16 12" fill="none" stroke="currentColor" stroke-width="1.6"><path d="M1 9 V2 H8 V10 H15 V3"/></svg>';
  }
  return '<svg aria-hidden="true" width="16" height="12" viewBox="0 0 16 12" fill="none" stroke="currentColor" stroke-width="1.6"><path d="M1 6 Q4.5 0 8 6 T15 6"/></svg>';
}

function renderChannelCards() {
  const dev = state.device;
  const chList = dev ? [dev.ch1, dev.ch2] : [
    { freqHz: 1000, phaseDeg: 0, wave: 0, gainPct: 60, enabled: true },
    { freqHz: 10000, phaseDeg: 0, wave: 1, gainPct: 60, enabled: true },
  ];
  const activeCh = dev?.activeChannel ?? 0;
  const stepIdx = dev?.freqStepIdx ?? state.activeStepIdx;
  const disabled = !state.isConnected;

  // Compute scope telemetry summary
  const dPhase = Math.abs(ch2PhaseDiff(chList[0].phaseDeg, chList[1].phaseDeg));
  const ratio = (chList[1].freqHz / Math.max(1, chList[0].freqHz)).toFixed(2);
  el.scopeTelemetry.innerHTML = `<span>Δφ = ${dPhase}°</span><span>·</span><span>f₂/f₁ = ${ratio}×</span>`;

  scope.setState(state.device);

  // Preserve active slider or text input focus during live interaction
  const active = document.activeElement;
  if (active && el.channelGrid.contains(active) && active.matches('input[type="range"], input[data-role="freq-input"]')) {
    return;
  }

  el.channelGrid.innerHTML = chList.map((ch, idx) => {
    const f = formatFreqParts(ch.freqHz);
    const digits = f.digits.split('');
    const firstNonZero = digits.findIndex((d) => d !== '0');
    const stepPower = stepIdx; // 0 => units digit (index 7), 6 => millions digit (index 1)
    const targetDigitIndex = 7 - stepPower;

    const digitHtml = digits.map((d, dIdx) => {
      const isGhost = firstNonZero === -1 ? dIdx < 7 : dIdx < firstNonZero;
      const isCursor = dIdx === targetDigitIndex;
      const sep = (dIdx === 2 || dIdx === 5) ? '<span class="freq-sep">,</span>' : '';
      const cls = `freq-digit${isGhost ? ' is-ghost' : ''}${isCursor ? ' is-step-cursor' : ''}`;
      const power = 7 - dIdx;
      return `<button type="button" class="${cls}" data-action="select-step" data-ch="${idx}" data-step="${Math.min(6, power)}" ${disabled ? 'disabled' : ''}>${d}</button>${sep}`;
    }).join('');

    const stepChips = STEP_LABELS.map((lbl, sIdx) =>
      `<button type="button" class="chip-btn${sIdx === stepIdx ? ' is-active' : ''}" data-action="select-step" data-ch="${idx}" data-step="${sIdx}" ${disabled ? 'disabled' : ''}>${lbl}</button>`
    ).join('');

    const waveBtns = WAVE_NAMES.map((name, wIdx) =>
      `<button type="button" class="wave-btn" data-action="set-wave" data-ch="${idx}" data-wave="${wIdx}" aria-pressed="${ch.wave === wIdx}" ${disabled ? 'disabled' : ''}>${waveSvg(wIdx)}<span>${name}</span></button>`
    ).join('');

    const quickFreqs = [
      ['1k', 1_000],
      ['10k', 10_000],
      ['100k', 100_000],
      ['1M', 1_000_000],
      ['10M', 10_000_000],
    ].map(([lbl, hz]) =>
      `<button type="button" class="chip-btn" data-action="quick-freq" data-ch="${idx}" data-hz="${hz}" ${disabled ? 'disabled' : ''}>${lbl}</button>`
    ).join('');

    const phaseChips = [0, 90, 180, 270].map((deg) =>
      `<button type="button" class="chip-btn${ch.phaseDeg === deg ? ' is-active' : ''}" data-action="quick-phase" data-ch="${idx}" data-deg="${deg}" ${disabled ? 'disabled' : ''}>${deg}°</button>`
    ).join('');

    return `
      <article class="channel-card${activeCh === idx ? ' is-active' : ''}" data-ch="${idx}">
        <div class="ch-header">
          <button type="button" class="ch-title-btn" data-action="focus-ch" data-ch="${idx}" ${disabled ? 'disabled' : ''}>
            <span class="ch-badge">CH${idx + 1}</span>
            <span class="ch-human-freq">${f.human}</span>
          </button>
          <button type="button" class="output-toggle" data-action="toggle-out" data-ch="${idx}" aria-pressed="${ch.enabled}" ${disabled ? 'disabled' : ''}>
            ${ch.enabled ? 'OUTPUT ON' : 'MUTED'}
          </button>
        </div>

        <div class="wave-selector" role="group" aria-label="CH${idx + 1} 波形选择">
          ${waveBtns}
        </div>

        <div class="freq-panel">
          <div class="freq-readout-row">
            <div class="freq-digits" data-action="wheel-freq" data-ch="${idx}" title="滚轮可按当前步进调频">
              ${digitHtml}
            </div>
            <span class="freq-unit">Hz</span>
          </div>
          <div class="freq-input-row">
            <label for="freq-input-${idx}" class="mono" style="font-size:11px;color:var(--text-dim);white-space:nowrap;">直输</label>
            <input id="freq-input-${idx}" class="text-input" type="text" value="${ch.freqHz}" data-ch="${idx}" data-role="freq-input" placeholder="如 250k / 1.5M" ${disabled ? 'disabled' : ''}>
            <button type="button" class="btn" data-action="apply-freq" data-ch="${idx}" ${disabled ? 'disabled' : ''}>应用</button>
          </div>
          <div class="quick-chips">${quickFreqs}</div>
          <div class="quick-chips">${stepChips}</div>
        </div>

        <div class="slider-grid">
          <div class="control-box">
            <div class="control-head">
              <label for="gain-range-${idx}">AD603 增益</label>
              <span class="control-val">${ch.gainPct}%</span>
            </div>
            <input id="gain-range-${idx}" type="range" min="0" max="100" value="${ch.gainPct}" data-ch="${idx}" data-role="gain-range" ${disabled ? 'disabled' : ''}>
          </div>

          <div class="control-box">
            <div class="control-head">
              <label for="phase-range-${idx}">相位偏移</label>
              <span class="control-val">${ch.phaseDeg}°</span>
            </div>
            <input id="phase-range-${idx}" type="range" min="0" max="359" value="${ch.phaseDeg}" data-ch="${idx}" data-role="phase-range" ${disabled ? 'disabled' : ''}>
            <div class="quick-chips">${phaseChips}</div>
          </div>
        </div>
      </article>
    `;
  }).join('');

  scope.setState(state.device);
}

function ch2PhaseDiff(a, b) {
  let diff = (b - a) % 360;
  if (diff > 180) diff -= 360;
  if (diff < -180) diff += 360;
  return diff;
}

function renderPresets() {
  el.presetList.innerHTML = state.presets.map((p) => {
    const c1 = formatFreqParts(p.ch1.freqHz).human;
    const c2 = formatFreqParts(p.ch2.freqHz).human;
    return `
      <li class="preset-item">
        <div class="preset-top">
          <span class="preset-name">${escapeHtml(p.name)}</span>
          <div class="preset-actions">
            <button type="button" class="btn btn-primary" style="min-block-size:26px;padding:0 10px;" data-action="apply-preset" data-id="${escapeHtml(p.id)}" ${!state.isConnected ? 'disabled' : ''}>应用</button>
            <button type="button" class="btn btn-danger" style="min-block-size:26px;padding:0 8px;" data-action="delete-preset" data-id="${escapeHtml(p.id)}">删</button>
          </div>
        </div>
        <div class="preset-meta">CH1 ${WAVE_NAMES[p.ch1.wave]} ${c1} · CH2 ${WAVE_NAMES[p.ch2.wave]} ${c2}</div>
        ${p.description ? `<div style="font-size:11px;color:var(--text-secondary);">${escapeHtml(p.description)}</div>` : ''}
      </li>
    `;
  }).join('');
}

function renderPacketLogs() {
  el.packetList.innerHTML = state.packetLogs.slice(0, 40).map((entry) => {
    const dirCls = entry.direction === 'TX' ? 'dir-tx' : entry.direction === 'EVT' ? 'dir-evt' : 'dir-rx';
    const time = new Date(entry.timestamp).toLocaleTimeString('zh-CN', { hour12: false });
    return `
      <div class="packet-row">
        <div class="packet-row-head">
          <span class="${dirCls}">${entry.direction} #${entry.sequence} ${escapeHtml(String(entry.command))}</span>
          <span style="color:var(--text-dim);">${time}</span>
        </div>
        <div>${escapeHtml(entry.summary)}</div>
        <div class="packet-hex">${escapeHtml(entry.hexFrame)}</div>
      </div>
    `;
  }).join('');
}

function escapeHtml(str) {
  return String(str).replace(/[&<>"']/g, (c) => (
    { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]
  ));
}

async function sendChannelPatch(chIdx, mask, patch) {
  if (!state.isConnected || !state.device) return;
  const current = chIdx === 0 ? state.device.ch1 : state.device.ch2;
  const next = clampChannel({ ...current, ...patch });
  clearError();
  try {
    const updated = await bridge.request('setChannel', { channel: chIdx, mask, state: next });
    state.device = updated;
    renderChannelCards();
  } catch (err) {
    showError(err);
  }
}

async function syncActiveUi(patch) {
  if (!state.isConnected || !state.device) return;
  const payload = {
    activeChannel: patch.activeChannel ?? state.device.activeChannel,
    activeParam: patch.activeParam ?? state.device.activeParam,
    freqStepIdx: patch.freqStepIdx ?? state.device.freqStepIdx,
  };
  state.activeStepIdx = payload.freqStepIdx;
  try {
    const updated = await bridge.request('setActiveUi', payload);
    state.device = updated;
    renderChannelCards();
  } catch (err) {
    showError(err);
  }
}

function wireEvents() {
  el.btnRefreshPorts.addEventListener('click', async () => {
    clearError();
    el.btnRefreshPorts.disabled = true;
    announce('正在扫描附近蓝牙 BLE 设备...');
    try {
      state.devices = await bridge.request('scanDevices');
      renderDevices();
      const bleCount = state.devices.filter((d) => !d.isVirtual).length;
      announce(`扫描完成，发现 ${bleCount} 台蓝牙 BLE 设备`);
    } catch (err) {
      showError(err);
    } finally {
      el.btnRefreshPorts.disabled = state.isConnected;
    }
  });

  el.btnConnect.addEventListener('click', async () => {
    clearError();
    try {
      if (state.isConnected) {
        await bridge.request('disconnect');
        state.isConnected = false;
        state.isVirtual = false;
        state.activeDeviceId = null;
        state.deviceInfo = null;
        state.sweepRunning = false;
        announce('已断开蓝牙连接');
      } else {
        const deviceId = el.portSelect.value;
        if (!deviceId) return;
        el.btnConnect.disabled = true;
        announce('正在建立 BLE GATT 连接并握手...');
        try {
          const res = await bridge.request('connect', { deviceId });
          state.isConnected = res.isConnected;
          state.isVirtual = res.isVirtual;
          state.activeDeviceId = res.activeDeviceId;
          state.deviceInfo = res.deviceInfo;
          state.device = res.state;
          state.lastRttMs = res.lastRttMs || 0;
          state.stats = res.stats || state.stats;
          announce(`已连接到 ${deviceId}`);
        } finally {
          el.btnConnect.disabled = false;
        }
      }
      renderConnectionUi();
      renderChannelCards();
      renderPresets();
    } catch (err) {
      showError(err);
    }
  });

  el.btnPing.addEventListener('click', async () => {
    clearError();
    try {
      const res = await bridge.request('ping');
      state.lastRttMs = res.lastRttMs;
      state.stats = res.stats;
      renderConnectionUi();
      announce(`Ping 响应正常：RTT ${res.lastRttMs.toFixed(1)} ms，设备运行时间 ${(res.uptimeMs / 1000).toFixed(1)} s`);
    } catch (err) {
      showError(err);
    }
  });

  el.btnSimKnob.addEventListener('click', async () => {
    try {
      await bridge.request('simulateKnob', { deltaSteps: 1 });
      announce('已触发虚拟板载旋钮步进，收到设备推送事件');
    } catch (err) {
      showError(err);
    }
  });

  el.btnAllOn.addEventListener('click', async () => {
    try {
      state.device = await bridge.request('setOutputAll', { ch1Enabled: true, ch2Enabled: true });
      renderChannelCards();
      announce('双通道输出已全部开启');
    } catch (err) {
      showError(err);
    }
  });

  el.btnAllOff.addEventListener('click', async () => {
    try {
      state.device = await bridge.request('setOutputAll', { ch1Enabled: false, ch2Enabled: false });
      renderChannelCards();
      announce('双通道输出已全部静音');
    } catch (err) {
      showError(err);
    }
  });

  el.btnResetDefaults.addEventListener('click', async () => {
    try {
      state.device = await bridge.request('resetDefaults');
      renderChannelCards();
      announce('已恢复出厂默认安全参数');
    } catch (err) {
      showError(err);
    }
  });

  // Scope controls
  document.querySelectorAll('[data-scope-mode]').forEach((btn) => {
    btn.addEventListener('click', () => {
      const mode = btn.dataset.scopeMode;
      document.querySelectorAll('[data-scope-mode]').forEach((b) =>
        b.setAttribute('aria-pressed', String(b === btn))
      );
      scope.setOptions({ viewMode: mode });
    });
  });

  el.btnScopeAnim.addEventListener('click', () => {
    const next = el.btnScopeAnim.getAttribute('aria-pressed') !== 'true';
    el.btnScopeAnim.setAttribute('aria-pressed', String(next));
    scope.setOptions({ animated: next });
  });

  // Channel Grid event delegation
  el.channelGrid.addEventListener('click', async (ev) => {
    const target = ev.target.closest('[data-action]');
    if (!target || !state.isConnected) return;

    const action = target.dataset.action;
    const ch = Number(target.dataset.ch);

    if (action === 'focus-ch') {
      await syncActiveUi({ activeChannel: ch });
    } else if (action === 'toggle-out') {
      const cur = ch === 0 ? state.device.ch1 : state.device.ch2;
      await sendChannelPatch(ch, CHANNEL_MASK_ENABLED, { enabled: !cur.enabled });
    } else if (action === 'set-wave') {
      const wave = Number(target.dataset.wave);
      await sendChannelPatch(ch, CHANNEL_MASK_WAVE, { wave });
    } else if (action === 'select-step') {
      const step = Number(target.dataset.step);
      await syncActiveUi({ activeChannel: ch, freqStepIdx: step });
    } else if (action === 'quick-freq') {
      const freqHz = Number(target.dataset.hz);
      await sendChannelPatch(ch, CHANNEL_MASK_FREQ, { freqHz });
    } else if (action === 'quick-phase') {
      const phaseDeg = Number(target.dataset.deg);
      await sendChannelPatch(ch, CHANNEL_MASK_PHASE, { phaseDeg });
    } else if (action === 'apply-freq') {
      const input = document.getElementById(`freq-input-${ch}`);
      const parsed = parseFreqInput(input.value);
      if (parsed === null) {
        showError(`无效频率格式: "${input.value}"，支持 1000 / 250k / 1.5MHz`);
        return;
      }
      await sendChannelPatch(ch, CHANNEL_MASK_FREQ, { freqHz: parsed });
    }
  });

  el.channelGrid.addEventListener('keydown', async (ev) => {
    if (ev.key === 'Enter' && ev.target.matches('[data-role="freq-input"]')) {
      const ch = Number(ev.target.dataset.ch);
      const parsed = parseFreqInput(ev.target.value);
      if (parsed === null) {
        showError(`无效频率格式: "${ev.target.value}"`);
        return;
      }
      await sendChannelPatch(ch, CHANNEL_MASK_FREQ, { freqHz: parsed });
    }
  });

  el.channelGrid.addEventListener('wheel', async (ev) => {
    const wrap = ev.target.closest('[data-action="wheel-freq"]');
    if (!wrap || !state.isConnected || !state.device) return;
    ev.preventDefault();
    const ch = Number(wrap.dataset.ch);
    const cur = ch === 0 ? state.device.ch1 : state.device.ch2;
    const step = FREQ_STEPS[state.device.freqStepIdx ?? state.activeStepIdx] || 1000;
    const dir = ev.deltaY < 0 ? 1 : -1;
    await sendChannelPatch(ch, CHANNEL_MASK_FREQ, { freqHz: cur.freqHz + dir * step });
  }, { passive: false });

  // Live debounced range sliders
  let sliderTimer = 0;
  el.channelGrid.addEventListener('input', (ev) => {
    if (!state.isConnected || !state.device) return;
    const target = ev.target;
    if (!target.matches('[data-role="gain-range"], [data-role="phase-range"]')) return;

    const ch = Number(target.dataset.ch);
    const isGain = target.dataset.role === 'gain-range';
    const val = Number(target.value);
    const cur = ch === 0 ? state.device.ch1 : state.device.ch2;

    if (isGain) cur.gainPct = val;
    else cur.phaseDeg = val;

    const valSpan = target.closest('.control-box').querySelector('.control-val');
    valSpan.textContent = isGain ? `${val}%` : `${val}°`;
    scope.setState(state.device);

    window.clearTimeout(sliderTimer);
    sliderTimer = window.setTimeout(() => {
      sendChannelPatch(
        ch,
        isGain ? CHANNEL_MASK_GAIN : CHANNEL_MASK_PHASE,
        isGain ? { gainPct: val } : { phaseDeg: val }
      );
    }, 35);
  });

  el.channelGrid.addEventListener('change', (ev) => {
    if (ev.target.matches('input[type="range"]')) {
      ev.target.blur();
      renderChannelCards();
    }
  });

  // Utility Dock ARIA Tabs
  const tabs = Array.from(document.querySelectorAll('[role="tab"]'));
  function activateTab(tab) {
    for (const t of tabs) {
      const selected = t === tab;
      t.setAttribute('aria-selected', String(selected));
      document.getElementById(t.getAttribute('aria-controls')).hidden = !selected;
    }
  }
  tabs.forEach((tab, i) => {
    tab.addEventListener('click', () => activateTab(tab));
    tab.addEventListener('keydown', (ev) => {
      if (ev.key === 'ArrowRight') {
        const next = tabs[(i + 1) % tabs.length];
        next.focus();
        activateTab(next);
      } else if (ev.key === 'ArrowLeft') {
        const prev = tabs[(i - 1 + tabs.length) % tabs.length];
        prev.focus();
        activateTab(prev);
      }
    });
  });

  // Presets & Modal Dialog
  el.btnOpenSavePreset.addEventListener('click', () => {
    el.presetNameInput.value = '';
    el.presetDescInput.value = '';
    el.presetDialog.showModal();
  });

  el.btnCancelPreset.addEventListener('click', () => {
    el.presetDialog.close();
  });

  el.presetForm.addEventListener('submit', async () => {
    if (!state.device) return;
    try {
      state.presets = await bridge.request('savePreset', {
        name: el.presetNameInput.value.trim(),
        description: el.presetDescInput.value.trim(),
        ch1: state.device.ch1,
        ch2: state.device.ch2,
      });
      renderPresets();
      announce('预设已保存到本机');
    } catch (err) {
      showError(err);
    }
  });

  el.presetList.addEventListener('click', async (ev) => {
    const btn = ev.target.closest('[data-action]');
    if (!btn) return;
    const id = btn.dataset.id;
    if (btn.dataset.action === 'apply-preset') {
      const preset = state.presets.find((p) => p.id === id);
      if (!preset) return;
      try {
        state.device = await bridge.request('applySnapshot', { ch1: preset.ch1, ch2: preset.ch2 });
        renderChannelCards();
        announce(`已应用预设：${preset.name}`);
      } catch (err) {
        showError(err);
      }
    } else if (btn.dataset.action === 'delete-preset') {
      try {
        state.presets = await bridge.request('deletePreset', { id });
        renderPresets();
      } catch (err) {
        showError(err);
      }
    }
  });

  // Sweep controls
  el.btnStartSweep.addEventListener('click', async () => {
    clearError();
    const startFreqHz = parseFreqInput(document.getElementById('sweep-start').value);
    const endFreqHz = parseFreqInput(document.getElementById('sweep-end').value);
    if (startFreqHz === null || endFreqHz === null) {
      showError('扫频起止频率格式无效');
      return;
    }

    try {
      await bridge.request('startSweep', {
        channel: Number(document.getElementById('sweep-channel').value),
        startFreqHz,
        endFreqHz,
        steps: Number(document.getElementById('sweep-steps').value),
        dwellMs: Number(document.getElementById('sweep-dwell').value),
        logarithmic: document.getElementById('sweep-log').checked,
        pingPong: document.getElementById('sweep-pingpong').checked,
        loop: document.getElementById('sweep-loop').checked,
      });
      state.sweepRunning = true;
      renderConnectionUi();
      announce('已启动自动扫频');
    } catch (err) {
      showError(err);
    }
  });

  el.btnStopSweep.addEventListener('click', async () => {
    try {
      await bridge.request('stopSweep');
      state.sweepRunning = false;
      renderConnectionUi();
      announce('已停止扫频');
    } catch (err) {
      showError(err);
    }
  });

  el.btnClearLogs.addEventListener('click', () => {
    state.packetLogs = [];
    renderPacketLogs();
  });

  // Host pushed events
  bridge.addEventListener('stateChanged', (ev) => {
    state.device = ev.detail.state;
    if (ev.detail.stats) state.stats = ev.detail.stats;
    renderConnectionUi();
    renderChannelCards();
  });

  bridge.addEventListener('connectionChanged', (ev) => {
    state.isConnected = ev.detail.isConnected;
    state.isVirtual = ev.detail.isVirtual;
    state.activeDeviceId = ev.detail.activeDeviceId;
    state.deviceInfo = ev.detail.deviceInfo;
    if (!state.isConnected) {
      state.sweepRunning = false;
    }
    renderConnectionUi();
    renderChannelCards();
    renderPresets();
  });

  bridge.addEventListener('packetLogged', (ev) => {
    state.packetLogs.unshift(ev.detail);
    if (state.packetLogs.length > 80) state.packetLogs.length = 80;
    renderPacketLogs();
  });

  bridge.addEventListener('sweepProgress', (ev) => {
    const p = ev.detail;
    state.sweepRunning = p.isRunning;
    if (p.isRunning) {
      const pct = Math.round((p.currentStep / Math.max(1, p.totalSteps)) * 100);
      el.sweepProgress.value = pct;
      el.sweepStatusText.textContent = `${p.currentStep}/${p.totalSteps} · ${formatFreqParts(p.currentFreqHz).human}`;
    } else {
      el.sweepProgress.value = 0;
      el.sweepStatusText.textContent = 'IDLE';
    }
    renderConnectionUi();
  });

  bridge.addEventListener('deviceError', (ev) => {
    showError(`设备异常事件: Code 0x${ev.detail.errorCode.toString(16)} (src=${ev.detail.source})`);
  });
}

async function bootstrap() {
  wireEvents();
  scope.start();

  if (!bridge.isHostedInWebView) {
    renderChannelCards();
    announce('预览模式（未接入 WebView2 宿主）');
    return;
  }

  try {
    const snap = await bridge.request('init');
    state.devices = snap.devices || [];
    state.isConnected = Boolean(snap.isConnected);
    state.isVirtual = Boolean(snap.isVirtual);
    state.activeDeviceId = snap.activeDeviceId;
    state.deviceInfo = snap.deviceInfo;
    state.device = snap.state;
    state.presets = snap.presets || [];
    state.stats = snap.stats || state.stats;
    state.sweepRunning = Boolean(snap.isSweepRunning);

    renderDevices();
    renderConnectionUi();
    renderChannelCards();
    renderPresets();
  } catch (err) {
    showError(err);
  }
}

bootstrap();
