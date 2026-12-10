// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Display names for artifact types, and the sentinel used where a link carries no type at all.  The
// same type is named in the step artifacts menu, in the title of the artifact browser and in retention
// wording, so the names live here rather than at each use, where they had already drifted apart.  The
// raw type key is a config key rather than anything a user chose, so it should not reach the screen.

/** Sentinel context for a link which carries an artifact id but no artifact type, ie a log line with no
 *  ArtifactType property, see the TagType.ArtifactId case in LogRender.tsx.  It matches no artifact
 *  type, and exists so such a link still opens the browser on the id alone. */
export const artifactNoContext = "_none";

// The types a step uploads under.  A type which is not here is a custom one, named by the artifact
// itself rather than by us.
const artifactTypeNames = new Map<string, string>([
   ["step-saved", "Logs"],
   ["step-output", "Temp Storage"],
   ["step-trace", "Traces"]
]);

/** Display name for an artifact type, or undefined for a type with no name of its own. */
export const getArtifactTypeName = (type?: string): string | undefined => {
   return type ? artifactTypeNames.get(type) : undefined;
}

/** Subject for wording about every artifact of a type, ie "Temp Storage artifacts", falling back to a
 *  phrase which names no type where the type has no display name of its own. */
export const getArtifactTypeSubject = (type?: string): string => {

   const name = getArtifactTypeName(type);
   return name ? `${name} artifacts` : "Artifacts of this type";
}
