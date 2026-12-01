#ifndef USB_H_
#define USB_H_

#include <stdint.h>

void UsbInit(void);
void UsbBulkCallback(const uint8_t* in_data, uint32_t in_length,
                     uint8_t* out_data, uint32_t* out_length);

#endif
