// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityComparison.h"

#include "AnimParityAnimBPAdapter.h"
#include "AnimParityComponent.h"
#include "AnimParitySystemAdapter.h"
#include "AnimParityUAFAdapter.h"
#include "Animation/AnimInstance.h"
#include "GameFramework/Actor.h"

namespace UE::AnimParity
{

namespace
{
	// Builds the adapter for a choice, or returns null for Detect and for a choice missing its class or system.
	UAnimParitySystemAdapter* MakeAdapter(UObject* InOuter, const FSystemChoice& InChoice)
	{
		switch (InChoice.Kind)
		{
		case ESystemKind::AnimBlueprint:
			if (InChoice.AnimClass)
			{
				UAnimParityAnimBPAdapter* const Adapter = NewObject<UAnimParityAnimBPAdapter>(InOuter);
				Adapter->AnimClass = InChoice.AnimClass;
				return Adapter;
			}
			return nullptr;

		case ESystemKind::UAFOwnerComponents:
			return NewObject<UAnimParityUAFAdapter>(InOuter);

		case ESystemKind::UAFSystem:
			if (InChoice.UAFSystem)
			{
				UAnimParityUAFAdapter* const Adapter = NewObject<UAnimParityUAFAdapter>(InOuter);
				Adapter->bUseOwnerComponents = false;
				Adapter->System = InChoice.UAFSystem;
				return Adapter;
			}
			return nullptr;

		case ESystemKind::Detect:
		default:
			return nullptr;
		}
	}
}

UAnimParityComponent* FindComparison(const AActor& InActor)
{
	UAnimParityComponent* const Component = InActor.FindComponentByClass<UAnimParityComponent>();
	return Component && (Component->IsComparing() || Component->IsStartPending()) ? Component : nullptr;
}

UAnimParityComponent* StartComparison(AActor& InActor, const FComparisonRequest& InRequest)
{
	if (FindComparison(InActor))
	{
		return nullptr;
	}
	if (UAnimParityComponent* const FailedComponent = InActor.FindComponentByClass<UAnimParityComponent>())
	{
		FailedComponent->DestroyComponent();
	}

	UAnimParityComponent* const Component = NewObject<UAnimParityComponent>(&InActor, NAME_None, RF_Transient);
	Component->Candidate = MakeAdapter(Component, InRequest.Candidate);
	if (Component->Candidate == nullptr)
	{
		Component->DestroyComponent();
		return nullptr;
	}

	Component->Baseline = MakeAdapter(Component, InRequest.Baseline);
	Component->RegisterComponent();
	return Component;
}

bool StopComparison(AActor& InActor)
{
	UAnimParityComponent* const Component = InActor.FindComponentByClass<UAnimParityComponent>();
	if (Component == nullptr)
	{
		return false;
	}

	Component->DestroyComponent();
	return true;
}

} // namespace UE::AnimParity
