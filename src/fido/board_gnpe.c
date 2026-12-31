// board_gnpe.c - GNPE Pocket-Dongle-S3 (AliExpress clone) LCD support for Pico Fido v8.4.
//
// The clone's LCD wiring (vendor schematic + lucanenni's working project on the
// same listing; see LCDバックライト制御_先人調査.md):
//   SCLK = GPIO10, MOSI = GPIO11, CS = GPIO12, DC = GPIO13, RST = GPIO14
//   Backlight: hardwired (LEDK -> 10 ohm -> GND), NO GPIO control. It cannot be
//   switched off in software; the best possible is panel sleep (DISPOFF+SLPIN),
//   which makes the Normally-Black IPS panel go dark and drops the controller
//   to sub-mA. The LED current itself keeps flowing.
// Panel: ST7735 80x160, GREENTAB160x80 variant (BGR, display inversion on,
// colstart 26, rowstart 1), the same variant used by TFT_eSPI Setup209 and
// Adafruit's 0.96" mini TFT init.
//
// Behaviour (v3):
//   - picokey_init() (strong override of the SDK's WEAK default) initialises
//     the panel and draws the bundled image (Sayoko thumbnail, 80x160 RGB565).
//   - Brightness is a level k/8 (8 = full, 2 = dim floor). The image is always
//     on display; every level change redraws the whole image at the new level.
//   - After 30 s without activity the level fades out step by step
//     (1 step / 150 ms) down to 2/8. v1 used DISPOFF+SLPIN and v2 jumped
//     straight to 1/4; the user asked for a gradual fade instead. Note the
//     backlight LED current (and thus the warmth) is identical at every
//     level: it is hardwired on this clone.
//   - A FIDO credential/PIN operation (signalled via gnpe_lcd_activity(),
//     called from cbor.c for MAKE_CREDENTIAL / GET_ASSERTION /
//     GET_NEXT_ASSERTION / CLIENT_PIN) wakes the panel instantly to full
//     brightness and restarts the idle timer.
//   - Pressing the BOOT button (GPIO0) fades in slowly (1 step / 150 ms) to
//     full brightness and restarts the timer. GPIO0 is only polled read-only.
//   - While the authenticator waits for a physical button press (user
//     presence: phy up_btn configured, per-credential button requirement,
//     reset/selection, or a FORCE_BUTTON_WAIT build), the SDK emits
//     SIGNAL_USER_PRESENCE_REQUEST; the LCD then shows a full-screen
//     'ボタン押して！' prompt at full brightness until the press completes,
//     is cancelled, or times out, then returns to the illustration.

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_log.h"

#include "gnpe_lcd_master.h"
#include "gnpe_lcd_button.h"
/* SDK signal.h by path: plain "signal.h" resolves to the IDF libc
   header on ESP-IDF 6.x (esp_libc platform_include comes first) */
#include "../../pico-keys-sdk/src/signal.h"

#define LCD_IMG_W 80
#define LCD_IMG_H 160

#define LCD_SCLK  GPIO_NUM_10
#define LCD_MOSI  GPIO_NUM_11
#define LCD_CS    GPIO_NUM_12
#define LCD_DC    GPIO_NUM_13
#define LCD_RST   GPIO_NUM_14
#define LCD_HOST  SPI3_HOST
#define LCD_CLK_HZ (10 * 1000 * 1000)
#define BOOT_BTN  GPIO_NUM_0
#define LCD_IDLE_SLEEP_MS 30000

static const char *TAG = "gnpe_lcd";
static spi_device_handle_t s_spi;
static volatile uint32_t s_activity = 0;
static volatile bool s_button_wait = false;

// SDK signal handlers: only flip a flag here. The LCD task owns the SPI
// bus and does the actual drawing, so there is no cross-task SPI access.
static int gnpe_signal_button_wait(signal_code_t code, void *data)
{
    (void)data;
    s_button_wait = (code == SIGNAL_USER_PRESENCE_REQUEST);
    if (s_button_wait) {
        s_activity++; // wake the panel logic as well
    }
    return 0;
}

// Strong version of the weak hook declared in cbor.c: bumped once per
// credential/PIN operation served by the authenticator.
void gnpe_lcd_activity(void)
{
    s_activity++;
}

static void lcd_cmd(uint8_t cmd)
{
    gpio_set_level(LCD_DC, 0);
    spi_transaction_t t = {0};
    t.length = 8;
    t.tx_buffer = &cmd;
    spi_device_polling_transmit(s_spi, &t);
}

static void lcd_data(const uint8_t *data, size_t len)
{
    if (len == 0) {
        return;
    }
    gpio_set_level(LCD_DC, 1);
    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = data;
    spi_device_polling_transmit(s_spi, &t);
}

