// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from 'vitest';
import { GetDashboardHolidayResponse } from 'horde/backend/Api';
import {
   activeHolidayFor, holidayHeaderUrl, holidayImageFit, holidayLogoUrl, holidayNoticeColors, holidayOverrideId, isHolidayActive,
   isHolidayEventsEnabled, resolveActiveHoliday, resolveLogoSrc, splitHolidayName
} from 'horde/base/utilities/holidayUtils';

const holiday = (start: string, end: string, id = 'test'): GetDashboardHolidayResponse => ({
   id,
   name: 'Test',
   start,
   end,
   hasLogo: true,
   hasHeaderImage: false
});

// Local-time constructor keeps the cases independent of the machine's timezone.
const on = (y: number, m: number, d: number) => new Date(y, m - 1, d);

describe('isHolidayActive', () => {
   it('one-off window is active from start through end inclusive and not outside', () => {
      const h = holiday('2026-03-01', '2026-03-07');
      expect(isHolidayActive(h, on(2026, 3, 1))).toBe(true);
      expect(isHolidayActive(h, on(2026, 3, 4))).toBe(true);
      expect(isHolidayActive(h, on(2026, 3, 7))).toBe(true);
      expect(isHolidayActive(h, new Date(2026, 2, 7, 23, 59, 59))).toBe(true);
      expect(isHolidayActive(h, on(2026, 2, 28))).toBe(false);
      expect(isHolidayActive(h, on(2026, 3, 8))).toBe(false);
      expect(isHolidayActive(h, on(2027, 3, 4))).toBe(false);
   });

   it('recurring window spanning New Year is active on both sides in any year', () => {
      const h = holiday('12-20', '01-02');
      expect(isHolidayActive(h, on(2026, 12, 25))).toBe(true);
      expect(isHolidayActive(h, on(2031, 1, 1))).toBe(true);
      expect(isHolidayActive(h, on(2026, 12, 20))).toBe(true);
      expect(isHolidayActive(h, on(2027, 1, 2))).toBe(true);
      expect(isHolidayActive(h, on(2027, 1, 3))).toBe(false);
      expect(isHolidayActive(h, on(2026, 12, 19))).toBe(false);
      expect(isHolidayActive(h, on(2026, 7, 4))).toBe(false);
   });

   it('recurring window within a year is inactive outside it', () => {
      const h = holiday('07-01', '07-04');
      expect(isHolidayActive(h, on(2026, 7, 1))).toBe(true);
      expect(isHolidayActive(h, on(2030, 7, 4))).toBe(true);
      expect(isHolidayActive(h, on(2026, 7, 5))).toBe(false);
      expect(isHolidayActive(h, on(2026, 6, 30))).toBe(false);
   });

   it('malformed window is never active', () => {
      const now = on(2026, 3, 4);
      expect(() => isHolidayActive(holiday('nonsense', '2026-03-07'), now)).not.toThrow();
      expect(isHolidayActive(holiday('nonsense', '2026-03-07'), now)).toBe(false);
      expect(isHolidayActive(holiday('2026-03-01', ''), now)).toBe(false);
      expect(isHolidayActive(holiday('03-01', '2026-03-07'), now)).toBe(false);
      expect(isHolidayActive(holiday('2026-03-01', '03-07'), now)).toBe(false);
      expect(isHolidayActive(holiday('13-01', '13-31'), now)).toBe(false);
      expect(isHolidayActive(holiday('2026-02-30', '2026-03-07'), now)).toBe(false);
   });
});

describe('resolveActiveHoliday', () => {
   const first = holiday('2026-03-01', '2026-03-07', 'first');
   const second = holiday('2026-03-01', '2026-03-31', 'second');
   const now = on(2026, 3, 4);

   it('first active holiday in list order wins', () => {
      expect(resolveActiveHoliday([first, second], now, undefined, true)?.id).toBe('first');
      expect(resolveActiveHoliday([second, first], now, undefined, true)?.id).toBe('second');
      expect(resolveActiveHoliday([], now, undefined, true)).toBeUndefined();
   });

   it('override id shows that holiday outside its window', () => {
      const outside = on(2026, 3, 20);
      expect(resolveActiveHoliday([first, second], outside, 'first', true)?.id).toBe('first');
      expect(resolveActiveHoliday([first, second], outside, 'FIRST', true)?.id).toBe('first');
   });

   it('unknown override id falls back to the date-based result', () => {
      expect(resolveActiveHoliday([first, second], now, 'missing', true)?.id).toBe('first');
      expect(resolveActiveHoliday([first, second], now, '', true)?.id).toBe('first');
      expect(resolveActiveHoliday([first], on(2026, 5, 1), 'missing', true)).toBeUndefined();
   });

   it('disabled preference yields no holiday even with an override', () => {
      expect(resolveActiveHoliday([first, second], now, 'second', false)).toBeUndefined();
   });
});

