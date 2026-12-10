// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/ActorComponentMeshDeformerHost.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"

namespace UE::MeshDeformer::Private
{
	void FActorComponentMeshDeformerHost::ForEachBindingCandidate(UObject* InHost, TFunctionRef<EIteration(UObject*)> InFunction) const
	{
		const UActorComponent* HostComponent = Cast<UActorComponent>(InHost);
		const AActor* Actor = HostComponent != nullptr ? HostComponent->GetOwner() : nullptr;
		if (Actor == nullptr)
		{
			return;
		}

		// Same set and order as the AActor::GetComponents search that deformer bindings have always used.
		TInlineComponentArray<UActorComponent*> Components;
		Actor->GetComponents(Components);
		for (UActorComponent* Component : Components)
		{
			if (InFunction(Component) == EIteration::Break)
			{
				return;
			}
		}
	}

	FActorComponentMeshDeformerHost& FActorComponentMeshDeformerHost::Get()
	{
		static FActorComponentMeshDeformerHost Host;
		return Host;
	}
}
