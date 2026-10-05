// Copyright Epic Games, Inc. All Rights Reserved.

#include "Details/PCGVolumeDetails.h"

#include "PCGComponentBase.h"
#include "PCGVolume.h"

TSharedRef<IDetailCustomization> FPCGVolumeDetails::MakeInstance()
{
	return MakeShareable(new FPCGVolumeDetails());
}

TArray<TWeakInterfacePtr<IPCGGraphExecutionSource>> FPCGVolumeDetails::GatherExecutionSourcesFromSelection(const TArray<TWeakObjectPtr<UObject>>& InObjectSelected) const
{
	TArray<TWeakInterfacePtr<IPCGGraphExecutionSource>> ExecutionSources;

	for (const TWeakObjectPtr<UObject>& Object : InObjectSelected)
	{
		if (APCGVolume* Volume = Cast<APCGVolume>(Object))
		{
			TInlineComponentArray<UPCGComponentBase*, 1> Components;
			Volume->GetComponents<UPCGComponentBase>(Components);
			for (UPCGComponentBase* Component : Components)
			{
				if (Component)
				{
					ExecutionSources.Add(Component);
				}
			}
		}
	}

	return ExecutionSources;
}
