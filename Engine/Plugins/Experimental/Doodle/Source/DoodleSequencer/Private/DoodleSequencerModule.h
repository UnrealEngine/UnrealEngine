// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Modules/ModuleManager.h"
#include "Share/DoodleEditorShareTargetHandle.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/UniquePtr.h"

class ISequencer;

namespace UE::Doodle
{

class FSequencerSelection;

class FSequencerModule : public IModuleInterface
{
public:
	/** Finds a registered open sequencer with a focused level sequence. */
	static TSharedPtr<ISequencer> FindActiveLevelSequencer();

	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

private:
	void RegisterSequencerCustomizations();
	void UnregisterSequencerCustomizations();

	void RegisterShareTargets();
	void UnregisterShareTargets();

	/** Called when a sequencer is created. */
	void OnSequencerCreated(TSharedRef<ISequencer> InSequencer);

	/** All the active sequencer selection listeners */
	TArray<TUniquePtr<FSequencerSelection>> SequencerSelections;

	/** Handles to all the share target types this module registered */
	TArray<FShareTargetHandle> ShareTargetHandles;

	FDelegateHandle CreateBindingDelegate;
	FDelegateHandle SequencerCreatedDelegate;
};

} // UE::Doodle
