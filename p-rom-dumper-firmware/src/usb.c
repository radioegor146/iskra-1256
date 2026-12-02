#include "usb.h"

#include <ch32v10x.h>
#include <ch32v10x_usb.h>
#include <stdbool.h>
#include <debug.h>
#include <string.h>

#define USB_PACKET_SIZE 64
#define USB_BULK_OUT 0x01
#define USB_BULK_IN 0x82
#define USB_BULK_TRANSFER 0x02
#define USB_CONFIG_SIZE (9 + 9 + 7 + 7)
#define USB_ENGLISH 0x0409
#define USB_PRIVATE_TEST_VENDOR_ID 0xE146
#define USB_PRIVATE_TEST_PRODUCT_ID 0x00E1
#define USB_STRING_TYPE (USB_DESCR_TYP_STRING << 8)
#define USB_READ_DEVICE (USB_REQ_TYP_IN << 8)
#define USB_READ_INTERFACE ((USB_REQ_TYP_IN | USB_REQ_RECIP_INTERF) << 8)
#define USB_READ_ENDPOINT ((USB_REQ_TYP_IN | USB_REQ_RECIP_ENDP) << 8)
#define USB_WRITE_INTERFACE (USB_REQ_RECIP_INTERF << 8)
#define USB_WRITE_ENDPOINT (USB_REQ_RECIP_ENDP << 8)

static const uint8_t kDeviceDescriptor[] = {18,
                                            USB_DESCR_TYP_DEVICE,
                                            0x00,
                                            0x02,
                                            0,
                                            0,
                                            0,
                                            USB_PACKET_SIZE,
                                            USB_PRIVATE_TEST_VENDOR_ID & 0xff,
                                            USB_PRIVATE_TEST_VENDOR_ID >> 8,
                                            USB_PRIVATE_TEST_PRODUCT_ID & 0xff,
                                            USB_PRIVATE_TEST_PRODUCT_ID >> 8,
                                            0x00,
                                            0x01,
                                            1,
                                            2,
                                            0,
                                            1};

static const uint8_t kConfigDescriptor[] = {9,
                                            USB_DESCR_TYP_CONFIG,
                                            USB_CONFIG_SIZE,
                                            0,
                                            1,
                                            1,
                                            0,
                                            0x80,
                                            50,
                                            9,
                                            USB_DESCR_TYP_INTERF,
                                            0,
                                            0,
                                            2,
                                            0xff,
                                            0,
                                            0,
                                            0,
                                            7,
                                            USB_DESCR_TYP_ENDP,
                                            USB_BULK_OUT,
                                            USB_BULK_TRANSFER,
                                            USB_PACKET_SIZE,
                                            0,
                                            0,
                                            7,
                                            USB_DESCR_TYP_ENDP,
                                            USB_BULK_IN,
                                            USB_BULK_TRANSFER,
                                            USB_PACKET_SIZE,
                                            0,
                                            0};

static const uint16_t kLanguageDescriptor[] = {USB_STRING_TYPE | 4, USB_ENGLISH};
static const uint16_t kManufacturerDescriptor[] = {USB_STRING_TYPE | 26,
                                                   'r',
                                                   'a',
                                                   'd',
                                                   'i',
                                                   'o',
                                                   'e',
                                                   'g',
                                                   'o',
                                                   'r',
                                                   '1',
                                                   '4',
                                                   '6'};
static const uint16_t kProductDescriptor[] = {USB_STRING_TYPE | 36,
                                              'I',
                                              's',
                                              'k',
                                              'r',
                                              'a',
                                              ' ',
                                              '1',
                                              '2',
                                              '5',
                                              '6',
                                              ' ',
                                              'D',
                                              'u',
                                              'm',
                                              'p',
                                              'e',
                                              'r'};

_Static_assert(sizeof(kDeviceDescriptor) < USB_PACKET_SIZE &&
                   sizeof(kConfigDescriptor) == USB_CONFIG_SIZE &&
                   USB_CONFIG_SIZE < USB_PACKET_SIZE &&
                   sizeof(kLanguageDescriptor) < USB_PACKET_SIZE &&
                   sizeof(kManufacturerDescriptor) < USB_PACKET_SIZE &&
                   sizeof(kProductDescriptor) < USB_PACKET_SIZE,
               "Single-packet descriptors required");

_Alignas(4) static uint8_t control_buffer[USB_PACKET_SIZE];
_Alignas(4) static uint8_t bulk_out_buffer[USB_PACKET_SIZE];
_Alignas(4) static uint8_t bulk_in_buffer[USB_PACKET_SIZE];
static bool configured;
static int next_address;

static void ResetBulkEndpoints(void) {
  R8_UEP1_CTRL = UEP_T_RES_NAK | (configured ? UEP_R_RES_ACK : UEP_R_RES_NAK);
  R8_UEP2_CTRL = UEP_R_RES_NAK | UEP_T_RES_NAK;
  R16_UEP2_T_LEN = 0;
  R8_UEP4_1_MOD = configured ? RB_UEP1_RX_EN : 0;
  R8_UEP2_3_MOD = configured ? RB_UEP2_TX_EN : 0;
}

