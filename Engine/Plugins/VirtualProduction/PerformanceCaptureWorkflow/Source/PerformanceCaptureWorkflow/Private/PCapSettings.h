// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorUtilityWidgetBlueprint.h"
#include "PCapStageRoot.h"
#include "PCapSubsystem.h"
#include "MVVMViewModelBase.h"
#include "UObject/Object.h"
#include "PCapSettings.generated.h"

class APerformanceCaptureStageRoot;
class UPCapSessionTemplate;
class UDataTable;
class UPCapDataTable;
class USkeletalMesh;

/*
 * Per Project Settings for Performance Capture.
 */
UCLASS(Config=PerformanceCaptureWorkflow, DefaultConfig, DisplayName="Performance Capture")

class PERFORMANCECAPTUREWORKFLOW_API UPerformanceCaptureSettings : public UObject
{
	GENERATED_BODY()
public:
	
	UFUNCTION(BlueprintPure, Category="Performance Capture|Settings")
	static UPerformanceCaptureSettings* GetPerformanceCaptureSettings();

	UFUNCTION(BlueprintCallable, Category = "Performance Capture|Settings")
	void ShowPerformanceCaptureProjectSettings();
	
	/**Stage Root Actor to spawn for Performance Capture. Class must derive from APerformanceCaptureStageRoot*/
	UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Config, NoClear, Category="Actors", DisplayName= "Stage Root Actor Class" ,meta = (MetaClass = "/Script/PerformanceCaptureWorkflow.PerformanceCaptureStageRoot"))
	TSoftClassPtr<APerformanceCaptureStageRoot> StageRoot;

	///
	/**Base skeletal mesh for Mocap performers*/
	UPROPERTY(BlueprintReadOnly, EditDefaultsOnly, Config, NoClear, Category="Actors", DisplayName= "Default Performer Mesh")
	TSoftObjectPtr<USkeletalMesh> DefaultPerformerSkelMesh;

	/** Blueprint Viewmodel class. If you change class you will need to restart the editor to pick up the change*/
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Config, NoClear, Category="UI", meta = (MetaClass = "/Script/ModelViewViewModel.MVVMViewModelBase",ConfigRestartRequired=true))
	TSoftClassPtr<UMVVMViewModelBase> ViewModelClass;

	/** Editor Utility Widget class that will be used for the Mocap Manager UI*/
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Config, Category="UI", meta = (MetaClass = "/Script/Blutility.EditorUtilityWidgetBlueprint"))
	TSoftObjectPtr<UEditorUtilityWidgetBlueprint> MocapManagerUI;
	
	UPROPERTY(BlueprintReadOnly, Config, EditDefaultsOnly, Category="Database", DisplayName = "Default Session Template", meta = ( tooltip="This Asset defines the folder structure and settings used in a performance capture session"))
	TSoftObjectPtr<UPCapSessionTemplate> DefaultSessionTemplate;
	
	/** Blueprint helper class for making database calls. If you change class you will need to restart the editor to pick up the change*/
	UPROPERTY(EditAnywhere, Config, NoClear, Category="Database", DisplayName = "Database Helper Class", meta=(ConfigRestartRequired=true))
	TSoftClassPtr<UPerformanceCaptureDatabaseHelper> DatabaseHelperClass;
	
	UPROPERTY(BlueprintReadOnly, Config, EditDefaultsOnly, Category = "Database|Internal Database Tables", DisplayName = "Session DataTable", meta = (RequiredAssetDataTags = "RowStructure=/Script/PerformanceCaptureWorkflow.PCapSessionRecord"))
	TSoftObjectPtr<UPCapDataTable> SessionTable;

	UPROPERTY(BlueprintReadOnly, Config, EditDefaultsOnly, Category="Database|Internal Database Tables", DisplayName = "Production DataTable", meta = (RequiredAssetDataTags = "RowStructure=/Script/PerformanceCaptureWorkflow.PCapProductionRecord"))
	TSoftObjectPtr<UPCapDataTable> ProductionTable;

	UFUNCTION(BlueprintCallable, Category="Performance Capture|Settings")
	void SetSessionTable(TSoftObjectPtr<UPCapDataTable> NewDataTable);

	UFUNCTION(BlueprintCallable, Category="Performance Capture|Settings")
	void SetProductionTable(TSoftObjectPtr<UPCapDataTable> NewDataTable); 

#if WITH_EDITOR
	
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnPCapSettingsChanged);
	
	UPROPERTY(BlueprintAssignable, Category="Performance Capture|Settings")
	FOnPCapSettingsChanged OnPCapSettingsChanged;
	
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	
#endif
};
