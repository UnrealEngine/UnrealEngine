// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StackableComponent.h"

#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "SimulationEntity.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseEvent.h"
#include "VerseVM/VVMNames.h"


#include "SceneGraph.change_max_stack_size_result.gen.ipp"
#include "SceneGraph.change_stack_size_result.gen.ipp"
#include "SceneGraph.stackable_component.gen.ipp"
#include "SceneGraph.basic_stackable_component.gen.ipp"

namespace verse
{

STACKABLE_COMPONENT_IMPL();
BASIC_STACKABLE_COMPONENT_IMPL();

TDelegate<TOptional<bool>(TNonNullPtr<const stackable_component>, TNonNullPtr<const stackable_component>)> stackable_component::IsStackingAllowedCallback;
TDelegate<void(TNonNullPtr<stackable_component>)> stackable_component::OnConsumedByMergeCallback;
TDelegate<void(TNonNullPtr<stackable_component>)> stackable_component::OnFieldsChangedCallback;
TDelegate<void(TNonNullPtr<stackable_component>, const bool)> stackable_component::OnInitializationChangedCallback;

namespace FStackableComponentHelpers
{
	static bool bBaseClassChecksCompleted = false;

	void ResetBaseClassCheck()
	{
		bBaseClassChecksCompleted = false;
	}

	bool WasBaseClassChecked()
	{
		return bBaseClassChecksCompleted;
	}

	void MarkBaseClassChecked()
	{
		bBaseClassChecksCompleted = true;
	}
}

void stackable_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	OnInitializationChangedCallback.ExecuteIfBound(this, true /* bIsInitializing */);

	// Catch the case where the component has been created with bad data (i.e. StackSize > MaxStackSize).
	if (MaxStackSize.Get().IsSet() && (StackSize.Get() > MaxStackSize.Get().GetValue()))
	{
		UE_LOGF(LogEntity, Verbose, "[stackable_component] Capping invalid StackSize %lld to MaxStackSize %lld.", StackSize.Get(), MaxStackSize.Get().GetValue());
		SetStackSize(MaxStackSize.Get().GetValue());
	}

	PrevStackSize = StackSize.Get();
	PrevMaxStackSize = MaxStackSize.Get();
}

void stackable_component::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	OnInitializationChangedCallback.ExecuteIfBound(this, false /* bIsInitializing */);
}

int64 stackable_component::GetStackSizeNative() const
{
	return StackSize.Get();
}

TOptional<int64> stackable_component::GetMaxStackSizeNative() const
{
	return MaxStackSize.Get();
}

void stackable_component::SetStackSize(int64 NewStackSize)
{
	constexpr bool bCheckMaxStackSize = true;
	SetStackSizeNative(NewStackSize, bCheckMaxStackSize);
}

void stackable_component::SetStackSizeNative(const int64 NewStackSize, const bool bCheckMaxStackSize)
{
	// Note: should setting the stack size to 0 directly from Verse effectively be a deletion (but be careful around native items)?
	if (NewStackSize < 0 || (bCheckMaxStackSize && MaxStackSize.Get().IsSet() && NewStackSize > MaxStackSize.Get().GetValue()))
	{
		return;
	}

	// Only change if required to avoid needlessly dirtying the package for prefabs.
	if (NewStackSize != StackSize.Get())
	{
#if WITH_EDITOR
		V_DEFINE_EDIT_PROPERTY(this, StackSize);
		V_DEFINE_EDIT_PROPERTY(this, HasChangedFields);
		entity* OwnerEntity = GetEntity() ? GetEntity() : Cast<entity>(GetOuter());
		const bool bIsCDO = OwnerEntity ? OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject) : false;
		if (!bIsCDO && OwnerEntity && !IsInGameWorld(OwnerEntity))
		{
			V_CALL_PRE_EDIT_CHANGE(OwnerEntity, this, StackSize);
			V_CALL_PRE_EDIT_CHANGE(OwnerEntity, this, HasChangedFields);
		}
#endif //WITH_EDITOR
		StackSize.Set(NewStackSize, this);
		HasChangedFields.Set(true, this);
#if WITH_EDITOR
		if (!bIsCDO && OwnerEntity && !IsInGameWorld(OwnerEntity))
		{
			V_CALL_POST_EDIT_CHANGE(OwnerEntity, this, StackSize);
			V_CALL_POST_EDIT_CHANGE(OwnerEntity, this, HasChangedFields);
		}
#endif //WITH_EDITOR
		OnFieldsChangedCallback.ExecuteIfBound(this);
		OnStackSizeChanged();
	}
}

