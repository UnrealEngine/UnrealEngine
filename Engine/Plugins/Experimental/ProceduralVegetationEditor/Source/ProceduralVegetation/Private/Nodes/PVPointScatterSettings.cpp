// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVPointScatterSettings.h"
#include "ProceduralVegetationPreset.h"
#include "Data/PCGBasePointData.h"
#include "Helpers/PCGHelpers.h"
#include "UObject/SoftObjectPath.h"

#define LOCTEXT_NAMESPACE "PVPointScatterSettings"

UPVPointScatterSettings::UPVPointScatterSettings(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
#if WITH_EDITOR
		DebugSettings.PointScale = 0.5f; 
		DebugSettings.ScaleMethod = EPCGDebugVisScaleMethod::Relative; 
#endif
		
		TWeakObjectPtr WeakThis(this);
		TSoftObjectPtr<UPCGGraphInterface> DefaultGraphSoftPtr = TSoftObjectPtr<UPCGGraphInterface>(FSoftObjectPath(TEXT("/ProceduralVegetationEditor/DefaultAssets/PCG/SeedPointScatter.SeedPointScatter")));
		DefaultGraphSoftPtr.LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateLambda([WeakThis, this](const FSoftObjectPath&, UObject* InObject)
		{
			if (!WeakThis.IsValid())
			{
				return;
			}
				
			if (InObject)
			{
				WeakThis.Get()->SetSubgraph(Cast<UPCGGraphInterface>(InObject));
			}
		}));
	}
}

FPCGElementPtr UPVPointScatterSettings::CreateElement() const
{
	return MakeShared<FPVPointScatterElement>();
}

bool FPVPointScatterElement::ExecuteInternal(FPCGContext* InContext) const
{
	return FPCGSubgraphElement::ExecuteInternal(InContext);
}

#undef LOCTEXT_NAMESPACE
