// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

class UMegaPlant;
class AActor;
class FUICommandList;
class FExtender;
struct FToolMenuContext;

DECLARE_LOG_CATEGORY_EXTERN(LogMegaPlantsEditor, Log, All);

class MEGAPLANTSEDITOR_API FMegaPlantsEditorModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	/** IModuleInterface implementation end */

private:
	TSharedPtr<class IFabWorkflowFactory> MegaPlantsImportWorkflowFactory;
	FDelegateHandle LevelEditorExtenderDelegateHandle;
	
	void RegisterMenus();
	void ExecuteOpenInMegaPlants(const FToolMenuContext& InContext);
	bool CanExecuteOpenInMegaPlants(const FToolMenuContext& InContext);

	void RegisterLevelEditorMenuExtension();
	void UnregisterLevelEditorMenuExtension();
	static TSharedRef<FExtender> OnExtendLevelEditorActorSelectionMenu(const TSharedRef<FUICommandList> InCommandList, TArray<AActor*> InSelectedActors);
	static void ExecuteOpenInMegaPlantsOnSelectedActors();
	static UMegaPlant* GetMegaPlantFromAsset(UObject* InObject);
	static UMegaPlant* GetMegaPlantFromActor(AActor* InActor);
};
