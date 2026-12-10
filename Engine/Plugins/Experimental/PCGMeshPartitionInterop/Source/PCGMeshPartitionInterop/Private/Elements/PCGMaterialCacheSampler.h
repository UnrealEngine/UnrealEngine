// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"
#include "Elements/PCGMaterialCacheResidency.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGMaterialCacheSampler.generated.h"

class UMaterialCacheVirtualTextureTag;

namespace UE::MeshPartition
{
	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheSamplerSettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
		UPCGMaterialCacheSamplerSettings();

#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheSampler")); }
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
		/** Tag whose cache is sampled */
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
	};
}
