#include "freertos_shim.h"
#include "heap_tracker.h"
#include "native_hal.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

struct TaskExitException {};

struct NativeTask {
    std::string name;
    TaskFunction_t fn = nullptr;
    void *param = nullptr;
    uint32_t stack_depth = 4096;
    pthread_t thread{};
    bool started = false;

    std::mutex mtx;
    std::condition_variable cv;
    bool suspend_requested = false;
    bool in_safepoint = false;
    bool delete_requested = false;
    bool exited = false;
};

std::mutex g_tasks_mtx;
std::vector<NativeTask *> g_all_tasks;
thread_local NativeTask *tl_current_task = nullptr;
auto g_boot_tp = std::chrono::steady_clock::now();

void check_task_state(NativeTask *t) {
    if (!t) return;
    std::unique_lock<std::mutex> lk(t->mtx);
    if (t->delete_requested) {
        throw TaskExitException{};
    }
    if (t->suspend_requested) {
        t->in_safepoint = true;
        t->cv.notify_all();
        while (t->suspend_requested && !t->delete_requested) {
            t->cv.wait(lk);
        }
        t->in_safepoint = false;
        if (t->delete_requested) {
            throw TaskExitException{};
        }
    }
}

void *task_thread_entry(void *arg) {
    NativeTask *t = static_cast<NativeTask *>(arg);
    tl_current_task = t;
    native_heap_record_alloc(t->stack_depth);
    try {
        check_task_state(t);
        t->fn(t->param);
    } catch (const TaskExitException &) {
        /* Cooperative vTaskDelete */
    }
    native_heap_record_free(t->stack_depth);
    {
        std::lock_guard<std::mutex> lk(t->mtx);
        t->exited = true;
        t->in_safepoint = true;
        t->cv.notify_all();
    }
    return nullptr;
}

struct NativeSem {
    std::recursive_mutex rmtx;
    std::mutex cmtx;
    std::condition_variable cv;
    bool is_recursive_mutex = false;
    UBaseType_t count = 1;
    UBaseType_t max_count = 1;
};

struct NativeQueue {
    std::mutex mtx;
    std::condition_variable cv_not_empty;
    std::condition_variable cv_not_full;
    size_t max_items = 1;
    size_t item_size = 1;
    std::deque<std::vector<uint8_t>> items;
};

struct NativeEventGroup {
    std::mutex mtx;
    std::condition_variable cv;
    EventBits_t bits = 0;
};

} // namespace

static std::mutex g_portmux_init_mtx;

extern "C" void native_freertos_enter_critical(portMUX_TYPE *mux) {
    if (!mux) return;
    if (!__atomic_load_n(&mux->initialized, __ATOMIC_ACQUIRE)) {
        std::lock_guard<std::mutex> lk(g_portmux_init_mtx);
        if (!mux->initialized) {
            pthread_mutex_init(&mux->mux, nullptr);
            __atomic_store_n(&mux->initialized, true, __ATOMIC_RELEASE);
        }
    }
    pthread_mutex_lock(&mux->mux);
}

