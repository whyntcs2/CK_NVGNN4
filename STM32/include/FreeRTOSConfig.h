/**
  ******************************************************************************
  * @file    FreeRTOSConfig.h
  * @brief   Cấu hình FreeRTOS cho STM32F103C8 (72 MHz, 20 KB RAM).
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* Hardware description ------------------------------------------------------*/
#define configCPU_CLOCK_HZ    ( ( unsigned long ) 72000000 ) /*!< Tần số CPU, dùng để tính chu kỳ SysTick */

/* Scheduling behaviour ------------------------------------------------------*/
#define configTICK_RATE_HZ                         ( 100U ) /*!< 1 tick = 10 ms */
#define configUSE_PREEMPTION                       1        /*!< Task ưu tiên cao được chiếm CPU ngay */
#define configUSE_TIME_SLICING                     1        /*!< Task cùng mức ưu tiên chia nhau từng tick */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION    0
#define configUSE_TICKLESS_IDLE                    0
#define configMAX_PRIORITIES                       5U   /*!< Mức ưu tiên hợp lệ: 0..4 */
#define configMINIMAL_STACK_SIZE                   128U /*!< Stack của task Idle, đơn vị word (4 byte) */
#define configMAX_TASK_NAME_LEN                    8U   /*!< Tính cả ký tự '\0' */
#define configTICK_TYPE_WIDTH_IN_BITS              TICK_TYPE_WIDTH_32_BITS /*!< Bộ đếm tick 32 bit */
#define configIDLE_SHOULD_YIELD                    1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES      1U
#define configQUEUE_REGISTRY_SIZE                  0U
#define configENABLE_BACKWARD_COMPATIBILITY        1
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS    0
#define configSTACK_DEPTH_TYPE                     size_t
#define configMESSAGE_BUFFER_LENGTH_TYPE           size_t
#define configUSE_NEWLIB_REENTRANT                 0

/* Software timers -----------------------------------------------------------*/
#define configUSE_TIMERS                0 /*!< Không dùng software timer */
#define configTIMER_TASK_PRIORITY       ( configMAX_PRIORITIES - 1U )
#define configTIMER_TASK_STACK_DEPTH    configMINIMAL_STACK_SIZE
#define configTIMER_QUEUE_LENGTH        10U

/* Memory allocation ---------------------------------------------------------*/
#define configSUPPORT_STATIC_ALLOCATION              0
#define configSUPPORT_DYNAMIC_ALLOCATION             1
#define configTOTAL_HEAP_SIZE                        ( 13U * 1024U ) /*!< Heap cho mọi task và hàng đợi (heap_4.c) */
#define configAPPLICATION_ALLOCATED_HEAP             0
#define configSTACK_ALLOCATION_FROM_SEPARATE_HEAP    0
#define configUSE_MINI_LIST_ITEM                     0

/* Interrupt nesting ---------------------------------------------------------*/
/* Cortex-M3 của ST dùng 4 bit cao của thanh ghi ưu tiên nên phải dịch trái 4.
   ISR có gọi hàm ...FromISR phải đặt mức ưu tiên từ 5 đến 15. */
#define configKERNEL_INTERRUPT_PRIORITY          ( 15 << 4 ) /*!< Kernel ở mức thấp nhất */
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     ( 5 << 4 )  /*!< Mức cao nhất được gọi API FreeRTOS */
#define configMAX_API_CALL_INTERRUPT_PRIORITY    ( 5 << 4 )

/* Hook and callback functions -----------------------------------------------*/
#define configUSE_IDLE_HOOK                   0
#define configUSE_TICK_HOOK                   0
#define configUSE_MALLOC_FAILED_HOOK          1 /*!< Hết heap: gọi vApplicationMallocFailedHook() */
#define configUSE_DAEMON_TASK_STARTUP_HOOK    0
#define configCHECK_FOR_STACK_OVERFLOW        2 /*!< Kiểm tra tràn stack bằng mẫu ở cuối stack */
/* Điều kiện sai: tắt ngắt và dừng tại chỗ, IWDG sẽ reset MCU */
#define configASSERT( x )                     do { if( ( x ) == 0 ) { portDISABLE_INTERRUPTS(); for( ;; ); } } while( 0 )

/* Run time and task stats ---------------------------------------------------*/
#define configGENERATE_RUN_TIME_STATS           0
#define configUSE_TRACE_FACILITY                0
#define configUSE_STATS_FORMATTING_FUNCTIONS    0
#define configKERNEL_PROVIDED_STATIC_MEMORY     1

/* Included functions --------------------------------------------------------*/
#define configUSE_TASK_NOTIFICATIONS           1 /*!< ISR đánh thức task bằng notification */
#define configUSE_MUTEXES                      1
#define configUSE_RECURSIVE_MUTEXES            0
#define configUSE_COUNTING_SEMAPHORES          0
#define configUSE_QUEUE_SETS                   1 /*!< Task điều khiển chờ nhiều hàng đợi cùng lúc */
#define configUSE_APPLICATION_TASK_TAG         0
#define INCLUDE_vTaskPrioritySet               0
#define INCLUDE_uxTaskPriorityGet              0
#define INCLUDE_vTaskDelete                    0
#define INCLUDE_vTaskSuspend                   1
#define INCLUDE_vTaskDelayUntil                1
#define INCLUDE_vTaskDelay                     1
#define INCLUDE_xTaskGetSchedulerState         1
#define INCLUDE_xTaskGetCurrentTaskHandle      1
#define INCLUDE_uxTaskGetStackHighWaterMark    1
#define INCLUDE_xTaskGetIdleTaskHandle         0
#define INCLUDE_eTaskGetState                  0
#define INCLUDE_xTimerPendFunctionCall         0
#define INCLUDE_xTaskAbortDelay                0
#define INCLUDE_xTaskGetHandle                 1 /*!< Màn hình chẩn đoán tìm task theo tên */
#define INCLUDE_xTaskResumeFromISR             0

/* Interrupt handlers --------------------------------------------------------*/
/* Gắn hàm xử lý của kernel vào tên trong bảng vector ngắt của ST */
#define vPortSVCHandler        SVC_Handler
#define xPortPendSVHandler     PendSV_Handler
#define xPortSysTickHandler    SysTick_Handler

#endif /* FREERTOS_CONFIG_H */
