// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "Containers/ArrayView.h"
#include "Elements/PCGActorSelector.h"
#include "Elements/PCGLoadObjectsContext.h"
#include "Math/Box.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#include "PCGGetMeshTerrainSection.generated.h"

namespace UE::MeshPartition
{

class UMeshPartitionDefinition;
class UMeshPartitionStaticMeshComponent;

/** Emits one UPCGMeshTerrainSectionData per mesh terrain section that overlaps the generation volume. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGGetMeshTerrainSectionSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	UPCGGetMeshTerrainSectionSettings();

	//~ Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GetMeshTerrainSection")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
	virtual bool CanDynamicallyTrackKeys() const override { return true; }
#endif
	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	/** When set, only sections of mesh terrains that use this mesh partition definition are emitted. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<UMeshPartitionDefinition> MeshPartitionDefinition;

	/** Build variant names to filter on. Matched against the section's FCompiledSectionBuildInfo::BuildVariantName. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	TArray<FName> SelectedBuildVariants;

	/** Emit sections EXCEPT those whose build variant is in SelectedBuildVariants. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bExcludeSelectedBuildVariants = true;

	/** Emit every overlapping section. When false, emit only the section covering the largest fraction of the generation bounds. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bEmitMultipleSections = true;

	/** Selects the mesh partition actors whose sections are emitted. Every mesh partition in the world is selected by default. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	FPCGActorSelectorSettings MeshPartitionActorSelector;

protected:
#if WITH_EDITOR
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~ End UPCGSettings interface
};

class FPCGGetMeshTerrainSectionElement : public IPCGElementWithCustomContext<FPCGLoadObjectsFromPathContext>
{
public:
	/** Query coverage in [0, 1]. Flat section axes count as covered when contained; other axes require positive overlap. */
	static PCGMESHPARTITIONINTEROP_API double GetOverlapScore(const FBox& InputBounds, const FBox& SectionBounds);

	/** Combined component coverage, falling back to individual components when only a flat surface touches the query. */
	static PCGMESHPARTITIONINTEROP_API double GetSectionOverlapScore(
		const FBox& InputBounds, TConstArrayView<TObjectPtr<UMeshPartitionStaticMeshComponent>> MeshComponents);

	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool PrepareDataInternal(FPCGContext* InContext) const override;
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};

} // namespace UE::MeshPartition