extern "C" void native_freertos_exit_critical(portMUX_TYPE *mux) {
    if (!mux || !__atomic_load_n(&mux->initialized, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_unlock(&mux->mux);
}

extern "C" void native_freertos_safepoint(void) {
    check_task_state(tl_current_task);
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
    auto *t = new NativeTask();
    t->name = pcName ? pcName : "task";
    t->fn = pxTaskCode;
    t->param = pvParameters;
    t->stack_depth = usStackDepth > 0 ? usStackDepth : 4096;

    {
        std::lock_guard<std::mutex> lk(g_tasks_mtx);
        g_all_tasks.push_back(t);
    }
    if (pxCreatedTask) {
        *pxCreatedTask = static_cast<TaskHandle_t>(t);
    }
    if (pthread_create(&t->thread, nullptr, task_thread_entry, t) != 0) {
        return pdFAIL;
    }
    t->started = true;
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
    NativeTask *t = xTaskToDelete ? static_cast<NativeTask *>(xTaskToDelete) : tl_current_task;
    if (!t) return;
    if (t == tl_current_task) {
        throw TaskExitException{};
    }
    {
        std::lock_guard<std::mutex> lk(t->mtx);
        t->delete_requested = true;
        t->suspend_requested = false;
        t->cv.notify_all();
    }
    if (t->started) {
        /* Wait briefly for cooperative exit */
        std::unique_lock<std::mutex> lk(t->mtx);
        t->cv.wait_for(lk, std::chrono::milliseconds(250), [&] { return t->exited; });
    }
}

extern "C" void vTaskDelay(TickType_t xTicksToDelay) {
    native_hal_poll_shm_inputs();
    NativeTask *self = tl_current_task;
    if (!self) {
        std::this_thread::sleep_for(std::chrono::milliseconds(xTicksToDelay > 0 ? xTicksToDelay : 1));
        return;
    }
    check_task_state(self);
    {
        std::unique_lock<std::mutex> lk(self->mtx);
        self->in_safepoint = true;
        self->cv.notify_all();
        auto dur = std::chrono::milliseconds(xTicksToDelay);
        if (xTicksToDelay > 0) {
            self->cv.wait_for(lk, dur, [&] { return self->delete_requested; });
        }
        while (self->suspend_requested && !self->delete_requested) {
            self->cv.wait(lk);
        }
        self->in_safepoint = false;
        if (self->delete_requested) {
            throw TaskExitException{};
        }
    }
}

extern "C" void vTaskSuspend(TaskHandle_t xTaskToSuspend) {
    NativeTask *t = xTaskToSuspend ? static_cast<NativeTask *>(xTaskToSuspend) : tl_current_task;
    if (!t) return;
    if (t == tl_current_task) {
        std::unique_lock<std::mutex> lk(t->mtx);
        t->suspend_requested = true;
        t->in_safepoint = true;
        while (t->suspend_requested && !t->delete_requested) {
            t->cv.wait(lk);
        }
        t->in_safepoint = false;
        if (t->delete_requested) throw TaskExitException{};
        return;
    }
    std::unique_lock<std::mutex> lk(t->mtx);
    if (t->exited) return;
    t->suspend_requested = true;
    t->cv.notify_all();
    /* Wait up to 25ms for target task to hit its cooperative safepoint; never OS-freeze mid-malloc! */
    t->cv.wait_for(lk, std::chrono::milliseconds(25), [&] { return t->in_safepoint || t->exited; });
}

extern "C" void vTaskResume(TaskHandle_t xTaskToResume) {
    NativeTask *t = static_cast<NativeTask *>(xTaskToResume);
    if (!t) return;
    std::lock_guard<std::mutex> lk(t->mtx);
    t->suspend_requested = false;
    t->cv.notify_all();
}

extern "C" TaskHandle_t xTaskGetCurrentTaskHandle(void) {
    return static_cast<TaskHandle_t>(tl_current_task);
}

extern "C" TickType_t xTaskGetTickCount(void) {
    auto now = std::chrono::steady_clock::now();
    return (TickType_t)std::chrono::duration_cast<std::chrono::milliseconds>(now - g_boot_tp).count();
}

extern "C" UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t xTask) {
    NativeTask *t = xTask ? static_cast<NativeTask *>(xTask) : tl_current_task;
    return t ? (UBaseType_t)(t->stack_depth / 2) : 2048u;
}

extern "C" BaseType_t xPortGetCoreID(void) {
    return 1;
}

extern "C" void native_freertos_shutdown_all_tasks(void) {
    std::vector<NativeTask *> copy;
    {
        std::lock_guard<std::mutex> lk(g_tasks_mtx);
        copy = g_all_tasks;
        g_all_tasks.clear();
    }
    for (NativeTask *t : copy) {
        {
            std::lock_guard<std::mutex> lk(t->mtx);
            t->delete_requested = true;
            t->suspend_requested = false;
            t->cv.notify_all();
        }
    }
    for (NativeTask *t : copy) {
        if (t->started) {
            pthread_join(t->thread, nullptr);
        }
        delete t;
    }
}

extern "C" SemaphoreHandle_t xSemaphoreCreateMutex(void) {
    auto *s = new NativeSem();
    s->is_recursive_mutex = true;
    return s;
}

extern "C" SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) {
    return xSemaphoreCreateMutex();
}

