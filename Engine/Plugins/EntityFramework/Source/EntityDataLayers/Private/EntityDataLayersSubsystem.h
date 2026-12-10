// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EntityDataLayersTypes.h"
#include "EntityDataLayersSubsystem.generated.h"

/**
 * Data layer runtime for one world (a server or a standalone world, never a client): one instance of every concrete data layer class, evaluated by Verse,
 * and their states. A data layer is a streaming filter: every state change is handed to entity streaming as the state
 * of that filter (EntityStreamingFilters.h), and entity streaming filters its cells. This runtime never touches an entity.
 * One active instance per process (prototype limitation).
 */
UCLASS()
class UEntityDataLayersSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEntityDataLayersSubsystem* GetActive();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// Verse-facing operations (see EntityDataLayers.native.verse).
	TArray<TNonNullPtr<verse::data_layer>> TakeNewLayerInstances();
	bool ReportInstanceState(UObject* Instance, Edata_layer_state NewState);
	void SetGameplayState(UClass* LayerClass, Edata_layer_state NewState);
	Edata_layer_state GetState(const UClass* LayerClass) const;
	// Manual testing (console command SceneGraph.DataLayers.SetState): sets a gameplay layer by short name or Verse path;
	// with no layer name, logs the current state of every layer.
	void ConsoleSetState(const TArray<FString>& Args);

	static int64 GetEpoch() { return Epoch; }

private:
	void ReportState(UClass* LayerClass, Edata_layer_state NewState, const TCHAR* Source);
	void PushFilterState(UClass* LayerClass, Edata_layer_state State);
	void DiscoverLayerClasses();
	void SpawnRuntimeEntity();
	UClass* FindLayerClass(const FString& LayerName) const;

	UPROPERTY()
	TArray<TObjectPtr<UObject>> LayerInstances;

	UPROPERTY()
	TArray<TObjectPtr<UClass>> LayerClasses;

	// The state of every layer, as last evaluated. Each change is handed to entity streaming as a filter state.
	// Its keys are classes of LayerClasses, which is what references them.
	TMap<TObjectPtr<UClass>, Edata_layer_state> States;

	TSet<UObject*> HandedOut;
	bool bActive = false;

	// When the layer classes were last looked for (FPlatformTime::Seconds).
	double LastDiscoverTime = 0.0;

	// Bumped whenever a layer state changes: what the Verse layer behaviors wait on.
	static int64 Epoch;
	static TWeakObjectPtr<UEntityDataLayersSubsystem> Active;
};