static void lcd_cmd_data(uint8_t cmd, const uint8_t *data, size_t len)
{
    lcd_cmd(cmd);
    lcd_data(data, len);
}

static void lcd_set_window(void)
{
    // CASET: x = 26..105 (colstart 26, width 80); RASET: y = 1..160 (rowstart 1, height 160)
    const uint8_t caset[] = {0x00, 0x1A, 0x00, 0x69};
    const uint8_t raset[] = {0x00, 0x01, 0x00, 0xA0};
    lcd_cmd_data(0x2A, caset, sizeof(caset));
    lcd_cmd_data(0x2B, raset, sizeof(raset));
}

// --- Ken Burns animation (v5) -------------------------------------------
// While the panel is awake it slowly drifts and zooms across the bundled
// illustration (path approved by the user from GIF samples: diagonal drift
// + zoom, 6 s ping-pong cycle with cosine easing). Frames are rendered on
// the fly by bilinear-sampling an embedded master image (192x356) that
// covers the whole path, so no per-frame storage is needed.
// Path endpoints are source-image coordinates (window centre x/y, height;
// the window is always 1:2, width = height/2).
#define KB_CX0 600.0f
#define KB_CY0 355.0f
#define KB_H0  710.0f
#define KB_CX1 670.0f
#define KB_CY1 305.0f
#define KB_H1  540.0f
#define KB_CYCLE_MS 6000
#define KB_RENDER_MS 80

static float kb_u_from_ms(uint32_t ms)
{
    float t = (float)(ms % KB_CYCLE_MS) / (float)KB_CYCLE_MS; // 0..1 over the cycle
    float p = (t < 0.5f) ? (t * 2.0f) : ((1.0f - t) * 2.0f);  // ping-pong 0->1->0
    return 0.5f - 0.5f * cosf(p * 3.14159265f);               // cosine ease
}

// Render one frame: Ken Burns position u (0..1) at brightness level/8.
static void lcd_render(float u, uint8_t level)
{
    float cx = KB_CX0 + (KB_CX1 - KB_CX0) * u;
    float cy = KB_CY0 + (KB_CY1 - KB_CY0) * u;
    float h = KB_H0 + (KB_H1 - KB_H0) * u;
    float w = h * 0.5f;
    float x0 = cx - w * 0.5f;
    float y0 = cy - h * 0.5f;
    const float mx_scale = (float)MASTER_W / (float)(MASTER_X1 - MASTER_X0);
    const float my_scale = (float)MASTER_H / (float)(MASTER_Y1 - MASTER_Y0);

    lcd_set_window();
    lcd_cmd(0x2C); // RAMWR
    gpio_set_level(LCD_DC, 1);
    uint8_t line[LCD_IMG_W * 2];
    for (int py = 0; py < LCD_IMG_H; py++) {
        float my = (y0 + (py + 0.5f) * h / LCD_IMG_H - MASTER_Y0) * my_scale - 0.5f;
        int yi = (int)floorf(my);
        float fy = my - yi;
        if (yi < 0) { yi = 0; fy = 0; }
        if (yi > MASTER_H - 2) { yi = MASTER_H - 2; fy = 1.0f; }
        for (int px = 0; px < LCD_IMG_W; px++) {
            float mx = (x0 + (px + 0.5f) * w / LCD_IMG_W - MASTER_X0) * mx_scale - 0.5f;
            int xi = (int)floorf(mx);
            float fx = mx - xi;
            if (xi < 0) { xi = 0; fx = 0; }
            if (xi > MASTER_W - 2) { xi = MASTER_W - 2; fx = 1.0f; }
            uint16_t p00 = lcd_master[yi * MASTER_W + xi];
            uint16_t p01 = lcd_master[yi * MASTER_W + xi + 1];
            uint16_t p10 = lcd_master[(yi + 1) * MASTER_W + xi];
            uint16_t p11 = lcd_master[(yi + 1) * MASTER_W + xi + 1];
            // bilinear blend per component, then brightness scale level/8
            float r = ((p00 >> 11) & 0x1F) * (1 - fx) * (1 - fy) + ((p01 >> 11) & 0x1F) * fx * (1 - fy)
                    + ((p10 >> 11) & 0x1F) * (1 - fx) * fy + ((p11 >> 11) & 0x1F) * fx * fy;
            float g = ((p00 >> 5) & 0x3F) * (1 - fx) * (1 - fy) + ((p01 >> 5) & 0x3F) * fx * (1 - fy)
                    + ((p10 >> 5) & 0x3F) * (1 - fx) * fy + ((p11 >> 5) & 0x3F) * fx * fy;
            float b = (p00 & 0x1F) * (1 - fx) * (1 - fy) + (p01 & 0x1F) * fx * (1 - fy)
                    + (p10 & 0x1F) * (1 - fx) * fy + (p11 & 0x1F) * fx * fy;
            uint16_t v = (uint16_t)(((uint16_t)(r * level / 8.0f + 0.5f) << 11)
                                  | ((uint16_t)(g * level / 8.0f + 0.5f) << 5)
                                  | (uint16_t)(b * level / 8.0f + 0.5f));
            line[px * 2] = (uint8_t)(v >> 8);
            line[px * 2 + 1] = (uint8_t)(v & 0xFF);
        }
        spi_transaction_t t = {0};
        t.length = sizeof(line) * 8;
        t.tx_buffer = line;
        spi_device_polling_transmit(s_spi, &t);
    }
}