describe('holiday preference and override helpers', () => {
   const first = holiday('2026-03-01', '2026-03-07', 'first');
   const second = holiday('2026-03-01', '2026-03-31', 'second');
   const now = on(2026, 3, 4);
   const outside = on(2026, 3, 20);

   it('holiday events are on unless the preference is exactly "false"', () => {
      expect(isHolidayEventsEnabled(undefined)).toBe(true);
      expect(isHolidayEventsEnabled('true')).toBe(true);
      expect(isHolidayEventsEnabled('')).toBe(true);
      expect(isHolidayEventsEnabled('FALSE')).toBe(true);
      expect(isHolidayEventsEnabled('false')).toBe(false);
   });

   it('override id comes from ?holiday= and is undefined when absent or empty', () => {
      expect(holidayOverrideId('?holiday=first')).toBe('first');
      expect(holidayOverrideId('holiday=first')).toBe('first');
      expect(holidayOverrideId('?a=1&holiday=first')).toBe('first');
      expect(holidayOverrideId('')).toBeUndefined();
      expect(holidayOverrideId('?a=1')).toBeUndefined();
      expect(holidayOverrideId('?holiday=')).toBeUndefined();
   });

   it('activeHolidayFor yields nothing when opted out even with an override', () => {
      expect(activeHolidayFor([first, second], '?holiday=second', 'false', now)).toBeUndefined();
      expect(activeHolidayFor([first, second], '', 'false', now)).toBeUndefined();
   });

   it('activeHolidayFor honours the override and falls back on an unknown id', () => {
      expect(activeHolidayFor([first, second], '?holiday=first', undefined, outside)?.id).toBe('first');
      expect(activeHolidayFor([first, second], '', undefined, now)?.id).toBe('first');
      expect(activeHolidayFor([first, second], '?holiday=missing', 'true', now)?.id).toBe('first');
   });
});

describe('holiday image urls', () => {
   it('logo url targets the holiday logo endpoint and carries darkTheme', () => {
      const h = holiday('2026-03-01', '2026-03-07', 'spring-fest-2026');
      expect(holidayLogoUrl(h, false)).toBe('/api/v1/dashboard/holidays/spring-fest-2026/logo');
      expect(holidayLogoUrl(h, true)).toBe('/api/v1/dashboard/holidays/spring-fest-2026/logo?darkTheme=true');
      expect(holidayLogoUrl(undefined, true)).toBeUndefined();
      expect(holidayLogoUrl({ ...h, hasLogo: false }, false)).toBeUndefined();
   });

   it('logo and header urls are undefined when the holiday lacks that image', () => {
      const logoOnly = holiday('2026-03-01', '2026-03-07', 'logo-only');
      expect(holidayLogoUrl(logoOnly, false)).toBe('/api/v1/dashboard/holidays/logo-only/logo');
      expect(holidayHeaderUrl(logoOnly)).toBeUndefined();
      expect(holidayHeaderUrl(undefined)).toBeUndefined();

      const headerOnly = { ...logoOnly, hasLogo: false, hasHeaderImage: true };
      expect(holidayLogoUrl(headerOnly, false)).toBeUndefined();
      expect(holidayHeaderUrl(headerOnly)).toBe('/api/v1/dashboard/holidays/logo-only/header');
   });
});

describe('holidayImageFit', () => {
   it('holidayImageFit chooses natural size for a picture narrower than the band', () => {
      expect(holidayImageFit(400, 1440)).toBe('natural');
      expect(holidayImageFit(1439, 1440)).toBe('natural');
      expect(holidayImageFit(1, 1440)).toBe('natural');
   });

   it('holidayImageFit chooses cover for a picture as wide or wider than the band', () => {
      expect(holidayImageFit(1440, 1440)).toBe('cover');
      expect(holidayImageFit(1441, 1440)).toBe('cover');
      expect(holidayImageFit(4000, 1440)).toBe('cover');
   });

   it('holidayImageFit chooses cover when the width is unknown', () => {
      expect(holidayImageFit(0, 1440)).toBe('cover');
      expect(holidayImageFit(-5, 1440)).toBe('cover');
      expect(holidayImageFit(NaN, 1440)).toBe('cover');
      expect(holidayImageFit(400, 0)).toBe('cover');
      expect(holidayImageFit(400, NaN)).toBe('cover');
      expect(holidayImageFit(400, Infinity)).toBe('cover');
      expect(holidayImageFit(Infinity, 1440)).toBe('cover');
   });
});

describe('holidayNoticeColors', () => {
   it('holidayNoticeColors is a black box with white text in the dark theme', () => {
      expect(holidayNoticeColors(true)).toEqual({ background: '#000000', text: '#ffffff' });
   });

   it('holidayNoticeColors is a white box with black text in the light theme', () => {
      expect(holidayNoticeColors(false)).toEqual({ background: '#ffffff', text: '#000000' });
   });
});

describe('splitHolidayName', () => {
   it('splitHolidayName separates leading and trailing whitespace from the text', () => {
      expect(splitHolidayName('  Spring Fest   ')).toEqual({ before: '  ', text: 'Spring Fest', after: '   ' });
   });

   it('splitHolidayName leaves a name without spaces alone', () => {
      expect(splitHolidayName('Halloween')).toEqual({ before: '', text: 'Halloween', after: '' });
   });

   it('splitHolidayName treats a whitespace-only name as having no text', () => {
      expect(splitHolidayName('   ')).toEqual({ before: '   ', text: '', after: '' });
      expect(splitHolidayName('')).toEqual({ before: '', text: '', after: '' });
   });
});

describe('resolveLogoSrc', () => {
   const url = '/api/v1/dashboard/holidays/test/logo';
   const def = '/images/horde.svg';

   it('resolveLogoSrc falls back to the default logo when the holiday logo has failed', () => {
      expect(resolveLogoSrc(url, url, def)).toBe(def);
   });

   it('resolveLogoSrc returns the holiday URL when nothing has failed', () => {
      expect(resolveLogoSrc(url, undefined, def)).toBe(url);
   });

   it('resolveLogoSrc returns the holiday URL when a different URL failed', () => {
      expect(resolveLogoSrc(url, '/api/v1/dashboard/holidays/other/logo', def)).toBe(url);
   });

   it('resolveLogoSrc returns the default when there is no holiday URL', () => {
      expect(resolveLogoSrc(undefined, undefined, def)).toBe(def);
      expect(resolveLogoSrc(undefined, url, def)).toBe(def);
   });
});