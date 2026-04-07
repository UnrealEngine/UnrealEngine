// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"

class USkeletalMesh;
class USkeleton;

namespace UE::MetaHuman::CrowdEditorUtilities
{
	/**
	 * Enables Nanite on a mesh, changing any settings necessary to ensure it will render correctly.
	 */
	void SafeEnableNanite(TNotNull<USkeletalMesh*> Mesh);

	/** Remove unskinned bones to reduce animation cost */
	void RemoveUnusedBones(TNotNull<USkeletalMesh*> Mesh);

	/** Set bOptimizeForInstancing on all LODs so the mesh works efficiently with ISMKs */
	void SetOptimizeForInstancing(TNotNull<USkeletalMesh*> Mesh);

	/**
	 * Rebind a skeletal mesh to a different skeleton. For each LOD, skin weights on bones that do not
	 * exist in the new skeleton are redistributed to the nearest surviving ancestor bone. The mesh's
	 * reference skeleton is then rebuilt to match the new skeleton and the skeleton pointer is updated.
	 *
	 * @param Mesh			The skeletal mesh to rebind.
	 * @param NewSkeleton	The target skeleton. Must share at least the root bone with the mesh.
	 */
	void RebindToSkeleton(TNotNull<USkeletalMesh*> Mesh, TNotNull<USkeleton*> NewSkeleton);
};
