/**
 * Cooperative Single-Worker Emscripten Fiber FreeRTOS Scheduler for `brucemod.wasm`.
 * Requires ZERO SharedArrayBuffer / pthreads — runs on every static host (GitHub Pages) at 60 FPS!
 */

#include "freertos_shim.h"
#include "heap_tracker.h"
#include "native_hal.h"

#include <emscripten.h>
#include <emscripten/fiber.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace {

constexpr size_t kDefaultCStackBytes = 131072;
constexpr size_t kDefaultAsyncifyStackBytes = 65536;

struct WasmTask {
    std::string name;
    TaskFunction_t fn = nullptr;
    void *param = nullptr;
    uint32_t stack_depth = 4096;
    uint8_t *c_stack = nullptr;
    size_t c_stack_bytes = 0;
    uint8_t *async_stack = nullptr;
    size_t async_stack_bytes = 0;
    emscripten_fiber_t fiber{};
    double wake_ms = 0.0;
    bool suspended = false;
    bool delete_requested = false;
    bool exited = false;
};

struct WasmSem {
    bool is_recursive_mutex = false;
    int lock_depth = 0;
    WasmTask *owner = nullptr;
    UBaseType_t count = 1;
    UBaseType_t max_count = 1;
};

struct WasmQueue {
    size_t max_items = 1;
    size_t item_size = 1;
    std::deque<std::vector<uint8_t>> items;
};

struct WasmEventGroup {
    EventBits_t bits = 0;
};

emscripten_fiber_t g_sched_fiber{};
alignas(16) uint8_t g_sched_async_stack[kDefaultAsyncifyStackBytes];
bool g_sched_initialized = false;
bool g_sched_running = false;
double g_boot_ms = 0.0;

std::vector<WasmTask *> g_tasks;
WasmTask *g_current_task = nullptr;

void wasm_task_trampoline(void *arg) {
    WasmTask *t = static_cast<WasmTask *>(arg);
    native_heap_record_alloc(t->stack_depth);
    if (t->fn && !t->delete_requested) {
        t->fn(t->param);
    }
    native_heap_record_free(t->stack_depth);
    t->exited = true;
    g_current_task = nullptr;
    emscripten_fiber_swap(&t->fiber, &g_sched_fiber);
}

void yield_current_fiber_until(double wake_ms) {
    WasmTask *me = g_current_task;
    if (!me) {
        double delta = wake_ms - emscripten_get_now();
        emscripten_sleep(delta > 1.0 ? (unsigned int)delta : 1u);
        return;
    }
    me->wake_ms = wake_ms;
    g_current_task = nullptr;
    emscripten_fiber_swap(&me->fiber, &g_sched_fiber);
    if (me->delete_requested) {
        native_heap_record_free(me->stack_depth);
        me->exited = true;
        g_current_task = nullptr;
        emscripten_fiber_swap(&me->fiber, &g_sched_fiber);
    }
}

} // namespace

extern "C" void wasm_freertos_run_scheduler(void (*on_frame_tick)(void)) {
    if (!g_sched_initialized) {
        g_boot_ms = emscripten_get_now();
        emscripten_fiber_init_from_current_context(
            &g_sched_fiber, g_sched_async_stack, sizeof(g_sched_async_stack)
        );
        g_sched_initialized = true;
    }
    g_sched_running = true;
    double last_host_yield = emscripten_get_now();

    while (g_sched_running) {
        native_hal_poll_shm_inputs();
        double now = emscripten_get_now();
        bool ran_any = false;

        for (size_t i = 0; i < g_tasks.size(); ++i) {
            WasmTask *t = g_tasks[i];
            if (!t || t->exited || t->suspended) continue;
            if (t->delete_requested) {
                t->exited = true;
                continue;
            }
            if (now >= t->wake_ms) {
                g_current_task = t;
                emscripten_fiber_swap(&g_sched_fiber, &t->fiber);
                g_current_task = nullptr;
                ran_any = true;
                now = emscripten_get_now();
            }
        }

        if (on_frame_tick) {
            on_frame_tick();
        }

        double elapsed = emscripten_get_now() - last_host_yield;
        if (!ran_any || elapsed >= 14.0) {
            emscripten_sleep(2);
            last_host_yield = emscripten_get_now();
        }
    }
}

