#ifndef BRUCEMOD_FREERTOS_SHIM_H
#define BRUCEMOD_FREERTOS_SHIM_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;
typedef void *TaskHandle_t;
typedef void *QueueHandle_t;
typedef void *SemaphoreHandle_t;
typedef void *EventGroupHandle_t;
typedef void *TimerHandle_t;
typedef uint32_t EventBits_t;
typedef void (*TaskFunction_t)(void *);
typedef void (*TimerCallbackFunction_t)(TimerHandle_t);

#define pdFALSE        0
#define pdTRUE         1
#define pdPASS         1
#define pdFAIL         0
#define errQUEUE_EMPTY 0
#define errQUEUE_FULL  0

#define portTICK_PERIOD_MS      1u
#define portTICK_RATE_MS        1u
#define portMAX_DELAY           0xFFFFFFFFu
#define pdMS_TO_TICKS(ms)       ((TickType_t)(ms))
#define configMAX_PRIORITIES    25
#define tskIDLE_PRIORITY        0

typedef struct {
    pthread_mutex_t mux;
    bool initialized;
} portMUX_TYPE;

#define portMUX_INITIALIZER_UNLOCKED { PTHREAD_MUTEX_INITIALIZER, true }

void native_freertos_enter_critical(portMUX_TYPE *mux);
void native_freertos_exit_critical(portMUX_TYPE *mux);

#define portENTER_CRITICAL(mux)     native_freertos_enter_critical(mux)
#define portEXIT_CRITICAL(mux)      native_freertos_exit_critical(mux)
#define portENTER_CRITICAL_ISR(mux) native_freertos_enter_critical(mux)
#define portEXIT_CRITICAL_ISR(mux)  native_freertos_exit_critical(mux)
#define taskENTER_CRITICAL(mux)     native_freertos_enter_critical(mux)
#define taskEXIT_CRITICAL(mux)      native_freertos_exit_critical(mux)
#define portYIELD_FROM_ISR(...)     do {} while (0)

typedef int StaticSemaphore_t;

BaseType_t xTaskCreate(
    TaskFunction_t pxTaskCode,
    const char *pcName,
    uint32_t usStackDepth,
    void *pvParameters,
    UBaseType_t uxPriority,
    TaskHandle_t *pxCreatedTask
);
BaseType_t xTaskCreatePinnedToCore(
    TaskFunction_t pxTaskCode,
    const char *pcName,
    uint32_t usStackDepth,
    void *pvParameters,
    UBaseType_t uxPriority,
    TaskHandle_t *pxCreatedTask,
    BaseType_t xCoreID
);
void vTaskDelete(TaskHandle_t xTaskToDelete);
void vTaskDelay(TickType_t xTicksToDelay);
void vTaskSuspend(TaskHandle_t xTaskToSuspend);
void vTaskResume(TaskHandle_t xTaskToResume);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
TickType_t xTaskGetTickCount(void);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t xTask);
BaseType_t xPortGetCoreID(void);

void native_freertos_safepoint(void);
void native_freertos_shutdown_all_tasks(void);

SemaphoreHandle_t xSemaphoreCreateMutex(void);
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
static inline SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t *buf) { (void)buf; return xSemaphoreCreateBinary(); }
static inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *buf) { (void)buf; return xSemaphoreCreateMutex(); }
SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t uxMaxCount, UBaseType_t uxInitialCount);
BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime);
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t xMutex, TickType_t xBlockTime);
BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore);
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t xMutex);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t xSemaphore, BaseType_t *pxHigherPriorityTaskWoken);
void vSemaphoreDelete(SemaphoreHandle_t xSemaphore);

QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize);
BaseType_t xQueueSend(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait);
BaseType_t xQueueSendToBack(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait);
BaseType_t xQueueSendFromISR(QueueHandle_t xQueue, const void *pvItemToQueue, BaseType_t *pxHigherPriorityTaskWoken);
BaseType_t xQueueOverwrite(QueueHandle_t xQueue, const void *pvItemToQueue);
BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait);
BaseType_t xQueueReset(QueueHandle_t xQueue);
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t xQueue);
void vQueueDelete(QueueHandle_t xQueue);

EventGroupHandle_t xEventGroupCreate(void);
EventBits_t xEventGroupSetBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToSet);
EventBits_t xEventGroupClearBits(EventGroupHandle_t xEventGroup, EventBits_t uxBitsToClear);
EventBits_t xEventGroupGetBits(EventGroupHandle_t xEventGroup);
EventBits_t xEventGroupWaitBits(
    EventGroupHandle_t xEventGroup,
    EventBits_t uxBitsToWaitFor,
    BaseType_t xClearOnExit,
    BaseType_t xWaitForAllBits,
    TickType_t xTicksToWait
);
void vEventGroupDelete(EventGroupHandle_t xEventGroup);

#ifdef __cplusplus
}
#endif

#endif /* BRUCEMOD_FREERTOS_SHIM_H */