void stackable_component::SetMaxStackSize(TOptional<int64> const& NewMaxStackSize, TOptional<bool> const& ClampStackSize)
{
	SetMaxStackSizeNative(NewMaxStackSize, ClampStackSize.Get(false));
}

void stackable_component::SetMaxStackSizeNative(TOptional<int64> NewMaxStackSize, const bool bClampStackSize)
{
	if (NewMaxStackSize.IsSet() && NewMaxStackSize.GetValue() < 0)
	{
		return;
	}

	// Only change if required to avoid needlessly dirtying the package for prefabs.
	if (NewMaxStackSize != MaxStackSize.Get())
	{
#if WITH_EDITOR
		V_DEFINE_EDIT_PROPERTY(this, MaxStackSize);
		V_DEFINE_EDIT_PROPERTY(this, HasChangedFields);
		entity* OwnerEntity = GetEntity() ? GetEntity() : Cast<entity>(GetOuter());
		const bool bIsCDO = OwnerEntity ? OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject) : false;
		if (!bIsCDO && OwnerEntity && !IsInGameWorld(OwnerEntity))
		{
			V_CALL_PRE_EDIT_CHANGE(OwnerEntity, this, MaxStackSize);
			V_CALL_PRE_EDIT_CHANGE(OwnerEntity, this, HasChangedFields);
		}
#endif //WITH_EDITOR
		MaxStackSize.Set(NewMaxStackSize, this);
		HasChangedFields.Set(true, this);
#if WITH_EDITOR
		if (!bIsCDO && OwnerEntity && !IsInGameWorld(OwnerEntity))
		{
			V_CALL_POST_EDIT_CHANGE(OwnerEntity, this, MaxStackSize);
			V_CALL_POST_EDIT_CHANGE(OwnerEntity, this, HasChangedFields);
		}
#endif //WITH_EDITOR
		OnFieldsChangedCallback.ExecuteIfBound(this);
		OnMaxStackSizeChanged();
	}

	if (bClampStackSize && MaxStackSize.Get().IsSet())
	{
		if (MaxStackSize.Get().GetValue() < StackSize.Get())
		{
			SetStackSize(MaxStackSize.Get().GetValue());
		}
	}
}

bool stackable_component::IsInGameWorld(const verse::entity* Owner) const
{
#if WITH_EDITOR
	// TODO: could potentially re-use Component::GetWorldOrOuterWorldInternal here.
	UWorld* World = nullptr;
	const entity* EntityItr = Owner;
	while (!World && EntityItr)
	{
		// If the entity has been added to a scene already, the world will be valid
		// Otherwise try to see if it is already outer to a world.
		World = EntityItr->GetWorld() ? EntityItr->GetWorld() : EntityItr->UObject::GetWorld();

		// Search on the parent if any as it might be different from the outer
		// This can happen for spawned entities
		if (const entity* Parent = EntityItr->GetParentNative())
		{
			EntityItr = Parent;
		}
		else
		{
			EntityItr = nullptr;
		}
	}

	const bool bIsInGameWorld = World && World->IsGameWorld();
	return bIsInGameWorld;
#else
	return true;
#endif // WITH_EDITOR
}

// Return value: <bAllowMerge> (if set). An unset value means 'no opinion' i.e. use the other checks.
TOptional<bool> stackable_component::CanMergeIntoInternal(TNonNullPtr<verse::entity> TargetEntity) const
{
	FStackableComponentHelpers::MarkBaseClassChecked();

	// Allow native code to override the merge
	verse::stackable_component* TargetStackableComponent = TargetEntity->GetComponentByType<verse::stackable_component>();
	if (TargetStackableComponent && IsStackingAllowedCallback.IsBound())
	{
		return IsStackingAllowedCallback.Execute(this, TargetStackableComponent);
	}

	return TOptional<bool>();
}

