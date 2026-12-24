# Changelog

## 0.3.0
- Six scenes: Particle sphere (as before), Lorenz attractor, Harmonograph, Shapes (sphere, torus, cube, knot), Flow
  field and Clock (the time as particles); or all six in turn (Change, 90 s each). Option Scene, default Particle sphere.
- Amount: 400, 600, 800, 1000 or 1200 (1600 is gone; a saved 1600 reads as 1200). Default 400.
- Colours: Colour from (own, fixed hue, colour of the entity), Hue, Saturation, Brightness, Colour range. The step's
  entity may now be a light, an input_number, an input_text or a sensor as well as sun.sun; with Colour from = entity a
  light's colour (hs_color or rgb_color), a number 0 to 360 or a text #rrggbb in its state sets the hue.
- The options Forming and Dissolving are gone (fixed at 2.5 s and 2 s) to stay within the 12 options of a saver.
- The picture and the physics of the Particle sphere are unchanged at the default colours.

## 0.2.0
- Own LVGL timer of 40 ms (25 pictures a second) instead of Plugin::on_interval (4 a second). Not covered by the plugin API.

## 0.1.0
- First version: a screensaver step of its own. A cloud of up to 1600 light points gathers into a turning, pulsing
  sphere and dissolves again. Options: points, the four phases in seconds, turn, pulse, dim at night.
