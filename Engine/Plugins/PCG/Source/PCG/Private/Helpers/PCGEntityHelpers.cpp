// Copyright Epic Games, Inc. All Rights Reserved.
#include "Helpers/PCGEntityHelpers.h"

#include "PCGGraphExecutionStateInterface.h"

#include "Entity.h"
#include "SimulationEntity.h"
#include "EntityTagFunctions.h"
#include "Tag.h"
#include "VerseTagTypeInfoContainer.h"

namespace PCGEntityHelpers
{
	verse::entity* GetEntity(const IPCGGraphExecutionSource* InExecutionSource)
	{
		return InExecutionSource ? InExecutionSource->GetExecutionState().GetTypedTarget<verse::entity>() : nullptr;
	}

	verse::simulation_entity* GetSimulationEntity(const IPCGGraphExecutionSource* InExecutionSource)
	{
		check(InExecutionSource);

		if (verse::entity* Entity = GetEntity(InExecutionSource))
		{
			return ASimulationEntity::GetSimulationEntity(Entity);
		}
		else if (UWorld* World = InExecutionSource->GetExecutionState().GetWorld())
		{
			return ASimulationEntity::GetRootSimulationEntity(World);
		}

		return nullptr;
	}

	TArray<TNonNullPtr<verse::entity>> FindEntitiesByTag(const IPCGGraphExecutionSource* InExecutionSource, const FVerseTagTypeInfoContainer& InTags)
	{
		if (InTags.Num() <= 0)
		{
			return {};
		}

		verse::simulation_entity* SimulationEntity = GetSimulationEntity(InExecutionSource);
		if (!SimulationEntity)
		{
			return {};
		}

		// Build first tag list
		auto It = InTags.CreateTypeInfoIterator();
		TArray<TNonNullPtr<verse::entity>> Candidates = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, It->GetInternalType().Get());
		++It;

		// If we only have one tag or no entities return Candidates directly
		if (!It || Candidates.IsEmpty())
		{
			return Candidates;
		}

		TSet<TNonNullPtr<verse::entity>> CandidateSet(Candidates);
		
		// Create an intersection for all tags
		do
		{
			TSet<TNonNullPtr<verse::entity>> LastCandidates = MoveTemp(CandidateSet);
			Candidates = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, It->GetInternalType().Get());

			for (const auto& Candidate : Candidates)
			{
				if (LastCandidates.Contains(Candidate))
				{
					CandidateSet.Add(Candidate);
				}
			}

			++It;
		}
		while (It && !CandidateSet.IsEmpty());
		
		return CandidateSet.Array();
	}
}