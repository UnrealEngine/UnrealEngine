// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/RefCounting.h"
#include "GaussianSplatCommon.h"
#include "RenderGraphFwd.h"
#include "RHIShaderPlatform.h"

class FRDGBuilder;
class FSceneView;
class FRHITexture;
class FRDGPooledBuffer;
struct FScreenPassRenderTarget;

class FGaussianSplatRenderProxy
{
public:
	FGaussianSplatRenderProxy() = default;

	int32 SplatID;
	uint32 NumSplats;
	int32  SHDegree;
	EGaussianSplatCoordinateSpace SHCoordinateSpace;

	TRefCountPtr<FRDGPooledBuffer> GpuBuffer; // set on render thread in RegisterComponent
	uint32 GpuDataStride;
	uint32 BufferFormat;

	// Cluster table, null with a count of zero when the asset was built without clustering
	TRefCountPtr<FRDGPooledBuffer> ClusterBuffer; // set on render thread in RegisterComponent
	uint32 NumClusters = 0;

	FVector3f PositionScale = FVector3f::One();
	FVector3f PositionBias  = FVector3f::Zero();
	FVector3f ScaleScale	= FVector3f::One();
	FVector3f ScaleBias		= FVector3f::Zero();
	FVector3f SHScale		= FVector3f::One();
	FVector3f SHBias		= FVector3f::Zero();
	FVector4f ColorScale	= FVector4f::One();
	FVector4f ColorBias		= FVector4f::Zero();

	FMatrix44f LocalToWorld;
	FMatrix44f WorldToLocal;

	float PointScaleFactor = 1.0f;
	float OpacityScale = 1.0f;

	bool bVisible = true;
	float InverseToneCurveStrength = 0.0f;
	bool bInvertExpandGamutLUT = true;

	bool HasClusters() const { return NumClusters > 0 && ClusterBuffer.IsValid(); }
};

struct FGaussianSplatRenderItem
{
	const FGaussianSplatRenderProxy* Proxy = nullptr;
	FRHITexture* InverseToneCurveLUTRHI = nullptr;
};

namespace GaussianSplat
{
	bool IsHardwareRasterization();
	bool IsHardwareRasterization(EShaderPlatform ShaderPlatform);
	bool IsGPUDrivenPipeline();

	void Render(
		FRDGBuilder& GraphBuilder,
		const FSceneView& View,
		TConstArrayView<FGaussianSplatRenderItem> RenderItems,
		const FScreenPassRenderTarget& Output,
		FRDGTextureRef SceneDepthTexture,
		FRDGTextureRef SceneVelocityTexture
	);
}
