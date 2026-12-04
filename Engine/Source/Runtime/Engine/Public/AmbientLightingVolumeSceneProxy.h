// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AmbientLightingVolumeCaptureId.h"
#include "Math/Color.h"
#include "SceneProxies/ReflectionCaptureProxy.h"

#include <atomic>

class UAmbientLightingVolumeComponent;
class UTextureCube;
enum class UAmbientLightingVolumeComponentShape : uint8;
enum class UAmbientLightingVolumeComponentBlendMode : uint8;

enum class EAmbientLightingVolumeShape : uint8
{
	Box = 0,
	Sphere = 1,
};

enum class EAmbientLightingVolumeBlendMode : uint8
{
	Multiply = 0,
	AlphaBlend = 1,
};

/**
 * The subset of component state the render thread mirrors and that a live proxy can absorb without being rebuilt.
 * Deliberately excludes anything a live proxy cannot absorb (bSceneCaptureContributesSpecular/Diffuse, Brightness,
 * CaptureOffset, Guid, SourceCubemap, SourceCubemapRotation) and anything the render thread owns (PackedIndex,
 * SortedCaptureIndex, the mobile uniform buffer).
 */
struct FAmbientLightingVolumeRenderData
{
	/** Matches the component's SoftTransitionDistance ClampMin, and the lower bound the shader assumes. */
	static constexpr float MinSoftTransitionDistance		= 0.1f;

	/** Inclusive bound on the component's VolumeSortPriority, matching its ClampMin/ClampMax metadata. */
	static constexpr int32 MaxAbsVolumeSortPriority			= 127;

	FLinearColor					DiffuseTint				= FLinearColor::White;
	FLinearColor					SpecularTint			= FLinearColor::White;
	float							SoftTransitionDistance	= MinSoftTransitionDistance;

	/** The component's cull distance and fade range. */
	float							CullDistance			= 0.0f;
	float							CullDistanceFadeRange	= 0.0f;

	EAmbientLightingVolumeShape		VolumeShape				= EAmbientLightingVolumeShape::Box;

	/** The component's VolumeSortPriority, sanitized by SanitizeVolumeSortPriority. */
	int8							VolumeSortPriority		= 0;

	bool							bTintEnabled			= false;
	EAmbientLightingVolumeBlendMode	BlendMode				= EAmbientLightingVolumeBlendMode::Multiply;

	static ENGINE_API FAmbientLightingVolumeRenderData FromComponent(const UAmbientLightingVolumeComponent& Component);

	static ENGINE_API FLinearColor SanitizeTint(const FLinearColor& In);
	static ENGINE_API float SanitizeSoftTransitionDistance(float In);
	static ENGINE_API float SanitizeCullDistance(float In);

	/**
	 * Distance fade of a volume whose center is Distance away from the view. See GetReflectionCaptureViewDistanceFade.
	 */
	static ENGINE_API float ComputeCullDistanceFade(float Distance, float CullDistance, float FadeRange);

	static ENGINE_API int32 SanitizeVolumeSortPriority(int32 In);
	static ENGINE_API bool IsValidVolumeShape(UAmbientLightingVolumeComponentShape In);
	static ENGINE_API bool IsValidVolumeBlendMode(UAmbientLightingVolumeComponentBlendMode In);
};

/** Represents a UAmbientLightingVolumeComponent to the rendering thread, created game side from the component. */
class FAmbientLightingVolumeSceneProxy : public FReflectionCaptureProxyBase
{
public:
	// Initialization constructor.
	ENGINE_API FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent, FAmbientLightingVolumeCaptureId InId);
	ENGINE_API ~FAmbientLightingVolumeSceneProxy();

	/**
	 * Applies an updated transform, deriving InfluenceRadius from the provided transform and current volume shape.
	 * If the volume shape is updated via ApplyRenderData, this must be called afterwards to rederive InfluenceRadius.
	 */
	ENGINE_API void SetTransform(const FMatrix& InTransform) override;

	/**
	 * Applies a render data snapshot, deriving the reflection-capture Shape from the new volume shape.
	 * If the shape changes, SetTransform must run afterwards to rederive InfluenceRadius.
	 */
	ENGINE_API void ApplyRenderData(const FAmbientLightingVolumeRenderData& InData);

public:
	class UAmbientLightingVolumeComponent* ComponentGT;

	FAmbientLightingVolumeCaptureId Id;

	FTransform VolumeTransform;
	EAmbientLightingVolumeShape VolumeShape;

	/* Skylight tint info */
	bool bTintEnabled;
	FLinearColor DiffuseTint;
	FLinearColor SpecularTint;
	uint8 BlendMode;
	int8 VolumeSortPriority;

	/** Distance culling data. */
	float CullDistance;
	float CullDistanceFadeRange;

	/** Scene capture info */
	bool bSceneCaptureContributesSpecular;
	bool bSceneCaptureContributesDiffuse;

	/**
	 * Last GFrameNumberRenderThread in which any view (non reflection capture) was within CullDistance of this volume.
	 * This is written on the render thread and read on the game thread to skip runtime capture updates of volumes culled for every view after a few frames, see IsWithinCullDistanceOfAnyViewGT.
	 */
	std::atomic<uint32> LastFrameWithinCullDistance = 0;

	/** True if a view rendered in the last few frames was within CullDistance, or CullDistance is disabled. Game thread. */
	ENGINE_API bool IsWithinCullDistanceOfAnyViewGT(float InCullDistance) const;

	/** Used for SpecifiedCubemap/RuntimeCubemapCopy mode only */
	UTextureCube* SourceCubemap; // Can be null
	float SourceCubemapRotation;

	/** Hash of the inputs to the SpecifiedCubemap copy.  Volumes with equal hashes can share one cubemap array slot and one fill. Zero if ineligible for sharing. */
	FXxHash64 SharedCubemapHash;
};
