#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CARDPUTER_QEMU_BRIDGE_BASE  0x600DF000u
#define CARDPUTER_QEMU_BRIDGE_MAGIC 0x43504252u /* 'CPBR' */

/* Registers at 0x600DF000 */
#define CP_BRIDGE_REG_MAGIC          0x00u
#define CP_BRIDGE_REG_PROFILE        0x04u
#define CP_BRIDGE_REG_FREE_HEAP      0x08u
#define CP_BRIDGE_REG_MIN_FREE_HEAP  0x0Cu
#define CP_BRIDGE_REG_TEXT_CHAR      0x10u
#define CP_BRIDGE_REG_TEXT_CLEAR     0x14u
#define CP_BRIDGE_REG_RADIO_RX_STAT  0x20u
#define CP_BRIDGE_REG_RADIO_RX_BYTE  0x24u
#define CP_BRIDGE_REG_RADIO_RX_ACK   0x28u
#define CP_BRIDGE_REG_RADIO_TX_BEGIN 0x30u
#define CP_BRIDGE_REG_RADIO_TX_BYTE  0x34u
#define CP_BRIDGE_REG_RADIO_TX_SEND  0x38u
#define CP_BRIDGE_REG_RGB_LED_COLOR  0x40u
#define CP_BRIDGE_REG_IR_TX_CODE     0x44u

bool qemu_bridge_is_present(void);
void qemu_bridge_ensure_started(void);
void qemu_bridge_publish_heap(void);
void qemu_bridge_log_clear(void);
void qemu_bridge_log_text(const char *text, int32_t x, int32_t y, uint8_t size);
void qemu_bridge_emit_radio_tx(uint8_t kind, const uint8_t *payload, size_t len);
void qemu_bridge_pump_radio_rx(void);

#ifdef __cplusplus
}
#endif
