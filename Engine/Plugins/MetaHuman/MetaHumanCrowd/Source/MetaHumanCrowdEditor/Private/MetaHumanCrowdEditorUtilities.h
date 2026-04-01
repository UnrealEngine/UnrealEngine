// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"

class USkeletalMesh;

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
};
