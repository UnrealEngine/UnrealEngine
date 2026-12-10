// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import moment from 'moment-timezone';
import {
   getBatchInitElapsedAligned, getElapsedString, getElapsedStringAligned,
   getStepElapsed, getStepElapsedAligned, msecToElapsed
} from 'horde/base/utilities/timeUtils';

// Importing Dashboard for real reaches UserInactivity, whose module body calls
// window.addEventListener, and there is no window here.  Nothing under test reads it.
vi.mock('horde/backend/Dashboard', () => ({ default: {} }));

const SECOND = 1000;
const MINUTE = 60 * SECOND;
const HOUR = 60 * MINUTE;
const DAY = 24 * HOUR;

const elapsed = (ms: number, includeSeconds?: boolean) => getElapsedString(moment(0), moment(ms), includeSeconds);

// msecToElapsed is untouched by this change, so these cases only pin it.  It feeds the timeline and
// trends axes, the timing delta sentences and a dozen plugin surfaces, none of them a narrow aligned
// column, so the column work went to getElapsedStringAligned instead of here.  Note the trailing
// space in most of the expectations: it is real, and doubles up at the two callers that splice this
// mid string, giving "(5m  longer than normal)" and "5m  / 3:01 PM - 3:06 PM".
describe('msecToElapsed', () => {

   it('drops every zero unit, so "1h 23s" is left as it is', () => {
      expect(msecToElapsed(HOUR + 23 * SECOND)).toBe('1h 23s ');
      expect(msecToElapsed(HOUR)).toBe('1h ');
      expect(msecToElapsed(HOUR + 5 * MINUTE + 23 * SECOND)).toBe('1h 5m 23s ');
   });

   it('returns "0s" with no trailing space, unlike every other duration', () => {
      // The zero case is assigned rather than appended, which is why it alone has no trailing space
      expect(msecToElapsed(0)).toBe('0s');
      expect(msecToElapsed(5 * MINUTE, false)).toBe('0s');
   });

   it('rolls days and longer up into hours', () => {
      // 366 days is really 8784h: the 365 day multiplier is pre-existing, pinned not corrected.
      // 31 + 9 is 40, so 40 days is exact; 31 + 31 + 1 is 63, so 62 days reads 1512h not 1488h
      expect(msecToElapsed(2 * DAY)).toBe('48h ');
      expect(msecToElapsed(2 * DAY + 5 * SECOND)).toBe('48h 5s ');
      expect(msecToElapsed(40 * DAY)).toBe('960h ');
      expect(msecToElapsed(62 * DAY)).toBe('1512h ');
      expect(msecToElapsed(366 * DAY)).toBe('8760h ');
   });

   it('omits seconds when not asked for, unless nothing coarser rendered', () => {
      expect(msecToElapsed(HOUR + 23 * SECOND, true, false)).toBe('1h ');
      expect(msecToElapsed(5 * MINUTE + 23 * SECOND, true, false)).toBe('5m ');
      expect(msecToElapsed(23 * SECOND, true, false)).toBe('23s ');
   });

   it('drops minutes and seconds together when minutes are excluded', () => {
      expect(msecToElapsed(HOUR + 5 * MINUTE + 23 * SECOND, false)).toBe('1h ');
   });

   it('signs every component of a negative duration', () => {
      // moment marks each component negative and this builds the string straight off them.  No caller
      // passes a negative - both timing deltas take Math.abs - so it is pinned rather than fixed.
      expect(msecToElapsed(-5 * MINUTE)).toBe('-5m ');
      expect(msecToElapsed(-(2 * MINUTE + 3 * SECOND))).toBe('-2m -3s ');
      expect(msecToElapsed(-(HOUR + 23 * SECOND))).toBe('-1h -23s ');
      expect(msecToElapsed(-500)).toBe('0s');
   });
});

// Left exactly as it was, so these cases pin the old behaviour - including the "1h 23s" this change
// exists to stop - and an edit to the shared helper has to be deliberate rather than a side effect.
describe('getElapsedString', () => {

   it('drops every zero unit, which is the misread the aligned form fixes', () => {
      expect(elapsed(HOUR + 23 * SECOND)).toBe('1h 23s');
      expect(elapsed(2 * DAY + 5 * SECOND)).toBe('2d 5s');
   });

   it('keeps days as a unit rather than prose', () => {
      expect(elapsed(2 * DAY)).toBe('2d 0s');
      expect(elapsed(29 * DAY + 11 * HOUR)).toBe('29d 11h 0s');
   });

   it('emits a trailing zero seconds field', () => {
      expect(elapsed(HOUR)).toBe('1h 0s');
      expect(elapsed(5 * MINUTE)).toBe('5m 0s');
   });

   it('does not clamp a window that runs backwards', () => {
      expect(elapsed(-(2 * MINUTE + 3 * SECOND))).toBe('-2m 0s');
      expect(elapsed(-(HOUR + 23 * SECOND))).toBe('-1h 0s');
   });

   it('omits seconds when not asked for, unless nothing coarser rendered', () => {
      expect(elapsed(DAY + 5 * MINUTE, false)).toBe('1d 5m');
      expect(elapsed(23 * SECOND, false)).toBe('23s');
      expect(elapsed(0, false)).toBe('0s');
   });

   it('describes a long window in prose, leading space and all', () => {
      expect(elapsed(31 * DAY)).toBe(' 1 month');
      expect(elapsed(365 * DAY)).toBe(' 11 months');
      expect(elapsed(366 * DAY)).toBe('1 year');
   });
});

