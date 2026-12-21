# Resonant

Press **F10** in a loaded level to open up the menu

| Key | Action |
| --- | --- |
| F4 | Next page of event listeners |
| F5 | Include hidden entities |
| F6 | Toggle trigger volumes independently of the other HUD layers |
| F7 | Cycle all → enter/exit → script links → hazards → load/transition → saved |
| F8 | Toggle the lower-left trigger details, including while F10 is closed |
| F9 | Cycle trigger and spawn range: 15, 35, 75, 150 and 300 m |
| F10 | Open the compact tools menu and free the mouse. Press F10 again or click × to return keyboard and mouse control to the game |
| Ctrl + wheel up/down | Select the previous/next matching trigger in view, wrapping at either end |
| Ctrl + middle mouse | Resume automatic focus |
| Ctrl + S | Bookmark or remove the focused trigger |
| Ctrl + B / Ctrl + L | Toggle saved-only / load-related-only view |
| Ctrl + T | Sort by crosshair, distance, name or loads first |
| Ctrl + 1–4 / Alt + 1–4 | Save / restore position, gravity shift and camera in a numbered slot |
| Ctrl + N | Toggle noclip. Fly with WASD, local up/down with E/Q, Shift for 4× speed |
| Hold LMB or RMB in noclip | Either button gives 10× speed, both give 100×. Stacks with Shift |
| Ctrl + M | Toggle both speedometers; select individual readings in **Player** |
| Ctrl + E / Ctrl + F | Toggle enemy spawn markers / fight status and wave counters in **Combat** |
| Ctrl + C / Ctrl + G | Toggle collision geometry / cycle 5, 10, 20 and 35 m radii. Ctrl+C copies text while F10 is open |

## Triggers

**F10 → Triggers** shows visible and saved trigger counts, filters, shortcuts
and collision statistics. Look toward a volume to focus it. **Draw trigger
details** shows its name, distance, ID, events and listeners even after you
switch tabs or close F10. “Inside” comes from the avatar's physics overlap.

- **Blue:** regular trigger. 
  **Green:** script or event link.
  **Gold:** avatar overlap. 
  **Red:** hazard-related.
  **Gray:** hidden trigger. 
  **Violet:** load-related.
- **Hidden** Hidden trigger may still fire.

- `Kill handler`, `Enemy kill handler`, `Toxic surface` and `OOB script` mean
  that a matching script registered a relevant event. Victim selection and
  conditions are up to the script. `Hazard?` is inferred from a name alone.
  `Physics OOB` is a rigid-body boundary.

- Boxes show oriented collision bounds through geometry. Names, bookmark
  status and distances appear in the detail panel instead of floating over
  the boxes. Entities without bounds are listed as **Point** when selected.

- Collision uses nearby PhysX scene-query geometry: cyan for static, orange
  for dynamic and gray for query-only shapes. Physics triggers are excluded.
  A limit indicator appears if the shape, triangle or line budget is reached.