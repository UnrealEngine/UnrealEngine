// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityBuilder.h"

#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntityManager.h"
#include "VisualLogger/VisualLogger.h"


namespace UE::Mass
{
//-----------------------------------------------------------------------------
// FEntityBuilder
//-----------------------------------------------------------------------------
FEntityBuilder::FEntityBuilder(FMassEntityManager& InEntityManager)
	: EntityManager(InEntityManager.AsShared())
{	
}

FEntityBuilder::FEntityBuilder(const TSharedRef<FMassEntityManager>& InEntityManager)
	: EntityManager(InEntityManager)
{
	
}

FEntityBuilder::FEntityBuilder(const FEntityBuilder& Other)
	: EntityManager(Other.EntityManager)
{
	*this = Other;
}

FEntityBuilder& FEntityBuilder::operator=(const FEntityBuilder& Other)
{
	if (testableEnsureMsgf(Other.IsValid(), TEXT("Copying invalid entity builder instances is not supported")))
	{
		// if we already have an EntityHandle reserved we might want to keep it - why reserve a handle again
		// soon, the reserved handle doesn't have an archetype associated with it?
		// We do need to release the handle if we're dealing with a different entity manager (unexpected in practice, but possible [for now])
		if (EntityManager != Other.EntityManager)
		{
			ConditionallyReleaseEntityHandle();
			EntityManager = Other.EntityManager;
		}
		// we also reset the handle if this builder has already committed its entity - the entity needs to 
		// be forgotten by this builder, it's "out in the wild" now and should be safe from accidental destruction.
		else if (State == EState::Committed)
		{
			EntityHandle.Reset();
		}
			
		Composition = Other.Composition;
		Fragments = Other.Fragments;
		SharedFragments = Other.SharedFragments;
		ConstSharedFragments = Other.ConstSharedFragments;

		State = Composition.IsEmpty() ? EState::Empty : EState::ReadyToCommit;
	}

	return *this;
}

FEntityBuilder& FEntityBuilder::operator=(FEntityBuilder&& Other)
{
	if (testableEnsureMsgf(Other.IsValid(), TEXT("Copying invalid entity builder instances is not supported")))
	{
		// if we already have an EntityHandle reserved we might want to keep it - why reserve a handle again
		// soon, the reserved handle doesn't have an archetype associated with it?
		// We do need to release the handle if we're dealing with a different entity manager (unexpected in practice, but possible [for now])
		if (EntityManager != Other.EntityManager)
		{
			ConditionallyReleaseEntityHandle();
			EntityManager = MoveTemp(Other.EntityManager);
		}
		Fragments = MoveTemp(Other.Fragments);
		SharedFragments = MoveTemp(Other.SharedFragments);
		ConstSharedFragments = MoveTemp(Other.ConstSharedFragments);

		// the main point of the elaborated logic below is to avoid needlessly releasing reserved entities.
		if (HasReservedEntityHandle())
		{
			if (Other.HasReservedEntityHandle())
			{
				ConditionallyReleaseEntityHandle();
				EntityHandle = Other.EntityHandle;
			}
			State = (Other.State == EState::Committed)
				? EState::ReadyToCommit // we have a reserved entity at hand, we can Commit again
				: Other.State;
		}
		else
		{
			// we just take everything as is
			EntityHandle = Other.EntityHandle;
			State = Other.State;
		}

		Other.EntityHandle.Reset();
		Other.State = EState::Invalid;
	}

	return *this;
}

FEntityBuilder::~FEntityBuilder()
{
	ConditionallyReleaseEntityHandle();
}

FMassEntityHandle FEntityBuilder::Commit()
{
	// @todo consider locking every builder instance to a single thread to prevent concurent add/flush

	if (!testableEnsureMsgf(State != EState::Committed, TEXT("Trying to commit an already committed EntityBuilder. This request will be ignored.")))
	{
		return EntityHandle;
	}
	if (Composition.IsEmpty())
	{
		UE_VLOG_ALWAYS_UELOG(EntityManager->GetOwner(), LogMass, Warning, TEXT("%hs: Attempting to commit while no composition has been configured."), __FUNCTION__);
		UE_CVLOG_ALWAYS_UELOG(EntityHandle.IsValid(), EntityManager->GetOwner(), LogMass, Error, TEXT("Failing to commit while the entity handle has already been reserved."));
		return FMassEntityHandle();
	}

	CacheEntityHandle();
	CacheSharedFragmentValue();
	CacheArchetypeHandle();

	if (EntityManager->IsProcessing())
	{
		// we need to issue commands in this case
		EntityManager->Defer().PushCommand<FMassDeferredCreateCommand>(
					[ReservedEntityHandle = EntityHandle, SharedFragmentValues = CachedSharedFragmentValues, ArchetypeHandle = CachedArchetypeHandle, FragmentsCopy = Fragments](FMassEntityManager& Manager)
					{
						Manager.BuildEntity(ReservedEntityHandle, ArchetypeHandle, SharedFragmentValues);
						Manager.SetEntityFragmentValues(ReservedEntityHandle, FragmentsCopy);
					});
	}
	else
	{
		// directly create the entity
		TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->GetOrMakeCreationContext();

		EntityManager->BuildEntity(EntityHandle, CachedArchetypeHandle, CachedSharedFragmentValues);
		EntityManager->SetEntityFragmentValues(EntityHandle, Fragments);
	}

	State = EState::Committed;

	return EntityHandle;
}

FMassEntityHandle FEntityBuilder::CommitAndReprepare()
{
	FMassEntityHandle CreatedEntity = Commit();
	Reprepare();
	return CreatedEntity;
}

void FEntityBuilder::Reprepare()
{
	if (ensureMsgf(State == EState::Committed, TEXT("Expected to be called only on Committed builders")))
	{
		EntityHandle.Reset();
		State = EState::ReadyToCommit;
	}
}

void FEntityBuilder::Reset()
{
	ConditionallyReleaseEntityHandle();

	State = EState::Empty;

	Composition.Reset();
	Fragments.Reset();
	SharedFragments.Reset();
	ConstSharedFragments.Reset();
}

FMassEntityHandle FEntityBuilder::GetEntityHandle() const
{
	CacheEntityHandle();
	return EntityHandle;
}

void FEntityBuilder::ConditionallyReleaseEntityHandle()
{
	if ((EntityHandle.IsValid() == true) && (State != EState::Committed))
	{
		EntityManager->ReleaseReservedEntity(EntityHandle);
	}

	EntityHandle.Reset();
}

void FEntityBuilder::CacheEntityHandle() const
{
	if (EntityHandle.IsValid() == false)
	{
		checkf(State != EState::Committed, TEXT("Reserving an entity while the builder has already committed. This should not happen. Indicates an error during builder copying from another instance."))
		EntityHandle = EntityManager->ReserveEntity();
	}
}

void FEntityBuilder::CacheArchetypeHandle()
{
	if (CachedArchetypeHandle.IsValid() == false)
	{
		CachedArchetypeHandle = EntityManager->CreateArchetype(Composition);
	}
}

FMassArchetypeHandle FEntityBuilder::GetArchetypeHandle()
{
	CacheArchetypeHandle();
	return CachedArchetypeHandle;
}

void FEntityBuilder::CacheSharedFragmentValue()
{
	if (CachedSharedFragmentValues.IsEmpty())
	{
		for (FInstancedStruct& SharedFragmentInstance : SharedFragments)
		{
			check(SharedFragmentInstance.IsValid());
			const FSharedStruct& SharedStruct = EntityManager->GetOrCreateSharedFragment(*SharedFragmentInstance.GetScriptStruct(), SharedFragmentInstance.GetMemory());
			CachedSharedFragmentValues.AddSharedFragment(SharedStruct);
		}
		for (FInstancedStruct& ConstSharedFragmentInstance : ConstSharedFragments)
		{
			check(ConstSharedFragmentInstance.IsValid());
			const FSharedStruct& ConstSharedStruct = EntityManager->GetOrCreateSharedFragment(*ConstSharedFragmentInstance.GetScriptStruct(), ConstSharedFragmentInstance.GetMemory());
			CachedSharedFragmentValues.AddConstSharedFragment(ConstSharedStruct);
		}

		CachedSharedFragmentValues.Sort();
	}
}

} // namespace UE::Mass