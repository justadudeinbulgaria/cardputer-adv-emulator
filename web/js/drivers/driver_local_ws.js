import { EmulatorDriver } from "./driver_base.js";

export class LocalWsDriver extends EmulatorDriver {
  async start() {
    this.onStatus({ driver: "local-ws", state: "unavailable", detail: "Local daemon not connected" });
  }
}
