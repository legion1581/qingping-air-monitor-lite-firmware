# Games

Seven small games for the touch strip on top: **Settings → Games**. Best scores are kept.
Hold the middle of the strip to leave a game when no round is on.

## Robo Run

<img align="right" width="300" src="../assets/games/robo-run.gif" alt="Robo Run: the robot jumps crates and pits at night, with a shield on">

Run as far as you can, over crates and pits and past drones, by day and by night.

- **Touch**: jump. **Hold**: jump higher. **Touch again in the air**: a boost from the jets.
- Pick up whole coin chains for more points.
- **S** is a shield: it takes one hit for you.

<br clear="right">

## Bounce Ball

<img align="right" width="300" src="../assets/games/bounce-ball.gif" alt="Bounce Ball: the ball breaks bricks, a capsule turns one ball into three">

Clear nine walls of bricks. Some bricks take two hits.

- **Slide**: move the paddle.
- Catch the capsules: **W** wide paddle, **M** more balls, **S** slow, **F** fire ball, **+** a spare ball.

<br clear="right">

## Highway

<img align="right" width="300" src="../assets/games/highway.gif" alt="Highway: the car weaves through city traffic and follows a line of coins">

Weave through the traffic. The road gets faster and the scenery changes.

- **Slide**: pick a lane.
- Coins show a safe way through, and close calls pay extra.
- **N** is nitro, **S** a shield. A blinking car is about to change lanes.

<br clear="right">

## Sky Hop

<img align="right" width="300" src="../assets/games/sky-hop.gif" alt="Sky Hop: a drone flies through the gaps between towers at night">

Fly the drone through the gaps between the towers.

- **Tap**: lift. **Hold**: glide down slowly.
- The middle of a gap pays most. **S** is a shield.
- Medals at 20, 60 and 120 points.

<br clear="right">

## Star Guard

<img align="right" width="300" src="../assets/games/star-guard.gif" alt="Star Guard: the ship shoots asteroids, which break into smaller ones">

Asteroids are coming down, and the guns fire on their own.

- **Slide**: steer the ship.
- Large rocks break into smaller ones, so finish what you start.
- Catch the capsule for a three-way gun. You have three ships.

<br clear="right">

## Bubble Pop

<img align="right" width="300" src="../assets/games/bubble-pop.gif" alt="Bubble Pop: a dotted line shows the shot, matching bubbles pop and the rest fall">

Match three bubbles of a kind to pop them. There is no clock, so take your time.

- **Slide**: aim along the dotted line, off the walls too. **Lift**: shoot.
- What hung on the popped bubbles falls, for double points. Drop six at once and you get a bomb.
- After five shots without a pop a new row pushes in. Keep the bubbles above the dashed line.

<br clear="right">

## Robo Sling

<img align="right" width="300" src="../assets/games/robo-sling.gif" alt="Robo Sling: a robot splits in three and knocks drones off their towers">

Fling robots at 15 forts and knock out the drones inside.

- **Slide**: set the angle. **Slide again**: set the pull. **Touch in flight**: the robot's trick.
- **D** robots dash, **B** robots blow up, **S** robots split in three.
- Glass shatters, wood gives, stone holds, and TNT goes off. A helmet takes two hits, and some drones float.
- Every fifth fort is a checkpoint.

<br clear="right">

## For developers

The clips above are bots playing the real game code on a PC. The same bots check that the games stay fair:

```sh
firmware/test/games/build.sh OUT      # builds one player per game into OUT
OUT/bubble 1 3 60                     # seed 1, three rounds, timing off by up to 60 ms
OUT/sling 1 1 -1                      # checks that every fort stands still and can be beaten
```
