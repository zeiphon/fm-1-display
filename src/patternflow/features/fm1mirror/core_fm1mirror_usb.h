// ═══════════════════════════════════════════════════════════
// fm1mirror - the DevKit's USB port as a USB-MIDI host
//
// ESP-IDF 4.4's USB Host Library, as Arduino core 2.0.17 ships it. It has
// no MIDI class driver, and needs none: a USB-MIDI 1.0 device is an audio
// class interface, subclass 3 (MIDI streaming), with a bulk endpoint each
// way carrying 4-byte event packets. This finds that interface by class,
// not by VID:PID, so any FM-1 firmware is found whatever it calls itself,
// claims it, keeps IN transfers queued on it and sends on its OUT endpoint.
// The FM-1's audio interfaces are left alone.
//
// Two tasks on PF_FM1MIRROR_CORE: the library's daemon, and the client,
// which opens and closes devices, runs the transfer callbacks and calls
// Handlers::tick every couple of milliseconds. Everything the handlers do
// runs on the client task, one thing at a time.
//
// Installing the host takes the USB PHY from the USB-Serial/JTAG
// controller, which is the port's USB serial: from then on Serial (USB)
// goes nowhere and drops what it is given (core 2.0.17 sees no SOF and
// stops waiting within 5 ms).
//
// License: MIT
// ═══════════════════════════════════════════════════════════
#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <usb/usb_helpers.h>
#include <usb/usb_host.h>

#include "fm1mirror_config.h"

namespace PatternflowFm1MirrorUsb {

struct Handlers {
  void (*opened)(const char* product);             // a MIDI device is ready
  void (*closed)();                                // it went away
  void (*packets)(const uint8_t* data, size_t n);  // an IN transfer: event packets
  void (*tick)();                                  // every pass of the client task
  void (*log)(const char* msg);                    // may be null
};

// Counters for /api/status. Written on the client task.
inline volatile uint32_t inTransfers = 0, inBytes = 0, outTransfers = 0, errors = 0, devicesSeen = 0;
inline const char* lastError = "";

namespace usbhost {

constexpr uint8_t MIDI_STREAMING = 0x03;
constexpr int OUT_SIZE = 64;

inline Handlers h = {};
inline usb_host_client_handle_t client = nullptr;
inline usb_device_handle_t dev = nullptr;
inline volatile bool newDev = false, gone = false;
inline volatile uint8_t newAddr = 0;
inline bool closing = false;
inline uint8_t intfNum = 0, epIn = 0, epOut = 0;
inline uint16_t mpsIn = 64;
inline bool claimed = false;
inline usb_transfer_t* in[PF_FM1MIRROR_IN_TRANSFERS] = {};
inline usb_transfer_t* out = nullptr;
inline volatile int inFlight = 0;
inline volatile bool outBusy = false;
inline char product[32] = {};

inline void log(const char* fmt, ...) {
  if (!h.log) return;
  char buf[120];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  h.log(buf);
}

inline void fail(const char* what, esp_err_t e) {
  errors = errors + 1;
  lastError = what;
  log("%s: %s", what, esp_err_to_name(e));
}

inline void onClientEvent(const usb_host_client_event_msg_t* msg, void*) {
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    if (!dev && !newDev) {
      newAddr = msg->new_dev.address;
      newDev = true;
    }
  } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    if (dev && msg->dev_gone.dev_hdl == dev) gone = true;
  }
}

inline void onIn(usb_transfer_t* t) {
  inFlight = inFlight - 1;
  if (t->status == USB_TRANSFER_STATUS_COMPLETED) {
    inTransfers = inTransfers + 1;
    inBytes = inBytes + (uint32_t)t->actual_num_bytes;
    if (t->actual_num_bytes > 0 && h.packets) h.packets(t->data_buffer, (size_t)t->actual_num_bytes);
  } else if (t->status != USB_TRANSFER_STATUS_CANCELED && t->status != USB_TRANSFER_STATUS_NO_DEVICE) {
    errors = errors + 1;
    lastError = "in transfer";
  }
  if (closing || gone || !dev) return;
  if (t->status == USB_TRANSFER_STATUS_NO_DEVICE) return;
  if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
    // a stall or an error comes straight back if sent straight back: it
    // goes again at the next pass of the client task instead
    t->context = (void*)1;
    return;
  }
  t->num_bytes = mpsIn;
  if (usb_host_transfer_submit(t) == ESP_OK) inFlight = inFlight + 1;
}

