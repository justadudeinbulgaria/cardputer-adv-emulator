import { EmulatorDriver } from "./driver_base.js";

export class WasmPreviewDriver extends EmulatorDriver {
  async start() {
    this.onStatus({ driver: "wasm-preview", state: "pending", detail: "brucemod.wasm not built yet" });
  }
}
