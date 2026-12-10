// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/MeshComponent.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector.h"
#include "MeshPaintCore.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MESHPAINTINGCORE_API

class UTexture2D;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
}

/** Identifies one thing that receives paint: an instance of a mesh component. */
struct FMeshPaintTargetKey
{
	TWeakObjectPtr<UMeshComponent> Component;
	/** Always 0 until instanced components are supported. */
	int32 InstanceIndex = 0;

	FMeshPaintTargetKey() = default;

	explicit FMeshPaintTargetKey(UMeshComponent* InComponent, const int32 InInstanceIndex = 0)
		: Component(InComponent)
		, InstanceIndex(InInstanceIndex)
	{
	}

	bool operator==(FMeshPaintTargetKey const& InOther) const
	{
		return Component == InOther.Component && InstanceIndex == InOther.InstanceIndex;
	}

	friend uint32 GetTypeHash(FMeshPaintTargetKey const& InKey)
	{
		return HashCombine(GetTypeHash(InKey.Component), GetTypeHash(InKey.InstanceIndex));
	}
};

/** Called when a backend has finished writing its result to the component data. */
using FMeshPaintCommitCompletion = TUniqueFunction<void()>;

/**
 * Applies dabs to one kind of paint data, for every target of one stroke.
 * A backend holds the working state of the stroke. Nothing is written to the component data before Commit,
 * except what UpdatePreview needs to make the result visible.
 */
class IMeshPaintTargetBackend
{
public:
	virtual ~IMeshPaintTargetBackend() = default;

	/**
	 * Prepares a target for painting and sampling. Call it once per target, the first time a dab may overlap it.
	 * Undo state is only recorded when a dab actually changes the target, so beginning a target that is never painted leaves it untouched.
	 * @return False if the target can't be painted by this backend.
	 */
	virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) = 0;

	/**
	 * Sets the alpha texture of the brush for the following dabs, in place of FMeshPaintBrush::Alpha, which backends never read.
	 * The texture is only valid during the call: a backend takes what it needs then and never reads the texture again.
	 * Null paints the round brush. A backend without alpha support ignores it.
	 * @param InTargets	Every target the stroke may begin, so a backend can tell now which of its paths will need the alpha.
	 */
	virtual void SetBrushAlpha(UTexture2D* InTexture, TConstArrayView<FMeshPaintTargetKey> InTargets)
	{
	}

	/** Applies the dabs, in order, to every begun target they overlap. */
	virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) = 0;

	/** Paints every texel or vertex of the begun targets with the brush paint color at its strength. Returns false if the backend has no fill. */
	virtual bool Fill(FMeshPaintBrush const& InBrush)
	{
		return false;
	}

	/** Makes the current result visible. Interactive callers call this once per frame, headless callers never. */
	virtual void UpdatePreview() = 0;

	/** Writes the result to the component data, inside the caller's transaction. May complete asynchronously. */
	virtual void Commit(FMeshPaintCommitCompletion InOnComplete) = 0;

	/** Drops the result and restores what UpdatePreview changed. */
	virtual void Cancel() = 0;

	/** Appends the targets that received paint so far. */
	virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const = 0;

	/**
	 * Reads the current value, including uncommitted paint, at the surface point of the begun targets closest to each location.
	 * @return One sample per location.
	 */
	virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const = 0;
};

namespace UE::MeshPaintingCore
{
	/** What a backend is created with, on top of the kind of target. */
	struct FMeshPaintBackendParams
	{
		/** Vertex color LOD to paint and sample. Ignored by texture targets, which always use LOD 0 geometry. */
		int32 LODIndex = 0;
		/** Optional session whose paint adapters the backend shares. It must outlive the backend. */
		FMeshPaintSession* Session = nullptr;
		/** Only for TextureAsset. Read during creation, a backend keeps it weakly. */
		UTexture2D* Texture = nullptr;
		/** Only for TextureAsset: the UV channel the texture is mapped with. */
		int32 UVChannel = 0;
	};

	/** Creates the backend that paints a kind of target on the CPU. */
	[[nodiscard]] UE_API TUniquePtr<IMeshPaintTargetBackend> CreateCpuBackend(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams);

	/**
	 * Creates a backend for a kind of target. Returns null when the backend can't run here, for example without a GPU.
	 * A factory registered for several targets tells them apart by InTarget.
	 */
	using FMeshPaintBackendFactory = TFunction<TUniquePtr<IMeshPaintTargetBackend>(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams)>;

	/**
	 * Registers the backend that CreateBackend prefers over the CPU backend for a kind of target. Game thread only.
	 * @param InIsAvailable	Tells whether the factory would accept right now, without creating a backend.
	 */
	UE_API void RegisterBackendFactory(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendFactory InFactory, TFunction<bool()> InIsAvailable);
	UE_API void UnregisterBackendFactory(const EMeshPaintStrokeTarget InTarget);

	/** True if a backend is registered for the kind of target and can run here. */
	UE_API bool IsRegisteredBackendAvailable(const EMeshPaintStrokeTarget InTarget);

	/**
	 * Creates the backend that paints a kind of target. The registered one is used when its factory accepts and either the
	 * caller has a session, which is how interactive callers ask for a preview, or MeshPaint.Core.UseRegisteredBackends is set.
	 * The CPU backend is used otherwise.
	 */
	[[nodiscard]] UE_API TUniquePtr<IMeshPaintTargetBackend> CreateBackend(const EMeshPaintStrokeTarget InTarget, FMeshPaintBackendParams const& InParams);
}

#undef UE_API