// Returns the amount merged in. This function is only called internally, and we guarantee TargetAmount has been approved.
TOptional<int64> stackable_component::MergeIntoInternal(TNonNullPtr<verse::entity> TargetItem, int64 TargetAmount)
{
	verse::stackable_component* TargetStackableComponent = TargetItem->GetComponentByType<verse::stackable_component>();
	if (!TargetStackableComponent)
	{
		return TOptional<int64>();
	}

	// Check the CanMergeInto function (both directions)
	// We check if the method call into the base class (CanMergeInto) as it contains important logic such as the merge rule checks.
	{
		FStackableComponentHelpers::ResetBaseClassCheck();

		{
			// #jira SOL-9701: should `<native`> + `<decides>` methods have an `FDecidesContext` parameter? If so we wouldn't need this `Transact`.
			TOptional<EVerseTrue> ReturnValue = FDecidesContext::Transact([&](FDecidesContext Context)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()));
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, TargetItem);
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
			if (!ReturnValue.IsSet())
			{
				return TOptional<int64>();
			}
		}

		if (!FStackableComponentHelpers::WasBaseClassChecked())
		{
			UE_LOGF(LogEntity, Warning, "stackable_component subclass %ls: please call (super:)CanMergeInto in overridden method.", *GetNameSafe(this));
			
			// #jira SOL-9701: should `<native`> + `<decides>` methods have an `FDecidesContext` parameter? If so we wouldn't need this `Transact`.
			TOptional<EVerseTrue> ReturnValue = FDecidesContext::Transact([&](FDecidesContext Context)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()));
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = stackable_component::CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, TargetItem);
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
			if (!ReturnValue.IsSet())
			{
				return TOptional<int64>();
			}
		}
	}

	{
		FStackableComponentHelpers::ResetBaseClassCheck();

		{
			// #jira SOL-9701: should `<native`> + `<decides>` methods have an `FDecidesContext` parameter? If so we wouldn't need this `Transact`.
			TOptional<EVerseTrue> ReturnValue = FDecidesContext::Transact([&](FDecidesContext Context)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()));
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = TargetStackableComponent->CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, GetEntity());
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
			if (!ReturnValue.IsSet())
			{
				return TOptional<int64>();
			}
		}

		if (!FStackableComponentHelpers::WasBaseClassChecked())
		{
			UE_LOGF(LogEntity, Warning, "stackable_component subclass %ls: please call (super:)CanMergeInto in overridden method.", *GetNameSafe(TargetStackableComponent));

			// #jira SOL-9701: should `<native`> + `<decides>` methods have an `FDecidesContext` parameter? If so we wouldn't need this `Transact`.
			TOptional<EVerseTrue> ReturnValue = FDecidesContext::Transact([&](FDecidesContext Context)
				{
					UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()));
					TIfNoRuntimeError<TOptional<EVerseTrue>> Result = TargetStackableComponent->stackable_component::CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, GetEntity());
					return Result ? *Result : TOptional<EVerseTrue>{};
				});
			if (!ReturnValue.IsSet())
			{
				return TOptional<int64>();
			}
		}
	}

	// At this point, we need to trust TargetAmount. If this function is called directly from Verse, TargetAmount will have been capped to the appropriate values.
	// If we are using legacy native items this value may be larger than fit in one slot.
	const int64 TargetStackSize = TargetStackableComponent->GetStackSizeNative();
	const int64 TargetMaxStackSize = TargetStackableComponent->GetMaxStackSizeNative().Get(MAX_int64);
	ensure(TargetMaxStackSize >= 0);

	// Make sure we're not adding more than we have space for
	const int64 AmountToAdd = FMath::Min(TargetMaxStackSize - TargetStackSize, TargetAmount);
	if (AmountToAdd <= 0)
	{
		// The target is full.
		return TOptional<int64>();
	}

	TargetStackableComponent->SetStackSize(TargetStackSize + AmountToAdd);

	const int64 NewStackSize = StackSize.Get() - AmountToAdd;
	SetStackSize(NewStackSize);

	// If this stack has been entirely consumed, send notifications and then remove from parent (the closest we have to a deletion).
	if (NewStackSize == 0)
	{
		OnConsumedByMergeCallback.ExecuteIfBound(this);
		GetEntity()->RemoveFromParent();
	}

	return TOptional<int64>{AmountToAdd};
}

bool stackable_component::CanEntitiesMerge(TNonNullPtr<verse::entity> SourceEntity, TNonNullPtr<verse::entity> TargetEntity)
{
	verse::stackable_component* SourceStackable = SourceEntity->GetComponentByType<verse::stackable_component>();
	verse::stackable_component* TargetStackable = TargetEntity->GetComponentByType<verse::stackable_component>();
	if (!SourceStackable || !TargetStackable)
	{
		return false;
	}

	const TOptional<EVerseTrue> ForwardCheck = FDecidesContext::Transact([&](FDecidesContext Context)
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(SourceEntity));
			TIfNoRuntimeError<TOptional<EVerseTrue>> Result = SourceStackable->CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, TargetEntity);
			return Result ? *Result : TOptional<EVerseTrue>{};
		});
	if (!ForwardCheck.IsSet())
	{
		return false;
	}

	const TOptional<EVerseTrue> ReverseCheck = FDecidesContext::Transact([&](FDecidesContext Context)
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(TargetEntity));
			TIfNoRuntimeError<TOptional<EVerseTrue>> Result = TargetStackable->CanMergeInto(verse::FExecutionContext::GetActiveContext(), Context, SourceEntity);
			return Result ? *Result : TOptional<EVerseTrue>{};
		});
	return ReverseCheck.IsSet();
}

