// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/Color.h"
#include "SceneProxies/ReflectionCaptureProxy.h"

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
	EAmbientLightingVolumeShape		VolumeShape				= EAmbientLightingVolumeShape::Box;

	/** Already packed into proxy space by PackVolumeSortPriority; not the component's [-127,127] value. */
	uint8							VolumeSortPriority		= uint8(MaxAbsVolumeSortPriority);

	bool							bTintEnabled			= false;
	EAmbientLightingVolumeBlendMode	BlendMode				= EAmbientLightingVolumeBlendMode::Multiply;

	static ENGINE_API FAmbientLightingVolumeRenderData FromComponent(const UAmbientLightingVolumeComponent& Component);

	static ENGINE_API FLinearColor SanitizeTint(const FLinearColor& In);
	static ENGINE_API float SanitizeSoftTransitionDistance(float In);
	static ENGINE_API int32 SanitizeVolumeSortPriority(int32 In);
	static ENGINE_API bool IsValidVolumeShape(UAmbientLightingVolumeComponentShape In);
	static ENGINE_API bool IsValidVolumeBlendMode(UAmbientLightingVolumeComponentBlendMode In);

	/** Converts a component-space priority to the proxy's packed form.  Sanitizes first, so the int8 narrowing cannot wrap. */
	static ENGINE_API uint8 PackVolumeSortPriority(int32 In);
};

/** Represents a UAmbientLightingVolumeComponent to the rendering thread, created game side from the component. */
class FAmbientLightingVolumeSceneProxy : public FReflectionCaptureProxyBase
{
public:
	// Initialization constructor.
	ENGINE_API FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent);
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

	FTransform VolumeTransform;
	EAmbientLightingVolumeShape VolumeShape;

	/* Skylight tint info */
	bool bTintEnabled;
	FLinearColor DiffuseTint;
	FLinearColor SpecularTint;
	uint8 BlendMode;
	uint8 VolumeSortPriority;

	/** Scene capture info */
	bool bSceneCaptureContributesSpecular;
	bool bSceneCaptureContributesDiffuse;

	/** Used for SpecifiedCubemap/RuntimeCubemapCopy mode only */
	UTextureCube* SourceCubemap; // Can be null
	float SourceCubemapRotation;

	/** Hash of the inputs to the SpecifiedCubemap copy.  Volumes with equal hashes can share one cubemap array slot and one fill. Zero if ineligible for sharing. */
	FXxHash64 SharedCubemapHash;
};
