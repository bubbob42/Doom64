# Concept: a joystick or CD32 pad in the joystick port

Status: concept 2026-11-17, written onto branch `joy-j1` overnight and
built there (the user, 2026-11-16: "continue implementing through the
night"; the open todo list: "Joystick and pads: not supported"). The
questions carry the recommendation taken; the user reviews the branch.

## What there is

- lowlevel.library (V40, in every 3.1+ ROM set): `ReadJoyPort(1)` gives
  a joystick's directions and fire, or a CD32 pad's seven buttons.
- The engine's own gamepad path (upstream's SDL3 code, `g_actions.c`):
  `ev_gamepaddown`/`ev_gamepadup` events run the action list bound to the
  button (`GamepadActions`, 60 slots); the menus turn the same events into
  keys (`I_JoystickToKey`). Upstream's buttons have no names, so the
  console's `bind` cannot reach them and nothing is bound by default.
- GLTron for AmigaOS (`../GLTron/amiga/joy_amiga.c`) and memory
  lowlevel-mouse-port: port 0 is never read (lowlevel's autosense left on
  the mouse port broke a held left button after the program ended), port
  1 is read only once something is there and its type is then locked;
  at the end port 1 to autosense, port 0 to the mouse.

## What the game does

- Port 1 at the start: a joystick or a CD32 pad (logged); nothing there:
  looked at again every two seconds (a pad plugged in later).
- Every direction and button is a gamepad button with an action from a
  variable (archived in config.cfg, changed at once):

      i_joyup      +forward       i_joyred      +fire
      i_joydown    +back          i_joyblue     +use
      i_joyleft    +left          i_joygreen    prevweap
      i_joyright   +right         i_joyyellow   nextweap
      i_joyreverse +strafeleft    i_joyforward  +straferight

  The stick works as the cursor keys do, with their acceleration, so a
  digital stick can aim; Shift (run) and the rest still apply.
- The menus: the stick moves the cursor, red is Return, blue Backspace,
  Play Escape; in the game Play opens the menu.
- `Doom64JoyFake=<tic>:<hex>,...` (a test aid): a made-up CD32 pad whose
  `ReadJoyPort` bits change at those game tics; the log says where the
  player ended up.

## Questions, with the recommendation taken

1. Port 1 only (port 0 stays the mouse's). *Taken.*
2. Directions as the cursor keys' actions (acceleration) rather than
   upstream's analog stick path (a fixed turn speed). *Taken.*
3. The buttons as above; a one-button joystick fires only (Use stays on
   Space/E). *Taken.*
4. Bindings by variables (`i_joyred "+fire"`), not `bind` names. *Taken.*

## Tests

- FS-UAE `JoyFake`: MAP01 twice with the made-up pad, idle and with fire,
  turn right, walk: 3 bullets fewer, the view turned clockwise, the player
  moved, alive (MEASURED 2026-11-17).
- FS-UAE with `joystick_port_1 = keyboard` and `joystick_port_1_mode =
  cd32 gamepad`: "a CD32 pad in the joystick port"; with nothing there:
  "nothing in the joystick port".
- A real joystick and CD32 pad: the user.
