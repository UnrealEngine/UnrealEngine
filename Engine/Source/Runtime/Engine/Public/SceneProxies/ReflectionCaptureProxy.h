// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Hash/xxhash.h"
#include "Math/DoubleFloat.h"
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

/** Reflection capture types. Baked captures are owned by Reflection Capture components, and Runtime captures are owned by Ambient Lighting Volume components. */
enum class EReflectionCaptureProxyType : uint8
{
	Baked,			
	Runtime
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FReflectionCaptureProxyBase
{
public:
	EReflectionCaptureProxyType ProxyType;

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

	// Box properties
	FMatrix44f BoxTransform;
	FVector3f BoxScales;
	float BoxTransitionDistance = 0.0f;

public:
	explicit FReflectionCaptureProxyBase(EReflectionCaptureProxyType InProxyType)
		: ProxyType(InProxyType)
	{}

	virtual ~FReflectionCaptureProxyBase() = default;

	virtual void SetTransform(const FMatrix& InTransform) = 0;
	ENGINE_API void UpdateMobileUniformBuffer(FRHICommandListBase& RHICmdList);

	bool IsRuntimeCapture() const { return ProxyType == EReflectionCaptureProxyType::Runtime; }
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