extern "C" void native_freertos_enter_critical(portMUX_TYPE *mux) {
    if (mux) mux->initialized = true;
}

extern "C" void native_freertos_exit_critical(portMUX_TYPE *mux) {
    (void)mux;
}

extern "C" void native_freertos_safepoint(void) {
    if (g_current_task && (g_current_task->delete_requested || g_current_task->suspended)) {
        yield_current_fiber_until(emscripten_get_now());
    }
}

extern "C" BaseType_t xTaskCreatePinnedToCore(
    TaskFunction_t pxTaskCode,
    const char *pcName,
    uint32_t usStackDepth,
    void *pvParameters,
    UBaseType_t uxPriority,
    TaskHandle_t *pxCreatedTask,
    BaseType_t xCoreID
) {
    (void)uxPriority;
    (void)xCoreID;
    auto *t = new WasmTask();
    t->name = pcName ? pcName : "task";
    t->fn = pxTaskCode;
    t->param = pvParameters;
    t->stack_depth = usStackDepth > 0 ? usStackDepth : 4096;
    t->c_stack_bytes = std::max<size_t>(kDefaultCStackBytes, (size_t)t->stack_depth * 8u);
    t->async_stack_bytes = kDefaultAsyncifyStackBytes;
    t->c_stack = static_cast<uint8_t *>(aligned_alloc(16, t->c_stack_bytes));
    t->async_stack = static_cast<uint8_t *>(aligned_alloc(16, t->async_stack_bytes));
    if (!t->c_stack || !t->async_stack) return pdFAIL;

    emscripten_fiber_init(
        &t->fiber,
        wasm_task_trampoline,
        t,
        t->c_stack,
        t->c_stack_bytes,
        t->async_stack,
        t->async_stack_bytes
    );
    t->wake_ms = emscripten_get_now();
    g_tasks.push_back(t);
    if (pxCreatedTask) *pxCreatedTask = static_cast<TaskHandle_t>(t);
    return pdPASS;
}

extern "C" BaseType_t xTaskCreate(
    TaskFunction_t pxTaskCode,
    const char *pcName,
    uint32_t usStackDepth,
    void *pvParameters,
    UBaseType_t uxPriority,
    TaskHandle_t *pxCreatedTask
) {
    return xTaskCreatePinnedToCore(pxTaskCode, pcName, usStackDepth, pvParameters, uxPriority, pxCreatedTask, 0);
}

extern "C" void vTaskDelete(TaskHandle_t xTaskToDelete) {
    WasmTask *t = xTaskToDelete ? static_cast<WasmTask *>(xTaskToDelete) : g_current_task;
    if (!t) return;
    t->delete_requested = true;
    t->suspended = false;
    if (t == g_current_task) {
        yield_current_fiber_until(emscripten_get_now());
    }
}

extern "C" void vTaskDelay(TickType_t xTicksToDelay) {
    native_hal_poll_shm_inputs();
    double target = emscripten_get_now() + (double)xTicksToDelay;
    yield_current_fiber_until(target);
}

extern "C" void vTaskSuspend(TaskHandle_t xTaskToSuspend) {
    WasmTask *t = xTaskToSuspend ? static_cast<WasmTask *>(xTaskToSuspend) : g_current_task;
    if (!t) return;
    t->suspended = true;
    if (t == g_current_task) {
        yield_current_fiber_until(emscripten_get_now());
    }
}

extern "C" void vTaskResume(TaskHandle_t xTaskToResume) {
    WasmTask *t = static_cast<WasmTask *>(xTaskToResume);
    if (t) {
        t->suspended = false;
        t->wake_ms = emscripten_get_now();
    }
}

extern "C" TaskHandle_t xTaskGetCurrentTaskHandle(void) {
    return static_cast<TaskHandle_t>(g_current_task);
}

extern "C" TickType_t xTaskGetTickCount(void) {
    return (TickType_t)(emscripten_get_now() - g_boot_ms);
}

extern "C" UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t xTask) {
    WasmTask *t = xTask ? static_cast<WasmTask *>(xTask) : g_current_task;
    return t ? (UBaseType_t)(t->stack_depth / 2) : 2048u;
}

