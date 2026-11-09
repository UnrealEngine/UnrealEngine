// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphMassTestTypes.h"

#include "Entity.h"
#include "EntityCommonFragments.h"
#include "EntityMassHelper.h"
#include "Mass/ExecutionContext.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "StructUtils/StructView.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphMassTestTypes)

UEntityMassSignalOnCreationTestProcessor::UEntityMassSignalOnCreationTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassSignalOnCreationTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassSignalOnCreationTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (SignalToRaise.IsNone())
	{
		return;
	}

	int32 ObservedEntityCount = 0;
	Query.ForEachEntityChunk(Context, [&ObservedEntityCount](FMassExecutionContext& ChunkContext)
	{
		ObservedEntityCount += ChunkContext.GetEntities().Num();
	});

	// The signaled entity is supplied by the test rather than read from the observed FVerseEntityFragment,
	// whose back-pointer is still default-valued here on the synchronous build path this test drives
	// (initial values are applied after the creation observers; see the EntityToSignal member doc).
	// That only holds while a single entity is built per run, so fail loudly instead of miscounting deliveries.
	if (!ensureMsgf(ObservedEntityCount == 1
		, TEXT("%hs expects a single entity per observer run, got %d - see EntityToSignal"), __FUNCTION__, ObservedEntityCount))
	{
		return;
	}

	if (verse::entity* Entity = EntityToSignal.Get())
	{
		UE::SceneGraphAPI::Mass::Signal(Entity, SignalToRaise);
	}
}

UEntityMassSiblingMutationTestProcessor::UEntityMassSiblingMutationTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassSiblingMutationTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassSiblingMutationTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	verse::entity* Sibling = SiblingToMutate.Get();
	if (Sibling == nullptr)
	{
		return;
	}
	SiblingToMutate.Reset();

	FEntityMassSiblingMutationTestFragment Fragment;
	Fragment.Value = 42;
	UE::SceneGraphAPI::Mass::AddFragmentInstance(Sibling, FConstStructView::Make(Fragment));

	UE::SceneGraphAPI::Mass::AddTag<FMassRenderISMCandidateTag>(Sibling);

	FMassPhysicsCollisionSettingsFragment CollisionSettings;
	CollisionSettings.CollisionType = ECollisionEnabled::QueryOnly;
	UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Sibling, FInstancedStruct::Make(CollisionSettings));
}

UEntityMassDestroyObservedTestProcessor::UEntityMassDestroyObservedTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassDestroyObservedTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassDestroyObservedTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	if (!bArmed)
	{
		return;
	}
	bArmed = false;

	Query.ForEachEntityChunk(Context, [](FMassExecutionContext& ChunkContext)
	{
		for (const FMassEntityHandle EntityHandle : ChunkContext.GetEntities())
		{
			ChunkContext.Defer().DestroyEntity(EntityHandle);
		}
	});
}

UEntityMassRemoveFromParentTestProcessor::UEntityMassRemoveFromParentTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassRemoveFromParentTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassRemoveFromParentTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	verse::entity* Sibling = SiblingToRemove.Get();
	if (Sibling == nullptr)
	{
		return;
	}
	SiblingToRemove.Reset();

	Sibling->RemoveFromParentNative();
}

UEntityMassConstSharedStripTestProcessor::UEntityMassConstSharedStripTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassConstSharedStripTestProcessor::SetObservedFragmentType(const UScriptStruct& FragmentType)
{
	ObservedTypes.Reset();
	ObservedTypes.Add(&FragmentType);
}

void UEntityMassConstSharedStripTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassConstSharedStripTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	verse::entity* Sibling = SiblingToStrip.Get();
	if (Sibling == nullptr)
	{
		return;
	}
	SiblingToStrip.Reset();

	UE::SceneGraphAPI::Mass::RemoveConstFragmentToShare(Sibling, FMassPhysicsCollisionSettingsFragment::StaticStruct());
}

UEntityMassCreationCountingTestProcessor::UEntityMassCreationCountingTestProcessor()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllNetModes);

	// Test-only observer: never register through the global registry, the tests register an instance explicitly.
	bAutoRegisterWithObserverRegistry = false;
}

void UEntityMassCreationCountingTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassCreationCountingTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	++ExecutionCount;
	Query.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
	{
		ObservedEntityCount += ChunkContext.GetEntities().Num();
	});
}

UEntityMassEndOfFrameRecordingTestProcessor::UEntityMassEndOfFrameRecordingTestProcessor()
{
	bAutoRegisterWithProcessingPhases = false;
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void UEntityMassEndOfFrameRecordingTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	++ExecutionCount;
	LastDeltaTime = Context.GetDeltaTimeSeconds();
}

UEntityMassEndOfFrameQueryTestProcessor::UEntityMassEndOfFrameQueryTestProcessor()
	: Query(*this)
{
	bAutoRegisterWithProcessingPhases = false;
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	QueryBasedPruning = EMassQueryBasedPruning::Never;
}

void UEntityMassEndOfFrameQueryTestProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FEntityMassEndOfFrameTestFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMassEndOfFrameQueryTestProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	++ExecutionCount;
}
