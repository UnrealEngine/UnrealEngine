// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/UniquePtr.h"

class ISequencer;

namespace UE::Doodle
{

class FSequencerSelection;

class FSequencerModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface

private:
	void RegisterSequencerCustomizations();
	void UnregisterSequencerCustomizations();

	/** Called when a sequencer is created. */
	void OnSequencerCreated(TSharedRef<ISequencer> InSequencer);

	/** All the active sequencer selection listeners */
	TArray<TUniquePtr<FSequencerSelection>> SequencerSelections;

	FDelegateHandle CreateBindingDelegate;
	FDelegateHandle SequencerCreatedDelegate;
};

} // UE::Doodle