extern "C" SemaphoreHandle_t xSemaphoreCreateBinary(void) {
    auto *s = new NativeSem();
    s->is_recursive_mutex = false;
    s->count = 0;
    s->max_count = 1;
    return s;
}

extern "C" SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount) {
    auto *s = new NativeSem();
    s->is_recursive_mutex = false;
    s->count = uxInitialCount;
    s->max_count = uxMaxCount > 0 ? uxMaxCount : 1;
    return s;
}

extern "C" BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime) {
    auto *s = static_cast<NativeSem *>(xSemaphore);
    if (!s) return pdFAIL;
    if (s->is_recursive_mutex) {
        s->rmtx.lock();
        return pdTRUE;
    }
    std::unique_lock<std::mutex> lk(s->cmtx);
    if (xBlockTime == portMAX_DELAY) {
        s->cv.wait(lk, [&] { return s->count > 0; });
    } else if (xBlockTime > 0) {
        if (!s->cv.wait_for(lk, std::chrono::milliseconds(xBlockTime), [&] { return s->count > 0; })) {
            return pdFALSE;
        }
    } else if (s->count == 0) {
        return pdFALSE;
    }
    s->count--;
    return pdTRUE;
}

extern "C" BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t xMutex, TickType_t xBlockTime) {
    return xSemaphoreTake(xMutex, xBlockTime);
}

extern "C" BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore) {
    auto *s = static_cast<NativeSem *>(xSemaphore);
    if (!s) return pdFAIL;
    if (s->is_recursive_mutex) {
        s->rmtx.unlock();
        return pdTRUE;
    }
    std::lock_guard<std::mutex> lk(s->cmtx);
    if (s->count < s->max_count) {
        s->count++;
        s->cv.notify_one();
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
    delete static_cast<NativeSem *>(xSemaphore);
}

extern "C" QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize) {
    auto *q = new NativeQueue();
    q->max_items = uxQueueLength > 0 ? uxQueueLength : 1;
    q->item_size = uxItemSize;
    return q;
}

extern "C" BaseType_t xQueueSendToBack(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait) {
    auto *q = static_cast<NativeQueue *>(xQueue);
    if (!q) return pdFAIL;
    std::unique_lock<std::mutex> lk(q->mtx);
    if (q->items.size() >= q->max_items) {
        if (xTicksToWait == 0) return errQUEUE_FULL;
        auto dur = std::chrono::milliseconds(xTicksToWait == portMAX_DELAY ? 5000 : xTicksToWait);
        if (!q->cv_not_full.wait_for(lk, dur, [&] { return q->items.size() < q->max_items; })) {
            return errQUEUE_FULL;
        }
    }
    std::vector<uint8_t> elem(q->item_size, 0);
    if (pvItemToQueue && q->item_size > 0) {
        memcpy(elem.data(), pvItemToQueue, q->item_size);
    }
    q->items.push_back(std::move(elem));
    q->cv_not_empty.notify_one();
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
    auto *q = static_cast<NativeQueue *>(xQueue);
    if (!q) return pdFAIL;
    std::lock_guard<std::mutex> lk(q->mtx);
    q->items.clear();
    std::vector<uint8_t> elem(q->item_size, 0);
    if (pvItemToQueue && q->item_size > 0) memcpy(elem.data(), pvItemToQueue, q->item_size);
    q->items.push_back(std::move(elem));
    q->cv_not_empty.notify_one();
    return pdPASS;
}

