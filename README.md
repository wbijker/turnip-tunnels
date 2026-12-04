# Turnip Tunnels

A 2D dig-and-trap puzzle game in C with [raylib](https://www.raylib.com/). You are a digger in a
hard hat. Collect every turnip on the level, keep away from the stoats, and climb out of the top
by the ladder that appears when the last turnip is yours.

![A level in play](docs/play.png)
![The start menu](docs/menu.png)

## Build and run

```
make run     # first build fetches and compiles raylib 5.5 into vendor/
make test    # headless rules test (./tunnels --selftest)

make build macos:silicon   # dist/macos-silicon/Turnip Tunnels.app (Apple Silicon, macOS 11+)
make build macos:intel     # dist/macos-intel/Turnip Tunnels.app (Intel, macOS 10.13+)
make build                 # both
```

Needs a C compiler, `make` and `git`. Tested on macOS; the Makefile also has Linux link flags.

## Controls

| Key | Gamepad | Action |
| --- | --- | --- |
| Arrows or `W` `A` `S` `D` | D-pad or left stick | Walk, climb roots, swing along vines. Down lets go of a vine |
| `Z` or `Q` | Left shoulder or X | Dig the earth below and to the left |
| `X` or `E` | Right shoulder or B | Dig the earth below and to the right |
| `R` | Back | Stuck? Restart the level, at the cost of a life |
| `P` | Start | Pause |
| `M` | | Sound on or off |
| `F` | | Full screen or a window (the game starts full screen) |
| Esc | | Back to the menu; from the menu, quit |
| Enter or Space | A | Start; on the menu, Left and Right choose the starting level |
| `1` `2` `3` `4` | | On the menu: dig alone, two at this keyboard, host a network game, join one |

## Rules

- There is no jump. You get about by walking, climbing roots, swinging hand over hand along
  vines, and falling. Falls never hurt, and you cannot steer one.
- You dig the earth diagonally below you, never straight down, and only earth with nothing on
  it. Rock cannot be dug.
- A hole fills in again after nine seconds. Be out of it by then.
- Some earth is loose: it looks sound, and you fall straight through.
- A stoat's touch costs a life. Stoats do not see open holes, so they walk into them and get
  stuck. You can cross on a stuck stoat's head. If the hole closes on it, it is buried and comes
  back at the top of the screen; otherwise it climbs out after a few seconds.
- Stoats pick up turnips and drop them when they fall into a hole.
- You start with five lives and earn one for each level. Turnip 100, trapping a stoat 50,
  burying one 100, finishing a level 1000. After the sixth level the set starts again with
  quicker stoats. The best score is saved.

## Two players

Two diggers work the same level together. They share the lives and the score: either one being
caught or buried costs a life and starts the level again, and either one climbing out finishes
it for both. Stoats go for whichever digger is nearer. The second digger wears an orange shirt.
Two-player games do not count towards the best score.

**At one keyboard** (`2` on the menu, or `./tunnels --two`): the first digger has `W` `A` `S` `D`
with `Q` and `E` to dig, the second the arrows with `,` and `.` to dig. A gamepad plays the second
digger; with two gamepads, the first pad plays the first.

**Over the local network**: one chooses **host a network game** (`3`) and waits; the other
chooses **join a network game** (`4`), picks the host from the list (or types the address the
host's screen shows) and presses Enter. `./tunnels --host` and `./tunnels --join <address>` do
the same without the menu. The host picks the starting level and plays the first digger; each
player uses the full one-player controls.

- If the guest leaves, the host carries on alone. If the host leaves, the game ends for the guest.
- There is no pause in a network game. After a game over the host starts the next one.

The host runs the game and sends the state of play to the guest over TCP port 47810; hosts
announce themselves on UDP port 47811. The state is packed to about 200 bytes a frame (the level's
tiles are never sent, only what changes), and a state is skipped rather than queued behind one
that has not gone yet. The guest does not wait for the host's word to see its own controls take
hold: it plays the game on from each state it is sent. macOS may ask each player to allow local
network access. Both players need the same build. Local network only, not the internet; macOS
and Linux only.

## Code

| File | What is in it |
| --- | --- |
| `src/main.c` | Window, keyboard and gamepad input, menu, host and join screens, pause, best score |
| `src/game.c` | Rules: movement on the grid, digging, holes, stoats, lives |
| `src/levels.c` | The levels, as rows of text |
| `src/render.c` | All drawing: tiles, digger, stoats, HUD, menu, app icon |
| `src/net.c` | Two-player networking: sockets, finding hosts, the packed state of play, the guest playing on ahead |
| `src/sound.c` | Sounds, synthesised at start-up (no audio files) |
| `src/selftest.c` | Headless tests of the rules, that every level can be finished, and a host and guest over loopback |

Levels are plain text in `src/levels.c` (the legend is at the top of the file); add one and
`make test` checks it can be finished. `./tunnels --shot name.png [level] [frames]` saves a picture.