static void ResetDevice(void) {
  configured = false;
  next_address = -1;
  R8_USB_DEV_AD = 0;
  R8_UEP0_T_LEN = 0;
  R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
  ResetBulkEndpoints();
}

static int CopyDescriptor(const void* descriptor, uint16_t size,
                          uint16_t requested) {
  uint16_t length = size < requested ? size : requested;
  memcpy(control_buffer, descriptor, length);
  return length;
}

static int GetDescriptor(const USB_SETUP_REQ* setup) {
  switch (setup->wValue) {
    case USB_DESCR_TYP_DEVICE << 8:
      return CopyDescriptor(kDeviceDescriptor, sizeof(kDeviceDescriptor),
                            setup->wLength);
    case USB_DESCR_TYP_CONFIG << 8:
      return CopyDescriptor(kConfigDescriptor, sizeof(kConfigDescriptor),
                            setup->wLength);
    case USB_STRING_TYPE:
      return CopyDescriptor(kLanguageDescriptor, sizeof(kLanguageDescriptor),
                            setup->wLength);
    case USB_STRING_TYPE | 1:
      return CopyDescriptor(kManufacturerDescriptor,
                            sizeof(kManufacturerDescriptor), setup->wLength);
    case USB_STRING_TYPE | 2:
      return CopyDescriptor(kProductDescriptor, sizeof(kProductDescriptor),
                            setup->wLength);
    default:
      return -1;
  }
}

static void SetBulkHalt(uint16_t endpoint, bool halted) {
  if (endpoint == USB_BULK_OUT) {
    if (halted) {
      R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_STALL;
    } else {
      R8_UEP1_CTRL =
          UEP_T_RES_NAK | (R16_UEP2_T_LEN ? UEP_R_RES_NAK : UEP_R_RES_ACK);
    }
  } else if (halted) {
    R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_STALL;
  } else {
    R8_UEP2_CTRL =
        UEP_R_RES_NAK | (R16_UEP2_T_LEN ? UEP_T_RES_ACK : UEP_T_RES_NAK);
  }
}

static int GetStatus(const USB_SETUP_REQ* setup) {
  if (setup->wValue != 0 || setup->wLength != 2) {
    return -1;
  }
  uint8_t status = 0;
  switch (setup->bRequestType & USB_REQ_RECIP_MASK) {
    case USB_REQ_RECIP_DEVICE:
      if (setup->wIndex != 0) {
        return -1;
      }
      break;
    case USB_REQ_RECIP_INTERF:
      if (!configured || setup->wIndex != 0) {
        return -1;
      }
      break;
    case USB_REQ_RECIP_ENDP:
      switch (setup->wIndex) {
        case 0x00:
        case 0x80:
          break;
        case USB_BULK_OUT:
          if (!configured) {
            return -1;
          }
          status = (R8_UEP1_CTRL & MASK_UEP_R_RES) == UEP_R_RES_STALL;
          break;
        case USB_BULK_IN:
          if (!configured) {
            return -1;
          }
          status = (R8_UEP2_CTRL & MASK_UEP_T_RES) == UEP_T_RES_STALL;
          break;
        default:
          return -1;
      }
      break;
  }
  control_buffer[0] = status;
  control_buffer[1] = 0;
  return 2;
}

static int HandleRequest(const USB_SETUP_REQ* setup) {
  switch ((setup->bRequestType << 8) | setup->bRequest) {
    case USB_READ_DEVICE | USB_GET_DESCRIPTOR:
      return GetDescriptor(setup);
    case USB_SET_ADDRESS:
      if (!configured && setup->wValue <= MASK_USB_ADDR && setup->wIndex == 0 &&
          setup->wLength == 0) {
        next_address = setup->wValue;
        return 0;
      }
      break;
    case USB_READ_DEVICE | USB_GET_CONFIGURATION:
      if (R8_USB_DEV_AD && setup->wValue == 0 && setup->wIndex == 0 &&
          setup->wLength == 1) {
        control_buffer[0] = configured;
        return 1;
      }
      break;
    case USB_SET_CONFIGURATION:
      if (R8_USB_DEV_AD && setup->wValue <= 1 && setup->wIndex == 0 &&
          setup->wLength == 0) {
        configured = setup->wValue == 1;
        ResetBulkEndpoints();
        return 0;
      }
      break;
    case USB_READ_INTERFACE | USB_GET_INTERFACE:
      if (configured && setup->wValue == 0 && setup->wIndex == 0 &&
          setup->wLength == 1) {
        control_buffer[0] = 0;
        return 1;
      }
      break;
    case USB_WRITE_INTERFACE | USB_SET_INTERFACE:
      if (configured && setup->wValue == 0 && setup->wIndex == 0 &&
          setup->wLength == 0) {
        ResetBulkEndpoints();
        return 0;
      }
      break;
    case USB_READ_DEVICE | USB_GET_STATUS:
    case USB_READ_INTERFACE | USB_GET_STATUS:
    case USB_READ_ENDPOINT | USB_GET_STATUS:
      return GetStatus(setup);
    case USB_WRITE_ENDPOINT | USB_SET_FEATURE:
    case USB_WRITE_ENDPOINT | USB_CLEAR_FEATURE:
      if (configured && setup->wValue == USB_REQ_FEAT_ENDP_HALT &&
          setup->wLength == 0 &&
          (setup->wIndex == USB_BULK_OUT || setup->wIndex == USB_BULK_IN)) {
        SetBulkHalt(setup->wIndex, setup->bRequest == USB_SET_FEATURE);
        return 0;
      }
      break;
  }
  return -1;
}

