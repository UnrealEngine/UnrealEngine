// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "Elements/PCGMaterialCacheCommon.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Tasks/Task.h"

#include "PCGMaterialCacheFootprintSeeds.generated.h"

namespace UE::MeshPartition
{
	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheFootprintSeedsSettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
		UPCGMaterialCacheFootprintSeedsSettings();

#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheFootprintSeeds")); }
		virtual FText GetDefaultNodeTitle() const override;
		virtual FText GetNodeTooltipText() const override;
		virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Sampler; }
#endif // WITH_EDITOR

	protected:
		virtual TArray<FPCGPinProperties> InputPinProperties() const override;
		virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return Super::DefaultPointOutputPinProperties(); }
		virtual FPCGElementPtr CreateElement() const override;

	public:
		/** Cache UV of each point */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGAttributePropertyInputSelector UVAttribute;

		/** Section input each point's UV belongs to */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		FPCGAttributePropertyInputSelector SectionIndexAttribute;
	};

	struct FPCGMaterialCacheFootprintSeed
	{
		/** Seed positions, centre first */
		FVector Positions[PCGMaterialCacheConstants::MaxSeeds];

		/** Number of seeds */
		int32 Count = 0;

		/** Union of the uv's leaves */
		FBox Box = FBox(ForceInit);
	};

	struct FPCGMaterialCacheFootprintSeedsContext : public FPCGContext
	{
		/** Seeds per point, across all inputs */
		TSharedPtr<TArray<FPCGMaterialCacheFootprintSeed>, ESPMode::ThreadSafe> Seeds;

		/** Seed build, off the game thread */
		UE::Tasks::FTask SeedTask;
	};

	class FPCGMaterialCacheFootprintSeedsElement : public IPCGElementWithCustomContext<FPCGMaterialCacheFootprintSeedsContext>
	{
	public:
		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
		virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }
		virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }

	protected:
		virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	};
}
