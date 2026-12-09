// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bounded.h"
#include "Entity.h"
#include "Entity.gen.h"
#include "Utils/ContentScopeRepository.h"
#include "EntityVerseEngineSubsystem.h"
#include "SceneGraph.bounded.gen.ipp"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Bounded)

FBoundedBox FBoundedBox::FromFBox(const FBox& InBox)
{
	FBoundedBox BoundedBox;

	if (InBox.IsValid)
	{
		BoundedBox.BoxMin = VerseSpatialMath::FromFVector(InBox.Min);
		BoundedBox.BoxMax = VerseSpatialMath::FromFVector(InBox.Max);
		Swap(BoundedBox.BoxMin.Left, BoundedBox.BoxMax.Left);
	}

	BoundedBox.bValid = !!InBox.IsValid;

	return BoundedBox;
}

FBox FBoundedBox::ToFBox(const FBoundedBox& InBoundedBox)
{
	FBox Box;

	if (InBoundedBox.bValid)
	{
		Box.Min = VerseSpatialMath::ToFVector(InBoundedBox.BoxMin);
		Box.Max = VerseSpatialMath::ToFVector(InBoundedBox.BoxMax);
		Swap(Box.Min.Y, Box.Max.Y);
	}

	Box.IsValid = InBoundedBox.bValid ? 1 : 0;

	return Box;
}

namespace UE::SceneGraphAPI
{
	template <class FuncType>
	inline FBox GetSelfBounds(TNonNullPtr<const verse::entity> InEntity, FuncType Func)
	{
		// Set up the requirements for calling into Verse
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(const_cast<verse::entity*>(InEntity.Get())));
		const verse::FExecutionContext& ActiveContext = verse::FExecutionContext::GetActiveContext();

		FBox SelfBounds;
		FForEachEntityComponentHelper::ForEachComponent(InEntity, [&ActiveContext, &SelfBounds, &Func](TNotNull<const verse::component*> Component)
		{
			if (Component->GetClass()->ImplementsInterface(verse::bounded::StaticClass()))
			{
				const TInterfaceInstance<verse::bounded> Bounded(const_cast<verse::component*>(static_cast<const verse::component*>(Component)));
				{
					FBoundedBox ComponentBox;
					Func(ActiveContext, Bounded, ComponentBox);

					if (ComponentBox.bValid)
					{
						SelfBounds += FBoundedBox::ToFBox(ComponentBox);
					}
				}
			}

			return true;
		});

		return SelfBounds;
	}

	template <class FuncType>
	inline FBox GetBounds(TNonNullPtr<const verse::entity> InEntity, FuncType Func)
	{
		FBox Bounds;

		TArray<TNonNullPtr<const verse::entity>> Entities;
		Entities.Add(InEntity.Get());

		int32 EntityIndex = 0;
		while (Entities.IsValidIndex(EntityIndex))
		{
			const verse::entity* Entity = Entities[EntityIndex++];
			const FBox EntityBounds = Func(Entity);

			Bounds += EntityBounds;

			FForEachEntityHelper::ForEachEntity(Entity, [&Entities](const verse::entity* OwnedEntity)
			{
				Entities.Add(OwnedEntity);
				return true;
			});
		}

		return Bounds;
	}

	FBox GetSelfGlobalBounds(TNonNullPtr<const verse::entity> InEntity)
	{
		return GetSelfBounds(InEntity, [](const verse::FExecutionContext& ActiveContext, const TInterfaceInstance<verse::bounded>& Bounded, FBoundedBox& OutBoundedBox)
		{
			Bounded->GetBoundedGlobalBox(ActiveContext, OutBoundedBox);
		});
	}

	FBox GetSelfLocalBounds(TNonNullPtr<const verse::entity> InEntity)
	{
		return GetSelfBounds(InEntity, [](const verse::FExecutionContext& ActiveContext, const TInterfaceInstance<verse::bounded>& Bounded, FBoundedBox& OutBoundedBox)
		{
			Bounded->GetBoundedLocalBox(ActiveContext, OutBoundedBox);
		});
	}

	FBox GetGlobalBounds(TNonNullPtr<const verse::entity> InEntity)
	{
		return GetBounds(InEntity, [](TNonNullPtr<const verse::entity> Entity)
		{
			return GetSelfGlobalBounds(Entity);
		});
	}

	FBox GetLocalBounds(TNonNullPtr<const verse::entity> InEntity)
	{
		const FTransform RootGlobalTransform = GetGlobalFTransform(InEntity.Get());

		return GetBounds(InEntity, [InEntity, &RootGlobalTransform](TNonNullPtr<const verse::entity> Entity)
		{
			// Each local box is in its own entity's space: bring the owned entities' boxes into the root entity's space.
			// Relative global transforms rather than composed local ones, since a local transform can be relative to an origin instead of the parent.
			const FBox SelfLocalBounds = GetSelfLocalBounds(Entity);
			if (!SelfLocalBounds.IsValid || Entity.Get() == InEntity.Get())
			{
				return SelfLocalBounds;
			}

			return SelfLocalBounds.TransformBy(GetGlobalFTransform(Entity.Get()).GetRelativeTransform(RootGlobalTransform));
		});
	}

} // UE::SceneGraphAPI

namespace verse::SceneGraph
{
	void operator_U_2eGetSelfGlobalBounds_U(TNonNullPtr<entity> InEntity, FBoundedBox& InSelfBounds)
	{
		InSelfBounds = FBoundedBox::FromFBox(UE::SceneGraphAPI::GetSelfGlobalBounds(InEntity));
	}

	void operator_U_2eGetSelfLocalBounds_U(TNonNullPtr<entity> InEntity, FBoundedBox& InSelfBoundsLocal)
	{
		InSelfBoundsLocal = FBoundedBox::FromFBox(UE::SceneGraphAPI::GetSelfLocalBounds(InEntity));
	}

	void operator_U_2eGetGlobalBounds_U(TNonNullPtr<entity> InEntity, FBoundedBox& InBounds)
	{
		InBounds = FBoundedBox::FromFBox(UE::SceneGraphAPI::GetGlobalBounds(InEntity));
	}

	void operator_U_2eGetLocalBounds_U(TNonNullPtr<entity> InEntity, FBoundedBox& InBoundsLocal)
	{
		InBoundsLocal = FBoundedBox::FromFBox(UE::SceneGraphAPI::GetLocalBounds(InEntity));
	}

} // verse::SceneGraph
