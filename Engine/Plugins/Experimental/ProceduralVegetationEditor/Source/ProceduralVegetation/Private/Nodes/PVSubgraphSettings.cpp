// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "Nodes/PVSubgraphSettings.h"

#include "ProceduralVegetation.h"
#include "ProceduralVegetationModule.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVFoliageJSONHelper.h"
#include "Helpers/PVJSONHelper.h"

#define LOCTEXT_NAMESPACE "PVSubgraph"

UPCGGraphInterface* UPVSubgraphSettings::GetSubgraphInterface() const
{
	return SubgraphInstance->GetGraph();
}

#if WITH_EDITOR
void UPVSubgraphSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPVSubgraphSettings, SubgraphInstance))
	{
		// Also rebuild the overrides
		InitializeCachedOverridableParams(/*bReset=*/true);
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

UObject* UPVSubgraphSettings::GetJumpTargetForDoubleClick() const
{
	return SubgraphInstance->ProceduralVegetation;
}

#endif

UPVSubgraphSettings::UPVSubgraphSettings(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	SubgraphInstance = InObjectInitializer.CreateDefaultSubobject<UProceduralVegetationInstance>(this, TEXT("ProceduralVegetationSubgraphInstance"));
}


UPCGNode* UPVSubgraphSettings::CreateNode() const
{
	return NewObject<UPCGSubgraphNode>();
}

FString UPVSubgraphSettings::GetAdditionalTitleInformation() const
{
	if (auto TargetSubgraph = SubgraphInstance->ProceduralVegetation)
	{
		// Use the same transformation than in the palette view to add spaces between uppercase characters
		return FName::NameToDisplayString(TargetSubgraph->GetName(), /*bIsBool=*/false);
	}
	else
	{
		return LOCTEXT("NodeTitleExtendedInvalidSubgraph", "Missing Subgraph").ToString();
	}
}

FPCGElementPtr UPVSubgraphSettings::CreateElement() const
{
	return MakeShared<FPCGSubgraphElement>();
}

void UPVSubgraphSettings::SetSubgraphInternal(UPCGGraphInterface* InGraph)
{
	SubgraphInstance->GraphInstance->SetGraph(InGraph);
}

#undef LOCTEXT_NAMESPACE
