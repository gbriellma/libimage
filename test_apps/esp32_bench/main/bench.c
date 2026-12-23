/* Measures the .jpg encoder on an ESP32: time, heap, stack and, with an
 * external meter, energy. Prints one CSV line per case. */

#include "workload.h"
#include "reference.h"

#include <stdio.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifndef BENCH_GPIO
#define BENCH_GPIO 13       /* high while encoding: trigger for the power meter */
#endif
#ifndef BENCH_RUNS
#define BENCH_RUNS 20
#endif
#define STRIP_ROWS 16

static uint8_t s_rows[IMAGE_WIDTH * STRIP_ROWS * 3];

typedef struct {
    output_t out;
    int64_t encode_us;
    size_t heap_used;
    limg_error_t error;
} result_t;

/* rows_per_call = 1 imitates a sensor that delivers line by line. */
static result_t run(const case_t *c, int rows_per_call)
{
    limg_params_t params = {.quality_factor = IMAGE_QUALITY, .dct_method = c->method, .subsampling = c->subsampling};
    result_t r = {{0, 2166136261u}, 0, 0, LIMG_SUCCESS};
    size_t free_before = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    limg_stream_t *stream = NULL;
    int64_t start = esp_timer_get_time();

    r.error = limg_stream_open(IMAGE_WIDTH, IMAGE_HEIGHT, LIMG_FORMAT_RGB888, &params,
                               hash_output, &r.out, &stream);
    r.encode_us += esp_timer_get_time() - start;
    if (r.error != LIMG_SUCCESS) return r;

    for (int y = 0; y < IMAGE_HEIGHT; y += rows_per_call) {
        make_rows(s_rows, y, rows_per_call);        /* not timed */
        gpio_set_level(BENCH_GPIO, 1);
        start = esp_timer_get_time();
        limg_stream_write_rows(stream, s_rows, 0, rows_per_call);
        r.encode_us += esp_timer_get_time() - start;
        gpio_set_level(BENCH_GPIO, 0);
    }
    /* The stream only allocates, so its use is highest just before close. */
    r.heap_used = free_before - heap_caps_get_free_size(MALLOC_CAP_8BIT);
    start = esp_timer_get_time();
    r.error = limg_stream_close(stream);
    r.encode_us += esp_timer_get_time() - start;
    return r;
}

void app_main(void)
{
    gpio_reset_pin(BENCH_GPIO);
    gpio_set_direction(BENCH_GPIO, GPIO_MODE_OUTPUT);

    printf("libimage %s, %dx%d RGB, k = %.1f, %d runs, PSRAM %u bytes, internal RAM free %u bytes\n",
           limg_version(), IMAGE_WIDTH, IMAGE_HEIGHT, (double)IMAGE_QUALITY, BENCH_RUNS,
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    printf("method,subsampling,rows_per_call,bytes,mean_us,min_us,heap_bytes,output\n");

    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        for (int rows = STRIP_ROWS; rows >= 1; rows -= STRIP_ROWS - 1) {
            const case_t *c = &CASES[i];
            int64_t sum = 0, shortest = INT64_MAX;
            result_t r = {0};
            for (int n = 0; n < BENCH_RUNS; n++) {
                r = run(c, rows);
                if (r.error != LIMG_SUCCESS) break;
                sum += r.encode_us;
                if (r.encode_us < shortest) shortest = r.encode_us;
            }
            /* Loeffler and Matrix use float, whose last bit may differ from the
             * PC and move a coefficient. The integer transforms must match. */
            int same = r.out.length == c->expected.length && r.out.hash == c->expected.hash;
            printf("%s,%s,%d,%u,%lld,%lld,%u,%s\n", METHOD_NAMES[c->method],
                   c->subsampling == LIMG_SUBSAMP_444 ? "444" : "420", rows,
                   (unsigned)r.out.length, (long long)(sum / BENCH_RUNS), (long long)shortest,
                   (unsigned)r.heap_used,
                   r.error != LIMG_SUCCESS ? limg_error_string(r.error) : same ? "same as PC" : "differs from PC");
            vTaskDelay(pdMS_TO_TICKS(200));     /* idle gap, visible on the meter */
        }
    }
    printf("stack left in the main task: %u bytes\ndone\n", (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
