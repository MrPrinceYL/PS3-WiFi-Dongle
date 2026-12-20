/* Network-stack binding of the module (net.c) and what it shares with mod.c. */
#ifndef RTNET_H
#define RTNET_H
extern struct rt2x00_dev mod_dev;   /* mod.c */
extern struct rt5370_sta mod_sta;   /* mod.c */
extern struct net_state ns;         /* net.c */
/* Starts the worker: firmware, chip, radio, then the jupiter hooks; 0 or thread error. */
int net_start(struct rt_ctx *c);
/* Stops the worker and removes the hooks: 0, or -16 if it does not leave in time. */
int net_stop(void);
int net_running(void);
long net_cable_cfg(unsigned long long obj, unsigned long long port, unsigned long long *status);
void net_force_redirect(unsigned int ms);
unsigned int net_capture(unsigned int k, unsigned char *out);
long net_inject(const unsigned char *f, unsigned int len);
unsigned int net_plog(unsigned char *out, unsigned int room);
#endif
