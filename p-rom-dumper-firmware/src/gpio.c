#include "gpio.h"

void GPIORCCInit() {
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                            RCC_APB2Periph_GPIOC | RCC_APB2Periph_GPIOD,
                        ENABLE);
}

void GPIOInitPin(GPIOPin pin, GPIOSpeed_TypeDef speed, GPIOMode_TypeDef mode) {
  GPIO_InitTypeDef init = {0};
  init.GPIO_Pin = pin.pin;
  init.GPIO_Speed = speed;
  init.GPIO_Mode = mode;
  GPIO_Init(pin.port, &init);
}

void GPIOWritePin(GPIOPin pin, bool value) {
  GPIO_WriteBit(pin.port, pin.pin, value ? Bit_SET : Bit_RESET);
}

bool GPIOReadPin(GPIOPin pin) {
  return GPIO_ReadInputDataBit(pin.port, pin.pin) == 1;
}