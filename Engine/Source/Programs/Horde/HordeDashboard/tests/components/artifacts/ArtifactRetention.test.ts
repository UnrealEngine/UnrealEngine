// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { GetDashboardArtifactTypeResponse } from 'horde/backend/Api';
import type { Dashboard } from 'horde/backend/Dashboard';
import {
   artifactBrowseFailedText,
   artifactLoadFailedText,
   getArtifactKeepDays,
   getArtifactNotFoundText,
   getArtifactPathGoneText,
   getArtifactPendingText,
   getArtifactRetentionText,
   getArtifactUnavailableText,
   isArtifactRetentionElapsed
} from 'horde/components/artifacts/ArtifactRetention';

// Retention policy comes from the dashboard config, ie server state, so it is the one input here which
// has to be mocked.  A type absent from this map stands for one the server told us nothing about, which
// is the common case and the reason the wording is hedged.
const { artifactTypeInfo } = vi.hoisted(() => ({ artifactTypeInfo: new Map<string, number | null | undefined>() }));

vi.mock('horde/backend/Dashboard', () => {

   // Typed off the real method, so renaming it or renaming keepDays on its response fails to compile here
   // rather than leaving the fake quietly answering a shape the source has stopped reading.  satisfies is
   // what makes the second of those bite — a misspelled key only widens the inferred return type, which
   // the annotation alone accepts.  The cast is for the null window below, out of contract for the
   // response and injected deliberately.
   const getArtifactTypeInfo: Dashboard['getArtifactTypeInfo'] = (type) => {
      return artifactTypeInfo.has(type)
         ? { type: type, keepDays: artifactTypeInfo.get(type) as number | undefined } satisfies GetDashboardArtifactTypeResponse
         : undefined;
   };

   return { default: { getArtifactTypeInfo } };
});

const DAY = 86400000;

beforeEach(() => {
   artifactTypeInfo.clear();
});

describe('getArtifactKeepDays', () => {

   it('returns the window the server gave for the type', () => {
      artifactTypeInfo.set('step-output', 7);
      expect(getArtifactKeepDays('step-output')).toBe(7);
   });

   it('is undefined for a type the server said nothing about', () => {
      expect(getArtifactKeepDays('step-output')).toBeUndefined();
   });

   it('is undefined with no type to look up', () => {
      expect(getArtifactKeepDays(undefined)).toBeUndefined();
   });
});

describe('getArtifactRetentionText', () => {

   it('singularises a one day window', () => {
      artifactTypeInfo.set('step-trace', 1);
      expect(getArtifactRetentionText('step-trace')).toBe('about 1 day');
   });

   it('pluralises every other window', () => {
      artifactTypeInfo.set('step-saved', 21);
      expect(getArtifactRetentionText('step-saved')).toBe('about 21 days');
   });

   it('is undefined for a type with no known policy', () => {
      expect(getArtifactRetentionText('step-saved')).toBeUndefined();
   });

   it('is undefined with no type to look up', () => {
      expect(getArtifactRetentionText(undefined)).toBeUndefined();
   });

   it('is undefined where the server knows the type but gave no window for it', () => {
      artifactTypeInfo.set('step-output', undefined);
      expect(getArtifactRetentionText('step-output')).toBeUndefined();
   });

   // null is out of contract for GetDashboardArtifactTypeResponse, and is defended anyway because the
   // alternative is reading it as a zero day window and telling everyone their artifacts have gone
   it('is undefined where the window arrives as null rather than absent', () => {
      artifactTypeInfo.set('step-output', null);
      expect(getArtifactRetentionText('step-output')).toBeUndefined();
   });

   // KeepDays is int? on the server and 0 is legal, meaning the next sweep rather than no policy at
   // all, so it has to read as a window and not as an unknown
   it('reads a zero day window as less than a day', () => {
      artifactTypeInfo.set('step-output', 0);
      expect(getArtifactKeepDays('step-output')).toBe(0);
      expect(getArtifactRetentionText('step-output')).toBe('less than a day');
   });
});

