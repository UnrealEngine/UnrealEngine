// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorUndoClient.h"
#include "LayeringUncookedOnlyTypes.h"
#include "Graph/AnimNextAnimationGraph_EditorData.h"
#include "UAFLayerStack_EditorData.generated.h"

class UUAFLayer;
class UUAFBaseLayer;
class UUAFLayerStack;

#define UE_API UAFLAYERINGUNCOOKEDONLY_API

DECLARE_MULTICAST_DELEGATE(FLayerLayoutChangedDelegate);
DECLARE_MULTICAST_DELEGATE_OneParam(FLayerSelectionChangedDelegate, const TWeakObjectPtr<UUAFLayer>);

UCLASS()
class UUAFLayerStack_EditorData : public UUAFAnimGraph_EditorData, public FEditorUndoClient
{
	GENERATED_BODY()

public:
	UE_API UUAFLayerStack_EditorData();
	UE_API virtual ~UUAFLayerStack_EditorData() override;
	
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	
	int32 GetNumLayers() const;
	TArray<TObjectPtr<UUAFLayer>> GetAllLayers() const;
	int32 GetIndexForLayer(UUAFLayer* Layer) const;
	int32 GetIndexForMoveableLayer(UUAFLayer* Layer) const;
	bool IsBaseLayer(UUAFLayer* Layer) const;
	bool IsLastLayer(UUAFLayer* Layer) const;
	bool IsLayerNameValid(const FName NewLayerName) const;
	
	void MoveLayerToIndex(UUAFLayer* LayerToMove, int32 NewLayerIndex);
	void MoveLayerUp(UUAFLayer* LayerToMove);
	void MoveLayerDown(UUAFLayer* LayerToMove);
	void DeleteLayer(UUAFLayer* LayerToDelete);
	void SetLayerState(UUAFLayer* Layer, EUAFLayerState LayerState);
	
	UE_API void SelectLayer(UUAFLayer* Layer) const;
	UE_API void ClearSelectedLayer() const;
	
	UUAFLayer* CreateDefaultAssetBasedLayer(const FAssetData& InAsset);
	
	void BroadcastLayerStackChanged(EAnimNextEditorDataNotifType InType, bool bRefreshUI = false);
	void NotifyLayerLayoutChanged() const;
	
protected:
	// Begin UUAFAnimGraph_EditorData interface
	UE_API virtual void Initialize(bool bRecompileVM) override;
	UE_API virtual TSubclassOf<UAssetUserData> GetAssetUserDataClass() const override;
	UE_API virtual TConstArrayView<TSubclassOf<UUAFRigVMAssetEntry>> GetEntryClasses() const override;
	virtual void OnPreCompileGetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, FAnimNextGetGraphCompileContext& OutCompileContext) override;
	// End UUAFAnimGraph_EditorData interface
	
	// Begin UObject interface
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	// End UObject interface
	
public:
	UPROPERTY(Transient)
	TWeakObjectPtr<URigVMGraph> CreatedGraph = nullptr;
	
	FLayerLayoutChangedDelegate OnLayerLayoutChanged;
	FLayerSelectionChangedDelegate OnLayerSelectionChanged;

private:
	UPROPERTY(Instanced, VisibleAnywhere, Category = "LayerStack")
	TObjectPtr<UUAFBaseLayer> BaseLayer;

	UPROPERTY(Instanced, EditAnywhere, Category = "LayerStack")
	TArray<TObjectPtr<UUAFLayer>> Layers;
	
	friend class UUAFLayerStackFactory;
	friend class UUAFLayer;
};

#undef UE_API
