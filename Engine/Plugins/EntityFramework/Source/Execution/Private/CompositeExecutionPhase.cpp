// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeExecutionPhase.h"

template <typename HeadType>
TCompositeExecutionPhase<HeadType>* TCompositeExecutionPhase<HeadType>::Create(FName Name, const FExecutionPhaseDependencies& Dependencies) requires (!HeadType::bStandAlone)
{
	FExecutionPhaseDependencies PreDependencies;
	PreDependencies.OuterPhase = Dependencies.OuterPhase;
	PreDependencies.RunAfterPhases = Dependencies.RunAfterPhases;

	TCompositeExecutionPhase* Phase = new TCompositeExecutionPhase();
	Phase->InitializeSubPhases(TExecutionPhase<HeadType>::Create(Name, PreDependencies), Name, Dependencies);
	return Phase;
}

template <typename HeadType>
TCompositeExecutionPhase<HeadType>* TCompositeExecutionPhase<HeadType>::Create(FName Name) requires (HeadType::bStandAlone)
{
	TCompositeExecutionPhase* Phase = new TCompositeExecutionPhase();
	Phase->InitializeSubPhases(TExecutionPhase<HeadType>::Create(Name), Name, FExecutionPhaseDependencies());
	return Phase;
}

// The exported instantiations declared extern in CompositeExecutionPhase.h
template class TCompositeExecutionPhase<FRegularPhaseHead>;
template class TCompositeExecutionPhase<FContinuablePhaseHead>;
template class TCompositeExecutionPhase<FStandAlonePhaseHead>;
