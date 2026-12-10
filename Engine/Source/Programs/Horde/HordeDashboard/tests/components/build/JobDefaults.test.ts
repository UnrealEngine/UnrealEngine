// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from 'vitest';
import { Priority } from 'horde/backend/Api';
import type { GetTemplateResponseBase } from 'horde/backend/Api';
import { isDefaultJobName, jobNameForRequest } from 'horde/components/build/JobDefaults';

// Template names are taken from HordeServer/Defaults/ue5-release-[version].stream.json so the fixtures
// stay recognisable
//
// typed rather than cast, so a change to GetTemplateResponseBase fails to compile here
const template = (name: string, priority?: Priority): GetTemplateResponseBase => {
   return {
      name: name,
      priority: priority,
      allowPreflights: true,
      updateIssues: false,
      arguments: [],
      parameters: []
   };
};

describe('isDefaultJobName', () => {

   it('treats a name still matching its template as the default', () => {
      expect(isDefaultJobName('Default Presubmit Tests', template('Default Presubmit Tests'))).toBe(true);
   });

   it('treats a name the user chose as a change', () => {
      expect(isDefaultJobName('My Preflight', template('Default Presubmit Tests'))).toBe(false);
   });

   it('is case sensitive, since the server stores the name verbatim', () => {
      expect(isDefaultJobName('default presubmit tests', template('Default Presubmit Tests'))).toBe(false);
   });

   // padding is not a naming choice, and jobNameForRequest trims the name it submits, so the
   // padded and unpadded spellings of a template name are the same job name on both sides
   it('ignores surrounding whitespace on either side', () => {
      expect(isDefaultJobName('  Default Presubmit Tests  ', template('Default Presubmit Tests'))).toBe(true);
      expect(isDefaultJobName('Default Presubmit Tests', template(' Default Presubmit Tests '))).toBe(true);
   });

   it('treats an absent or blank name as the default', () => {
      expect(isDefaultJobName(undefined, template('Default Presubmit Tests'))).toBe(true);
      expect(isDefaultJobName('', template('Default Presubmit Tests'))).toBe(true);
      expect(isDefaultJobName('   ', template('Default Presubmit Tests'))).toBe(true);
   });

   it('treats any name as a change when there is no template to compare against', () => {
      expect(isDefaultJobName('My Preflight', undefined)).toBe(false);
      expect(isDefaultJobName(undefined, undefined)).toBe(true);
   });
});

describe('jobNameForRequest', () => {

   it('omits a default name so the server resolves it from the template', () => {
      expect(jobNameForRequest('Default Presubmit Tests', template('Default Presubmit Tests'))).toBe(undefined);
   });

   it('omits an absent or blank name', () => {
      expect(jobNameForRequest(undefined, template('Default Presubmit Tests'))).toBe(undefined);
      expect(jobNameForRequest('', template('Default Presubmit Tests'))).toBe(undefined);
      expect(jobNameForRequest('   ', template('Default Presubmit Tests'))).toBe(undefined);
   });

   it('sends a name the user chose', () => {
      expect(jobNameForRequest('My Preflight', template('Default Presubmit Tests'))).toBe('My Preflight');
   });

   // the compare trims, so submission has to trim as well or a padded name would round trip
   // differently depending on whether it happened to match the template
   it('trims the name it sends, matching the compare', () => {
      expect(jobNameForRequest('  My Preflight  ', template('Default Presubmit Tests'))).toBe('My Preflight');
      expect(jobNameForRequest('  Default Presubmit Tests  ', template('Default Presubmit Tests'))).toBe(undefined);
   });
});
