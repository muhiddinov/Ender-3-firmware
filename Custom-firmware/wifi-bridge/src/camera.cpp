#include "app.h"
#ifdef HAS_CAMERA
#include <esp_camera.h>

static bool ready = false;

bool cameraBegin() {
  camera_config_t c = {};
  c.pin_pwdn = 32; c.pin_reset = -1; c.pin_xclk = 0;
  c.pin_sccb_sda = 26; c.pin_sccb_scl = 27;
  c.pin_d7 = 35; c.pin_d6 = 34; c.pin_d5 = 39; c.pin_d4 = 36;
  c.pin_d3 = 21; c.pin_d2 = 19; c.pin_d1 = 18; c.pin_d0 = 5;
  c.pin_vsync = 25; c.pin_href = 23; c.pin_pclk = 22;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0; c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_VGA;
  c.jpeg_quality = 12;
  c.fb_count = 2;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  if (!psramFound()) { Serial.println("Camera: PSRAM not found"); return false; }
  const esp_err_t e = esp_camera_init(&c);
  ready = e == ESP_OK;
  if (ready) Serial.printf("Camera: ready, sensor 0x%x\n", esp_camera_sensor_get()->id.PID);
  else Serial.printf("Camera: failed, 0x%x %s\n", e, esp_err_to_name(e));
  return ready;
}

void cameraSend(WebServer& s) {
  camera_fb_t* fb = ready ? esp_camera_fb_get() : nullptr;
  if (!fb) return reply(s, 503, "camera is not available");
  s.sendHeader("Cache-Control", "no-store");
  s.setContentLength(fb->len);
  s.send(200, "image/jpeg", "");
  s.client().write(fb->buf, fb->len);
  esp_camera_fb_return(fb);
}
#else
bool cameraBegin() { return false; }
void cameraSend(WebServer& s) { reply(s, 503, "no camera on this board"); }
#endif
