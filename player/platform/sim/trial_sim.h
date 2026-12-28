/* trial_sim.h - made-up trial start of the NW-A55 for the browser.
 *
 * Plays the part of the boot script S00a55-trial: counts in the same files and
 * "saves" the confirmation.  Chosen in the address of the page, passed on as
 * environment variables:
 *   ?trial=ok       a confirmation succeeds after 2 s
 *   ?trial=fail     it does not
 *   ?trial=late     it does not, but the confirmation turns up 5 s later
 *   ?trial=stopped  nobody counts
 *   &left=70        seconds to begin with (default 300)
 * Without ?trial= there is no trial start. */
#ifndef PLAYER_SIM_TRIAL_SIM_H
#define PLAYER_SIM_TRIAL_SIM_H

void trial_sim_start(void);     /* before the daemon */
void trial_sim_poll(void);      /* once per main loop */

#endif /* PLAYER_SIM_TRIAL_SIM_H */
