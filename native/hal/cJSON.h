#pragma once
#include <stdlib.h>
#include <string.h>
typedef struct cJSON {
    struct cJSON *next, *prev, *child;
    int type;
    char *valuestring;
    int valueint;
    double valuedouble;
    char *string;
} cJSON;
#define cJSON_Number (1 << 3)
#define cJSON_String (1 << 4)
#define cJSON_Array (1 << 5)
#define cJSON_Object (1 << 6)
static inline cJSON *cJSON_CreateObject(void) { return (cJSON*)calloc(1, sizeof(cJSON)); }
static inline cJSON *cJSON_CreateArray(void) { return (cJSON*)calloc(1, sizeof(cJSON)); }
static inline void cJSON_Delete(cJSON *c) { while (c) { cJSON *n = c->next; if (c->child) cJSON_Delete(c->child); free(c->valuestring); free(c->string); free(c); c = n; } }
static inline void cJSON_AddItemToObject(cJSON *obj, const char *s, cJSON *item) { if (!obj || !item) return; item->string = strdup(s ? s : ""); item->next = obj->child; obj->child = item; }
static inline void cJSON_AddItemToArray(cJSON *arr, cJSON *item) { if (!arr || !item) return; item->next = arr->child; arr->child = item; }
static inline cJSON *cJSON_AddStringToObject(cJSON *obj, const char *n, const char *s) { cJSON *i = cJSON_CreateObject(); i->type = cJSON_String; i->valuestring = strdup(s ? s : ""); cJSON_AddItemToObject(obj, n, i); return i; }
static inline cJSON *cJSON_AddNumberToObject(cJSON *obj, const char *n, double num) { cJSON *i = cJSON_CreateObject(); i->type = cJSON_Number; i->valuedouble = num; i->valueint = (int)num; cJSON_AddItemToObject(obj, n, i); return i; }
static inline char *cJSON_PrintUnformatted(const cJSON *item) { (void)item; return strdup("{}"); }
static inline char *cJSON_Print(const cJSON *item) { return cJSON_PrintUnformatted(item); }