describe('getElapsedStringAligned', () => {

   const aligned = (ms: number, includeSeconds?: boolean) =>
      getElapsedStringAligned(moment(0), moment(ms), includeSeconds);

   it('renders a zero window as seconds', () => {
      expect(aligned(0)).toBe('0s');
   });

   it('renders every unit from the coarsest non-zero one down to the finest', () => {
      // Nothing is dropped off the tail, so every row has a seconds field to line up with
      expect(aligned(HOUR)).toBe('1h 00m 00s');
      expect(aligned(HOUR + 5 * MINUTE)).toBe('1h 05m 00s');
      expect(aligned(5 * MINUTE)).toBe('5m 00s');
   });

   it('pads every unit after the leading one to two digits', () => {
      // The leading unit is the magnitude, with no band above it to line up with
      expect(aligned(HOUR + MINUTE + SECOND)).toBe('1h 01m 01s');
      expect(aligned(5 * MINUTE + 3 * SECOND)).toBe('5m 03s');
      expect(aligned(3 * HOUR + 7 * MINUTE + 2 * SECOND)).toBe('3h 07m 02s');
   });

   it('puts the 23 of "1h 23s" in the seconds band, not the minutes one', () => {
      // The original misread: right aligned, this 23 sits under the 23s of "1h 15m 23s"
      expect(aligned(HOUR + 23 * SECOND)).toBe('1h 00m 23s');
      expect(aligned(HOUR + 15 * MINUTE + 23 * SECOND)).toBe('1h 15m 23s');
   });

   it('lines the seconds field up across every window the unit list covers', () => {
      [HOUR + 23 * SECOND, HOUR + 15 * MINUTE + 23 * SECOND, 23 * HOUR + 59 * MINUTE + 59 * SECOND,
         5 * MINUTE + 3 * SECOND, 59 * MINUTE + 59 * SECOND].forEach(ms => {
            expect(aligned(ms)).toMatch(/\s\d{2}s$/);
         });
   });

   it('drops the units above the first non-zero one', () => {
      expect(aligned(23 * SECOND)).toBe('23s');
      expect(aligned(5 * MINUTE + 23 * SECOND)).toBe('5m 23s');
      expect(aligned(23 * HOUR + 59 * MINUTE + 59 * SECOND)).toBe('23h 59m 59s');
   });

   it('caps the unit list at eleven characters, which is what moving days to prose bought', () => {
      // The columns are 90 to 110px.  As a unit, days reached "29d 11h 59m 59s", fifteen characters.
      expect(aligned(DAY - SECOND)).toBe('23h 59m 59s');
      expect(aligned(DAY - SECOND)).toHaveLength(11);
   });

   it('renders a window of a day or more as prose, swallowing the finer units', () => {
      // The server caps a step at 24h, so this is near unreachable for one.  Batch windows are not.
      expect(aligned(DAY)).toBe('1 day');
      expect(aligned(2 * DAY + 5 * SECOND)).toBe('2 days');
      expect(aligned(29 * DAY + 11 * HOUR)).toBe('29 days');
   });

   it('stops at minutes when seconds are excluded, still padded', () => {
      expect(aligned(23 * HOUR + 5 * MINUTE, false)).toBe('23h 05m');
      expect(aligned(HOUR + 23 * SECOND, false)).toBe('1h 00m');
      expect(aligned(DAY + 5 * MINUTE, false)).toBe('1 day');
   });

   it('still shows seconds when nothing coarser would render, even with seconds excluded', () => {
      expect(aligned(23 * SECOND, false)).toBe('23s');
      expect(aligned(0, false)).toBe('0s');
   });

   it('never returns padding whitespace', () => {
      // Unlike getElapsedString, which leaks a leading space on a months only window
      [0, 23 * SECOND, HOUR + 23 * SECOND, DAY - SECOND, DAY, 2 * DAY, 30 * DAY,
         31 * DAY, 62 * DAY, 366 * DAY].forEach(ms => {
            const result = aligned(ms);
            expect(result).toBe(result.trim());
         });
   });

   it('counts days up to the point moment starts reporting months', () => {
      expect(aligned(28 * DAY)).toBe('28 days');
      expect(aligned(30 * DAY)).toBe('30 days');
      expect(aligned(31 * DAY)).toBe('1 month');
   });

   it('renders only the most significant prose unit', () => {
      // What moment leaves under a month or a year is a remainder of an approximation, not a real
      // quantity: 62 days bubbles to 2 months and 1 day only because 2 of its 30.44 day months round
      // up to 61.  moment's components for each input are given on the right.
      expect(aligned(1066 * DAY)).toBe('2 years');       // y2 mo11
      expect(aligned(800 * DAY)).toBe('2 years');        // y2 mo2  d8
      expect(aligned(397 * DAY)).toBe('1 year');         // y1 mo1  d1
      expect(aligned(366 * DAY)).toBe('1 year');         // y1
      expect(aligned(365 * DAY)).toBe('11 months');      // mo11 d30
      expect(aligned(91 * DAY)).toBe('2 months');        // mo2  d30
      expect(aligned(62 * DAY)).toBe('2 months');        // mo2  d1
      expect(aligned(DAY + 23 * HOUR)).toBe('1 day');    // d1   h23
   });

   it('keeps the whole function within eleven characters', () => {
      // The unit list is capped by "23h 59m 59s" and single unit prose cannot beat it
      [0, 23 * SECOND, DAY - SECOND, DAY, 30 * DAY, 62 * DAY, 365 * DAY, 1066 * DAY].forEach(ms => {
         expect(aligned(ms).length).toBeLessThanOrEqual(11);
      });
   });

   it('clamps a window that runs backwards, which clock skew between server and client produces', () => {
      // A running step diffs a server timestamp against Date.now().  Past a day the clamp is the only
      // thing working: the unit list drops negatives itself, but both prose branches would sign them.
      expect(aligned(-3 * SECOND)).toBe('0s');
      expect(aligned(-(HOUR + 23 * SECOND))).toBe('0s');
      expect(aligned(-2 * DAY)).toBe('0s');
      expect(aligned(-40 * DAY)).toBe('0s');
   });
});

