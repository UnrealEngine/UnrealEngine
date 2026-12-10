// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"
#include "Elements/PCGMaterialCacheResidency.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGMaterialCacheProjectToSurface.generated.h"

class UMaterialCacheVirtualTextureTag;

namespace UE::MeshPartition
{
	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheProjectToSurfaceSettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
		UPCGMaterialCacheProjectToSurfaceSettings();

#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheProjectToSurface")); }
		virtual FText GetDefaultNodeTitle() const override;
		virtual FText GetNodeTooltipText() const override;
		virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Sampler; }
		virtual void CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const override;
#endif // WITH_EDITOR

	protected:
		virtual TArray<FPCGPinProperties> InputPinProperties() const override;
		virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return Super::DefaultPointOutputPinProperties(); }
		virtual FPCGElementPtr CreateElement() const override;

	public:
		/** Tag holding the world space normal and surface plane */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
		TSoftObjectPtr<UMaterialCacheVirtualTextureTag> Tag;

		/** Resolution to read the cache at */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGMaterialCacheResolution Resolution;

		/** Projection steps per point */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "1", ClampMax = "64"))
		int32 MaxIterations = 8;

		/** Plane distance at which a point has converged */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0"))
		float Tolerance = 1.0f;
	};
}
