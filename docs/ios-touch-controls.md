# iOS touch controls

The native overlay feeds the same `input::PadState` used by Apple GameController input. `gfx/input.mm`
merges the touch state before `VPADRead` and `KPADReadEx`; the existing HLE code performs the Wii U
GamePad and Pro Controller structure mapping. Touch controls therefore use Nintendo button positions
and do not patch translated game functions or bypass padscore/VPAD.

The on-screen map is A/B/X/Y in the Nintendo diamond, left and right sticks, four-way D-pad, L/R,
ZL/ZR, and Plus/Minus. Buttons are held until their particular UIKit touch ends or is cancelled.
Each touch has its own identity, so separate fingers can hold buttons and move both sticks together.
Sticks are radial, normalized, dead-zoned, sensitivity-scaled and recentered as soon as their owning
touch ends.

The GamePad touchscreen remains a separate path. Touches that begin outside the control circles pass
through to `WWMetalView` and the existing GamePad touchscreen emulation. This keeps the game's touch
screen available for inventory, item selection, map and other GamePad interactions; the opening
cutscene does not exercise those later flows, so their physical gameplay behavior remains to be tested.

The gear opens a UIKit settings sheet. Opacity, size, sensitivity, dead zone, visibility, controller
auto-hide and manual visibility override persist in app preferences. Phone and tablet layouts have
separate normalized positions within each device's safe area. Layout editing captures the whole screen,
so dragging controls cannot send gameplay input; drag a control to reposition it and tap Done to save.

Apple GameController remains unchanged. A connection event updates overlay visibility immediately and
clears active touch state when auto-hide applies. A disconnect makes the overlay available again without
restarting the app. Scene suspension, cancellation and orientation/bounds changes also clear the touch
state. The pure model tests cover input mapping, multiple identities, cancellation, dead zones, editing,
visibility, persistence and safe-area geometry; they do not replace physical-device gameplay testing.

## WindCrafter HD test controls

The experimental WindCrafter iOS build adds a five-button row above the existing overlay. The
**Minecraft** button toggles block mode; **Place**, **Break**, **‹ Slot**, and **Slot ›** appear while
the mode is on. Each control has an accessibility label and accepts a separate touch, so the left
stick can keep moving Link while another finger places or breaks a block. These buttons send actions
to the same native WindCrafter adapter as keyboard input; with Minecraft mode off, existing Zelda
buttons keep their original behavior. This temporary row is not part of the ordinary touch layout
editor. The combined game has not yet been validated on an iPhone.
