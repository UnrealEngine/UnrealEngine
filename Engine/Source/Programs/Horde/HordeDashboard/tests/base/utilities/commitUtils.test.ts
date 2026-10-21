// Copyright Epic Games, Inc. All Rights Reserved.

import { describe, expect, it } from 'vitest';
import { getJobCommitHash, getPreflightCL, isRevisionSignature, normalizePreflightRef } from 'horde/base/utilities/commitUtils';

const signature = 'A1B2C3D4E5F6A1B2C3D4E5F6A1B2C3D4E5F6A1B2C3D4E5F6A1B2C3D4E5F6A1B2';

describe('getJobCommitHash', () => {

   it('returns the hash from a { name, order } commit', () => {
      expect(getJobCommitHash({ name: signature })).toBe(signature);
   });

   it('returns a hash that starts with a digit', () => {
      expect(getJobCommitHash({ name: '4' + signature.substring(1) })).toBe('4' + signature.substring(1));
   });

   it('returns undefined for a Perforce changelist or no commit', () => {
      expect(getJobCommitHash({ name: '12345' })).toBeUndefined();
      expect(getJobCommitHash({ name: '' })).toBeUndefined();
      expect(getJobCommitHash(undefined)).toBeUndefined();
   });
});

describe('isRevisionSignature', () => {

   it('accepts 64 hex characters in either case', () => {
      expect(isRevisionSignature(signature)).toBe(true);
      expect(isRevisionSignature(signature.toLowerCase())).toBe(true);
   });

   it('accepts a signature that starts with a digit', () => {
      expect(isRevisionSignature('4' + signature.substring(1))).toBe(true);
   });

   it('rejects a revision number, a branch name and a truncated hash', () => {
      expect(isRevisionSignature('12345')).toBe(false);
      expect(isRevisionSignature('users/AnneDroid/MyFeature')).toBe(false);
      expect(isRevisionSignature(signature.substring(0, 63))).toBe(false);
   });

   it('rejects a 64 character string containing a non-hex character', () => {
      expect(isRevisionSignature('g' + signature.substring(1))).toBe(false);
   });
});

describe('normalizePreflightRef', () => {

   it('folds a revision signature to lowercase', () => {
      expect(normalizePreflightRef(signature)).toBe(signature.toLowerCase());
   });

   it('leaves a branch name exactly as typed', () => {
      // The server matches branch names case-sensitively, so folding makes them unresolvable
      expect(normalizePreflightRef('users/AnneDroid/MyFeature')).toBe('users/AnneDroid/MyFeature');
   });

   it('treats a hex-looking name that is not 64 characters as a branch', () => {
      expect(normalizePreflightRef(signature.substring(0, 63))).toBe(signature.substring(0, 63));
   });
});

describe('getPreflightCL', () => {

   it('reads a numeric commit id as a changelist', () => {
      expect(getPreflightCL('12345', 12345)).toBe(12345);
   });

   it('returns undefined for a hash, rather than the -1 the legacy field carries', () => {
      // GetJobResponse derives preflightChange from the commit id, so a job on a hash VCS reports
      // -1. Callers seeding a changelist field depend on that not coming back as a number.
      expect(getPreflightCL(signature.toLowerCase(), -1)).toBeUndefined();
   });

   it('falls back to the legacy field when there is no commit id', () => {
      expect(getPreflightCL(undefined, 12345)).toBe(12345);
      expect(getPreflightCL(undefined, -1)).toBeUndefined();
   });
});
