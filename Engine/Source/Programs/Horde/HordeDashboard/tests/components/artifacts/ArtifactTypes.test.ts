// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from 'vitest';
import { artifactNoContext, getArtifactTypeName, getArtifactTypeSubject } from 'horde/components/artifacts/ArtifactTypes';

describe('artifactNoContext', () => {

   // The sentinel travels in the artifactContext query parameter of a link built from a log line, so it
   // is a value the dashboard reads back out of a URL rather than a private detail
   it('is the sentinel a log line link carries and the artifact browser reads back', () => {
      expect(artifactNoContext).toBe('_none');
   });
});

describe('getArtifactTypeName', () => {

   // The step artifacts menu, the title of the artifact browser and the retention wording all read
   // these, and had named the same type differently before they shared them, so they are pinned here
   it('names each type a step uploads under', () => {
      expect(getArtifactTypeName('step-saved')).toBe('Logs');
      expect(getArtifactTypeName('step-output')).toBe('Temp Storage');
      expect(getArtifactTypeName('step-trace')).toBe('Traces');
   });

   it('is undefined for a custom type, which is named by the artifact itself', () => {
      expect(getArtifactTypeName('some-custom-type')).toBeUndefined();
   });

   it('is undefined with no type to look up', () => {
      expect(getArtifactTypeName(undefined)).toBeUndefined();
   });

   it('is undefined for the no context sentinel, which matches no artifact type', () => {
      expect(getArtifactTypeName(artifactNoContext)).toBeUndefined();
   });
});

describe('getArtifactTypeSubject', () => {

   it('reads as a plural subject for a named type', () => {
      expect(getArtifactTypeSubject('step-output')).toBe('Temp Storage artifacts');
   });

   // The type key is a config key rather than anything a user chose, so an unnamed type is described
   // without being named
   it('names no type where the type has no name of its own', () => {
      expect(getArtifactTypeSubject('some-custom-type')).toBe('Artifacts of this type');
      expect(getArtifactTypeSubject(undefined)).toBe('Artifacts of this type');
   });
});
