// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EngineDefines.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Object.h"

#include "EngineDefines.h"
#include "MeshMerge/MeshMergingSettings.h"
#include "MeshMerge/MeshProxySettings.h"
#include "MeshMerge/MeshApproximationSettings.h"

#include "WorldPartition/HLOD/HLODBuilder.h"

#include "HLODLayer.generated.h"

class AActor;
class AWorldPartitionHLOD;
class UHLODBuilder;
class UHLODBuilderSettings;
class UMaterial;
class UWorldPartition;
class UWorldPartitionHLODModifier;
class FWorldPartitionActorDesc;

UENUM()
enum class EHLODLayerType : uint8
{
	Instancing				UMETA(DisplayName = "Instancing"),
	MeshMerge				UMETA(DisplayName = "Merged Mesh"),
	MeshSimplify			UMETA(DisplayName = "Simplified Mesh"),
	MeshApproximate			UMETA(DisplayName = "Approximated Mesh"),
	Custom					UMETA(DisplayName = "Custom"),
};

UCLASS(Blueprintable, MinimalAPI)
class UHLODLayer : public UObject
{
	GENERATED_UCLASS_BODY()
	
#if WITH_EDITOR
public:
	/** Get the default engine HLOD layers setup */
	static ENGINE_API UHLODLayer* GetEngineDefaultHLODLayersSetup();

	/** Duplicate the provided HLOD layers setup */
	static ENGINE_API UHLODLayer* DuplicateHLODLayersSetup(UHLODLayer* HLODLayer, const FString& DestinationPath, const FString& Prefix);

	ENGINE_API EHLODLayerType GetLayerType() const;
	ENGINE_API void SetLayerType(EHLODLayerType InLayerType);
	ENGINE_API const TSubclassOf<UHLODBuilder> GetHLODBuilderClass() const;
	ENGINE_API const UHLODBuilderSettings* GetHLODBuilderSettings() const;
	ENGINE_API const TSubclassOf<AWorldPartitionHLOD> GetHLODActorClass() const;
	ENGINE_API const TSubclassOf<UWorldPartitionHLODModifier> GetHLODModifierClass() const;
	ENGINE_API UHLODLayer* GetParentLayer() const;
	ENGINE_API void SetParentLayer(UHLODLayer* InParentLayer);
	ENGINE_API bool DoesRequireWarmup() const;

	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	ENGINE_API bool IsSpatiallyLoaded() const;
	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	ENGINE_API void SetIsSpatiallyLoaded(bool bInIsSpatiallyLoaded);
	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	ENGINE_API FName GetRuntimeGrid(uint32 InHLODLevel) const;
	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	ENGINE_API int32 GetCellSize() const;
	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	ENGINE_API double GetLoadingRange() const;
	UE_DEPRECATED(5.7, "Deprecated. These streaming grid properties are now specified in the partition's settings.")
	static ENGINE_API FName GetRuntimeGridName(uint32 InLODLevel, int32 InCellSize, double InLoadingRange);

private:
	//~ Begin UObject Interface.
	ENGINE_API virtual void PostInitProperties() override;
	ENGINE_API virtual void PostLoad() override;
	ENGINE_API virtual void PostDuplicate(bool bDuplicateForPIE) override;
	ENGINE_API virtual bool Rename(const TCHAR* NewName, UObject* NewOuter, ERenameFlags Flags) override;
	ENGINE_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
#if WITH_EDITORONLY_DATA
	static ENGINE_API void DeclareConstructClasses(TArray<FTopLevelAssetPath>& OutConstructClasses, const UClass* SpecificSubclass);
#endif
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
	//~ End UObject Interface.
#endif

private:
#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Instanced, Category = General, meta = (AllowEditInlineCustomization, EditInline, ShowInnerProperties))
	TObjectPtr<UHLODLayerEditorOnlyData> EditorOnlyData;
#endif

