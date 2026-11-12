#ifndef RTC_BASE_EPOCH_TIME_OFFSET_H_
#define RTC_BASE_EPOCH_TIME_OFFSET_H_

#include <time.h>

/**
 * Sets the current epoch time in seconds.
 * The time offset will be set to the delta between the system's local epoch time & the provided epoch time.
 *
 * @param epoch_time_seconds The current epoch time in seconds.
 */
extern "C" void rtc_set_epoch_time(const time_t epoch_time_seconds);

/**
 * Sets the current epoch time offset.
 *
 * @param epoch_time_offset_seconds The offset to apply to the system's local epoch time.
 */
extern "C" void rtc_set_epoch_time_offset(const time_t epoch_time_offset_seconds);

/**
 * Fetches the time offset that is applied to the local system's epoch time.
 *
 * @returns The offset that is applied to the local system's epoch time.
 */
extern "C" time_t rtc_get_epoch_time_offset();

#endif // RTC_BASE_EPOCH_TIME_OFFSET_H_
