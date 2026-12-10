// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "MeshPaintCore.generated.h"

#define UE_API MESHPAINTINGCORE_API

class UMeshComponent;
class UTexture2D;

/** The data a stroke writes to. */
UENUM(meta = (PythonType))
enum class EMeshPaintStrokeTarget : uint8
{
	/** Per instance vertex colors. */
	VertexColor,
	/** The component's mesh paint texture, either its own MeshPaintTexture or the shared MeshPaintTextureAsset. */
	MeshPaintTexture,
	/** A texture asset sampled by the materials of the components, named by the stroke. */
	TextureAsset,
};

/** The texture a TextureAsset stroke paints and the UV channel it is mapped with. */
USTRUCT(meta = (PythonType))
struct FMeshPaintTextureTarget
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadWrite))
	TObjectPtr<UTexture2D> Texture = nullptr;

	UPROPERTY(meta = (PythonReadWrite))
	int32 UVChannel = 0;
};

/**
 * A world channel: the texture a world channel stroke paints, the channels it writes, and how world XY maps onto it.
 * Python: get one from a channel set with channel_set.get_world_channel_target(name).
 */
USTRUCT(meta = (PythonType))
struct FMeshPaintWorldChannelTarget
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadWrite))
	TObjectPtr<UTexture2D> Texture = nullptr;

	/** World units per UV unit. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector2D UVToWorldScale = FVector2D::One();

	/** UV offset added after scaling from world into UV space. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector2D WorldToUVBias = FVector2D::Zero();

	/** UV rect the channel owns. Paint never leaves it. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector2D ClampUVMin = FVector2D::Zero();

	UPROPERTY(meta = (PythonReadWrite))
	FVector2D ClampUVMax = FVector2D::One();

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteRed = false;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteGreen = false;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteBlue = false;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteAlpha = false;
};

/** Brush settings shared by every dab of a stroke. */
USTRUCT(meta = (PythonType))
struct FMeshPaintBrush
{
	GENERATED_BODY()

	/** World space radius. Paint depth along the dab normal uses the same value. */
	UPROPERTY(meta = (PythonReadWrite))
	float Radius = 64.0f;

	/** Opacity of the stroke, from 0 to 1. */
	UPROPERTY(meta = (PythonReadWrite))
	float Strength = 0.5f;

	/** Fraction of the radius and depth over which paint fades out, from 0 (hard edge) to 1. */
	UPROPERTY(meta = (PythonReadWrite))
	float Falloff = 0.5f;

	/** Color painted by dabs that don't erase. */
	UPROPERTY(meta = (PythonReadWrite))
	FLinearColor PaintColor = FLinearColor::White;

	/** Color painted by erasing dabs. Transparent black by default, as in the paint tools. */
	UPROPERTY(meta = (PythonReadWrite))
	FLinearColor EraseColor = FLinearColor::Transparent;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteRed = true;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteGreen = true;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteBlue = true;

	UPROPERTY(meta = (PythonReadWrite))
	bool bWriteAlpha = false;

	/** Only paint triangles that face the dab normal. Stops paint bleeding through thin geometry. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bOnlyFrontFacing = true;

	/** Vertex color LOD to paint. Ignored by texture targets, which always use LOD 0 geometry. */
	UPROPERTY(meta = (PythonReadWrite))
	int32 LODIndex = 0;

	/** When painting LOD 0 vertex colors, remap the result onto the other LODs at the end of the stroke. This overwrites custom per LOD colors. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bPropagateToLODs = true;

	/** Share of the stroke opacity each dab adds, from 0 to 1. Below 1 the paint builds up where dabs overlap. */
	UPROPERTY(meta = (PythonReadWrite))
	float Flow = 1.0f;

	/** Largest angle, in degrees, between a surface and the dab normal that still takes paint. Used when bOnlyFrontFacing is set. */
	UPROPERTY(meta = (PythonReadWrite))
	float BackfaceAngle = 90.0f;

	/** Optional grayscale mask (red channel) that replaces the round falloff over a square of side 2 * Radius. */
	UPROPERTY(meta = (PythonReadWrite))
	TObjectPtr<UTexture2D> Alpha = nullptr;

	/** Rotation of the brush alpha around the dab normal, in degrees. */
	UPROPERTY(meta = (PythonReadWrite))
	float AlphaAngle = 0.0f;
};

/** One brush application. */
USTRUCT(meta = (PythonType))
struct FMeshPaintDab
{
	GENERATED_BODY()

	/** World space brush center, usually a point on the surface. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector Location = FVector::ZeroVector;

	/** Direction the brush faces, usually the surface normal at Location. Paint depth is measured along it. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector Normal = FVector::UpVector;

	/** Paint the brush erase color instead of the paint color. */
	UPROPERTY(meta = (PythonReadWrite))
	bool bErase = false;

	/** Direction the top of the brush alpha points to, projected onto the dab plane. Zero lets the backend pick. */
	UPROPERTY(meta = (PythonReadWrite))
	FVector Tangent = FVector::ZeroVector;
};

