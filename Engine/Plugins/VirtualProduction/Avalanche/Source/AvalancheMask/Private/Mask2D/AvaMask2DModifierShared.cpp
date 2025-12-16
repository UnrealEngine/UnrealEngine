// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mask2D/AvaMask2DModifierShared.h"
#include "Mask2D/AvaMask2DReadModifier.h"

void UAvaMask2DReadModifierShared::RegisterModifier(TNotNull<UAvaMask2DReadModifier*> InModifier)
{
	const AActor* ModifiedActor = InModifier->GetModifiedActor();
	if (!ModifiedActor)
	{
		return;
	}

	FAvaMask2DReadModifierGroup& ModifierGroup = ModifierGroups.FindOrAdd(ModifiedActor);
	ModifierGroup.Modifiers.AddUnique(InModifier);
}

void UAvaMask2DReadModifierShared::UnregisterModifier(TNotNull<UAvaMask2DReadModifier*> InModifier)
{
	const AActor* ModifiedActor = InModifier->GetModifiedActor();
	if (!ModifiedActor)
	{
		return;
	}

	const TObjectKey<AActor> ActorKey(ModifiedActor);
	if (FAvaMask2DReadModifierGroup* ModifierGroup = ModifierGroups.Find(ActorKey))
	{
		ModifierGroup->Modifiers.Remove(InModifier);
		if (ModifierGroup->Modifiers.IsEmpty())
		{
			ModifierGroups.Remove(ActorKey);
		}
	}
}

int32 UAvaMask2DReadModifierShared::GatherCanvases(TNotNull<UAvaMask2DReadModifier*> InModifier, TAdderReserverRef<TNotNull<const UGeometryMaskCanvas*>> InCanvases) const
{
	int32 CanvasAddedCount = 0;

	// limit already reached. Can't add more
	if (InCanvases.Num() >= MaxCanvasGatherCount)
	{
		return CanvasAddedCount;
	}

	// adds the canvas to the container ref and reduces the mask count 
	auto AddCanvas = [&InCanvases, &CanvasAddedCount](UGeometryMaskCanvas* InCanvas)
		{
			if (InCanvas)
			{
				InCanvases.Add(InCanvas);
				++CanvasAddedCount;
			}
			return InCanvases.Num() < MaxCanvasGatherCount;
		};

	if (!AddCanvas(InModifier->GetCurrentCanvas()))
	{
		return CanvasAddedCount;
	}

	// stop at just adding the current canvas if nested masking is not enabled
	if (!InModifier->IsNestedMaskingEnabled())
	{
		return CanvasAddedCount;
	}

	const AActor* Actor = InModifier->GetModifiedActor();
	while (Actor)
	{
		if (const FAvaMask2DReadModifierGroup* ModifierGroup = ModifierGroups.Find(Actor))
		{
			for (UAvaMask2DReadModifier* IteratedModifier : ModifierGroup->Modifiers)
			{
				// skip invalid modifier and the parameter modifier as it has already been processed
				if (IteratedModifier && IteratedModifier != InModifier)
				{
					if (!AddCanvas(IteratedModifier->GetCurrentCanvas()))
					{
						return CanvasAddedCount;
					}
				}
			}
		}
		Actor = Actor->GetAttachParentActor();
	}

	return CanvasAddedCount;
}

void UAvaMask2DReadModifierShared::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UAvaMask2DReadModifierShared* const This = CastChecked<UAvaMask2DReadModifierShared>(InThis);
	for (TPair<TObjectKey<AActor>, FAvaMask2DReadModifierGroup>& Pair : This->ModifierGroups)
	{
		Collector.AddPropertyReferencesWithStructARO(FAvaMask2DReadModifierGroup::StaticStruct(), &Pair.Value, This);
	}
}
