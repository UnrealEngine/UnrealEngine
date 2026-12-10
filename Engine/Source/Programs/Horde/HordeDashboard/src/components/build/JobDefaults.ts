// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { GetTemplateResponseBase } from "../../backend/Api";

// The server fills in whatever the create request leaves out: name = create.Name ?? template.Name.
// So a job seeded into the new build dialog carries a name nobody chose, and "has a name" has to be
// asked against that default.

export const isDefaultJobName = (name?: string, template?: GetTemplateResponseBase): boolean => {
   const trimmed = name?.trim();
   return !trimmed || trimmed === template?.name?.trim();
}

// The name to put on a create request: nothing at all when it is only the default, so the server
// resolves it as it would for a fresh build, and trimmed otherwise.  Padding is not a naming choice,
// and the request trims every other field it sends, so it is normalised on both sides of the compare.
export const jobNameForRequest = (name?: string, template?: GetTemplateResponseBase): string | undefined => {
   return isDefaultJobName(name, template) ? undefined : name?.trim();
}
