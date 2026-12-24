#include "partikelkugel.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#define PK_BASE tessera::InPsram  // the scene objects in PSRAM too, as the saver itself
#define PK_ALLOC(n) ::roomy::allocate(n)
#define PK_FREE(p) ::roomy::release(p)
#include "engine.h"

namespace esphome::partikelkugel {

static const char *const TAG = "partikelkugel";

// A screensaver step of its own with six scenes (engine.h): Kugel (the pulsing sphere of 0.2.0), Lorenz attractor,
// Harmonograph, Formen (sphere, torus, cube, knot), Flow field and Uhr (the time as particles), or all in turn
// ("Wechsel", 90 s each).
//
// How it is drawn: one RGB565 picture of the whole glass in PSRAM, painted by the CPU (engine.h) and shown as one LVGL
// image; a frame clears and invalidates only the box the scene painted (the flow field darkens the whole picture).
//
// ============================================================================================================
// NOT COVERED BY THE PLUGIN API. The API gives a screensaver on_tick once a second and Plugin::on_interval every 250 ms
// (docs/LIMITS.md "Cannot, yet": no animation faster than on_tick's second). This saver therefore makes its own LVGL
// timer (lv_timer_create, 40 ms = 25 pictures a second), as Tessera's own energy card does (energy_view.cpp, `timer`,
// FRAME_MS = 40). It is built and checked against: Tessera app 0.4.x, firmware smart_display 0.71 and 0.80, plugin
// API 0.29 (LVGL 9). A Tessera update that changes how the saver's glass is made or deleted (plugin_host.cpp
// saver_show / saver_end), or LVGL's timer or image API, can break this plugin: look here first.
// Lifetime: the timer is made in show() and deleted in the destructor, so it never outlives the saver; the image
// object clears img_ on LV_EVENT_DELETE, so the timer never touches a freed object.
// ============================================================================================================
//
// Colours: the options (Color, Hue, Saturation, Brightness, Spread) and, with Color = entity, the colour of the
// step's entity: a light's hs_color or rgb_color, else the state as a number (0 to 360, an input_number or a
// sensor) or as text (#rrggbb, an input_text). The scene's own colours are moved by the hue; see Palette (engine.h).

namespace {

constexpr uint32_t FRAME_MS = 40;         // 25 pictures a second
constexpr uint32_t WECHSEL_MS = 90000;    // Wechsel: how long each of the five scenes stays
constexpr int SCENES = 6;

float option_number(JsonObjectConst o, const char *key, float def, float lo, float hi) {
  JsonVariantConst v = o[key];
  const float x = v.is<float>() || v.is<int>() ? v.as<float>() : def;
  return std::min(hi, std::max(lo, x));
}

// hue 0..360 and saturation 0..1 of an rgb colour
void rgb_to_hs(float r, float g, float b, float &h, float &s) {
  const float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), d = mx - mn;
  s = mx <= 0.f ? 0.f : d / mx;
  if (d <= 0.f) { h = 0.f; return; }
  if (mx == r) h = std::fmod((g - b) / d, 6.f);
  else if (mx == g) h = (b - r) / d + 2.f;
  else h = (r - g) / d + 4.f;
  h *= 60.f;
  if (h < 0) h += 360.f;
}

int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

class KugelSaver : public tessera::Saver {
 public:
  ~KugelSaver() override {
    if (timer_) lv_timer_delete(timer_);
    timer_ = nullptr;
    if (img_) lv_image_set_src(img_, nullptr);  // the image goes with the glass; it must not read the picture after this
    delete scene_;
    ::roomy::release(pixels_);
  }

