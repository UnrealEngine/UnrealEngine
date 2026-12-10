// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Mass/Processor.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/ProcessorDependencySolver.h"
#include "MassCharacterTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

UE_DISABLE_OPTIMIZATION_SHIP

/**
 * Phase and ordering declarations of every loaded processor that joins or orders against a character processor group.
 * Mass solves each phase on its own, so a group whose members span phases splits into unrelated nodes.
 */
namespace UE::MassCharacters::Tests::ProcessorOrder
{

static TConstArrayView<FName> GetCharacterGroupNames()
{
	static const FName GroupNames[] =
	{
		UE::Mass::ProcessorGroupNames::CharacterInterpolation,
		UE::Mass::ProcessorGroupNames::CharacterFullBodyDrivers,
		UE::Mass::ProcessorGroupNames::CharacterVisualization,
		UE::Mass::ProcessorGroupNames::CharacterAnimationExtraction,
	};
	return GroupNames;
}

static bool ContainsCharacterGroup(TConstArrayView<FName> Names)
{
	for (const FName Name : Names)
	{
		if (GetCharacterGroupNames().Contains(Name))
		{
			return true;
		}
	}
	return false;
}

/** Defaults of every concrete auto registered processor class that joins a character group or orders against one. */
static TArray<const UMassProcessor*> GatherCharacterProcessorDefaults()
{
	TArray<const UMassProcessor*> Defaults;
	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		const UClass* const Class = *ClassIt;
		if (!Class->IsChildOf<UMassProcessor>() || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}
		const UMassProcessor* const Default = GetDefault<UMassProcessor>(Class);
		const FMassProcessorExecutionOrder& ExecutionOrder = Default->GetExecutionOrder();
		const FName Groups[] = { ExecutionOrder.ExecuteInGroup };
		if (Default->ShouldAutoAddToGlobalList()
			&& (ContainsCharacterGroup(Groups) || ContainsCharacterGroup(ExecutionOrder.ExecuteAfter) || ContainsCharacterGroup(ExecutionOrder.ExecuteBefore)))
		{
			Defaults.Add(Default);
		}
	}
	Defaults.Sort([](const UMassProcessor& A, const UMassProcessor& B) { return A.GetClass()->GetName() < B.GetClass()->GetName(); });
	return Defaults;
}

static FString DescribeNames(TConstArrayView<FName> Names)
{
	FString Result;
	for (const FName Name : Names)
	{
		Result += Result.IsEmpty() ? Name.ToString() : (TEXT(", ") + Name.ToString());
	}
	return Result;
}

/** Every member of a character group runs in the same phase as the rest of its group. */
struct FProcessorOrderGroupsStayInOnePhaseTest : FCharacterTestBase
{
	virtual bool InstantTest() override
	{
		const TArray<const UMassProcessor*> Defaults = GatherCharacterProcessorDefaults();
		AITEST_TRUE("Setup: character processors are expected to be loaded", Defaults.Num() > 0);

		for (const FName GroupName : GetCharacterGroupNames())
		{
			TMap<EMassProcessingPhase, TArray<FString>> MembersByPhase;
			for (const UMassProcessor* const Default : Defaults)
			{
				if (Default->GetExecutionOrder().ExecuteInGroup == GroupName)
				{
					MembersByPhase.FindOrAdd(Default->GetResolvedProcessingPhase()).Add(Default->GetClass()->GetName());
				}
			}
			for (const TPair<EMassProcessingPhase, TArray<FString>>& Phase : MembersByPhase)
			{
				AITEST_INFO(FString::Printf(TEXT("%s in %s: %s"), *GroupName.ToString(), *UEnum::GetValueAsString(Phase.Key),
					*FString::Join(Phase.Value, TEXT(", "))));
			}
			AITEST_TRUE(*FString::Printf(TEXT("Group %s is expected to run in one phase"), *GroupName.ToString()), MembersByPhase.Num() <= 1);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FProcessorOrderGroupsStayInOnePhaseTest
	, "System.Mass.Characters.ProcessorOrder.GroupsStayInOnePhase", WorldTestFlags);


/** Solves each phase's character processors with the dependency solver and logs the resulting order. */
struct FProcessorOrderSolvesEveryPhaseTest : FCharacterTestBase
{
	virtual bool InstantTest() override
	{
		const TArray<const UMassProcessor*> Defaults = GatherCharacterProcessorDefaults();
		AITEST_TRUE("Setup: character processors are expected to be loaded", Defaults.Num() > 0);

		const EMassProcessingPhase Phases[] = { EMassProcessingPhase::PrePhysics, EMassProcessingPhase::PostPhysics };
		for (const EMassProcessingPhase Phase : Phases)
		{
			TArray<UMassProcessor*> PhaseProcessors;
			for (const UMassProcessor* const Default : Defaults)
			{
				if (Default->GetResolvedProcessingPhase() == Phase)
				{
					UMassProcessor* const Processor = GetProcessor(Default->GetClass());
					AITEST_NOT_NULL(*FString::Printf(TEXT("Setup: %s is expected to initialize"), *Default->GetClass()->GetName()), Processor);
					PhaseProcessors.Add(Processor);
				}
			}

			TArray<FMassProcessorOrderInfo> Result;
			{
				// Runtime mode prunes processors whose queries match no archetype, which would drop them from the order.
				const bool bIsGameRuntime = false;
				FMassProcessorDependencySolver Solver(PhaseProcessors, bIsGameRuntime);
				Solver.ResolveDependencies(Result);
			}

			const FString PhaseName = UEnum::GetValueAsString(Phase);
			int32 NumSolved = 0;
			for (const FMassProcessorOrderInfo& Info : Result)
			{
				if (Info.NodeType == FMassProcessorOrderInfo::EDependencyNodeType::Processor && Info.Processor)
				{
					++NumSolved;
					const FMassProcessorExecutionOrder& ExecutionOrder = Info.Processor->GetExecutionOrder();
					AITEST_INFO(FString::Printf(TEXT("%s %d: %s group=%s after=[%s] before=[%s] depends=[%s]"), *PhaseName, NumSolved,
						*Info.Name.ToString(), *ExecutionOrder.ExecuteInGroup.ToString(), *DescribeNames(ExecutionOrder.ExecuteAfter),
						*DescribeNames(ExecutionOrder.ExecuteBefore), *DescribeNames(Info.Dependencies)));
				}
			}
			AITEST_EQUAL(*FString::Printf(TEXT("Every %s processor is expected in the solved order"), *PhaseName), NumSolved, PhaseProcessors.Num());
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FProcessorOrderSolvesEveryPhaseTest
	, "System.Mass.Characters.ProcessorOrder.SolvesEveryPhase", WorldTestFlags);

} // namespace UE::MassCharacters::Tests::ProcessorOrder

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
