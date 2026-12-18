// Stub for protocols that merely include <furi_hal_rtc.h>; none of the
// selected static protocols calls the RTC.
#pragma once
#include <stdint.h>

typedef struct {
  uint8_t second;
  uint8_t minute;
  uint8_t hour;
  uint8_t day;
  uint8_t month;
  uint16_t year;
  uint8_t weekday;
} DateTime;
