// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Kept free of API imports so the layout worker bundle stays small.

/** Dependency kinds in precedence order. A step can report several relations to the same prerequisite; the first kind wins. */
export const dependencyKinds = ["required-input", "optional-input", "order"] as const;

export type DependencyKind = typeof dependencyKinds[number];

export type DependencyEdge = {
   key: string;
   prerequisiteId: string;
   dependentId: string;
   kind: DependencyKind;
};

/** Ordinal (not locale-aware) comparison: fast and deterministic, for ordering that users never read. */
export function compareOrdinal(first: string, second: string): number {
   return first < second ? -1 : first > second ? 1 : 0;
}

export function compareEdges(first: DependencyEdge, second: DependencyEdge): number {
   return compareOrdinal(first.prerequisiteId, second.prerequisiteId)
      || compareOrdinal(first.dependentId, second.dependentId)
      || dependencyKinds.indexOf(first.kind) - dependencyKinds.indexOf(second.kind);
}
