// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"

#include "PCGMaterialCacheFootprintQuery.generated.h"

namespace UE::MeshPartition
{
	namespace PCGMaterialCacheFootprintQueryConstants
	{
		inline const FName BoundsLabel = TEXT("Bounds");
	}

	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheFootprintQuerySettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheFootprintQuery")); }
		virtual FText GetDefaultNodeTitle() const override;
		virtual FText GetNodeTooltipText() const override;
		virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
#endif // WITH_EDITOR

	protected:
		virtual TArray<FPCGPinProperties> InputPinProperties() const override;
		virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
		virtual FPCGElementPtr CreateElement() const override;

	public:
		/** Emit separate regions instead of one rect per section */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
		bool bSplitRegions = true;
	};

	class FPCGMaterialCacheFootprintQueryElement : public IPCGElement
	{
	public:
		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
		virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

	protected:
		virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	};
}