extern "C" BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait) {
    auto *q = static_cast<NativeQueue *>(xQueue);
    if (!q) return pdFAIL;
    std::unique_lock<std::mutex> lk(q->mtx);
    if (q->items.empty()) {
        if (xTicksToWait == 0) return errQUEUE_EMPTY;
        auto dur = std::chrono::milliseconds(xTicksToWait == portMAX_DELAY ? 50 : xTicksToWait);
        if (!q->cv_not_empty.wait_for(lk, dur, [&] { return !q->items.empty(); })) {
            return errQUEUE_EMPTY;
        }
    }
    auto elem = std::move(q->items.front());
    q->items.pop_front();
    if (pvBuffer && q->item_size > 0) {
        memcpy(pvBuffer, elem.data(), q->item_size);
    }
    q->cv_not_full.notify_one();
    return pdPASS;
}

extern "C" BaseType_t xQueueReset(QueueHandle_t xQueue) {
    auto *q = static_cast<NativeQueue *>(xQueue);
    if (!q) return pdFAIL;
    std::lock_guard<std::mutex> lk(q->mtx);
    q->items.clear();
    q->cv_not_full.notify_all();
    return pdPASS;
}

extern "C" UBaseType_t uxQueueMessagesWaiting(QueueHandle_t xQueue) {
    auto *q = static_cast<NativeQueue *>(xQueue);
    if (!q) return 0;
    std::lock_guard<std::mutex> lk(q->mtx);
    return (UBaseType_t)q->items.size();
}

extern "C" void vQueueDelete(QueueHandle_t xQueue) {
    delete static_cast<NativeQueue *>(xQueue);
}

extern "C" EventGroupHandle_t xEventGroupCreate(void) {
    return new NativeEventGroup();
}

extern "C" EventBits_t xEventGroupSetBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToSet) {
    auto *eg = static_cast<NativeEventGroup *>(xEventGroup);
    if (!eg) return 0;
    std::lock_guard<std::mutex> lk(eg->mtx);
    eg->bits |= uxBitsToSet;
    eg->cv.notify_all();
    return eg->bits;
}

extern "C" EventBits_t xEventGroupClearBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToClear) {
    auto *eg = static_cast<NativeEventGroup *>(xEventGroup);
    if (!eg) return 0;
    std::lock_guard<std::mutex> lk(eg->mtx);
    EventBits_t prev = eg->bits;
    eg->bits &= ~uxBitsToClear;
    return prev;
}

extern "C" EventBits_t xEventGroupGetBits(EventGroupHandle_t xEventGroup) {
    auto *eg = static_cast<NativeEventGroup *>(xEventGroup);
    if (!eg) return 0;
    std::lock_guard<std::mutex> lk(eg->mtx);
    return eg->bits;
}

extern "C" EventBits_t xEventGroupWaitBits(
    EventGroupHandle_t xEventGroup,
    EventBits_t uxBitsToWaitFor,
    BaseType_t xClearOnExit,
    BaseType_t xWaitForAllBits,
    TickType_t xTicksToWait
) {
    auto *eg = static_cast<NativeEventGroup *>(xEventGroup);
    if (!eg) return 0;
    std::unique_lock<std::mutex> lk(eg->mtx);
    auto pred = [&] {
        return xWaitForAllBits ? ((eg->bits & uxBitsToWaitFor) == uxBitsToWaitFor)
                               : ((eg->bits & uxBitsToWaitFor) != 0);
    };
    if (!pred() && xTicksToWait > 0) {
        auto dur = std::chrono::milliseconds(xTicksToWait == portMAX_DELAY ? 2000 : xTicksToWait);
        eg->cv.wait_for(lk, dur, pred);
    }
    EventBits_t ret = eg->bits;
    if (pred() && xClearOnExit) {
        eg->bits &= ~uxBitsToWaitFor;
    }
    return ret;
}

extern "C" void vEventGroupDelete(EventGroupHandle_t xEventGroup) {
    delete static_cast<NativeEventGroup *>(xEventGroup);
}