	// Deprecated - Moved to optional editor data through UHLODLayerEditorOnlyData
#if WITH_EDITORONLY_DATA
	UPROPERTY()
	EHLODLayerType LayerType_DEPRECATED;
	UPROPERTY()
	TSubclassOf<UHLODBuilder> HLODBuilderClass_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UHLODBuilderSettings> HLODBuilderSettings_DEPRECATED;
	UPROPERTY()
	uint32 bIsSpatiallyLoaded_DEPRECATED : 1;
	UPROPERTY()
	int32 CellSize_DEPRECATED;
	UPROPERTY()
	double LoadingRange_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UHLODLayer> ParentLayer_DEPRECATED;
	UPROPERTY()
	TSubclassOf<AWorldPartitionHLOD> HLODActorClass_DEPRECATED;
	UPROPERTY()
	TSubclassOf<UWorldPartitionHLODModifier> HLODModifierClass_DEPRECATED;
#endif

private:
	friend class FWorldPartitionHLODUtilities;

	// Deprecated - Data now stored in HLODBuilderSettings
#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FMeshMergingSettings MeshMergeSettings_DEPRECATED;
	UPROPERTY()
	FMeshProxySettings MeshSimplifySettings_DEPRECATED;
	UPROPERTY()
	FMeshApproximationSettings MeshApproximationSettings_DEPRECATED;
	UPROPERTY()
	TSoftObjectPtr<UMaterialInterface> HLODMaterial_DEPRECATED;
	UPROPERTY()
	uint32 bAlwaysLoaded_DEPRECATED : 1;
#endif
};


UCLASS(Optional, Within = HLODLayer)
class UHLODLayerEditorOnlyData : public UObject
{
	GENERATED_BODY()

	friend class UHLODLayer;

public:
	// Get name of properties
	static const FName GetLayerTypePropertyName() { return GET_MEMBER_NAME_CHECKED(UHLODLayerEditorOnlyData, LayerType); };
	static const FName GetHLODBuilderSettingsPropertyName() { return GET_MEMBER_NAME_CHECKED(UHLODLayerEditorOnlyData, HLODBuilderSettings); }

private:
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	void FixupHLODBuilderSettings();

private:
	/** Type of HLOD generation to use */
	UPROPERTY(EditAnywhere, Category=General)
	EHLODLayerType LayerType;

	/** HLOD Builder class */
	UPROPERTY(EditAnywhere, Category=General, meta = (DisplayName = "HLOD Builder Class", EditConditionHides, EditCondition = "LayerType == EHLODLayerType::Custom"))
	TSubclassOf<UHLODBuilder> HLODBuilderClass;

	UPROPERTY(VisibleAnywhere, Instanced, NoClear, Category=General, meta = (NoResetToDefault, EditInline, ShowInnerProperties))
	TObjectPtr<UHLODBuilderSettings> HLODBuilderSettings;

	/** Whether HLOD actors generated for this layer will be spatially loaded */
	UPROPERTY(EditAnywhere, Category=General)
	uint32 bIsSpatiallyLoaded : 1;

	/** Cell size of the runtime grid created to encompass HLOD actors generated for this HLOD Layer */
	UPROPERTY(EditAnywhere, Category=General)
	int32 CellSize;

	/** Loading range of the runtime grid created to encompass HLOD actors generated for this HLOD Layer */
	UPROPERTY(EditAnywhere, Category=General)
	double LoadingRange;

	/** HLOD Layer to assign to the generated HLOD actors */
	UPROPERTY(EditAnywhere, Category=General)
	TObjectPtr<UHLODLayer> ParentLayer;

	/** Specify a custom HLOD Actor class, the default is AWorldPartitionHLOD */
	UPROPERTY(EditAnywhere, Category = General, AdvancedDisplay, meta = (DisplayName = "HLOD Actor Class"))
	TSubclassOf<AWorldPartitionHLOD> HLODActorClass;

	/** HLOD Modifier class, to allow changes to the HLOD at runtime */
	UPROPERTY(EditAnywhere, Category = General, AdvancedDisplay, meta = (DisplayName = "HLOD Modifier Class"))
	TSubclassOf<UWorldPartitionHLODModifier> HLODModifierClass;

	friend class FWorldPartitionHLODLayerDetailsCustomization;
};


#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_5
#include "Engine/MeshMerging.h"
#endif