describe('isArtifactRetentionElapsed', () => {

   const now = new Date('2026-08-18T12:00:00.000Z');

   beforeEach(() => {
      vi.useFakeTimers();
      vi.setSystemTime(now);
      artifactTypeInfo.set('step-output', 7);
   });

   afterEach(() => {
      vi.useRealTimers();
   });

   it('is false at exactly the retention window, which has not elapsed yet', () => {
      expect(isArtifactRetentionElapsed('step-output', new Date(now.getTime() - (7 * DAY)))).toBe(false);
   });

   it('is true one millisecond past the retention window', () => {
      expect(isArtifactRetentionElapsed('step-output', new Date(now.getTime() - (7 * DAY) - 1))).toBe(true);
   });

   // Both forms the signature accepts are pinned as equivalent, the string being the one the live
   // callers pass and the Date the one the tests around this reach for
   it('accepts a server timestamp string as well as a Date', () => {
      expect(isArtifactRetentionElapsed('step-output', '2026-08-01T12:00:00.000Z')).toBe(true);
      expect(isArtifactRetentionElapsed('step-output', '2026-08-17T12:00:00.000Z')).toBe(false);
      expect(isArtifactRetentionElapsed('step-output', new Date('2026-08-01T12:00:00.000Z'))).toBe(true);
      expect(isArtifactRetentionElapsed('step-output', new Date('2026-08-17T12:00:00.000Z'))).toBe(false);
   });

   // The function exists to stop callers asserting an expiry they cannot back up, so every unknown has
   // to come back false however old the artifact is
   it('is false for a type with no known policy, however old the artifact', () => {
      expect(isArtifactRetentionElapsed('step-trace', new Date(now.getTime() - (365 * DAY)))).toBe(false);
   });

   it('is false with no reference time to measure from', () => {
      expect(isArtifactRetentionElapsed('step-output', undefined)).toBe(false);
   });

   // Both callers hand a server timestamp straight through (StepRetryModal.tsx:154 and
   // JobOperationsBar.tsx:370), so a malformed one reaches the comparison as NaN and has to come back
   // false like any other unknown rather than reading as a window which has run out
   it('is false for a reference time which cannot be parsed', () => {
      expect(isArtifactRetentionElapsed('step-output', 'not-a-timestamp')).toBe(false);
   });

   it('is false with no type to look up', () => {
      expect(isArtifactRetentionElapsed(undefined, new Date(now.getTime() - (365 * DAY)))).toBe(false);
   });

   // A zero day window sweeps on the next pass, so it has elapsed for anything already uploaded.
   it('treats a zero day window as elapsed as soon as the artifact exists', () => {
      artifactTypeInfo.set('step-output', 0);
      expect(isArtifactRetentionElapsed('step-output', new Date(now.getTime() - 1))).toBe(true);
      expect(isArtifactRetentionElapsed('step-output', now)).toBe(false);
   });

   it('is false where the server knows the type but gave no window for it', () => {
      artifactTypeInfo.set('step-output', undefined);
      expect(isArtifactRetentionElapsed('step-output', new Date(now.getTime() - (365 * DAY)))).toBe(false);
   });

   // The one input for which the unknown window guard is load bearing rather than incidental: null
   // multiplies out to a zero millisecond window, so without the guard everything already uploaded
   // reads as expired.  Every other unknown reaches the comparison as NaN and is false anyway.
   it('is false where the window arrives as null rather than absent', () => {
      artifactTypeInfo.set('step-output', null);
      expect(isArtifactRetentionElapsed('step-output', new Date(now.getTime() - (365 * DAY)))).toBe(false);
   });
});

