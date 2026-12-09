/**
 * WebView2 <-> .NET HostBridgeDispatcher RPC & event client.
 */
export class HostBridgeClient extends EventTarget {
  #pending = new Map();
  #nextId = 1;

  constructor() {
    super();
    if (window.chrome?.webview) {
      window.chrome.webview.addEventListener('message', (ev) => {
        this.#handleMessage(ev.data);
      });
    }
  }

  get isHostedInWebView() {
    return Boolean(window.chrome?.webview);
  }

  request(type, payload = undefined) {
    if (!this.isHostedInWebView) {
      return Promise.reject(new Error('Not running inside .NET WebView2 host.'));
    }

    const id = String(this.#nextId++);
    return new Promise((resolve, reject) => {
      const timer = window.setTimeout(() => {
        this.#pending.delete(id);
        reject(new Error(`Host bridge timeout on '${type}'.`));
      }, 5000);

      this.#pending.set(id, { resolve, reject, timer });
      window.chrome.webview.postMessage({ id, type, payload });
    });
  }

  #handleMessage(msg) {
    if (!msg || typeof msg !== 'object') {
      return;
    }

    if (typeof msg.id === 'string' && msg.id.length > 0 && this.#pending.has(msg.id)) {
      const entry = this.#pending.get(msg.id);
      this.#pending.delete(msg.id);
      window.clearTimeout(entry.timer);

      if (msg.ok) {
        entry.resolve(msg.data);
      } else {
        entry.reject(new Error(msg.error || 'Unknown host error.'));
      }
      return;
    }

    if (typeof msg.event === 'string') {
      this.dispatchEvent(new CustomEvent(msg.event, { detail: msg.payload }));
    }
  }
}