TOptional<int64> stackable_component::MergeEntities(TNonNullPtr<verse::entity> SourceEntity, TNonNullPtr<verse::entity> TargetEntity, int64 TargetAmount)
{
	verse::stackable_component* SourceStackable = SourceEntity->GetComponentByType<verse::stackable_component>();
	if (!SourceStackable)
	{
		return TOptional<int64>();
	}

	const int64 SourceStackBefore = SourceStackable->GetStackSizeNative();
	const TOptional<EVerseTrue> Result = FDecidesContext::Transact([&](FDecidesContext Context)
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(SourceEntity));
			TIfNoRuntimeError<TOptional<EVerseTrue>> MergeResult = SourceStackable->MergeInto(
				verse::FExecutionContext::GetActiveContext(),
				Context,
				TargetEntity,
				TOptional<TOptional<int64>>(TOptional<int64>(TargetAmount)));
			return MergeResult ? *MergeResult : TOptional<EVerseTrue>{};
		});

	if (!Result.IsSet())
	{
		return TOptional<int64>();
	}

	return TOptional<int64>(SourceStackBefore - SourceStackable->GetStackSizeNative());
}

TOptional<TNonNullPtr<entity>> stackable_component::Split(const int64 Amount)
{
	TOptional<TNonNullPtr<entity>> ReturnValue = FDecidesContext::Transact([&](FDecidesContext Context)
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(GetEntity()));
			TIfNoRuntimeError<TOptional<TNonNullPtr<entity>>> Result = Split(verse::FExecutionContext::GetActiveContext(), Context, Amount);
			return Result ? *Result : TOptional<TNonNullPtr<entity>>{};
		});
	if (!ReturnValue.IsSet())
	{
		return TOptional<TNonNullPtr<entity>>();
	}
	return ReturnValue.GetValue();
}

void stackable_component::OnRep_StackSize()
{
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void stackable_component::OnRep_MaxStackSize()
{
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void stackable_component::OnStackSizeChanged()
{
	if (PrevStackSize != StackSize.Get())
	{
		entity* OwnerEntity = GetEntity() ? GetEntity() : Cast<entity>(GetOuter());
		const bool bIsCDO = OwnerEntity ? OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject) : false;
		if (OwnerEntity && !bIsCDO && IsInGameWorld(OwnerEntity))
		{
			if (verse::subscribable_event_intrnl* Event = Cast<verse::subscribable_event_intrnl>(ChangeStackSizeEvent.Get().GetObject().Get()))
			{
				verse::change_stack_size_result* Change = NewObject<verse::change_stack_size_result>(this, NAME_None, RF_Transactional | RF_Public);
				Change->StackableComponent.Init(TNonNullPtr<stackable_component>(this), Change);
				Change->PreviousStackSize.Init(PrevStackSize, Change);
				Change->CurrentStackSize.Init(StackSize.Get(), Change);
				Event->Signal(FVerseValue(TNonNullPtr<verse::change_stack_size_result>(Change)));
			}
			ensure(!OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject));
		}

		PrevStackSize = StackSize.Get();
	}
}

void stackable_component::OnMaxStackSizeChanged()
{
	if (PrevMaxStackSize != MaxStackSize.Get())
	{
		entity* OwnerEntity = GetEntity() ? GetEntity() : Cast<entity>(GetOuter());
		const bool bIsCDO = OwnerEntity ? OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject) : false;
		if (OwnerEntity && !bIsCDO && IsInGameWorld(OwnerEntity))
		{
			if (verse::subscribable_event_intrnl* Event = Cast<verse::subscribable_event_intrnl>(ChangeMaxStackSizeEvent.Get().GetObject().Get()))
			{
				verse::change_max_stack_size_result* Change = NewObject<verse::change_max_stack_size_result>(this, NAME_None, RF_Transactional | RF_Public);
				Change->StackableComponent.Init(TNonNullPtr<stackable_component>(this), Change);
				Change->PreviousMaxStackSize.Init(PrevMaxStackSize, Change);
				Change->CurrentMaxStackSize.Init(MaxStackSize.Get(), Change);
				Event->Signal(FVerseValue(TNonNullPtr<verse::change_max_stack_size_result>(Change)));
			}
			ensure(!OwnerEntity->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject));
		}

		PrevMaxStackSize = MaxStackSize.Get();
	}
}

} // verse
