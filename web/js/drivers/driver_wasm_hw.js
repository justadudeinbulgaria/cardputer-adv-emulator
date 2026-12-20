import { EmulatorDriver } from "./driver_base.js";

export class WasmHwDriver extends EmulatorDriver {
  async start() {
    this.onStatus({ driver: "wasm-hw", state: "pending", detail: "qemu-xtensa.wasm not built yet" });
  }
}