describe('getArtifactUnavailableText', () => {

   it('names the artifact and quotes the window when the server gave one', () => {
      artifactTypeInfo.set('step-saved', 21);
      const text = getArtifactUnavailableText('step-saved', 'Logs');
      expect(text).toContain('The Logs artifact');
      expect(text).toContain('Logs artifacts are kept for about 21 days');
   });

   // The type key is a config key rather than anything a user chose, so it is named in words or not at
   // all.  A type outside the fixed set a step uploads under has no name of its own to give.
   it('names the type in words and never by its key', () => {
      artifactTypeInfo.set('step-output', 3);
      const text = getArtifactUnavailableText('step-output', 'Temp Storage');
      expect(text).toContain('Temp Storage artifacts are kept for about 3 days');
      expect(text).not.toContain('step-output');
   });

   it('says nothing of the type where it has no name of its own', () => {
      artifactTypeInfo.set('some-custom-type', 3);
      const text = getArtifactUnavailableText('some-custom-type', 'Custom');
      expect(text).toContain('Artifacts of this type are kept for about 3 days');
      expect(text).not.toContain('some-custom-type');
   });

   it('still gives both causes when no window is known', () => {
      const text = getArtifactUnavailableText('step-saved', 'Logs');
      expect(text).toContain('The Logs artifact');
      expect(text).toContain('may not have been produced');
      expect(text).toContain('cleaned up by artifact retention');
   });

   it('falls back to a generic subject with no display name', () => {
      expect(getArtifactUnavailableText('step-saved', undefined)).toContain('This artifact');
   });

   // Deletion leaves no tombstone, so the dashboard can never state a cause outright.  Both branches
   // have to stay hedged, including the one which knows a retention window
   it('never states a cause outright, with or without a known window', () => {
      artifactTypeInfo.set('step-saved', 21);
      const withWindow = getArtifactUnavailableText('step-saved', 'Logs');
      const withoutWindow = getArtifactUnavailableText('step-trace', 'Traces');
      for (const text of [withWindow, withoutWindow]) {
         expect(text).toContain('may not have been produced');
         expect(text).toContain('cleaned up');
      }
   });
});

describe('getArtifactPendingText', () => {

   // An artifact is registered with the server when its upload begins, so a running step's artifact can
   // be absent or unbrowsable for reasons retention has nothing to do with
   it('blames the running step and never retention', () => {
      const text = getArtifactPendingText('Traces');
      expect(text).toContain('The Traces artifact');
      expect(text).toContain('still running');
      expect(text).toContain('may not have been produced');
      expect(text).toContain('may still be uploading');
      expect(text).not.toMatch(/retention|cleaned up/i);
   });

   it('falls back to a generic subject with no display name', () => {
      const text = getArtifactPendingText(undefined);
      expect(text).toContain('This artifact');
      expect(text).not.toMatch(/retention|cleaned up/i);
   });
});

describe('getArtifactPathGoneText', () => {

   it('quotes the path which went missing', () => {
      expect(getArtifactPathGoneText('Engine/Saved/Logs')).toContain('"Engine/Saved/Logs"');
   });

   it('names the root when the path is the root', () => {
      expect(getArtifactPathGoneText('')).toContain('The root of this artifact');
   });

   it('warns that the listing on screen is now stale', () => {
      expect(getArtifactPathGoneText('Engine/Saved/Logs')).toContain('out of date');
   });

   // The path reaches this function from a DetailsList renderer whose item is typed any
   // (ArtifactsModal.tsx:681), so a directory entry with no name arrives as undefined in spite of the
   // string signature.  The optional chain is what turns that into the root wording instead of a throw,
   // which is worth pinning since nothing in the type system is holding it up
   it('falls back to the root wording rather than throwing when the path is missing entirely', () => {
      expect(getArtifactPathGoneText(undefined as unknown as string)).toContain('The root of this artifact');
   });
});

describe('getArtifactNotFoundText', () => {

   it('quotes the id, which is all a link from outside Horde carries', () => {
      expect(getArtifactNotFoundText('65c1f0e3d4b2a1')).toContain('65c1f0e3d4b2a1');
   });

   it('gives both retention and a bad link as causes, since no type is known to look up a policy for', () => {
      const text = getArtifactNotFoundText('65c1f0e3d4b2a1');
      expect(text).toContain('cleaned up by artifact retention');
      expect(text).toContain('link may be incorrect');
   });
});

describe('request failure wording', () => {

   // Only a 404 is evidence that an artifact is gone.  A server or connection error means it may well
   // still be there, so neither of these may present a failure as a deletion
   it('never presents a request failure as a deletion', () => {
      expect(artifactLoadFailedText).not.toMatch(/retention|cleaned up/i);
      expect(artifactBrowseFailedText).not.toMatch(/retention|cleaned up/i);
   });

   it('says the artifact may still be there', () => {
      expect(artifactLoadFailedText).toContain('may still be available');
      expect(artifactBrowseFailedText).toContain('may still be there');
   });
});
