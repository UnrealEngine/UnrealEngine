// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"
#include "Elements/PCGMaterialCacheResidency.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGMaterialCacheUVToSurface.generated.h"

class UMaterialCacheVirtualTextureTag;

namespace UE::MeshPartition
{
	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheUVToSurfaceSettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
		UPCGMaterialCacheUVToSurfaceSettings();

#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheUVToSurface")); }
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

		/** Cache UV of each point */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGAttributePropertyInputSelector UVAttribute;

		/** Section input each point's UV belongs to */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGAttributePropertyInputSelector SectionIndexAttribute;

		/** Resolution to read the cache at */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGMaterialCacheResolution Resolution;

		/** Distance from an unseeded point a solution may land */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0"))
		float SeedRadius = 300.0f;

		/** Solver steps per seed */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "1", ClampMax = "64"))
		int32 MaxIterations = 16;

		/** Plane distance at which a point has converged */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0"))
		float Tolerance = 1.0f;

		/** UV distance at which a point has converged */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0"))
		float UVTolerance = 0.0001f;

		/** Finite difference step of the UV Jacobian */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0.01"))
		float StepSize = 10.0f;

		/** Longest step taken along the surface */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "1"))
		float MaxStep = 200.0f;
	};
}
