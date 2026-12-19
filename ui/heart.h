/* The heart: the arc reactor character screen. Portable LVGL code, shared by the simulator
   and the firmware. The reactor pulses like a heartbeat, flashes on a tap (a power surge),
   flickers when shaken, lights its windows one by one on wake, and sleeps like Pip did:
   left alone the screen dims and goes dark, and a touch, a button, picking it up or turning
   it over wakes it again. */
#pragma once
#include "lvgl.h"
#include "reactor.h"
#include <stdbool.h>
#include <stdint.h>

enum { HEART_BTN_PWR, HEART_BTN_BOOT }; /* the top and the bottom side keys */
enum { HEART_GAME_WON, HEART_GAME_LOST, HEART_GAME_RECORD };

void heart_create(lv_obj_t *parent);
void heart_imu(float ax, float ay, float az, float dt); /* accelerometer in g, device axes */
void heart_on_swipe(void (*cb)(int dir));            /* a quick horizontal flick: -1 left, +1 right */
void heart_seen(void);                              /* someone touched it or pressed a key: wake up */
void heart_wake_up(void);                           /* power-on: the ignition sequence */
void heart_wake(void);                              /* something to look at: light up */
void heart_power(int seconds);                      /* sleep after this long alone; 0 = never */
int heart_power_after(void);
void heart_hold_awake(bool on);                     /* an app that is there to be looked at keeps it awake */
int heart_display_level(void);                      /* the panel: 0 off, 25 dimmed, 100 */
bool heart_display_on(void);
void heart_eco(bool on);                            /* energy saving: fewer frames */
bool heart_eco_on(void);
bool heart_mic_wanted(void);                         /* false on the heart screen: the mic may sleep */
void heart_battery(int pct, bool charging);
void heart_shake_ok(bool ok);                       /* false while an app wants the shakes for itself */
void heart_game(int result);                        /* HEART_GAME_*: won, lost, a new best */
void heart_alarm(void);                              /* the timer rang: a big surge over the heart */
void heart_status(void);                            /* the bottom key: a plate with battery and uptime */
float heart_frame_ms(void);                         /* smoothed frame time, for the log */
int heart_steps(void);                              /* today's steps, for the clock app */
