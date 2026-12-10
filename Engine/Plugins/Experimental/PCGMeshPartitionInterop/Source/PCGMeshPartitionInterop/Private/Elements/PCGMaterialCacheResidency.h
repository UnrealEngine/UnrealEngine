// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGManagedResource.h"
#include "PCGSettings.h"
#include "MaterialCache/MaterialCacheResidency.h"
#include "PCGMaterialCacheResidency.generated.h"

class AActor;
class UMaterialCacheVirtualTexture;
class UPCGParamData;

namespace UE::MeshPartition
{
	namespace PCGMaterialCacheResidencyConstants
	{
		inline const FName ResultLabel = TEXT("Result");
		inline const FName RegionsLabel = TEXT("Regions");
		inline const FName SectionIndexAttribute = TEXT("SectionIndex");
		inline const FName UVMinAttribute = TEXT("UVMin");
		inline const FName UVMaxAttribute = TEXT("UVMax");
	}

	UENUM()
	enum class EPCGMaterialCacheResolutionMode : uint8
	{
		WorldTexelSize UMETA(DisplayName = "World Texel Size"),
		MipLevel UMETA(DisplayName = "Mip Level")
	};

	USTRUCT(BlueprintType)
	struct FPCGMaterialCacheResolution
	{
		GENERATED_BODY()

		/** How the level is chosen */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable))
		EPCGMaterialCacheResolutionMode Mode = EPCGMaterialCacheResolutionMode::WorldTexelSize;

		/** Largest acceptable texel in world units */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable, ClampMin = "0", Units = "Centimeters", EditCondition = "Mode == EPCGMaterialCacheResolutionMode::WorldTexelSize", EditConditionHides))
		float WorldTexelSize = 100.0f;

		/** Level relative to full resolution */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Mode == EPCGMaterialCacheResolutionMode::MipLevel", EditConditionHides))
		int32 MipLevel = 0;
	};

	USTRUCT(BlueprintType)
	struct FPCGMaterialCacheResidencyRequest
	{
		GENERATED_BODY()

		/** Residency operation to perform */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable))
		EMaterialCacheResidencyMode Mode = EMaterialCacheResidencyMode::RequestAndPin;

		/** Region minimum in texture UV space */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable))
		FVector2D UVMin = FVector2D::ZeroVector;

		/** Region maximum in texture UV space */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable))
		FVector2D UVMax = FVector2D(1.0, 1.0);

		/** Resolution to make resident */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable, ShowOnlyInnerProperties))
		FPCGMaterialCacheResolution Resolution;

		/** Seconds to wait for a region */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable, ClampMin = "0", ClampMax = "10", EditCondition = "Mode != EMaterialCacheResidencyMode::Query"))
		float AcquireTimeoutSeconds = 5.0f;

		/** Raise an error instead of a warning on non-resident regions */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Residency, meta = (PCG_Overridable, EditCondition = "Mode != EMaterialCacheResidencyMode::Query"))
		bool bFailIfNotResident = false;
	};

	struct FPCGMaterialCacheResidencyRegion
	{
		/** Section input the region belongs to */
		int32 SectionIndex = 0;

		/** Region in the section's texture UV space */
		FBox2f UVRegion = FBox2f(ForceInit);
	};

	struct FPCGMaterialCacheResidencyPin
	{
		/** Residency handle */
		FMaterialCacheResidencyHandle Handle;

		/** Name of the requesting section */
		FString SectionName;

		/** Texture index within the section */
		int32 TextureIndex = 0;
	};

	/** Residency pins owned by the PCG component, so pages stay resident until its next cleanup or regeneration */
	UCLASS()
	class UPCGManagedMaterialCacheResidency : public UPCGManagedResource
	{
		GENERATED_BODY()

	public:
		virtual bool Release(bool bHardRelease, TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete) override;

		/** A pin held past world teardown would outlive its scene */
		virtual bool ReleaseOnTeardown() const override
		{
			return true;
		}

		void SetPins(TArray<FPCGMaterialCacheResidencyPin>&& InPins)
		{
			Pins = MoveTemp(InPins);
		}

	private:
		/** Pins owned by this resource */
		TArray<FPCGMaterialCacheResidencyPin> Pins;
	};

	UCLASS(BlueprintType, ClassGroup = (Procedural))
	class UPCGMaterialCacheResidencySettings : public UPCGSettings
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FName GetDefaultNodeName() const override { return FName(TEXT("MaterialCacheResidency")); }
		virtual FText GetDefaultNodeTitle() const override;
		virtual FText GetNodeTooltipText() const override;
		virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
#endif // WITH_EDITOR

	protected:
		virtual TArray<FPCGPinProperties> InputPinProperties() const override;
		virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
		virtual FPCGElementPtr CreateElement() const override;

	public:
		/** Residency to request */
		UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ShowOnlyInnerProperties))
		FPCGMaterialCacheResidencyRequest Request;
	};

	struct FPCGMaterialCacheResidencyContext : public FPCGContext
	{
	protected:
		virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

	public:
		/** Residency pin per material cache texture */
		TArray<FPCGMaterialCacheResidencyPin> Pins;

		/** Per texture residency report */
		TObjectPtr<UPCGParamData> ResultData;

		/** Requests have been issued */
		bool bRequestsIssued = false;
	};

	class FPCGMaterialCacheResidencyElement : public IPCGElementWithCustomContext<FPCGMaterialCacheResidencyContext>
	{
	public:
		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
		virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

	protected:
		virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	};

	int32 ResolvePCGMaterialCacheMipLevel(const FPCGMaterialCacheResolution& Resolution, const UMaterialCacheVirtualTexture* Texture);

	FBox2f MakePCGMaterialCacheResidencyRegion(const FVector2D& UVMin, const FVector2D& UVMax);

	void RequestPCGMaterialCacheResidency(
		const FPCGMaterialCacheResidencyRequest& Request,
		const FBox2f& UVRegion,
		const AActor* SectionActor,
		UMaterialCacheVirtualTexture* Texture,
		int32 TextureIndex,
		TArray<FPCGMaterialCacheResidencyPin>& OutPins
	);

	bool ArePCGMaterialCacheResidencyPinsComplete(const TArray<FPCGMaterialCacheResidencyPin>& Pins);

	bool IsPCGMaterialCacheResidencySuccess(EMaterialCacheResidencyMode Mode, EMaterialCacheResidencyStatus Status);

	void LogPCGMaterialCacheResidencyFailure(FPCGContext* Context, const FPCGMaterialCacheResidencyPin& Pin, bool bFailIfNotResident);

	void HandOverPCGMaterialCacheResidencyPins(FPCGContext* Context, EMaterialCacheResidencyMode Mode, TArray<FPCGMaterialCacheResidencyPin>&& Pins);
}
