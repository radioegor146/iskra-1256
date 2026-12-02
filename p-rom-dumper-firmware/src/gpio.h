#ifndef GPIO_H_
#define GPIO_H_

#include <ch32v10x.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
  GPIO_TypeDef* port;
  uint16_t pin;
} GPIOPin;

#define MAKE_PIN(port_v, pin_v) { .port = port_v, .pin = pin_v }

void GPIORCCInit();

void GPIOInitPin(GPIOPin pin, GPIOSpeed_TypeDef speed,
                 GPIOMode_TypeDef mode);
void GPIOWritePin(GPIOPin pin, bool value);
bool GPIOReadPin(GPIOPin pin);

#endif