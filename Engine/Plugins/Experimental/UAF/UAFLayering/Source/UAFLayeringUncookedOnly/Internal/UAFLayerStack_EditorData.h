// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LayeringUncookedOnlyTypes.h"
#include "Graph/AnimNextAnimationGraph_EditorData.h"
#include "UAFLayerStack_EditorData.generated.h"

class UUAFLayer;
class UUAFBaseLayer;
class UUAFLayerStack;

#define UE_API UAFLAYERINGUNCOOKEDONLY_API

DECLARE_MULTICAST_DELEGATE(FLayerLayoutChangedDelegate);

UCLASS()
class UUAFLayerStack_EditorData : public UUAFAnimGraph_EditorData
{
	GENERATED_BODY()

public:
	int32 GetNumLayers() const;
	TArray<TObjectPtr<UUAFLayer>> GetAllLayers() const;
	int32 GetIndexForLayer(UUAFLayer* Layer) const;
	bool IsBaseLayer(UUAFLayer* Layer) const;
	bool IsLastLayer(UUAFLayer* Layer) const;
	bool IsLayerNameValid(const FName NewLayerName) const;
	
	void MoveLayerUp(UUAFLayer* LayerToMove);
	void MoveLayerDown(UUAFLayer* LayerToMove);
	void DeleteLayer(UUAFLayer* LayerToDelete);
	void SetLayerState(UUAFLayer* Layer, EUAFLayerState LayerState);
	
	UUAFLayer* CreateDefaultAssetBasedLayer(const FAssetData& InAsset);
	void NotifyLayerLayoutChanged();
	
protected:
	// Begin UAnimNextAnimationGraph_EditorData interface
	UE_API virtual void Initialize(bool bRecompileVM) override;
	UE_API virtual TSubclassOf<UAssetUserData> GetAssetUserDataClass() const override;
	UE_API virtual TConstArrayView<TSubclassOf<UAnimNextRigVMAssetEntry>> GetEntryClasses() const override;
	virtual void OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext) override;
	// End UAnimNextAnimationGraph_EditorData interface
	
	// Begin UObject interface
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	// End UObject interface
	
public:
	UPROPERTY()
	TWeakObjectPtr<URigVMGraph> CreatedGraph = nullptr;
	
	FLayerLayoutChangedDelegate OnLayerLayoutChanged;

private:
	UPROPERTY(Instanced, VisibleAnywhere, Category = "LayerStack")
	TObjectPtr<UUAFBaseLayer> BaseLayer;

	UPROPERTY(Instanced, EditAnywhere, Category = "LayerStack")
	TArray<TObjectPtr<UUAFLayer>> Layers;
	
	friend class UUAFLayerStackFactory;
	friend class UUAFLayer;
};

#undef UE_API