  void show(const tessera::SaverContext &c) override {
    w_ = c.width;
    h_ = c.height;
    const char *scene = c.options["scene"] | "kugel";
    scene_id_ = !std::strcmp(scene, "lorenz") ? 1 : !std::strcmp(scene, "harmono") ? 2 : !std::strcmp(scene, "formen") ? 3
              : !std::strcmp(scene, "flow") ? 4 : !std::strcmp(scene, "uhr") ? 5 : 0;
    wechsel_ = !std::strcmp(scene, "wechsel");
    count_ = std::min(pk::MAX_COUNT, std::max(100, std::atoi(c.options["count"] | "400")));
    kp_.cloud = option_number(c.options, "cloud", 5.f, 0.f, 30.f);
    kp_.hold = option_number(c.options, "hold", 7.f, 1.f, 60.f);
    kp_.spin = option_number(c.options, "spin", 0.45f, 0.f, 2.f);
    kp_.pulse = option_number(c.options, "pulse", 10.f, 0.f, 20.f) / 100.f;
    pal_.dim = c.night && (c.options["night"] | true) ? 0.4f : 1.f;
    const char *color = c.options["color"] | "own";
    color_mode_ = !std::strcmp(color, "fixed") ? 1 : !std::strcmp(color, "entity") ? 2 : 0;
    hue_opt_ = option_number(c.options, "hue", 195.f, 0.f, 360.f);
    pal_.sat = option_number(c.options, "saturation", 100.f, 0.f, 100.f) / 100.f;
    pal_.bright = option_number(c.options, "brightness", 100.f, 20.f, 100.f) / 100.f;
    pal_.spread = option_number(c.options, "spread", 100.f, 0.f, 200.f) / 100.f;
    sat_opt_ = pal_.sat;
    apply_colour();

    const size_t picture = (size_t) w_ * h_ * 2;
    pixels_ = static_cast<uint16_t *>(::roomy::allocate(picture));
    if (!pixels_) {  // no room: a black glass is the answer, never a crash
      ESP_LOGW(TAG, "no memory for the picture (%u bytes)", (unsigned) picture);
      return;
    }
    std::memset(pixels_, 0, picture);
    canvas_.setup(pixels_, w_, h_);
    rng_seed();
    if (!start_scene(scene_id_)) return;

    img_ = lv_image_create(c.parent);
    lv_obj_remove_flag(img_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(img_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(img_, 0, 0);
    lv_obj_set_size(img_, w_, h_);
    dsc_ = {};
    dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    dsc_.header.w = w_;
    dsc_.header.h = h_;
    dsc_.header.stride = w_ * 2;
    dsc_.data = reinterpret_cast<const uint8_t *>(pixels_);
    dsc_.data_size = picture;
    lv_image_set_src(img_, &dsc_);
    lv_obj_add_event_cb(img_, [](lv_event_t *e) { static_cast<KugelSaver *>(lv_event_get_user_data(e))->img_ = nullptr; },
                        LV_EVENT_DELETE, this);
    timer_ = lv_timer_create([](lv_timer_t *t) { static_cast<KugelSaver *>(lv_timer_get_user_data(t))->frame(millis()); },
                             FRAME_MS, this);
    ESP_LOGI(TAG, "on the glass: scene %s, count %d, %dx%d, picture %u bytes", wechsel_ ? "wechsel" : scene, count_, w_, h_,
             (unsigned) picture);
  }

  // The entity's state (the step's `data`): the colour of a light, or a number or a text in the state.
  void on_state(JsonObjectConst data) override {
    ent_valid_ = false;
    ent_sat_ = 1.f;
    JsonObjectConst a = data["attributes"];
    JsonArrayConst hs = a["hs_color"].as<JsonArrayConst>();
    JsonArrayConst rgb = a["rgb_color"].as<JsonArrayConst>();
    const char *state = data["state"] | "";
    if (hs && hs.size() >= 2) {
      ent_hue_ = hs[0].as<float>(); ent_sat_ = hs[1].as<float>() / 100.f; ent_valid_ = true;
    } else if (rgb && rgb.size() >= 3) {
      rgb_to_hs(rgb[0].as<float>() / 255.f, rgb[1].as<float>() / 255.f, rgb[2].as<float>() / 255.f, ent_hue_, ent_sat_);
      ent_valid_ = true;
    } else if (state[0] == '#' || (std::strlen(state) == 6 && hex_digit(state[0]) >= 0)) {
      const char *p = state[0] == '#' ? state + 1 : state;
      int v[6];
      bool ok = std::strlen(p) == 6;
      for (int i = 0; ok && i < 6; i++) { v[i] = hex_digit(p[i]); ok = v[i] >= 0; }
      if (ok) {
        rgb_to_hs((v[0] * 16 + v[1]) / 255.f, (v[2] * 16 + v[3]) / 255.f, (v[4] * 16 + v[5]) / 255.f, ent_hue_, ent_sat_);
        ent_valid_ = true;
      }
    } else if (state[0]) {
      char *end = nullptr;
      const float v = std::strtof(state, &end);
      if (end != state && *end == '\0') { ent_hue_ = std::fmod(std::max(0.f, v), 360.f); ent_valid_ = true; }
    }
    apply_colour();
  }

 private:
  void apply_colour() {
    float hue = hue_opt_;
    float sat = sat_opt_;
    if (color_mode_ == 2 && ent_valid_) { hue = ent_hue_; sat = sat_opt_ * ent_sat_; }
    pal_.anchor = color_mode_ == 0 ? 195.f : hue;
    pal_.sat = color_mode_ == 0 ? sat_opt_ : sat;
    pal_.build();
  }

  static void rng_seed() { pk::rng_state() = 2463534242u ^ (uint32_t) millis(); }

  bool start_scene(int id) {
    delete scene_;
    scene_ = pk::make_scene(id, kp_);
    scene_start_ = last_t_ms_;
    cur_id_ = id;
    if (!scene_->init(count_, canvas_.S)) {
      ESP_LOGW(TAG, "no memory for scene %d (%d)", id, count_);
      delete scene_;
      scene_ = nullptr;
      return false;
    }
    canvas_.clear_all();
    return true;
  }

  // The beat (the LVGL timer, every 40 ms): move the scene on, paint the picture, show the changed box.
  void frame(uint32_t now_ms) {
    if (!img_ || !scene_) return;
    const uint32_t began = micros();
    if (!started_) { started_ = true; t0_ = now_ms; last_t_ms_ = 0; }
    const uint32_t t = now_ms - t0_;
    const float dt = (t - last_t_ms_) / 1000.f;
    last_t_ms_ = t;
    if (wechsel_) {
      const int want = (int) ((t / WECHSEL_MS) % SCENES);
      if (want != cur_id_ && !start_scene(want)) return;
    }
    // The time of day for the clock scene: the screen's own clock and zone (tessera::epoch, tessera::local_time),
    // 0 until Home Assistant has set it; then the clock scene shows only its cloud.
    const uint32_t epoch = tessera::epoch();
    if (epoch) {
      const tessera::LocalTime lt = tessera::local_time(epoch);
      scene_->set_clock(lt.hour, lt.minute, true);
    } else {
      scene_->set_clock(0, 0, false);
    }
    canvas_.begin(scene_->clears);
    scene_->frame(canvas_, pal_, t - scene_start_, dt);
    int ax, ay, bx, by;
    if (canvas_.changed(ax, ay, bx, by)) {
      lv_area_t a;
      lv_obj_get_coords(img_, &a);
      lv_area_t box{a.x1 + ax, a.y1 + ay, a.x1 + bx, a.y1 + by};
      lv_obj_invalidate_area(img_, &box);
    }
    if (++frames_ <= 3 || frames_ % 250 == 0)  // ten seconds: what a frame costs, for whoever watches the log
      ESP_LOGI(TAG, "frame %u us (scene %d, count %d)", (unsigned) (micros() - began), cur_id_, count_);
  }

  lv_timer_t *timer_ = nullptr;
  lv_obj_t *img_ = nullptr;
  lv_image_dsc_t dsc_{};
  uint16_t *pixels_ = nullptr;
  pk::Canvas canvas_;
  pk::Palette pal_;
  pk::Scene *scene_ = nullptr;
  pk::KugelParams kp_;
  int w_ = 0, h_ = 0, count_ = 400, scene_id_ = 0, cur_id_ = -1, color_mode_ = 0;
  bool wechsel_ = false, started_ = false, ent_valid_ = false;
  float hue_opt_ = 195.f, sat_opt_ = 1.f, ent_hue_ = 195.f, ent_sat_ = 1.f;
  uint32_t t0_ = 0, last_t_ms_ = 0, scene_start_ = 0, frames_ = 0;
};

void Partikelkugel::setup() {
  add_saver("kugel", tessera::SaverStep::OWN, []() { return new KugelSaver(); });
}

}  // namespace esphome::partikelkugel
