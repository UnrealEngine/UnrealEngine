// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::Mutable::Private
{
	class FSkeletalMesh;

	/** Merge AddedMesh into Base. The result keeps the overlay material of Base. With bBakeAddedOverlayMaterial, the overlay
	  * material of AddedMesh is written into its slots that have none, so that its sections keep rendering it. */
	void SkeletalMeshMerge(FSkeletalMesh& Base, FSkeletalMesh& AddedMesh, bool bBakeAddedOverlayMaterial);
}