// The wrappers and the two windows behind them are new here, and the batch init window is the only
// non-trivial logic in the change: it measures to the earliest step start, not the latest.
describe('step and batch elapsed wrappers', () => {

   const START = '2026-01-01T00:00:00.000Z';
   const NOW = '2026-01-01T01:00:00.000Z';

   beforeEach(() => {
      vi.useFakeTimers();
      vi.setSystemTime(new Date(NOW));
   });

   afterEach(() => {
      vi.useRealTimers();
   });

   const step = (startTime?: string, finishTime?: string) =>
      ({ startTime: startTime, finishTime: finishTime }) as any;

   const batch = (startTime?: string, finishTime?: string, steps: any[] = []) =>
      ({ startTime: startTime, finishTime: finishTime, steps: steps }) as any;

   it('returns an empty string when there is no window to measure', () => {
      expect(getStepElapsed(undefined)).toBe('');
      expect(getStepElapsedAligned(undefined)).toBe('');
      expect(getBatchInitElapsedAligned(undefined)).toBe('');
      // A batch that has not started yet, even though one of its steps somehow has
      expect(getBatchInitElapsedAligned(batch(undefined, undefined, [step(START)]))).toBe('');
   });

   it('renders the aligned form only from the Aligned wrappers', () => {
      const finished = step(START, '2026-01-01T01:00:23.000Z');
      expect(getStepElapsed(finished)).toBe('1h 23s');
      expect(getStepElapsedAligned(finished)).toBe('1h 00m 23s');
   });

   it('measures a running step against the current time', () => {
      vi.setSystemTime(new Date('2026-01-01T00:05:03.000Z'));
      expect(getStepElapsedAligned(step(START))).toBe('5m 03s');
   });

   it('stops measuring a step once it has finished', () => {
      // The finish time has to win over Date.now(), or a completed step keeps ticking for ever
      vi.setSystemTime(new Date('2026-01-01T10:00:00.000Z'));
      expect(getStepElapsedAligned(step(START, '2026-01-01T00:05:00.000Z'))).toBe('5m 00s');
   });

   it('measures batch init to the earliest step start, not the latest', () => {
      const b = batch(START, undefined, [
         step('2026-01-01T00:09:00.000Z'),
         step('2026-01-01T00:02:00.000Z'),
         step('2026-01-01T00:05:00.000Z')
      ]);
      expect(getBatchInitElapsedAligned(b)).toBe('2m 00s');
   });

   it('compares step starts to the millisecond, not the second', () => {
      // Later step first: a whole second comparison sees the pair as equal and keeps it, landing on
      // .999 instead of .001.  The batch start is offset so the two windows straddle a second.
      const b = batch('2026-01-01T00:00:00.500Z', undefined, [
         step('2026-01-01T00:00:01.999Z'),
         step('2026-01-01T00:00:01.001Z')
      ]);
      expect(getBatchInitElapsedAligned(b)).toBe('0s');
   });

   it('skips steps that have not started when finding the earliest', () => {
      const b = batch(START, undefined, [step(), step('2026-01-01T00:02:00.000Z'), step()]);
      expect(getBatchInitElapsedAligned(b)).toBe('2m 00s');
   });

   it('falls back to the batch finish time when no step ever started', () => {
      const b = batch(START, '2026-01-01T00:30:00.000Z', [step(), step()]);
      expect(getBatchInitElapsedAligned(b)).toBe('30m 00s');
   });

   it('measures to the current time when no step started and the batch is unfinished', () => {
      expect(getBatchInitElapsedAligned(batch(START, undefined, [step()]))).toBe('1h 00m 00s');
   });
});