// IN transfers that came back failed, sent again (client task, each pass).
inline void retryIn() {
  if (closing || gone || !dev) return;
  for (auto t : in) {
    if (!t || t->context != (void*)1) continue;
    t->context = nullptr;
    t->num_bytes = mpsIn;
    if (usb_host_transfer_submit(t) == ESP_OK) inFlight = inFlight + 1;
  }
}

inline void onOut(usb_transfer_t* t) {
  if (t->status == USB_TRANSFER_STATUS_COMPLETED) outTransfers = outTransfers + 1;
  outBusy = false;
}

// UTF-16 string descriptor to ASCII, anything else as '?'.
inline void productName(const usb_str_desc_t* s, char* outName, size_t cap) {
  size_t n = 0;
  if (s && s->bLength > 2) {
    const size_t chars = (s->bLength - 2) / 2;
    for (size_t i = 0; i < chars && n + 1 < cap; i++) {
      const uint16_t c = s->wData[i];
      outName[n++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
  }
  outName[n] = 0;
}

// The first MIDI streaming interface and its bulk (or interrupt) endpoints.
inline bool findMidi(const usb_config_desc_t* cfg) {
  int offset = 0;
  const usb_standard_desc_t* d = (const usb_standard_desc_t*)cfg;
  bool inMidi = false, found = false;
  epIn = epOut = 0;
  while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &offset)) != nullptr) {
    if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
      const usb_intf_desc_t* i = (const usb_intf_desc_t*)d;
      if (found) {
        inMidi = i->bInterfaceNumber == intfNum;
      } else if (i->bInterfaceClass == USB_CLASS_AUDIO && i->bInterfaceSubClass == MIDI_STREAMING) {
        intfNum = i->bInterfaceNumber;
        inMidi = found = true;
      } else {
        inMidi = false;
      }
    } else if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT && inMidi) {
      const usb_ep_desc_t* e = (const usb_ep_desc_t*)d;
      const uint8_t type = e->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK;
      if (type != USB_BM_ATTRIBUTES_XFER_BULK && type != USB_BM_ATTRIBUTES_XFER_INT) continue;
      if (e->bEndpointAddress & USB_B_ENDPOINT_ADDRESS_EP_DIR_MASK) {
        if (!epIn) {
          epIn = e->bEndpointAddress;
          mpsIn = e->wMaxPacketSize & 0x7FF;
        }
      } else if (!epOut) {
        epOut = e->bEndpointAddress;
      }
    }
  }
  return found && epIn;
}

inline void freeTransfers() {
  for (auto& t : in) {
    if (t) usb_host_transfer_free(t);
    t = nullptr;
  }
  if (out) usb_host_transfer_free(out);
  out = nullptr;
}

inline void close() {
  if (!dev) return;
  closing = true;
  if (epIn && !gone) {
    usb_host_endpoint_halt(dev, epIn);
    usb_host_endpoint_flush(dev, epIn);
  }
  // let the cancelled transfers come back before freeing them
  for (int i = 0; i < 200 && (inFlight > 0 || outBusy); i++) usb_host_client_handle_events(client, pdMS_TO_TICKS(5));
  if (epIn && !gone) usb_host_endpoint_clear(dev, epIn);
  freeTransfers();
  if (claimed) usb_host_interface_release(client, dev, intfNum);
  claimed = false;
  usb_host_device_close(client, dev);
  dev = nullptr;
  inFlight = 0;
  outBusy = false;
  closing = false;
  gone = false;
  log("closed %s", product);
  if (h.closed) h.closed();
}

