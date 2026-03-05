// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "PCGSettings.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "PVBaseInteractiveTool.generated.h"

class UPVBaseSettings;
class UEditorInteractiveToolsContext;

UCLASS()
class UPVBaseInteractiveTool : public UInteractiveTool
{
	GENERATED_BODY()

public:
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

	virtual void OnNodeSettingsUpdated() {}
	
	void SetTargetWorld(TObjectPtr<UWorld> InWorld);
	TObjectPtr<UWorld> GetTargetWorld();

	void SetCollection(const FManagedArrayCollection& InCollection);
	bool HasCollection() const;
	const FManagedArrayCollection& GetCollection();

	template <typename T=UPVBaseSettings>
	TObjectPtr<T> GetNodeSettings() { return CastChecked<T>(NodeSettings); }
	
	template <typename T=UPVBaseSettings>
	TObjectPtr<const T> GetNodeSettings() const { return CastChecked<T>(NodeSettings); }

private:
	void OnLinkedNodeSettingsChanged(UPCGSettings* InPCGSettings, EPCGChangeType InChangeType);

protected:
	UPROPERTY(Transient)
	TObjectPtr<UWorld> TargetWorld = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<AActor> PreviewActor = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UPVBaseSettings> NodeSettings = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UEditorInteractiveToolsContext> InteractiveToolsContext;

private:
	TUniquePtr<FManagedArrayCollection> Collection;

	friend class UPVToolBuilder;
};

UCLASS()
class UPVToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;

	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;

public:
	UPROPERTY()
	TObjectPtr<UClass> ToolClass = nullptr;
};
