// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationRegistry.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "Engine/World.h"

namespace
{
	UUnrealCanvasSpatialAnnotationRegistry* FindRegistry(const UUnrealCanvasSpatialAnnotationComponent* Component)
	{
		UWorld* World = Component ? Component->GetWorld() : nullptr;
		return World ? World->GetSubsystem<UUnrealCanvasSpatialAnnotationRegistry>() : nullptr;
	}
}

void UUnrealCanvasSpatialAnnotationRegistry::Add(UUnrealCanvasSpatialAnnotationComponent* Component)
{
	if (UUnrealCanvasSpatialAnnotationRegistry* Registry = FindRegistry(Component))
	{
		Registry->Components.Add(Component);
	}
}

void UUnrealCanvasSpatialAnnotationRegistry::Remove(UUnrealCanvasSpatialAnnotationComponent* Component)
{
	if (UUnrealCanvasSpatialAnnotationRegistry* Registry = FindRegistry(Component))
	{
		Registry->Components.Remove(Component);
	}
}

void UUnrealCanvasSpatialAnnotationRegistry::GetAnnotations(TArray<UUnrealCanvasSpatialAnnotationComponent*>& Out)
{
	const int32 FirstAdded = Out.Num();
	Out.Reserve(FirstAdded + Components.Num());
	for (auto It = Components.CreateIterator(); It; ++It)
	{
		if (UUnrealCanvasSpatialAnnotationComponent* Component = It->Get())
		{
			Out.Add(Component);
		}
		else
		{
			It.RemoveCurrent();
		}
	}

	// TSet order shifts as removals free slots for later adds, so callers would see annotations reorder.
	TArrayView<UUnrealCanvasSpatialAnnotationComponent*> Added(Out.GetData() + FirstAdded, Out.Num() - FirstAdded);
	Added.Sort([](const UUnrealCanvasSpatialAnnotationComponent& A, const UUnrealCanvasSpatialAnnotationComponent& B)
	{
		// Blueprint-templated components share an Id, so Sort being unstable needs a second key.
		return A.Id == B.Id ? A.GetPathName() < B.GetPathName() : A.Id < B.Id;
	});
}
