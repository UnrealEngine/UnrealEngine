// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class UMaterialInterface;
class UPrimitiveComponent;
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

	/** Remove the gray-out and restore the custom depth setting of every component this shading touched. */
	void Reset();

private:
	// Keys may go stale when components are destroyed.
	using FColoredComponentMap = TMap<TWeakObjectPtr<UPrimitiveComponent>, bool, FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<UPrimitiveComponent>, bool>>;

	TSharedPtr<FIsolationShadingViewExtension, ESPMode::ThreadSafe> ViewExtension;
	TStrongObjectPtr<UMaterialInterface> IsolationMaterial;

	// Components this shading enabled custom depth on, with their original bRenderCustomDepth.
	FColoredComponentMap ColoredComponents;

	// Scratch for Update, kept to avoid reallocating every tick.
	TSet<UPrimitiveComponent*> DesiredComponents;
};

} // namespace UE::MeshPartition
