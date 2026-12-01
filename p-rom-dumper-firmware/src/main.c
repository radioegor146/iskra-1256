#include <ch32v10x.h>
#include <debug.h>
#include <string.h>

#include "usb.h"

int main(void) {
  SystemCoreClockUpdate();
  Delay_Init();
//   UsbInit();

  for (;;) {
    __WFI();
  }
}

void UsbBulkCallback(const uint8_t* in_data, uint32_t in_length,
                     uint8_t* out_data, uint32_t* out_length) {
  memcpy(out_data, in_data, in_length);
  *out_length = in_length;
}

void NMI_Handler(void) {}
void HardFault_Handler(void) {}