static void HandleSetup(void) {
  USB_SETUP_REQ setup;
  memcpy(&setup, control_buffer, sizeof(setup));
  next_address = -1;
  int length = HandleRequest(&setup);
  if (length < 0) {
    R8_UEP0_CTRL = UEP_R_RES_STALL | UEP_T_RES_STALL;
  } else {
    R8_UEP0_T_LEN = length;
    R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_T_RES_ACK |
                   (setup.wLength ? UEP_R_RES_ACK : UEP_R_RES_NAK);
  }
}

static void HandleBulkOut(void) {
  uint16_t length = R16_USB_RX_LEN & MASK_UIS_RX_LEN;
  uint32_t reply_length = 0;
  if (length <= USB_PACKET_SIZE) {
    UsbBulkCallback(bulk_out_buffer, length, bulk_in_buffer, &reply_length);
  }

  uint8_t response = UEP_R_RES_ACK;
  if (reply_length > 0 && reply_length <= USB_PACKET_SIZE) {
    R16_UEP2_T_LEN = reply_length;
    if ((R8_UEP2_CTRL & MASK_UEP_T_RES) != UEP_T_RES_STALL) {
      R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_ACK;
    }
    response = UEP_R_RES_NAK;
  }
  R8_UEP1_CTRL = ((R8_UEP1_CTRL ^ RB_UEP_R_TOG) & ~MASK_UEP_R_RES) | response;
}

void USBFS_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

void USBFS_IRQHandler(void) {
  uint8_t flags = R8_USB_INT_FG;
  if (flags & RB_UIF_BUS_RST) {
    ResetDevice();
    R8_USB_INT_FG = RB_UIF_BUS_RST | RB_UIF_TRANSFER;
  } else if (flags & RB_UIF_TRANSFER) {
    uint8_t status = R8_USB_INT_ST;
    if (!(status & RB_UIS_IS_NAK)) {
      switch (status & (MASK_UIS_TOKEN | MASK_UIS_ENDP)) {
        case UIS_TOKEN_SETUP:
          HandleSetup();
          break;
        case UIS_TOKEN_IN:
          if (next_address >= 0) {
            R8_USB_DEV_AD = next_address;
            next_address = -1;
          }
          R8_UEP0_CTRL = RB_UEP_R_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;
          break;
        case UIS_TOKEN_OUT:
          if (status & RB_UIS_TOG_OK) {
            R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
          }
          break;
        case UIS_TOKEN_OUT | USB_BULK_OUT:
          if (status & RB_UIS_TOG_OK) {
            HandleBulkOut();
          }
          break;
        case UIS_TOKEN_IN | (USB_BULK_IN & MASK_UIS_ENDP):
          R8_UEP2_CTRL =
              ((R8_UEP2_CTRL ^ RB_UEP_T_TOG) & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;
          R16_UEP2_T_LEN = 0;
          if ((R8_UEP1_CTRL & MASK_UEP_R_RES) != UEP_R_RES_STALL) {
            R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
          }
          break;
      }
    }
    R8_USB_INT_FG = RB_UIF_TRANSFER;
  }
}

void UsbInit(void) {
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
  EXTEN->EXTEN_CTR |= EXTEN_USBFS_IO_EN | EXTEN_USB_5V_SEL;
  RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_1Div5);
  RCC_AHBPeriphClockCmd(RCC_AHBPeriph_USBFS, ENABLE);

  R8_USB_CTRL = RB_UC_RESET_SIE | RB_UC_CLR_ALL;
  Delay_Us(10);
  R8_USB_CTRL = 0;
  R16_UEP0_DMA = (uint16_t)(uintptr_t)control_buffer;
  R16_UEP1_DMA = (uint16_t)(uintptr_t)bulk_out_buffer;
  R16_UEP2_DMA = (uint16_t)(uintptr_t)bulk_in_buffer;
  R8_UEP5_6_MOD = 0;
  R8_UEP7_MOD = 0;
  ResetDevice();
  R8_USB_INT_FG = 0xff;
  R8_USB_INT_EN = RB_UIE_BUS_RST | RB_UIE_TRANSFER;
  NVIC_ClearPendingIRQ(USBFS_IRQn);
  NVIC_EnableIRQ(USBFS_IRQn);
  R8_UDEV_CTRL = RB_UD_PD_DIS | RB_UD_PORT_EN;
  R8_USB_CTRL = RB_UC_DEV_PU_EN | RB_UC_INT_BUSY | RB_UC_DMA_EN;
}
