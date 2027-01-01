/* WaveX Mini / wavexradio.com: stand-in registers for the updater (src/wavex/fup/blob.c) on a PC: every read and write
 * goes to the model in tests/host/fup_host.cpp */
#ifndef BSP_AC695N_H
#define BSP_AC695N_H
#include <stdint.h>
uint32_t hw_get(uint32_t a);
void hw_put(uint32_t a, uint32_t v);
struct Reg {
	uint32_t a;
	operator uint32_t() const { return hw_get(a); }
	void operator=(uint32_t v) const { hw_put(a, v); }
	void operator|=(uint32_t v) const { hw_put(a, hw_get(a) | v); }
	void operator&=(uint32_t v) const { hw_put(a, hw_get(a) & v); }
};
#define REG32(x) (Reg{ (uint32_t)(x) })
struct Port { Reg OUT, IN, DIR, DIE, PU, PD; Port *operator->() { return this; } };
#define PORT(b) (Port{ { b }, { b + 4 }, { b + 8 }, { b + 12 }, { b + 16 }, { b + 20 } })
#define GPIOA PORT(0x1E5000u)
#define GPIOB PORT(0x1E5040u)
#define SPI1_BASE 0x001E1D00u
#define P33_PR_OUT 0x8099u
#define P33_PR_DIR 0x809Au
uint8_t P33_Read(uint16_t r);
void P33_Write(uint16_t r, uint8_t v);
static inline void P33_Or(uint16_t r, uint8_t v) { P33_Write(r, P33_Read(r) | v); }
#endif
