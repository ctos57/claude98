#ifndef PIM_WIN9X_RAND_H
#define PIM_WIN9X_RAND_H
#ifdef __cplusplus
extern "C" {
#endif
unsigned long pim_win9x_rand_gen(void);
int pim_win9x_rand_gen_block(unsigned char* output, unsigned int sz);
#ifdef __cplusplus
}
#endif
#endif
