// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextAnimGraphModule.h"
#include "AnimNextAnimGraphSettings.h"
#include "Animation/BlendProfile.h"
#include "Curves/CurveFloat.h"
#include "Module/AnimNextModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Animation/AnimSequence.h"
#include "IAnimNextModuleInterface.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IUpdate.h"
#include "EvaluationVM/EvaluationVM.h"
#include "Graph/AnimNext_LODPose.h"
#include "Graph/AnimNextAnimationGraph.h"

namespace UE::AnimNext::AnimGraph
{

// Delay loading of default asset factory mappings in settings 
static FDelayedAutoRegisterHelper AutoRegisterFactoryMappings(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	UAnimNextAnimGraphSettings* Settings = GetMutableDefault<UAnimNextAnimGraphSettings>();
	Settings->LoadAndRebuildMappings();
});

void FAnimNextAnimGraphModule::StartupModule()
{
	// Ensure that AnimNext modules are loaded so we can correctly load plugin content
	FModuleManager::LoadModuleChecked<IModuleInterface>("AnimNext");
#if WITH_EDITORONLY_DATA
	FModuleManager::LoadModuleChecked<IModuleInterface>("AnimNextUncookedOnly");
#endif

	// Setup default settings/factories
	{
		UAnimNextAnimGraphSettings* Settings = GetMutableDefault<UAnimNextAnimGraphSettings>();
		Settings->LoadConfig();
	}

	static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
	{
		{ UAnimSequence::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		{ UScriptStruct::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		{ UBlendProfile::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		{ UCurveFloat::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		{ UAnimNextModule::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
	};

	FRigVMRegistry::Get().RegisterObjectTypes(AllowedObjectTypes);

	IAnimNextModuleInterface::Get().RegisterAnimNextAnimGraph(*this);
}

void FAnimNextAnimGraphModule::ShutdownModule()
{
	IAnimNextModuleInterface::Get().UnregisterAnimNextAnimGraph();
	LoadedGraphs.Reset();
}

void FAnimNextAnimGraphModule::UpdateGraph(FAnimNextGraphInstance& GraphInstance, float DeltaTime, UE::AnimNext::FTraitEventList& InputEventList, FTraitEventList& OutputEventList) const
{
	UE::AnimNext::UpdateGraph(GraphInstance, DeltaTime, InputEventList, OutputEventList);
}

void FAnimNextAnimGraphModule::EvaluateGraph(FAnimNextGraphInstance& GraphInstance, const UE::AnimNext::FReferencePose& RefPose, int32 GraphLODLevel, FAnimNextGraphLODPose& OutputPose) const
{
	const FEvaluationProgram EvaluationProgram = UE::AnimNext::EvaluateGraph(GraphInstance);

	FEvaluationVM EvaluationVM(EEvaluationFlags::All, RefPose, GraphLODLevel);
	bool bHasValidOutput = false;

	if (!EvaluationProgram.IsEmpty())
	{
		EvaluationProgram.Execute(EvaluationVM);

		TUniquePtr<FKeyframeState> EvaluatedKeyframe;
		if (EvaluationVM.PopValue(KEYFRAME_STACK_NAME, EvaluatedKeyframe))
		{
			OutputPose.LODPose.CopyFrom(EvaluatedKeyframe->Pose);
			OutputPose.Curves.CopyFrom(EvaluatedKeyframe->Curves);
			OutputPose.Attributes.CopyFrom(EvaluatedKeyframe->Attributes);
			bHasValidOutput = true;
		}
	}

	if (!bHasValidOutput)
	{
		// We need to output a valid pose, generate one
		FKeyframeState ReferenceKeyframe = EvaluationVM.MakeReferenceKeyframe(false);
		OutputPose.LODPose.CopyFrom(ReferenceKeyframe.Pose);
		OutputPose.Curves.CopyFrom(ReferenceKeyframe.Curves);
		OutputPose.Attributes.CopyFrom(ReferenceKeyframe.Attributes);
	}
}

void FAnimNextAnimGraphModule::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObjects(LoadedGraphs);
}

FString FAnimNextAnimGraphModule::GetReferencerName() const
{
	return TEXT("AnimNextAnimGraphModule");
}

}

IMPLEMENT_MODULE(UE::AnimNext::AnimGraph::FAnimNextAnimGraphModule, AnimNextAnimGraph)
