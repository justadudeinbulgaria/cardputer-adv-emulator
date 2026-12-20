#ifndef CARDPUTER_GMODULE_WASM_SHIM_H
#define CARDPUTER_GMODULE_WASM_SHIM_H

#include <glib.h>

G_BEGIN_DECLS

#define G_MODULE_EXPORT
#define G_MODULE_IMPORT extern

typedef struct _GModule GModule;

typedef enum {
    G_MODULE_BIND_LAZY  = 1 << 0,
    G_MODULE_BIND_LOCAL = 1 << 1,
    G_MODULE_BIND_MASK  = 0x03
} GModuleFlags;

static inline gboolean g_module_supported(void) { return FALSE; }
static inline GModule *g_module_open(const gchar *file_name, GModuleFlags flags) {
    (void)file_name;
    (void)flags;
    return NULL;
}
static inline gboolean g_module_close(GModule *module) {
    (void)module;
    return FALSE;
}
static inline gboolean g_module_symbol(GModule *module, const gchar *symbol_name, gpointer *symbol) {
    (void)module;
    (void)symbol_name;
    if (symbol) *symbol = NULL;
    return FALSE;
}
static inline const gchar *g_module_error(void) { return "gmodule disabled in static WASM build"; }

G_END_DECLS

#endif /* CARDPUTER_GMODULE_WASM_SHIM_H */
