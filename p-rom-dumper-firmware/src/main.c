#include <ch32v10x.h>
#include <debug.h>

#include "usb.h"
#include "gpio.h"
#include "mcu_config.h"

#define ADDRESS_BITS 15
#define DATA_BITS 8

#define TIMEOUT_TICKS 10000

const GPIOPin kAddressPins[ADDRESS_BITS] = {
  MAKE_PIN(X1_15_PORT, X1_15_PIN), // MK/CT

  MAKE_PIN(X1_17_PORT, X1_17_PIN),
  MAKE_PIN(X1_18_PORT, X1_18_PIN),
  MAKE_PIN(X1_19_PORT, X1_19_PIN),
  MAKE_PIN(X1_20_PORT, X1_20_PIN),

  MAKE_PIN(X1_21_PORT, X1_21_PIN),
  MAKE_PIN(X1_22_PORT, X1_22_PIN),
  MAKE_PIN(X1_23_PORT, X1_23_PIN),
  MAKE_PIN(X1_24_PORT, X1_24_PIN),

  MAKE_PIN(X1_25_PORT, X1_25_PIN),
  MAKE_PIN(X1_26_PORT, X1_26_PIN),
  MAKE_PIN(X1_27_PORT, X1_27_PIN),
  MAKE_PIN(X1_28_PORT, X1_28_PIN),

  MAKE_PIN(X1_29_PORT, X1_29_PIN),
  MAKE_PIN(X1_30_PORT, X1_30_PIN),
};

const GPIOPin kDataPins[DATA_BITS] = {
  MAKE_PIN(X1_33_PORT, X1_33_PIN),
  MAKE_PIN(X1_34_PORT, X1_34_PIN),
  MAKE_PIN(X1_35_PORT, X1_35_PIN),
  MAKE_PIN(X1_36_PORT, X1_36_PIN),
  MAKE_PIN(X1_37_PORT, X1_37_PIN),
  MAKE_PIN(X1_38_PORT, X1_38_PIN),
  MAKE_PIN(X1_39_PORT, X1_39_PIN),
  MAKE_PIN(X1_40_PORT, X1_40_PIN)
};

const GPIOPin kRequestPin = MAKE_PIN(X1_13_PORT, X1_13_PIN);

const GPIOPin kAcknowledgePin = MAKE_PIN(X1_16_PORT, X1_16_PIN);

bool ReadByteAt(uint32_t address, uint8_t* data_out) {
  uint32_t timeout = 0;

  for (uint32_t i = 0; i < ADDRESS_BITS; i++) {
    GPIOWritePin(kAddressPins[i], (address & (1 << i)) ? false : true);
  }
  Delay_Us(100);
  GPIOWritePin(kRequestPin, false);
  
  timeout = 0;
  while (GPIOReadPin(kAcknowledgePin)) {
    timeout++;
    if (timeout >= TIMEOUT_TICKS) {
      return false;
    }
    Delay_Us(1);
  }
  Delay_Us(100);
  uint8_t data = 0;
  for (uint32_t i = 0; i < DATA_BITS; i++) {
    data |= (GPIOReadPin(kDataPins[i]) ? 0 : 1) << i;
  }
  GPIOWritePin(kRequestPin, true);

  timeout = 0;
  while (!GPIOReadPin(kAcknowledgePin)) {
    timeout++;
    if (timeout >= TIMEOUT_TICKS) {
      return false;
    }
    Delay_Us(1);
  }
  Delay_Us(100);
  *data_out = data;
  return true;
}

bool Read64BytesAt(uint32_t address, uint8_t* data) {
  for (uint32_t i = 0; i < 64; i++) {
    if (!ReadByteAt(address + i, &data[i])) {
      return false;
    }
  }
  return true;
}

void PinsInit() {
  GPIORCCInit();
  for (uint32_t i = 0; i < ADDRESS_BITS; i++) {
    GPIOInitPin(kAddressPins[i], GPIO_Speed_50MHz, GPIO_Mode_Out_PP);
    GPIOWritePin(kAddressPins[i], true);
  }
  for (uint32_t i = 0; i < DATA_BITS; i++) {
    GPIOInitPin(kDataPins[i], GPIO_Speed_50MHz, GPIO_Mode_IPU);
  }
  GPIOInitPin(kRequestPin, GPIO_Speed_50MHz, GPIO_Mode_Out_PP);
  GPIOWritePin(kRequestPin, true);
  GPIOInitPin(kAcknowledgePin, GPIO_Speed_50MHz, GPIO_Mode_IPU);
}

int main(void) {
  SystemCoreClockUpdate();
  Delay_Init();
  UsbInit();
  PinsInit();

  for (;;) {
  }
}

void UsbBulkCallback(const uint8_t* in_data, uint32_t in_length,
                     uint8_t* out_data, uint32_t* out_length) {
  if (in_length != 6 || in_data[0] != 0xE1 || in_data[1] != 0x46) {
    out_data[0] = 0xFF;
    *out_length = 1;
    return;
  }
  uint32_t address = in_data[2] | ((uint16_t) in_data[3] << 8) | ((uint16_t) in_data[4] << 16) | ((uint16_t) in_data[5] << 24);
  if (!Read64BytesAt(address, out_data)) {
    out_data[0] = 0xFE;
    *out_length = 1;
    return;
  }
  *out_length = 64;
}

void NMI_Handler(void) {}
void HardFault_Handler(void) {}