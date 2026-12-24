/* openvelo: who is using the Wi-Fi radio. One function at a time turns it on: it claims the radio first and releases it
 * when it has finished with it, off or left on for the idle link. Plain atomic value, no lock: safe from any
 * task. ov_net.c is pure C (tested on the PC).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "ov_wifi.h"

typedef enum {
    OV_NET_FREE,
    OV_NET_TIME,       /* wifi_aid: network time, GPS help */
    OV_NET_SCAN,       /* ov_scan: networks nearby */
    OV_NET_MAPS,       /* ov_mapnet: maps, update */
    OV_NET_PHONE,      /* ov_upload: our own network for the phone */
    OV_NET_KEEP,       /* the idle link to a saved network: gives way to all the others */
} ov_net_user_t;

bool ov_net_claim(ov_net_user_t who);      /* false: taken, also when `who` already has it */
/* The same, asking again up to `tries` times while the radio is taken. pause(arg) waits between two of them; false = give up. */
bool ov_net_claim_wait(ov_net_user_t who, int tries, bool (*pause)(void *arg), void *arg);
/* Only the claim; whoever may have the radio on uses ov_net_end(). No effect if `who` does not have it. OV_NET_KEEP: also
 * says that its task has let go, whoever has the radio now, so only that task may call it. */
void ov_net_release(ov_net_user_t who);
ov_net_user_t ov_net_user(void);
bool ov_net_in_use(void);                  /* by a function; the idle link does not count */

/* The idle link. The others claim the radio over it and get it at once; its task sees that ov_net_user() is no longer
 * OV_NET_KEEP and ends with ov_net_keep_end(). Until then ov_net_sta_on() and ov_net_ap_on() of the new user wait. */
bool ov_net_keeping(void);                 /* its task has not let go yet */
/* for ov_net_esp.c: while the task has not let go, and `who` has claimed the radio over it. false: not so (any more) */
bool ov_net_hand_over(ov_net_user_t to);   /* the task lets go, the radio stays on */
bool ov_net_decline(ov_net_user_t who);    /* `who` gives up, the task turns the radio off */
/* The way back: a function that ends while joined leaves the radio on and parked, of OV_NET_KEEP but with no task yet. The
 * tick of the idle link adopts it, to keep it or to turn it off; a function that claims it first uses it at once. */
bool ov_net_park(ov_net_user_t who);       /* for ov_net_esp.c. false: `who` does not have it, or the task has not let go */
bool ov_net_adopt(void);                   /* true: the caller is now that task, and must end with ov_net_keep_end() */
esp_err_t ov_net_keep_on(void);            /* like ov_net_sta_on(), only for that task */
void ov_net_keep_end(void);                /* its last call, instead of ov_net_end(): on for the new user, else off */

/* The idle link lent to one job of ours that works by itself: the radio stays of OV_NET_KEEP, so a function that claims it
 * still gets it at once. The task of the link lends it once joined and has it back before it lets go of the radio. */
void ov_net_lend(void);
bool ov_net_reclaim(void);                 /* false: still in use; the job is told, ask again */
bool ov_net_lent(void);                    /* there to be borrowed */
bool ov_net_borrow(void);                  /* true: until ov_net_give_back() the network does not go away by our doing */
bool ov_net_borrow_ok(void);               /* asked by the borrower between two steps; false: give it back */
void ov_net_give_back(void);

/* The radio itself, in ov_net_esp.c. Only between claim and release, all from the same task. */
/* Ready to search or join, perhaps already joined (see ov_net_sta_linked). On an error everything is off again, or, with
 * ESP_ERR_TIMEOUT, the task of the idle link has not let go, or `keep` (may be NULL), asked meanwhile, said false. */
esp_err_t ov_net_sta_on(bool (*keep)(void *arg), void *arg);
/* ESP_ERR_TIMEOUT: refused, or no answer in time; the attempt is over and another network can be tried.
 * Any other error: the call itself failed. The radio stays on. `keep` (may be NULL) is asked about four times a second:
 * false gives up, as at the end of the time. Joined to that network already: ESP_OK at once; to another one: leaves it. */
esp_err_t ov_net_sta_join(const char *ssid, const char *pass, unsigned timeout_ms, bool (*keep)(void *arg), void *arg);
bool ov_net_sta_linked(void);              /* joined, and the link has not dropped since */
const char *ov_net_sta_ssid(void);         /* the network joined last, "" = none */
bool ov_net_quiet(void);                   /* off, and still claimed, so that nobody turns it on; false: the idle link has not let go */
void ov_net_sta_fast(void);                /* no power saving, for downloads; until ov_net_end */
esp_err_t ov_net_scan(ov_wifi_seen_t *list, int *count, int max);   /* networks nearby, strongest first; takes seconds */
/* our own network, WPA2, for one phone at a time; `phone` is told when it joins and leaves, from the event task.
 * `keep` and errors as for ov_net_sta_on(). */
esp_err_t ov_net_ap_on(const char *ssid, const char *pass, void (*phone)(bool joined), bool (*keep)(void *arg), void *arg);
/* Joined to a network: left on for the idle link (ov_net_park). Else everything off, the icon too, then release; also when
 * nothing was turned on. */
void ov_net_end(ov_net_user_t who);