extern "C" BaseType_t xPortGetCoreID(void) {
    return 1;
}

extern "C" void native_freertos_shutdown_all_tasks(void) {
    g_sched_running = false;
    for (WasmTask *t : g_tasks) {
        if (!t) continue;
        free(t->c_stack);
        free(t->async_stack);
        delete t;
    }
    g_tasks.clear();
    g_current_task = nullptr;
}

extern "C" SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    auto *s = new WasmSem();
    s->is_recursive_mutex = true;
    return s;
}

extern "C" SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) {
    return xSemaphoreCreateMutex();
}

extern "C" SemaphoreHandle_t xSemaphoreCreateBinary(void) {
    auto *s = new WasmSem();
    s->is_recursive_mutex = false;
    s->count = 0;
    s->max_count = 1;
    return s;
}

extern "C" SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount) {
    auto *s = new WasmSem();
    s->is_recursive_mutex = false;
    s->count = uxInitialCount;
    s->max_count = uxMaxCount > 0 ? uxMaxCount : 1;
    return s;
}

extern "C" BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime) {
    auto *s = static_cast<WasmSem *>(xSemaphore);
    if (!s) return pdFAIL;
    if (s->is_recursive_mutex) {
        double deadline = emscripten_get_now() + (double)(xBlockTime == portMAX_DELAY ? 5000 : xBlockTime);
        while (s->lock_depth > 0 && s->owner != g_current_task) {
            if (xBlockTime == 0 || emscripten_get_now() >= deadline) return pdFALSE;
            vTaskDelay(1);
        }
        s->owner = g_current_task;
        s->lock_depth++;
        return pdTRUE;
    }
    double deadline = emscripten_get_now() + (double)(xBlockTime == portMAX_DELAY ? 5000 : xBlockTime);
    while (s->count == 0) {
        if (xBlockTime == 0 || emscripten_get_now() >= deadline) return pdFALSE;
        vTaskDelay(1);
    }
    s->count--;
    return pdTRUE;
}

extern "C" BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t xMutex, TickType_t xBlockTime) {
    return xSemaphoreTake(xMutex, xBlockTime);
}

extern "C" BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore) {
    auto *s = static_cast<WasmSem *>(xSemaphore);
    if (!s) return pdFAIL;
    if (s->is_recursive_mutex) {
        if (s->lock_depth > 0) {
            s->lock_depth--;
            if (s->lock_depth == 0) s->owner = nullptr;
        }
        return pdTRUE;
    }
    if (s->count < s->max_count) {
        s->count++;
        return pdTRUE;
    }
    return pdFALSE;
}

extern "C" BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t xMutex) {
    return xSemaphoreGive(xMutex);
}

extern "C" BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t xSemaphore, BaseType_t *pxHigherPriorityTaskWoken) {
    if (pxHigherPriorityTaskWoken) *pxHigherPriorityTaskWoken = pdFALSE;
    return xSemaphoreGive(xSemaphore);
}

extern "C" void vSemaphoreDelete(SemaphoreHandle_t xSemaphore) {
    delete static_cast<WasmSem *>(xSemaphore);
}

extern "C" QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize) {
    auto *q = new WasmQueue();
    q->max_items = uxQueueLength > 0 ? uxQueueLength : 1;
    q->item_size = uxItemSize;
    return q;
}

extern "C" BaseType_t xQueueSendToBack(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait) {
    auto *q = static_cast<WasmQueue *>(xQueue);
    if (!q) return pdFAIL;
    double deadline = emscripten_get_now() + (double)(xTicksToWait == portMAX_DELAY ? 2000 : xTicksToWait);
    while (q->items.size() >= q->max_items) {
        if (xTicksToWait == 0 || emscripten_get_now() >= deadline) return errQUEUE_FULL;
        vTaskDelay(1);
    }
    std::vector<uint8_t> elem(q->item_size, 0);
    if (pvItemToQueue && q->item_size > 0) memcpy(elem.data(), pvItemToQueue, q->item_size);
    q->items.push_back(std::move(elem));
    return pdPASS;
}

extern "C" BaseType_t xQueueSend(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait) {
    return xQueueSendToBack(xQueue, pvItemToQueue, xTicksToWait);
}

