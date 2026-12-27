/* The network, as the UI sees it: bring Wi-Fi up while the chat is open, drain the message
   ring the firmware fills (the phone page drives the conversation through the device), take a
   fresh NTP time. Pure data, no platform headers here: firmware/main/net.c implements it. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { NET_OFF, NET_AP, NET_CONNECTING, NET_CONNECTED, NET_ERROR } net_state_t;

void net_start(void);          /* once from app_main: load the credentials, stay OFF until asked */
void net_set_active(bool on);  /* the chat app opened/closed: Wi-Fi up, NTP sync, server up */
net_state_t net_state(void);
const char *net_ip(void);      /* "0.0.0.0" until there is one */
const char *net_hint(void);    /* a human hint for the screen ("подключись к Wi-Fi JARVIS...") */

int net_seen(void);            /* messages ever pushed (the ring keeps the last ones) */
bool net_msg(int i, int *role, char *out, int cap); /* role 0 = user, 1 = jarvis; false if gone */

bool net_time_ready(void);     /* NTP landed a fresh wall clock */
int64_t net_take_time(void);   /* local unix seconds, clears the flag */
