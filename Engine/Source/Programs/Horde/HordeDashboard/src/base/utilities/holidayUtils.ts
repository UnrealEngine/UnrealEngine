// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { GetDashboardHolidayResponse } from 'horde/backend/Api';

const oneOffPattern = /^(\d{4})-(\d{2})-(\d{2})$/;
const recurringPattern = /^(\d{2})-(\d{2})$/;

// Returns [year, month, day], or undefined if the text is not a real calendar date.
// Recurring dates use year 0 as a placeholder and are checked against a leap year so 02-29 is valid.
function parseDate(text: string, recurring: boolean): [number, number, number] | undefined {
   const match = (recurring ? recurringPattern : oneOffPattern).exec(text);
   if (!match) {
      return undefined;
   }

   const year = recurring ? 0 : Number(match[1]);
   const month = Number(recurring ? match[1] : match[2]);
   const day = Number(recurring ? match[2] : match[3]);

   const daysInMonth = new Date(recurring ? 2000 : year, month, 0).getDate();
   if (month < 1 || month > 12 || day < 1 || day > daysInMonth) {
      return undefined;
   }

   return [year, month, day];
}

// Packs a date into a number that sorts chronologically.
const key = (year: number, month: number, day: number) => (year * 100 + month) * 100 + day;

/**
 * Whether the holiday's window includes the browser's local calendar date for `now`.
 * One-off windows (yyyy-MM-dd) are inclusive on both ends; recurring windows (MM-dd) repeat
 * yearly and wrap New Year when the end is before the start. A malformed or mixed-form window
 * is never active.
 */
export function isHolidayActive(holiday: GetDashboardHolidayResponse, now: Date): boolean {

   // The form of the strings decides the window type.
   const recurring = recurringPattern.test(holiday.start ?? '');
   const start = parseDate(holiday.start ?? '', recurring);
   const end = parseDate(holiday.end ?? '', recurring);
   if (!start || !end) {
      return false;
   }

   const month = now.getMonth() + 1;
   const day = now.getDate();

   if (!recurring) {
      const today = key(now.getFullYear(), month, day);
      return today >= key(...start) && today <= key(...end);
   }

   const today = key(0, month, day);
   const from = key(...start);
   const to = key(...end);
   return from <= to ? today >= from && today <= to : today >= from || today <= to;
}

/**
 * Picks the holiday to theme the dashboard with. A disabled preference wins over everything; an
 * `overrideId` (case-insensitive, matching the server lookup) forces that holiday regardless of
 * its window; otherwise the first holiday in list order whose window includes `now`.
 *
 * This is the pure core, exported so its rules can be tested directly. Callers that start from the
 * `?holiday=` query string and the stored preference should use `activeHolidayFor`.
 */
export function resolveActiveHoliday(
   holidays: GetDashboardHolidayResponse[], now: Date,
   overrideId: string | undefined, enabled: boolean): GetDashboardHolidayResponse | undefined {

   if (!enabled) {
      return undefined;
   }

   if (overrideId) {
      const wanted = overrideId.toLowerCase();
      const forced = holidays.find(h => h.id.toLowerCase() === wanted);
      if (forced) {
         return forced;
      }
   }

   return holidays.find(h => isHolidayActive(h, now));
}

/** Holiday theming is on unless the stored preference is exactly "false". */
export function isHolidayEventsEnabled(pref: string | undefined): boolean {
   return pref !== 'false';
}

/** URL of the holiday's logo, or undefined when it has none. `darkTheme` requests the dark-theme variant. */
export function holidayLogoUrl(holiday: GetDashboardHolidayResponse | undefined, darkTheme: boolean): string | undefined {
   if (!holiday?.hasLogo) {
      return undefined;
   }

   const url = `/api/v1/dashboard/holidays/${encodeURIComponent(holiday.id)}/logo`;
   return darkTheme ? `${url}?darkTheme=true` : url;
}

/**
 * The logo URL to render: the holiday's, unless there is none or that exact URL already failed to
 * load, in which case `defaultSrc`. A different URL (another holiday or theme) is tried afresh.
 */
export function resolveLogoSrc(holidayUrl: string | undefined, failedUrl: string | undefined, defaultSrc: string): string {
   return holidayUrl !== undefined && holidayUrl !== failedUrl ? holidayUrl : defaultSrc;
}

/** URL of the holiday's header image, or undefined when it has none. */
export function holidayHeaderUrl(holiday: GetDashboardHolidayResponse | undefined): string | undefined {
   if (!holiday?.hasHeaderImage) {
      return undefined;
   }

   return `/api/v1/dashboard/holidays/${encodeURIComponent(holiday.id)}/header`;
}

/**
 * How to lay out a header image in the band: "natural" keeps a picture narrower than the band at its
 * own size; anything else, including an unknown width, fills and crops the band ("cover").
 */
export function holidayImageFit(imageWidth: number, bandWidth: number): "natural" | "cover" {
   const known = Number.isFinite(imageWidth) && imageWidth > 0 && Number.isFinite(bandWidth) && bandWidth > 0;
   return known && imageWidth < bandWidth ? "natural" : "cover";
}

/** Colours for the holiday notice: an opaque black box with white text in the dark theme, inverted in the light theme. */
export function holidayNoticeColors(darkTheme: boolean): { background: string; text: string } {
   return darkTheme ? { background: "#000000", text: "#ffffff" } : { background: "#ffffff", text: "#000000" };
}

/**
 * Splits a holiday name into its leading whitespace, visible text and trailing whitespace. The notice
 * draws the whitespace outside its box so it can nudge the text sideways. A whitespace-only name has no text.
 */
export function splitHolidayName(name: string): { before: string; text: string; after: string } {
   const text = name.trim();
   if (!text) {
      return { before: name, text: "", after: "" };
   }

   const start = name.indexOf(text);
   return { before: name.slice(0, start), text, after: name.slice(start + text.length) };
}

/** The `?holiday=` query value, or undefined when absent or empty. `search` may start with `?`. */
export function holidayOverrideId(search: string): string | undefined {
   return new URLSearchParams(search).get('holiday') || undefined;
}

/**
 * Composes the preference, the query override and the date window; the store calls this and holds no logic.
 * It parses the `?holiday=` query and the preference, then delegates to `resolveActiveHoliday`. This is
 * the entry point callers should use.
 */
export function activeHolidayFor(
   holidays: GetDashboardHolidayResponse[], search: string,
   pref: string | undefined, now: Date): GetDashboardHolidayResponse | undefined {

   return resolveActiveHoliday(holidays, now, holidayOverrideId(search), isHolidayEventsEnabled(pref));
}
