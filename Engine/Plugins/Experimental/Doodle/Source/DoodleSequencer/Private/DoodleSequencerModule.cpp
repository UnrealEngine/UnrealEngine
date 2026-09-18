// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSequencerModule.h"
#include "DoodleSequencerBinding.h"
#include "DoodleSequencerSelection.h"
#include "ISequencerModule.h"
#include "Templates/SharedPointer.h"

namespace UE::Doodle
{

void FSequencerModule::StartupModule()
{
	RegisterSequencerCustomizations();
}

void FSequencerModule::ShutdownModule()
{
	UnregisterSequencerCustomizations();
}

void FSequencerModule::RegisterSequencerCustomizations()
{
	ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer");

	CreateBindingDelegate = SequencerModule.RegisterEditorObjectBinding(FOnCreateEditorObjectBinding::CreateLambda(
		[](const TSharedRef<ISequencer>& InSequencer)
		{
			return MakeShared<FSequencerBinding>(InSequencer);
		}));

	SequencerCreatedDelegate = SequencerModule.RegisterOnSequencerCreated(FOnSequencerCreated::FDelegate::CreateRaw(this, &FSequencerModule::OnSequencerCreated));
}

void FSequencerModule::UnregisterSequencerCustomizations()
{
	SequencerSelections.Reset();

	ISequencerModule* const SequencerModule = FModuleManager::GetModulePtr<ISequencerModule>("Sequencer");
	if (!SequencerModule)
	{
		return;
	}

	SequencerModule->UnRegisterEditorObjectBinding(CreateBindingDelegate);
	CreateBindingDelegate.Reset();

	SequencerModule->UnregisterOnSequencerCreated(SequencerCreatedDelegate);
	SequencerCreatedDelegate.Reset();
}

void FSequencerModule::OnSequencerCreated(TSharedRef<ISequencer> InSequencer)
{
	SequencerSelections.RemoveAll(
		[](const TUniquePtr<FSequencerSelection>& InSelection)
		{
			return !InSelection.IsValid() || !InSelection->IsValid();
		});

	SequencerSelections.Add(MakeUnique<FSequencerSelection>(InSequencer));
}

} // UE::Doodle


IMPLEMENT_MODULE(UE::Doodle::FSequencerModule, DoodleSequencer)
