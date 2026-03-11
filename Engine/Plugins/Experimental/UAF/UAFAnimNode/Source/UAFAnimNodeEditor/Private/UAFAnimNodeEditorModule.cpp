// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeEditorModule.h"

#include "Features/IModularFeatures.h"
#include "IAnimNextEditorModule.h"
#include "IWorkspaceEditorModule.h"
#include "IWorkspaceEditor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "RewindDebugger/UAFAnimNodeTraceModule.h"
#include "RewindDebugger/UAFAnimOpTrack.h"
#include "RewindDebugger/UAFSequenceInfoTrack.h"
#include "UAFAnimNodeDataFactory.h"
#include "UAF/AnimNodes/UAFSequencePlayer.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeEditorModule"

namespace
{
	FUAFAnimNodeTraceModule GUAFAnimNodeTraceModule;
	UE::UAF::Editor::FUAFAnimOpTrackCreator GUAFModulesTrackCreator;
	UE::UAF::Editor::FUAFSequenceInfoTrackCreator GUAFSequenceInfoTrackCreator;
}

namespace UE::UAF::AnimNodeEditor
{

void FModule::StartupModule()
{
	AnimSequenceClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFSequencePlayerData, UAnimSequence>(
		[](UAnimSequence* AnimSequence)
			{
				FUAFSequencePlayerData SequencePlayer;
				SequencePlayer.Sequence = AnimSequence;
				return SequencePlayer;
			});

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomPropertyTypeLayout(
		FUAFSequenceTraceInfo::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FUAFSequenceTraceInfoCustomization>(); }));

	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &GUAFAnimNodeTraceModule);
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFModulesTrackCreator);
	IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFSequenceInfoTrackCreator);
}

void FModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFSequenceInfoTrackCreator);
	IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &GUAFModulesTrackCreator);
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &GUAFAnimNodeTraceModule);

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FUAFSequenceTraceInfo::StaticStruct()->GetFName());
	}

	FUAFAnimNodeDataFactory::UnregisterAsset(AnimSequenceClassPath);
}
	
}

IMPLEMENT_MODULE(UE::UAF::AnimNodeEditor::FModule, UAFAnimNodeEditor);

#undef LOCTEXT_NAMESPACE