inline void open(uint8_t addr) {
  esp_err_t e = usb_host_device_open(client, addr, &dev);
  if (e != ESP_OK) {
    dev = nullptr;
    fail("open", e);
    return;
  }
  devicesSeen = devicesSeen + 1;
  usb_device_info_t info;
  product[0] = 0;
  if (usb_host_device_info(dev, &info) == ESP_OK) productName(info.str_desc_product, product, sizeof product);
  const usb_config_desc_t* cfg = nullptr;
  if (usb_host_get_active_config_descriptor(dev, &cfg) != ESP_OK || !cfg || !findMidi(cfg)) {
    log("'%s': no USB-MIDI interface, left alone", product);
    usb_host_device_close(client, dev);
    dev = nullptr;
    return;
  }
  // the interface's alternate setting 0 carries the endpoints on every
  // USB-MIDI 1.0 device
  e = usb_host_interface_claim(client, dev, intfNum, 0);
  if (e != ESP_OK) {
    fail("claim", e);
    usb_host_device_close(client, dev);
    dev = nullptr;
    return;
  }
  claimed = true;
  for (auto& t : in) {
    if (usb_host_transfer_alloc(mpsIn, 0, &t) != ESP_OK) {
      t = nullptr;
      continue;
    }
    t->device_handle = dev;
    t->bEndpointAddress = epIn;
    t->callback = onIn;
    t->context = nullptr;
    t->num_bytes = mpsIn;
    if (usb_host_transfer_submit(t) == ESP_OK) inFlight = inFlight + 1;
  }
  if (epOut && usb_host_transfer_alloc(OUT_SIZE, 0, &out) == ESP_OK) {
    out->device_handle = dev;
    out->bEndpointAddress = epOut;
    out->callback = onOut;
    out->context = nullptr;
  }
  log("opened '%s': interface %u, IN 0x%02x (%u), OUT 0x%02x", product, intfNum, epIn, mpsIn, epOut);
  if (h.opened) h.opened(product);
}

inline void daemonTask(void*) {
  for (;;) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

inline void clientTask(void*) {
  usb_host_client_config_t cfg = {};
  cfg.is_synchronous = false;
  cfg.max_num_event_msg = 5;
  cfg.async.client_event_callback = onClientEvent;
  cfg.async.callback_arg = nullptr;
  esp_err_t e = usb_host_client_register(&cfg, &client);
  if (e != ESP_OK) {
    fail("client register", e);
    vTaskDelete(nullptr);
    return;
  }
  for (;;) {
    usb_host_client_handle_events(client, pdMS_TO_TICKS(2));
    if (newDev && !dev) {
      newDev = false;
      open(newAddr);
    }
    if (gone) close();
    retryIn();
    if (h.tick) h.tick();
  }
}

}  // namespace usbhost

// Start the host. Takes the port from USB serial for good (until reset).
inline bool begin(const Handlers& handlers, int core) {
  usbhost::h = handlers;
  usb_host_config_t cfg = {};
  cfg.skip_phy_setup = false;
  cfg.intr_flags = ESP_INTR_FLAG_LEVEL1;
  esp_err_t e = usb_host_install(&cfg);
  if (e != ESP_OK) {
    usbhost::fail("usb_host_install", e);
    return false;
  }
  xTaskCreatePinnedToCore(usbhost::daemonTask, "fm1usb_lib", 3072, nullptr, 5, nullptr, core);
  xTaskCreatePinnedToCore(usbhost::clientTask, "fm1usb", 6144, nullptr, 4, nullptr, core);
  return true;
}

// Event packets to the device's OUT endpoint. Never waits: false when
// there is no device, no OUT endpoint, or the last send is still going.
// Call it from a handler (the client task).
inline bool send(const uint8_t* data, size_t n) {
  using namespace usbhost;
  if (!dev || !out || outBusy || closing || n == 0 || n > (size_t)OUT_SIZE) return false;
  memcpy(out->data_buffer, data, n);
  out->num_bytes = (int)n;
  outBusy = true;
  if (usb_host_transfer_submit(out) != ESP_OK) {
    outBusy = false;
    errors = errors + 1;
    lastError = "out transfer";
    return false;
  }
  return true;
}

inline bool deviceOpen() { return usbhost::dev != nullptr; }

}  // namespace PatternflowFm1MirrorUsb
