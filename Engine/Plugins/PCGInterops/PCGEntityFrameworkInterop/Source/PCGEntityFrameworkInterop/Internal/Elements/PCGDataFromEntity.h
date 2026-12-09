// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGSettings.h"

#include "VerseTagTypeInfoContainer.h"

#include "PCGDataFromEntity.generated.h"

class UVerseTagBase;

// @todo_pcg: ParseComponents missing as we don't have much to parse for now. When we get a spline component it might be a good first example and should probably be done through registry extension
UENUM()
enum class EPCGDataFromEntityMode : uint8
{
	PointPerEntity UMETA(Tooltip = "Produces a single point per entity with the entity transform and bounds."),
	PointPerComponent UMETA(Tooltip = "Produces a single point per component with the component transform and bounds."),
	EntityReference UMETA(Tooltip = "Produces one entry per entity within the selection."),
	ComponentsReference UMETA(Tooltip = "Produces one entry per component within the selection.")
};

UENUM()
enum class EPCGDataFromEntityDataSource : uint8
{
	Self,
	All
};

/** Builds a collection of PCG-compatible data from the selected entities. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGDataFromEntitySettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GetEntityData")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGDataFromEntitySettings", "NodeTitle", "Get Entity Data"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
	virtual void GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const override;
	virtual bool CanDynamicallyTrackKeys() const override { return true; }
#endif

	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::AccessesEntities; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings

public:

	UPROPERTY(EditAnywhere, Category = Settings)
	EPCGDataFromEntityDataSource DataSource = EPCGDataFromEntityDataSource::Self;

	UPROPERTY(EditAnywhere, Category = "Data Retrieval Settings")
	EPCGDataFromEntityMode Mode = EPCGDataFromEntityMode::PointPerEntity;

	UPROPERTY(EditAnywhere, Category = "Data Retrieval Settings")
	FVerseTagTypeInfoContainer Tags;

	UPROPERTY(EditAnywhere, Category = "Data Retrieval Settings", meta = (AllowedClasses = "/EntityFramework/_Verse/VNI/Entity.component"))
	TSubclassOf<UObject> ComponentClass = nullptr;

	UPROPERTY(EditAnywhere, Category = "Data Retrieval Settings", meta = (EditCondition = "DataSource != EPCGDataFromEntityDataSource::Self", EditConditionHides))
	bool bMustOverlapSelf = false;
};