// Full-screen 'ボタン押して！' prompt (pre-rendered RGB565, see
// tools/make_button_image.py). Drawn at full brightness while waiting.
static void lcd_draw_button_prompt(void)
{
    lcd_set_window();
    lcd_cmd(0x2C); // RAMWR
    gpio_set_level(LCD_DC, 1);
    uint8_t line[LCD_IMG_W * 2];
    for (int py = 0; py < LCD_IMG_H; py++) {
        for (int px = 0; px < LCD_IMG_W; px++) {
            uint16_t v = gnpe_lcd_button_img[py * LCD_IMG_W + px];
            line[px * 2] = (uint8_t)(v >> 8);
            line[px * 2 + 1] = (uint8_t)(v & 0xFF);
        }
        spi_transaction_t t = {0};
        t.length = sizeof(line) * 8;
        t.tx_buffer = line;
        spi_device_polling_transmit(s_spi, &t);
    }
}

static void lcd_panel_init(void)
{
    // Hardware reset
    gpio_set_level(LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    lcd_cmd(0x01); // SWRESET
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11); // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(120));

    // Frame rate control (Adafruit ST7735R Rcmd1)
    lcd_cmd_data(0xB1, (const uint8_t[]){0x01, 0x2C, 0x2D}, 3);
    lcd_cmd_data(0xB2, (const uint8_t[]){0x01, 0x2C, 0x2D}, 3);
    lcd_cmd_data(0xB3, (const uint8_t[]){0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D}, 6);
    lcd_cmd_data(0xB4, (const uint8_t[]){0x07}, 1); // INVCTR
    // Power control
    lcd_cmd_data(0xC0, (const uint8_t[]){0xA2, 0x02, 0x84}, 3);
    lcd_cmd_data(0xC1, (const uint8_t[]){0xC5}, 1);
    lcd_cmd_data(0xC2, (const uint8_t[]){0x0A, 0x00}, 2);
    lcd_cmd_data(0xC3, (const uint8_t[]){0x8A, 0x2A}, 2);
    lcd_cmd_data(0xC4, (const uint8_t[]){0x8A, 0xEE}, 2);
    lcd_cmd_data(0xC5, (const uint8_t[]){0x0E}, 1); // VMCTR1
    lcd_cmd(0x21); // INVON (GREENTAB160x80 is inverted)
    // MADCTL: MY | MX | BGR -> portrait, matches GREENTAB160x80 rotation 0
    lcd_cmd_data(0x36, (const uint8_t[]){0xC8}, 1);
    // Gamma (Rcmd3)
    lcd_cmd_data(0xE0, (const uint8_t[]){0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D,
                                         0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10}, 16);
    lcd_cmd_data(0xE1, (const uint8_t[]){0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D,
                                         0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10}, 16);
    lcd_cmd_data(0x3A, (const uint8_t[]){0x55}, 1); // COLMOD: 16-bit/pixel
    lcd_cmd(0x13); // NORON
    vTaskDelay(pdMS_TO_TICKS(10));
    lcd_cmd(0x29); // DISPON
    vTaskDelay(pdMS_TO_TICKS(100));
}

#define LEVEL_FULL 8
#define LEVEL_DIM  2
#define FADE_OUT_STEP_MS 150
#define FADE_IN_STEP_MS  150

