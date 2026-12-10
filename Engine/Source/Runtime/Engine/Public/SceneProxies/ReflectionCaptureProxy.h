// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Hash/xxhash.h"
#include "Math/DoubleFloat.h"
#include "Misc/AssertionMacros.h"
#include "Misc/EnumClassFlags.h"
#include "ShaderParameterMacros.h"

class FMobileReflectionCaptureShaderParameters;
class FTexture;
class UReflectionCaptureComponent;

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Reflection capture shapes. */
namespace EReflectionCaptureShape
{
	enum Type
	{
		Sphere,
		Box,
		Plane,
		Num
	};
}

/**
 * Per-capture flags packed into the CaptureProperties.b channel of the reflection capture uniform buffers, in the bits
 * above the shape field.  Flag values must start above ReflectionCaptureShapeBits.
 */
enum class EReflectionCaptureShaderFlags : uint32
{
	None					= 0,
	ContributesSpecular		= 1u << 2,
	ContributesDiffuse		= 1u << 3,
	IsAmbientLightingVolume = 1u << 4,
};
ENUM_CLASS_FLAGS(EReflectionCaptureShaderFlags);

/** Width of the shape field in CaptureProperties.b. */
inline constexpr uint32 ReflectionCaptureShapeBits = 2;
inline constexpr uint32 ReflectionCaptureShapeMask = (1u << ReflectionCaptureShapeBits) - 1u;

static_assert(uint32(EReflectionCaptureShape::Num) <= ReflectionCaptureShapeMask + 1,
	"EReflectionCaptureShape outgrew the low bits of CaptureProperties.b. Widen ReflectionCaptureShapeBits here and "
	"REFLECTION_CAPTURE_SHAPE_MASK in ReflectionEnvironmentShared.ush, and shift EReflectionCaptureShaderFlags up to match.");

/** Packs a capture's shape and shader flags as a uint bitwise into the single float carried in CaptureProperties.b. */
inline float PackReflectionCaptureShapeAndFlags(EReflectionCaptureShape::Type Shape, EReflectionCaptureShaderFlags Flags)
{
	checkSlow((EnumToUnderlyingType(Flags) & ReflectionCaptureShapeMask) == 0);
	return FMath::AsFloat(uint32(Shape) | EnumToUnderlyingType(Flags));
}

/**
 * How a capture's cubemap array slot gets filled.
 * BakedUpload always corresponds to a reflection capture component, while RuntimeSceneCapture and RuntimeCubemapCopy are used by ambient lighting volume components.
 */
enum class EReflectionCaptureFillMode : uint8
{
	/** Precomputed bytes uploaded from FReflectionCaptureData. */
	BakedUpload,
	/** Scene rendered into the slot at runtime, timesliced across frames. */
	RuntimeSceneCapture,
	/** A user-supplied UTextureCube copied and filtered into the slot once. */
	RuntimeCubemapCopy,
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FReflectionCaptureProxyBase
{
public:
	EReflectionCaptureFillMode FillMode;

	int32 PackedIndex;

	/** Used with mobile renderer */
	TUniformBufferRef<FMobileReflectionCaptureShaderParameters> MobileUniformBuffer;
	FTexture* EncodedHDRCubemap;
	float EncodedHDRAverageBrightness;

	EReflectionCaptureShape::Type Shape;

	// Properties shared among all shapes
	FDFVector3 Position;
	float InfluenceRadius;
	float Brightness;
	FXxHash64 Guid;
	FVector3f CaptureOffset;
	int32 SortedCaptureIndex; // Index into ReflectionSceneData.SortedCaptures (and ReflectionCaptures uniform buffer).

	// Properties used by box and sphere
	FMatrix44f InverseTransform;
	FVector3f ScaleVector;
	float SoftTransitionDistance = 0.0f;

public:
	explicit FReflectionCaptureProxyBase(EReflectionCaptureFillMode InFillMode)
		: FillMode(InFillMode)
	{}

	virtual ~FReflectionCaptureProxyBase() = default;

	virtual void SetTransform(const FMatrix& InTransform) = 0;
	ENGINE_API void UpdateMobileUniformBuffer(FRHICommandListBase& RHICmdList);

	/** 
	 * If true, this proxy corresponds to an ambient lighting volume and can be safely cast to FAmbientLightingVolumeSceneProxy.
	 * If false, it corresponds to a baked reflection capture and can be safely cast to FReflectionCaptureProxy.
	 */
	bool IsAmbientLightingVolume() const { return FillMode != EReflectionCaptureFillMode::BakedUpload; }
};

/** Represents a baked capture to the renderer. */

class FReflectionCaptureProxy : public FReflectionCaptureProxyBase
{
public:
	class UReflectionCaptureComponent* ComponentGT;

	// Plane properties
	FPlane4f LocalReflectionPlane;
	FVector4 ReflectionXAxisAndYScale;

	bool bUsingPreviewCaptureData;

	ENGINE_API FReflectionCaptureProxy(class UReflectionCaptureComponent* InComponent);

	ENGINE_API void SetTransform(const FMatrix& InTransform) override;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
