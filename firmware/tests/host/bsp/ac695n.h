/* WaveX Mini / wavexradio.com: the host tests' stand-in for src/open/bsp/ac695n.h: the GPIO ports are an array. */
#ifndef BSP_AC695N_H
#define BSP_AC695N_H
#include <stdint.h>
typedef struct {
	volatile uint32_t OUT, IN, DIR, DIE, PU, PD;
	uint32_t pad[10];          /* a port every 0x40 bytes, as on the chip */
} GPIO_Port_t;
extern GPIO_Port_t host_gpio[4];
#define GPIO_PORTA_BASE ((uintptr_t)&host_gpio[0])
#define GPIOA (&host_gpio[0])
#define GPIOB (&host_gpio[1])
#define GPIOC (&host_gpio[2])
#define GPIOD (&host_gpio[3])
#define IO_PORTA(n) (0u + (n))
#define IO_PORTB(n) (16u + (n))
#define IO_PORTC(n) (32u + (n))
#define IO_PORTD(n) (48u + (n))
#endif