static void lcd_task(void *arg)
{
    (void)arg;
    uint8_t level = LEVEL_FULL;
    int fading = 0; // -1 = fading out, +1 = fading in, 0 = steady
    TickType_t idle_since = xTaskGetTickCount();
    TickType_t step_at = idle_since;
    uint32_t seen_activity = 0;
    uint32_t anim_ms = 0;
    float u = 0.0f;
    TickType_t prev = idle_since;
    TickType_t last_render = idle_since;
    bool prompt_shown = false;
    for (;;) {
        TickType_t now = xTaskGetTickCount();

        // Button-presence wait: show the prompt and freeze everything else
        // (no fade, no animation) until the wait ends.
        if (s_button_wait) {
            if (!prompt_shown) {
                prompt_shown = true;
                level = LEVEL_FULL;
                fading = 0;
                lcd_draw_button_prompt();
                ESP_LOGI(TAG, "button prompt shown");
            }
            idle_since = now;
            prev = now;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (prompt_shown) {
            prompt_shown = false;
            idle_since = now;
            lcd_render(u, LEVEL_FULL);
            last_render = now;
            ESP_LOGI(TAG, "button prompt cleared");
        }

        // FIDO activity: wake instantly to full brightness.
        if (s_activity != seen_activity) {
            seen_activity = s_activity;
            idle_since = now;
            fading = 0;
            if (level != LEVEL_FULL) {
                level = LEVEL_FULL;
                lcd_render(u, level);
                last_render = now;
                ESP_LOGI(TAG, "wake on FIDO activity");
            }
        }

        // BOOT button: fade in slowly (at full level it just resets the timer).
        if (gpio_get_level(BOOT_BTN) == 0) {
            vTaskDelay(pdMS_TO_TICKS(30));
            if (gpio_get_level(BOOT_BTN) == 0) {
                idle_since = now;
                if (level < LEVEL_FULL) {
                    fading = 1;
                    step_at = now;
                }
                while (gpio_get_level(BOOT_BTN) == 0) {
                    vTaskDelay(pdMS_TO_TICKS(20));
                }
            }
        }

        // Idle at full brightness: start fading out.
        if (fading == 0 && level == LEVEL_FULL &&
            (now - idle_since) >= pdMS_TO_TICKS(LCD_IDLE_SLEEP_MS)) {
            fading = -1;
            step_at = now;
        }

        // Fade stepping: each step redraws the image at the new level.
        if (fading != 0 &&
            (now - step_at) >= pdMS_TO_TICKS(fading < 0 ? FADE_OUT_STEP_MS : FADE_IN_STEP_MS)) {
            step_at = now;
            if (fading < 0) {
                level--;
                if (level <= LEVEL_DIM) {
                    level = LEVEL_DIM;
                    fading = 0;
                }
            }
            else {
                level++;
                if (level >= LEVEL_FULL) {
                    level = LEVEL_FULL;
                    fading = 0;
                    idle_since = now;
                }
            }
            lcd_render(u, level);
        }

        // Ken Burns animation: advance and render while fully awake.
        if (level == LEVEL_FULL && fading == 0) {
            anim_ms += (uint32_t)((now - prev) * portTICK_PERIOD_MS);
            u = kb_u_from_ms(anim_ms);
            if ((now - last_render) >= pdMS_TO_TICKS(KB_RENDER_MS)) {
                lcd_render(u, LEVEL_FULL);
                last_render = now;
            }
        }
        prev = now;

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

int picokey_init(void)
{
    // Control pins
    gpio_config_t io = {0};
    io.pin_bit_mask = (1ULL << LCD_CS) | (1ULL << LCD_DC) | (1ULL << LCD_RST);
    io.mode = GPIO_MODE_OUTPUT;
    gpio_config(&io);
    gpio_set_level(LCD_CS, 1);
    gpio_set_level(LCD_DC, 1);
    gpio_set_level(LCD_RST, 1);

    // SPI bus (no MISO, no hardware CS: CS is toggled by the driver via cs pin in devcfg)
    spi_bus_config_t bus = {0};
    bus.mosi_io_num = LCD_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = LCD_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = LCD_IMG_W * 2 + 16;
    esp_err_t err = spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
        return 0; // never break the FIDO key over the display
    }
    spi_device_interface_config_t dev = {0};
    dev.clock_speed_hz = LCD_CLK_HZ;
    dev.mode = 0;
    dev.spics_io_num = LCD_CS;
    dev.queue_size = 1;
    err = spi_bus_add_device(LCD_HOST, &dev, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
        return 0;
    }

    lcd_panel_init();
    lcd_render(0.0f, LEVEL_FULL);
    ESP_LOGI(TAG, "panel initialised, image drawn");

    signal_add(SIGNAL_USER_PRESENCE_REQUEST, SIGNAL_FLAG_NONE, gnpe_signal_button_wait);
    signal_add(SIGNAL_USER_PRESENCE_COMPLETED, SIGNAL_FLAG_NONE, gnpe_signal_button_wait);
    signal_add(SIGNAL_USER_PRESENCE_CANCELLED, SIGNAL_FLAG_NONE, gnpe_signal_button_wait);
    signal_add(SIGNAL_USER_PRESENCE_TIMEOUT, SIGNAL_FLAG_NONE, gnpe_signal_button_wait);

    xTaskCreate(lcd_task, "gnpe_lcd", 4096, NULL, tskIDLE_PRIORITY + 1, NULL);
    return 0;
}
