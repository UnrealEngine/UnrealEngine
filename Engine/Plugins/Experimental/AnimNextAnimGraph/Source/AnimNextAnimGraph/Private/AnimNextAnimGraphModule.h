// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IAnimNextModuleInterface.h"
#include "Modules/ModuleInterface.h"

class UAnimNextAnimationGraph;
class UAnimNextAnimGraphSettings;

namespace UE::AnimNext::AnimGraph
{

class FAnimNextAnimGraphModule : public IModuleInterface, public IAnimNextAnimGraph, public FGCObject
{
	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// IAnimNextAnimGraph interface
	virtual void UpdateGraph(FAnimNextGraphInstance& GraphInstance, float DeltaTime, UE::AnimNext::FTraitEventList& InputEventList, FTraitEventList& OutputEventList) const override;
	virtual void EvaluateGraph(FAnimNextGraphInstance& GraphInstance, const UE::AnimNext::FReferencePose& RefPose, int32 GraphLODLevel, FAnimNextGraphLODPose& OutputPose) const override;

	// FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;

	friend UAnimNextAnimGraphSettings;
	
	// References to loaded default graphs to prevent GC.
	// They must exist here rather than on the UAnimNextAnimGraphSettings CDO to avoid breaking DisregardForGC assumptions
	TArray<TObjectPtr<const UAnimNextAnimationGraph>> LoadedGraphs;	
};

}