extern "C" BaseType_t xQueueSendFromISR(
    QueueHandle_t xQueue, const void *pvItemToQueue, BaseType_t *pxHigherPriorityTaskWoken
) {
    if (pxHigherPriorityTaskWoken) *pxHigherPriorityTaskWoken = pdFALSE;
    return xQueueSendToBack(xQueue, pvItemToQueue, 0);
}

extern "C" BaseType_t xQueueOverwrite(QueueHandle_t xQueue, const void *pvItemToQueue) {
    auto *q = static_cast<WasmQueue *>(xQueue);
    if (!q) return pdFAIL;
    q->items.clear();
    std::vector<uint8_t> elem(q->item_size, 0);
    if (pvItemToQueue && q->item_size > 0) memcpy(elem.data(), pvItemToQueue, q->item_size);
    q->items.push_back(std::move(elem));
    return pdPASS;
}

extern "C" BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait) {
    auto *q = static_cast<WasmQueue *>(xQueue);
    if (!q) return pdFAIL;
    double deadline = emscripten_get_now() + (double)(xTicksToWait == portMAX_DELAY ? 30 : xTicksToWait);
    while (q->items.empty()) {
        if (xTicksToWait == 0 || emscripten_get_now() >= deadline) return errQUEUE_EMPTY;
        vTaskDelay(1);
    }
    auto elem = std::move(q->items.front());
    q->items.pop_front();
    if (pvBuffer && q->item_size > 0) memcpy(pvBuffer, elem.data(), q->item_size);
    return pdPASS;
}

extern "C" BaseType_t xQueueReset(QueueHandle_t xQueue) {
    auto *q = static_cast<WasmQueue *>(xQueue);
    if (!q) return pdFAIL;
    q->items.clear();
    return pdPASS;
}

extern "C" UBaseType_t uxQueueMessagesWaiting(QueueHandle_t xQueue) {
    auto *q = static_cast<WasmQueue *>(xQueue);
    return q ? (UBaseType_t)q->items.size() : 0;
}

extern "C" void vQueueDelete(QueueHandle_t xQueue) {
    delete static_cast<WasmQueue *>(xQueue);
}

extern "C" EventGroupHandle_t xEventGroupCreate(void) {
    return new WasmEventGroup();
}

extern "C" EventBits_t xEventGroupSetBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToSet) {
    auto *eg = static_cast<WasmEventGroup *>(xEventGroup);
    if (!eg) return 0;
    eg->bits |= uxBitsToSet;
    return eg->bits;
}

extern "C" EventBits_t xEventGroupClearBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToClear) {
    auto *eg = static_cast<WasmEventGroup *>(xEventGroup);
    if (!eg) return 0;
    EventBits_t prev = eg->bits;
    eg->bits &= ~uxBitsToClear;
    return prev;
}

extern "C" EventBits_t xEventGroupGetBits(EventGroupHandle_t xEventGroup) {
    auto *eg = static_cast<WasmEventGroup *>(xEventGroup);
    return eg ? eg->bits : 0;
}

extern "C" EventBits_t xEventGroupWaitBits(
    EventGroupHandle_t xEventGroup,
    EventBits_t uxBitsToWaitFor,
    BaseType_t xClearOnExit,
    BaseType_t xWaitForAllBits,
    TickType_t xTicksToWait
) {
    auto *eg = static_cast<WasmEventGroup *>(xEventGroup);
    if (!eg) return 0;
    auto pred = [&] {
        return xWaitForAllBits ? ((eg->bits & uxBitsToWaitFor) == uxBitsToWaitFor)
                               : ((eg->bits & uxBitsToWaitFor) != 0);
    };
    double deadline = emscripten_get_now() + (double)(xTicksToWait == portMAX_DELAY ? 200 : xTicksToWait);
    while (!pred() && xTicksToWait > 0 && emscripten_get_now() < deadline) {
        vTaskDelay(1);
    }
    EventBits_t ret = eg->bits;
    if (pred() && xClearOnExit) eg->bits &= ~uxBitsToWaitFor;
    return ret;
}

extern "C" void vEventGroupDelete(EventGroupHandle_t xEventGroup) {
    delete static_cast<WasmEventGroup *>(xEventGroup);
}
