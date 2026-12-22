#pragma once
typedef void *TaskHandle_t;
typedef unsigned TickType_t;
#define pdMS_TO_TICKS(ms) (ms)
static inline void vTaskDelay(TickType_t ticks) { (void)ticks; }
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffu
unsigned ulTaskNotifyTake(int clear, unsigned wait);
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int prio, TaskHandle_t *out);
int xTaskNotifyGive(TaskHandle_t t);
