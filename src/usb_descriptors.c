#include "tusb.h"
#include "pico/unique_id.h"

static const tusb_desc_device_t desc_device = {
  .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
  .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0, .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
  .idVendor = 0x2E8A, .idProduct = 0x4010, .bcdDevice = 0x0100,
  .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};
uint8_t const *tud_descriptor_device_cb(void) { return (uint8_t const *)&desc_device; }

enum { ITF_NUM_MSC = 0, ITF_NUM_TOTAL };
#define EPNUM_MSC_OUT 0x01
#define EPNUM_MSC_IN 0x81
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)
static const uint8_t desc_cfg[] = {
  TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
  TUD_MSC_DESCRIPTOR(ITF_NUM_MSC, 0, EPNUM_MSC_OUT, EPNUM_MSC_IN, 64),
};
uint8_t const *tud_descriptor_configuration_cb(uint8_t index) { (void)index; return desc_cfg; }

static const char *const strs[] = {"", "Sprig OS", "Sprig Drive"};
static uint16_t str_buf[32];
uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void)langid;
  uint8_t n;
  if (index == 0) { str_buf[1] = 0x0409; n = 1; }
  else {
    char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char *s;
    if (index == 3) { pico_get_unique_board_id_string(serial, sizeof serial); s = serial; }
    else if (index < 3) s = strs[index];
    else return NULL;
    for (n = 0; n < 31 && s[n]; n++) str_buf[1 + n] = (uint16_t)s[n];
  }
  str_buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
  return str_buf;
}