// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import moment from 'moment-timezone';
import { displayTimeZone } from 'horde/base/utilities/timeUtils';
import { TestOutcome } from './api';

export const outcomeRank = (outcome: TestOutcome): number => outcome === TestOutcome.Unspecified ? 2 : outcome === TestOutcome.Failure ? 1 : 0;

export const worstSession = <T extends { outcome: TestOutcome }>(sessions: readonly T[]): T | undefined =>
    sessions.reduce<T | undefined>((worst, s) => !worst || outcomeRank(s.outcome) > outcomeRank(worst.outcome) ? s : worst, undefined);

export const isSameDay = (time: Date | number | undefined, now: Date | number, timeZone: string): boolean => {
    const ms = time instanceof Date ? time.getTime() : time;
    if (!ms || ms <= 0) return false;
    return moment.tz(ms, timeZone).isSame(moment.tz(now, timeZone), 'day');
};

export const isFromToday = (time: Date | number | undefined, now: number = Date.now()): boolean => isSameDay(time, now, displayTimeZone());
