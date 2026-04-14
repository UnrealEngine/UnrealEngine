// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "Timecode/HitchlessProtectionRootLogic.h"
#include "Timecode/Visualization/Sequencer/SequencerHitchVisualizer.h"
#include "UObject/GCObject.h"
#include "Timecode/HitchlessProtectionRootLogic.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FExtender;
class FTakePresetActions;
class UTakePreset;
class FSerializedRecorder;
class UTakeRecorderSources;
class USequencerSettings;

class FTakeRecorderEditorModule : public IModuleInterface, public FGCObject
{
public:
	FTakeRecorderEditorModule();

	//~ Begin IModuleInterface Interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface Interface
	
private:
	
	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return "FTakeRecorderModule"; }
	//~ End FGCObject Interface

	void RegisterDetailCustomizations();
	void UnregisterDetailCustomizations();

	void RegisterLevelEditorExtensions();
	void UnregisterLevelEditorExtensions() const;

	void RegisterSettings();
	void UnregisterSettings();

	void RegisterMenus();

	void OnEditorClose();

private:

	FDelegateHandle LevelEditorLayoutExtensionHandle;
	FDelegateHandle LevelEditorTabManagerChangedHandle;
	FDelegateHandle ModulesChangedHandle;

	TSharedPtr<FSerializedRecorder> SerializedRecorder;

	/**
	 * Sets up all sub-systems related to managing timecode in Take Recorder
	 * 
	 * For future maintainers: this could totally live in a separate module / plugin / whatever.
	 * There's no technical reason to have this live in TakeRecorder. The reason it's here is that we probably always want hitching to be handled
	 * gracefully.
	 */
	TUniquePtr<UE::TakeRecorder::FHitchlessProtectionRootLogic> TimecodeManagement;
#if WITH_EDITOR
	TUniquePtr<UE::TakeRecorder::FSequencerHitchVisualizer> SequencerHitchVisualizer;
#endif

	/** Extra class default objects that should appear in the Take Recorder panel. */
	TArray<TWeakObjectPtr<>> ExternalObjects;

	/** The settings object registers with the Settings module. */
	TObjectPtr<USequencerSettings> SequencerSettings;
};