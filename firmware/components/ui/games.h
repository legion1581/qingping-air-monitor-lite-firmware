// Games on the screen, started from the settings menu (Games). Each runs in the ui task until
// the player leaves (a long press in the middle while no round is on) or nothing touches the
// strip for a minute, then returns.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// True while a firmware update installs (ui.c): a game then steps aside for the update screen.
bool ui_updating(void);

// Robo Run: a robot runs along the ground; a touch anywhere jumps (hold for a higher jump) and
// a second one in the air fires the jets. Crates, pits, drones, coins, a shield; day and night.
void game_run(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_run_best(void);

// Bounce Ball: knock out a wall of bricks with a ball; the paddle at the bottom follows the
// finger along the strip. Nine walls, two-hit bricks, falling capsules (wide, more balls, slow,
// fire, a spare ball).
void game_ball(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_ball_best(void);

// Highway: drive down a four-lane road; your car follows the finger along the strip and weaves
// through slower traffic. Coins, close calls, nitro, a shield, cars that change lanes.
void game_road(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_road_best(void);

// Sky Hop: a drone flies through the gaps between towers; a finger landing on the strip gives
// it a lift. Coins, a bonus for the middle of a gap, a shield, drifting gaps, medals.
void game_sky(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_sky_best(void);

// Star Guard: a ship at the bottom fires on its own and follows the finger along the strip;
// rocks drift down and break into smaller ones when shot. Three ships; the best is kept.
void game_star(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_star_best(void);

// Bubble Pop: slide to aim, lift the finger to shoot; three of a kind pop and what hung on them
// falls. New rows push in after a few misses; a big drop earns a bomb.
void game_bubble(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_bubble_best(void);

// Robo Sling: fling round robots at forts of tumbling blocks and knock out the drones inside; one
// slide sets the angle, the next the pull, and a touch in flight sets off the robot's trick.
void game_sling(QueueHandle_t touch_q, uint8_t *fb, void (*show)(const uint8_t *fb));
int game_sling_best(void);
