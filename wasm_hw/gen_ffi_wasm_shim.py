#!/usr/bin/env python3
"""Generate pure-C wasm32 Basic-C-ABI libffi dispatcher for QEMU TCG Interpreter (TCI).

Keeps every QEMU TCG helper call 100% on the native WebAssembly call_indirect stack
(zero WASM->JS->WASM crossings, zero BigInt boxing, and 100% Emscripten Asyncify & Fiber safe).
"""

from __future__ import annotations

import sys
from pathlib import Path


def generate_c() -> str:
    lines: list[str] = [
        '#include "ffi.h"',
        "#include <assert.h>",
        "#include <stdlib.h>",
        "#include <string.h>",
        "",
        "ffi_type ffi_type_void    = { 1, 1, FFI_TYPE_VOID,    NULL };",
        "ffi_type ffi_type_uint8   = { 1, 1, FFI_TYPE_UINT8,   NULL };",
        "ffi_type ffi_type_sint8   = { 1, 1, FFI_TYPE_SINT8,   NULL };",
        "ffi_type ffi_type_uint16  = { 2, 2, FFI_TYPE_UINT16,  NULL };",
        "ffi_type ffi_type_sint16  = { 2, 2, FFI_TYPE_SINT16,  NULL };",
        "ffi_type ffi_type_uint32  = { 4, 4, FFI_TYPE_UINT32,  NULL };",
        "ffi_type ffi_type_sint32  = { 4, 4, FFI_TYPE_SINT32,  NULL };",
        "ffi_type ffi_type_uint64  = { 8, 8, FFI_TYPE_UINT64,  NULL };",
        "ffi_type ffi_type_sint64  = { 8, 8, FFI_TYPE_SINT64,  NULL };",
        "ffi_type ffi_type_float   = { 4, 4, FFI_TYPE_FLOAT,   NULL };",
        "ffi_type ffi_type_double  = { 8, 8, FFI_TYPE_DOUBLE,  NULL };",
        "ffi_type ffi_type_pointer = { 4, 4, FFI_TYPE_POINTER, NULL };",
        "",
        "/* Key encoding: (ret_kind << 16) | (wasm_n << 12) | arg_is64_bitmask",
        " * ret_kind: 0 = void (or sret struct), 1 = i32, 2 = i64 */",
        "static uint32_t compute_sig_key(ffi_type *rtype, unsigned nargs, ffi_type **atypes) {",
        "    unsigned ret_kind = 0;",
        "    unsigned wasm_n = 0;",
        "    uint32_t mask = 0;",
        "    if (!rtype || rtype->type == FFI_TYPE_VOID) {",
        "        ret_kind = 0;",
        "    } else if (rtype->type == FFI_TYPE_STRUCT && rtype->size > 8) {",
        "        /* wasm32 Basic C ABI: >8B struct returned via hidden first i32 sret pointer */",
        "        ret_kind = 0;",
        "        wasm_n = 1;",
        "    } else if (rtype->size == 8) {",
        "        ret_kind = 2;",
        "    } else {",
        "        ret_kind = 1;",
        "    }",
        "    for (unsigned i = 0; i < nargs; ++i) {",
        "        ffi_type *t = atypes[i];",
        "        if (t->type != FFI_TYPE_STRUCT && t->size == 8) {",
        "            mask |= (1u << wasm_n);",
        "        }",
        "        wasm_n++;",
        "    }",
        "    return (ret_kind << 16) | (wasm_n << 12) | mask;",
        "}",
        "",
        "ffi_status ffi_prep_cif(ffi_cif *cif, ffi_abi abi, unsigned int nargs,",
        "                        ffi_type *rtype, ffi_type **atypes) {",
        "    if (!cif || !rtype) return FFI_BAD_TYPEDEF;",
        "    if (abi <= FFI_FIRST_ABI || abi >= FFI_LAST_ABI) return FFI_BAD_ABI;",
        "    if (nargs > 7) return FFI_BAD_TYPEDEF;",
        "    cif->abi = abi;",
        "    cif->nargs = nargs;",
        "    cif->arg_types = atypes;",
        "    cif->rtype = rtype;",
        "    cif->bytes = 0;",
        "    cif->flags = 0;",
        "    cif->wasm_sig_key = compute_sig_key(rtype, nargs, atypes);",
        "    return FFI_OK;",
        "}",
        "",
        "void ffi_call(ffi_cif *cif, void (*fn)(void), void *rvalue, void **avalue) {",
        "    uint64_t a[8] = {0};",
        "    uint64_t byval_copies[8][2];",
        "    unsigned w = 0;",
        "    if (cif->rtype && cif->rtype->type == FFI_TYPE_STRUCT && cif->rtype->size > 8) {",
        "        a[w++] = (uint32_t)(uintptr_t)rvalue;",
        "    }",
        "    for (unsigned i = 0; i < cif->nargs; ++i) {",
        "        ffi_type *t = cif->arg_types[i];",
        "        if (t->type == FFI_TYPE_STRUCT && t->size > 8) {",
        "            memcpy(byval_copies[i], avalue[i], 16);",
        "            a[w++] = (uint32_t)(uintptr_t)byval_copies[i];",
        "        } else if (t->size == 8) {",
        "            uint64_t v64 = 0;",
        "            memcpy(&v64, avalue[i], 8);",
        "            a[w++] = v64;",
        "        } else if (t->size == 4) {",
        "            uint32_t v32 = 0;",
        "            memcpy(&v32, avalue[i], 4);",
        "            a[w++] = v32;",
        "        } else if (t->size == 2) {",
        "            uint16_t v16 = 0;",
        "            memcpy(&v16, avalue[i], 2);",
        "            a[w++] = (t->type == FFI_TYPE_SINT16) ? (uint32_t)(int32_t)(int16_t)v16 : (uint32_t)v16;",
        "        } else {",
        "            uint8_t v8 = 0;",
        "            memcpy(&v8, avalue[i], 1);",
        "            a[w++] = (t->type == FFI_TYPE_SINT8) ? (uint32_t)(int32_t)(int8_t)v8 : (uint32_t)v8;",
        "        }",
        "    }",
        "    uint32_t r32 = 0;",
        "    uint64_t r64 = 0;",
        "    switch (cif->wasm_sig_key) {",
    ]

    ret_defs = [
        (0, "void", ""),
        (1, "uint32_t", "r32 = "),
        (2, "uint64_t", "r64 = "),
    ]

    for ret_kind, ret_c, ret_lhs in ret_defs:
        max_n = 8 if ret_kind == 0 else 7
        for n in range(0, max_n + 1):
            for mask in range(1 << n):
                key = (ret_kind << 16) | (n << 12) | mask
                if n == 0:
                    param_types = "void"
                    call_args = ""
                else:
                    pt = []
                    ca = []
                    for j in range(n):
                        if (mask >> j) & 1:
                            pt.append("uint64_t")
                            ca.append(f"a[{j}]")
                        else:
                            pt.append("uint32_t")
                            ca.append(f"(uint32_t)a[{j}]")
                    param_types = ", ".join(pt)
                    call_args = ", ".join(ca)
                lines.append(
                    f"    case 0x{key:05x}u: {ret_lhs}(({ret_c} (*)({param_types}))fn)({call_args}); break;"
                )

    lines.extend(
        [
            "    default:",
            "        abort();",
            "    }",
            "    if (rvalue) {",
            "        unsigned rk = cif->wasm_sig_key >> 16;",
            "        if (rk == 1) {",
            "            memcpy(rvalue, &r32, 4);",
            "        } else if (rk == 2) {",
            "            memcpy(rvalue, &r64, 8);",
            "        }",
            "    }",
            "}",
            "",
        ]
    )
    return "\n".join(lines)


if __name__ == "__main__":
    out_path = Path(sys.argv[1])
    out_path.write_text(generate_c(), encoding="utf-8")
