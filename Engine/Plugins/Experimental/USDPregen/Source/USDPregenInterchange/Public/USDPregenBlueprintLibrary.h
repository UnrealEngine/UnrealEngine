// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "USDPregenInterchangeModule.h"

#include "Kismet/BlueprintFunctionLibrary.h"

#include "USDPregenBlueprintLibrary.generated.h"

DECLARE_DYNAMIC_DELEGATE_ThreeParams(
	FUSDPregenOnImportDoneDynamic,
	const FPregenImportTask&, Task,
	bool, bSuccess,
	const TArray<FString>&, SavedPackageFilePaths);

UCLASS()
class USDPREGENINTERCHANGE_API UUSDPregenBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Kicks off an asynchronous USD pregen import described by Task. If bound,
	// OnImportDone fires on the game thread once manifests have been stored,
	// optionally persisted, and (when Task.bAutoSavePackages is true) imported
	// asset packages have been saved to disk.
	//
	// This wraps FUSDPregenInterchangeModule::ImportFile for Python and blueprint usage.
	// OnImportDone is optional.
	//
	// === Python usage ===
	//   import unreal
	//
	//   task = unreal.PregenImportTask()
	//   task.source_file_path = '/abs/path/to/scene.usda'
	//
	//   # Without callback (fire-and-forget):
	//   unreal.USDPregenBlueprintLibrary.import_file(task, unreal.USDPregenOnImportDoneDynamic())
	//
	//   # With callback:
	//   def on_done(completed_task, success, saved_paths):
	//       print('Done!')
	//
	//   delegate = unreal.USDPregenOnImportDoneDynamic()
	//   delegate.bind_callable(on_done)
	//   unreal.USDPregenBlueprintLibrary.import_file(task, delegate)
	//
	UFUNCTION(BlueprintCallable, Category = "USD Pregen", meta = (AutoCreateRefTerm = "OnImportDone"))
	static void ImportFile(const FPregenImportTask& Task, const FUSDPregenOnImportDoneDynamic& OnImportDone);
};
