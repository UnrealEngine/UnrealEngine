// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditLocks.h"

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "CoreGlobals.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "UObject/Object.h"

namespace UE::RuntimeEdit
{
	namespace Private
	{
		static TArray<ILockSource*>& GetLockSources()
		{
			static TArray<ILockSource*> LockSources;
			return LockSources;
		}

		static TArray<const FParentResolverRegistration*>& GetParentResolvers()
		{
			static TArray<const FParentResolverRegistration*> ParentResolvers;
			return ParentResolvers;
		}

		static FLockHolder FindOtherHolder(UWorld& World, const UObject& Object, const FLockHolder& Except)
		{
			for (const ILockSource* Source : GetLockSources())
			{
				FLockHolder Found = Source->FindHolder(World, Object);
				if (Found.IsSet() && !(Found == Except))
				{
					return Found;
				}
			}
			return FLockHolder();
		}
	}

	FLockHolder FLockHolder::MakePlayer(const APlayerState& PlayerState)
	{
		FLockHolder Holder;
		Holder.Kind = ELockHolderKind::Player;
		Holder.Player = &PlayerState;
		return Holder;
	}

	FLockHolder FLockHolder::MakeEditor(FString InEditorId)
	{
		FLockHolder Holder;
		Holder.Kind = ELockHolderKind::Editor;
		Holder.EditorId = MoveTemp(InEditorId);
		return Holder;
	}

	FLockHolder FLockHolder::MakeBatch(const FGuid& InBatchId)
	{
		FLockHolder Holder;
		Holder.Kind = ELockHolderKind::Batch;
		Holder.BatchId = InBatchId;
		return Holder;
	}

	FLockHolder FLockHolder::ForRequester(const FRuntimeEditRequester& Requester)
	{
		if (const APlayerController* PlayerController = Requester.PlayerController.Get())
		{
			const APlayerState* PlayerState = PlayerController->PlayerState.Get();
			return PlayerState ? MakePlayer(*PlayerState) : FLockHolder();
		}

		if (Requester.Origin == ERuntimeEditOrigin::EditorConnection && !Requester.AccountableId.IsEmpty())
		{
			return MakeEditor(Requester.AccountableId);
		}
		return FLockHolder();
	}

	bool operator==(const FLockHolder& Lhs, const FLockHolder& Rhs)
	{
		if (Lhs.Kind != Rhs.Kind)
		{
			return false;
		}

		switch (Lhs.Kind)
		{
			case ELockHolderKind::None:
				return true;
			case ELockHolderKind::Player:
				return Lhs.Player.HasSameIndexAndSerialNumber(Rhs.Player);
			case ELockHolderKind::Editor:
				return Lhs.EditorId.Equals(Rhs.EditorId, ESearchCase::CaseSensitive);
			case ELockHolderKind::Batch:
				return Lhs.BatchId == Rhs.BatchId;
		}
		return false;
	}

	FLockSourceRegistration::FLockSourceRegistration(ILockSource& InSource)
		: Source(InSource)
	{
		check(IsInGameThread());
		Private::GetLockSources().Add(&Source);
	}

	FLockSourceRegistration::~FLockSourceRegistration()
	{
		check(IsInGameThread());
		Private::GetLockSources().RemoveSingle(&Source);
	}

	FParentResolverRegistration::FParentResolverRegistration(FParentResolver InResolver)
		: Resolver(MoveTemp(InResolver))
	{
		check(IsInGameThread());
		Private::GetParentResolvers().Add(this);
	}

	FParentResolverRegistration::~FParentResolverRegistration()
	{
		check(IsInGameThread());
		Private::GetParentResolvers().RemoveSingle(this);
	}

	const UObject* FindEditParent(const UObject& Object)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Edit parents are found on the game thread only.")))
		{
			return nullptr;
		}

		for (const FParentResolverRegistration* Registration : Private::GetParentResolvers())
		{
			if (const TOptional<const UObject*> Parent = Registration->Resolver(Object))
			{
				return *Parent;
			}
		}

		if (const AActor* Actor = Cast<AActor>(&Object))
		{
			return Actor->GetAttachParentActor();
		}
		return Object.GetTypedOuter<AActor>();
	}

	FLockQuery::FLockQuery(UWorld& InWorld, const FLockHolder& InHolder)
		: World(InWorld)
		, Holder(InHolder)
	{
		check(IsInGameThread());

		for (const ILockSource* Source : Private::GetLockSources())
		{
			Source->ForEachLock(World, [this](const UObject& Object, const FLockHolder& LockHolder)
			{
				if (!LockHolder.IsSet() || LockHolder == Holder)
				{
					return;
				}

				for (const UObject* Parent = FindEditParent(Object); Parent; Parent = FindEditParent(*Parent))
				{
					const FObjectKey ParentKey(Parent);
					if (HolderBelow.Contains(ParentKey))
					{
						break;
					}

					HolderBelow.Add(ParentKey, LockHolder);
				}
			});
		}
	}

	FLockHolder FLockQuery::FindHolderOnOrAbove(const UObject& Object) const
	{
		TArray<FObjectKey, TInlineAllocator<32>> Walked;
		FLockHolder Found;
		for (const UObject* Current = &Object; Current; Current = FindEditParent(*Current))
		{
			const FObjectKey CurrentKey(Current);
			if (const FLockHolder* Known = HolderOnOrAbove.Find(CurrentKey))
			{
				Found = *Known;
				break;
			}

			HolderOnOrAbove.Add(CurrentKey);
			Walked.Add(CurrentKey);
			Found = Private::FindOtherHolder(World, *Current, Holder);
			if (Found.IsSet())
			{
				break;
			}
		}

		for (const FObjectKey& WalkedKey : Walked)
		{
			HolderOnOrAbove.FindChecked(WalkedKey) = Found;
		}
		return Found;
	}

	FLockHolder FLockQuery::FindBlocker(const UObject& Subject, EEditEffect Effect) const
	{
		if (FLockHolder OnOrAbove = FindHolderOnOrAbove(Subject); OnOrAbove.IsSet())
		{
			return OnOrAbove;
		}

		if (Effect != EEditEffect::Create)
		{
			if (const FLockHolder* Below = HolderBelow.Find(FObjectKey(&Subject)))
			{
				return *Below;
			}
		}
		return FLockHolder();
	}

	FLockHolder FindLockBlocker(UWorld& World, const UObject& Subject, const FLockHolder& Holder, EEditEffect Effect)
	{
		return FLockQuery(World, Holder).FindBlocker(Subject, Effect);
	}
}
