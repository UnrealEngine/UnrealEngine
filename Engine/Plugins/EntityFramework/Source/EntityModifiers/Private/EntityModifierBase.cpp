// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityModifierBase.h"

#include "EntityModifiersModule.h"
#include "Verse.modifier.gen.h"
#include "EntityModifiersUtils.h"
#include "ExecutionEngine.h"
#include "IEntityModifierImplInterface.h"
#include "Mass/ExecutionContext.h"
#include "SimulationEntity.h"
#include "VerseModifierStack.h"
#include "Mass/MassUtils.h"
#include "Net/Core/PushModel/PushModel.h"
#include "UObject/UObjectIterator.h"
#include "Verse.Verse.gen.h"
#include "Mass/EntityModifierRelevancyFragment.h"

void UEntityModifierBase::OnRep_Entity()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::OnRep_Entity: Entity replicated.", *verse::Modifiers::NetModeToString(this));

	if (ensure(Entity))
	{
		UWorld* World = Entity->GetWorld();
		if (World)
		{
			BindToWorld(World);

			// Create the modifier's resources on the replicated client
			LazyCreate();
		}
	}
}

void UEntityModifierBase::BeginDestroy()
{
	if (!IsTemplate())
	{
		UnbindFromEntity();

		if (bIsLazyCreated)
		{
			OnDestroyModifier();
			bIsLazyCreated = false;
		}
	}

	Super::BeginDestroy();
}

void UEntityModifierBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
}

bool UEntityModifierBase::IsNameStableForNetworking() const
{
	if (IsTemplate())
	{
		return true;
	}

	const bool bIsStable = Super::IsNameStableForNetworking();

	// We can only be considered stable if our entire outer chain is also stable.
	// Since this object can be referenced externally any stable object part of a dynamic prefab must also be considered dynamic.
	if (bIsStable && GetOuter() && !GetOuter()->IsFullNameStableForNetworking())
	{
		// Force the stable object to be dynamic, this will cause the replicated object to have a different Outer on the client side.
		return false;
	}

	return bIsStable;
}

void UEntityModifierBase::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const
{
	NetAdapter.FillRootObjectReplicationParams(Context, OutParams);
}

UWorld* UEntityModifierBase::GetWorld() const
{
	return WeakWorld.Get();
}

bool UEntityModifierBase::LazyCreate()
{
	if (!bIsLazyCreated && !bIsLazyCreating)
	{
		BindToEntity();

		if (GetWorld() != nullptr && GetWorld()->bIsWorldInitialized && !verse::FExecutionContext::IsExecutionBlocked())
		{
			FGuardValue_Bitfield(bIsLazyCreating, true);
			bIsLazyCreated = TryCreateModifier();
		}
	}
	
	return bIsLazyCreated;
}

void UEntityModifierBase::RecordRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InSource)
{
	LazyCreate();

	if (FEntityModifierRelevancyFragment* RelevancyFragment = GetMassFragment<FEntityModifierRelevancyFragment>())
	{
		RelevancyFragment->RecordRelevancy(InSource);
	}
}

void UEntityModifierBase::ClearRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InSource)
{
	if (FEntityModifierRelevancyFragment* RelevancyFragment = GetMassFragment<FEntityModifierRelevancyFragment>())
	{
		RelevancyFragment->ClearRelevancy(InSource);
	}
}

bool UEntityModifierBase::IsRelevant() const
{
	if (FEntityModifierRelevancyFragment* RelevancyFragment = GetMassFragment<FEntityModifierRelevancyFragment>())
	{
		return RelevancyFragment->IsRelevant();
	}
	return false;
}

void UEntityModifierBase::BindToWorld(TNotNull<UWorld*> InWorld)
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToWorld.", *verse::Modifiers::NetModeToString(this));

	// Skip binding to worlds if we are already bound
	if (!WeakWorld.IsExplicitlyNull())
	{
		if (WeakWorld.Get() != InWorld)
		{
			// If we cross worlds (can happen e.g. in live edit -> play scenarios), we have to unbind first
			UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToWorld: Switching worlds", *verse::Modifiers::NetModeToString(this));
			UnbindFromWorld();
		}
		else
		{
			// Early-out, dont rebind to the same world twice
			return;
		}
	}

	WeakWorld = InWorld;
}

void UEntityModifierBase::UnbindFromWorld()
{
	WeakWorld = nullptr;
}

void UEntityModifierBase::HandleNativeConstructInternal()
{
	// On servers and in editor, we will have a world-embedded instantiation outer (usually the simulation entity)
	// On clients, we need our entity replicated to us
	if (UObject* Object = verse::GetInstantiationOuter())
	{
		if (UWorld* OuterWorld = Object->GetWorld())
		{
			if (OuterWorld && (OuterWorld->IsNetMode(NM_DedicatedServer) || OuterWorld->IsNetMode(NM_Standalone)))
			{
				Entity = Object;
			}
		}
	}

	LazyCreate();
}

void UEntityModifierBase::BindToEntity()
{
	UE_LOGF(LogEntityModifiers, Verbose, "%ls: UEntityModifierBase::BindToEntity.", *verse::Modifiers::NetModeToString(this));

	auto BindToEntityWorld = [this]()
	{
		if (Entity != nullptr)
		{
			// Attempt to bind to the entities world
			if (UWorld* EntityWorld = Entity->GetWorld())
			{
				BindToWorld(EntityWorld);
			}
			// In certain cases (e.g. entity not added to simulation yet, editor worlds etc.) the entity world will be null.
			// In those cases we fall back to the outer UWorld, if any.
			else if (UWorld* OuterWorld = Entity->GetTypedOuter<UWorld>())
			{
				BindToWorld(OuterWorld);
			}
		}
	};

	if (Entity != nullptr)
	{
		BindToEntityWorld();
		return;
	}

	// We may be embedded in a stack that is being serialized/duplicated as part of an entity/prefab. If so, we will have an outer world
	if (verse::entity* OuterEntity = GetTypedOuter<verse::entity>())
	{
		Entity = OuterEntity;
		BindToEntityWorld();
	}
}

void UEntityModifierBase::UnbindFromEntity()
{
	Entity = nullptr;

	UnbindFromWorld();
}

bool UEntityModifierBase::IsInNetworkedWorld() const
{
	UWorld* World = GetWorld();
	return World && World->GetNetDriver();
}

const IEntityModifierImplInterface* UEntityModifierBase::GetModifierImpl(TObjectPtr<UStruct> InStructType) const
{
	if (CachedImpl == nullptr)
	{
		// The InStructType encodes the type t
		CachedImpl = Cast<UObject>(CacheModifierImpl(InStructType));
	}
	return Cast<IEntityModifierImplInterface>(CachedImpl);
}

const IEntityModifierImplInterface* UEntityModifierBase::CacheModifierImpl(TObjectPtr<UStruct> InStructType) const
{
	// The InStructType encodes the type t
	return Cast<IEntityModifierImplInterface>(EntityModifiers::GetModifierImpl(GetClass(), InStructType));
}