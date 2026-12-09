// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "OrientedBoxTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class UTexture2D;
class UWorld;

namespace UE::MeshPartition
{
class FIsolationShadingViewExtension;

/**
* Grays out everything in a world's views except a chosen set of primitives
* The kept primitives render custom depth, and a post-process material injected through
* a world scene view extension keeps the pixels where custom depth matches scene depth.
* So primitives already rendering custom depth stay colored too, and instances active in the same world keep the union
* of their sets: the material is blendable, so the view applies it once.
* Optionally, the colored pixels inside two sets of world boxes are tinted (SetHighlightRegions). An instance doing so pushes
* its own material instance, which no longer merges with other instances.
*/
class FIsolationShading
{
public:
	/** Loads the gray-out material; the shading stays disabled if it's missing. */
	FIsolationShading();
	~FIsolationShading();

	// Copies would restore the same components twice.
	UE_NONCOPYABLE(FIsolationShading);

	/**
	 * Keep InColoredComponents colored and gray out the rest of InWorld (see the class doc for what else stays colored).
	 * Pass the full set each time, without duplicates: components dropped from it get their custom depth setting restored,
	 * and an empty set grays out everything. Call again whenever the set may change, e.g. every tick when rebuilds recreate
	 * the components: passing an unchanged set only costs one lookup per component.
	 */
	void Update(UWorld* InWorld, TConstArrayView<UPrimitiveComponent*> InColoredComponents);

	/**
	 * Tint the colored pixels inside any of the world boxes, with the selected color in InSelectedBoxes and the highlight
	 * color in InHoveredBoxes, which wins where both overlap. Boxes past MaxHighlightBoxes in total are dropped, hovered ones
	 * first. A no-op while the gray-out is off, so call it after Update. Pass the full sets each time: unchanged sets skip
	 * the upload.
	 */
	void SetHighlightRegions(TConstArrayView<Geometry::FOrientedBox3d> InSelectedBoxes, TConstArrayView<Geometry::FOrientedBox3d> InHoveredBoxes);

	/** Remove the tint, keeping the gray-out. */
	void ClearHighlightRegions();

	/** @return Whether the gray-out is on, which SetHighlightRegions needs. */
	bool IsActive() const { return ViewExtension.IsValid(); }

	/** Remove the gray-out and restore the custom depth setting of every component this shading touched. */
	void Reset();

private:
	void CreateHighlightResources();

private:
	// Keys may go stale when components are destroyed.
	using FColoredComponentMap = TMap<TWeakObjectPtr<UPrimitiveComponent>, bool, FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<UPrimitiveComponent>, bool>>;

	/** Highlight boxes the material receives; each one takes three texels of the box texture. */
	static constexpr int32 MaxHighlightBoxes = 256;

	TSharedPtr<FIsolationShadingViewExtension, ESPMode::ThreadSafe> ViewExtension;
	TStrongObjectPtr<UMaterialInterface> IsolationMaterial;

	// Components this shading enabled custom depth on, with their original bRenderCustomDepth.
	FColoredComponentMap ColoredComponents;

	// Scratch for Update, kept to avoid reallocating every tick.
	TSet<UPrimitiveComponent*> DesiredComponents;

	// Created on the first SetHighlightRegions. The view renders this instance directly, since OverrideBlendableSettings
	// would drop its texture parameter.
	TStrongObjectPtr<UMaterialInstanceDynamic> HighlightMaterial;
	TStrongObjectPtr<UTexture2D> HighlightBoxTexture;

	// Texels last uploaded to HighlightBoxTexture with the origin they are relative to and how many of the boxes are
	// selected ones, and the next texels packed by SetHighlightRegions.
	TArray<FVector4f> HighlightBoxTexels;
	TArray<FVector4f> PackedBoxTexels;
	FVector HighlightOrigin = FVector::ZeroVector;
	int32 HighlightSelectedBoxCount = 0;

	bool bWarnedTooManyHighlightBoxes = false;
};

} // namespace UE::MeshPartition
