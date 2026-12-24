# Particle sphere (Partikelkugel)

A screensaver step of its own for Tessera, in cyan to violet on black, with six scenes:

| Scene | What | Amount means |
|---|---|---|
| Particle sphere | a cloud of light points gathers into a turning, pulsing sphere and dissolves (the original) | points |
| Lorenz attractor | the attractor as a trail of line pieces, turning | line pieces |
| Harmonograph | a damped Lissajous curve that slowly changes | line pieces |
| Shapes | points that flow from sphere to torus to cube to knot | points |
| Flow field | short-lived particles in a flow field, trails by darkening the picture | particles (a third of the number) |
| Clock | the time of day as 5x7 digits made of particles, hours above minutes (cloud 4 s, forming 2.2 s, clock 9 s, dissolving 2.2 s) | points |

**Change** shows all six in turn, 90 seconds each. **Amount**: 400 (default), 600, 800, 1000 or 1200.

The clock takes the time from the screen itself (`tessera::epoch()`, `tessera::local_time()`: the screen's own clock and the time zone Home Assistant gave it, the one Tessera's own clock shows). A new minute is taken up in the cloud phase of the next round. Until the screen has its time, the clock scene shows only the cloud.

## Colours

- **Colour from**: the scene's own colours, a fixed hue, or **the colour of the entity** chosen for the step.
- **Hue**, **Saturation**, **Brightness**, **Colour range** (how far the colours spread around the hue; 0 is one colour).
- With Colour from = entity, the step's entity gives the hue: a **light** (its `hs_color`, else `rgb_color`; a white
  light gives white, an off light the Hue option), an **input_number** or **sensor** with a number 0 to 360 in its state, an
  **input_text** or **sensor** with `#rrggbb` in its state. Choose the entity in the Screensaver card instead of `sun.sun`;
  `sun.sun` has no colour, so the options decide.
- Only the Particle sphere has the options Cloud, Sphere, Turn and Pulse (7 s, 0.45 rad/s, 10 % and so on as before).

## Warning: the timer is NOT covered by the plugin API

The plugin API (0.29) gives a screensaver `on_tick` once a second and `Plugin::on_interval` every 250 ms; faster
animation is listed as "Cannot, yet" in docs/LIMITS.md. This plugin therefore runs **its own LVGL timer of 40 ms**
(25 pictures a second), made in the saver's `show()` and deleted in its destructor (`partikelkugel.cpp`, `timer_`),
as Tessera's own energy card does (`energy_view.cpp`, `FRAME_MS = 40`).

**Built and checked against:** Tessera app 0.4.x, firmware `smart_display` 0.71, plugin API 0.29, LVGL 9, bench build
with ESPHome 2026.11. A Tessera update that changes how a saver's glass is made or deleted (`plugin_host.cpp`
`saver_show`/`saver_end`) or LVGL's timer/image API can break it. If a build fails or the screen misbehaves after an
update, look at the timer and the image object first, then remove the plugin from the screen and build again.

## How it is drawn

One RGB565 picture of the whole glass in PSRAM (460 KB on 480 x 480), painted by the CPU and shown as one LVGL image;
only the box the points covered is cleared and invalidated. The scenes keep at most 1200 points of 12 to 68 bytes. The points move
by 1/60 s physics steps between pictures. Needs PSRAM. If a frame takes longer than 40 ms the rate drops; the log
prints `frame N us` every ten seconds. Fewer (the Amount option) is the first remedy.

## Set up

1. Add the plugin to a screen in Tessera. The screen builds once.
2. Open the screen's **Settings** and the **Screensaver** card. Turn on **Show in standby** (and **Auto standby**).
3. Put **Particle sphere** into the order of steps. It asks for an entity: `sun.sun`, or a light, input_number, input_text or sensor for the colour.
4. Choose the scene, the amount and the colours in the same drawer.

## Good to know

- A screen without the plugin skips the step and shows the next one.
- The sphere moves itself, so the screen does not shift it a millimetre every minute.

## Tested on

Guition ESP32-S3-4848S040 (480x480, 8 MB PSRAM), firmware 0.80.0, plugin API 0.35, 400 points at 25 fps. The other
amounts (600 to 1200) and the other scenes were checked on the bench only; on the panel a larger amount may need more
time per picture than the 40 ms of the timer. Other boards are untested.

## Maintenance

Best effort, as is. This is a hobby plugin made for two panels at home. Issues are welcome, but I do not promise fixes or
updates for new Tessera releases. A fork is just as welcome.

## Auf Deutsch (kurz)

Ein eigener Bildschirmschoner-Schritt mit sechs Szenen: Partikelkugel, Lorenz-Attraktor, Harmonograph, Formen,
Flow Field und eine Uhr aus Partikeln (Stunden oben, Minuten darunter). Die Szene "Wechsel" zeigt alle nacheinander,
je 90 Sekunden. Menge 400 bis 1200 (Vorgabe 400). Die Farbe kommt aus den Optionen (Farbton, Sättigung, Helligkeit,
Farbspanne) oder live aus der gewählten Entität: eine Lampe (`hs_color` oder `rgb_color`), ein `input_number`
(Zahl 0 bis 360) oder ein `input_text` (`#rrggbb`). Szene, Menge und Farbe stellst du im Tessera-Editor um (Bildschirm,
Bildschirmschoner, Partikelkugel, Optionen), nicht per Home-Assistant-Entität.

**Achtung:** Das Plugin startet einen eigenen LVGL-Timer mit 40 ms (25 Bilder pro Sekunde). Das deckt die Plugin-API
nicht ab. Ein Tessera-Update kann das brechen. Getestet auf dem Guition ESP32-S3-4848S040.

**Pflege:** Ohne Gewähr, nach bestem Wissen. Ein Hobby-Plugin für zwei Panels zuhause. Issues sind willkommen, aber
Fixes oder Updates für neue Tessera-Versionen sind nicht zugesagt. Forks sind willkommen.