/** Result of tracing a ray against paintable geometry. */
USTRUCT(meta = (PythonType))
struct FMeshPaintTraceHit
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bHit = false;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UMeshComponent> Component = nullptr;

	UPROPERTY(meta = (PythonReadOnly))
	FVector Location = FVector::ZeroVector;

	/** Front face normal of the hit triangle, suitable for FMeshPaintDab::Normal. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Normal = FVector::UpVector;

	UPROPERTY(meta = (PythonReadOnly))
	float Distance = 0.0f;
};

/** Painted value read back at a world location. */
USTRUCT(meta = (PythonType))
struct FMeshPaintSample
{
	GENERATED_BODY()

	/** False when no paintable surface of the target type was found within the search distance. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bValid = false;

	/** Vertex colors are returned as stored. Texture values are linear. */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor Color = FLinearColor::Transparent;

	/** Surface point the value was read from. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Location = FVector::ZeroVector;
};

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
	struct FStrokeState;
}

/** Runs when a stroke's paint was written, inside the stroke's undo transaction, with the components it painted. */
using FMeshPaintCommitAction = TFunction<void(TConstArrayView<UMeshComponent*> InPaintedComponents)>;

/**
 * Paints a set of mesh components without any tool, selection or viewport.
 * Dabs are applied in order. The result is committed to the components' paint data when the stroke ends,
 * inside a single undo transaction. Only components overlapped by a dab are touched.
 * A stroke that spans several frames calls UpdatePreview once per frame to show its progress.
 */
class FMeshPaintStroke
{
public:
	/** @param InSession	Optional session of an interactive caller. It gives the stroke a preview and must outlive the stroke. */
	UE_API FMeshPaintStroke(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, FMeshPaintBrush const& InBrush, FText const& InDescription, UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr);
	/** A TextureAsset stroke that paints the texture of InTextureTarget, mapped with its UV channel. A null texture paints nothing. */
	UE_API FMeshPaintStroke(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintTextureTarget const& InTextureTarget, FMeshPaintBrush const& InBrush, FText const& InDescription, UE::MeshPaintingCore::FMeshPaintSession* InSession = nullptr);
	UE_API ~FMeshPaintStroke();

	FMeshPaintStroke(FMeshPaintStroke const&) = delete;
	FMeshPaintStroke& operator=(FMeshPaintStroke const&) = delete;

	/** Applies the dabs, in order, to every target they overlap. */
	UE_API void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs);

	void ApplyDab(FMeshPaintDab const& InDab)
	{
		ApplyDabs(MakeArrayView(&InDab, 1));
	}

	/** Fills every component of the stroke with the paint color at the brush strength. Call End after it. */
	UE_API bool Fill();

	/** Changes the brush used by the following dabs. The vertex color LOD is fixed when the stroke starts. */
	UE_API void SetBrush(FMeshPaintBrush const& InBrush);

	/** Makes the paint applied so far visible. Not needed by a stroke that starts and ends in one call. */
	UE_API void UpdatePreview();

	/** Commits the paint and closes the transaction. Called by the destructor if needed. */
	void End()
	{
		End(nullptr);
	}

	/**
	 * Commits the paint, runs InOnCommitted once the paint is written and before the transaction closes, then closes it.
	 * The backend may write later than this call. InOnCommitted only runs when the stroke painted something.
	 */
	UE_API void End(FMeshPaintCommitAction InOnCommitted);

	/** Drops the paint and the transaction. */
	UE_API void Cancel();

	bool IsActive() const
	{
		return bActive;
	}

	/** Reads the current value, including the paint of this stroke, at the surface point closest to each location. Only valid while the stroke is active. */
	UE_API TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance);

	/** Returns the components that received paint so far. */
	UE_API TArray<UMeshComponent*> GetPaintedComponents() const;

private:
	TUniquePtr<UE::MeshPaintingCore::FStrokeState> State;
	bool bActive = true;
};

/** Read only helpers that work on any mesh components, independent of the editor selection. */
namespace UE::MeshPaintingCore
{
	/** Traces each ray (InRayStarts[i] to InRayEnds[i]) against the paint geometry of the components. Returns one hit per ray. */
	UE_API TArray<FMeshPaintTraceHit> TraceComponents(TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds);

	/** Same, with the paint adapters of a session, so that repeated traces don't rebuild them, against the geometry of a LOD. */
	UE_API TArray<FMeshPaintTraceHit> TraceComponents(FMeshPaintSession& InOutSession, TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds, const int32 InLODIndex = 0);

	/** Reads the painted value at the surface point closest to each location, searching up to InMaxDistance. Returns one sample per location. */
	UE_API TArray<FMeshPaintSample> SampleComponents(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, TConstArrayView<FVector> InLocations, const float InMaxDistance, const int32 InLODIndex = 0);

	/** Same, for a TextureAsset target: reads the texture of InTextureTarget on the sections whose material samples it, mapped with its UV channel. */
	UE_API TArray<FMeshPaintSample> SampleComponents(TConstArrayView<UMeshComponent*> InComponents, FMeshPaintTextureTarget const& InTextureTarget, TConstArrayView<FVector> InLocations, const float InMaxDistance);
}

#undef UE_API
