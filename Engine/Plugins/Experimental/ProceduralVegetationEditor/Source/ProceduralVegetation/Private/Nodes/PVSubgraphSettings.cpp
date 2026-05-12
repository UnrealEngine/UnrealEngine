// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "Nodes/PVSubgraphSettings.h"

#include "ProceduralVegetation.h"
#include "ProceduralVegetationModule.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVSubgraph"

UPCGGraphInterface* UPVSubgraphSettings::GetSubgraphInterface() const
{
	return SubgraphInstance ? SubgraphInstance->GetGraph() : nullptr;
}

void FPVSubgraphElement::PostExecuteInternal(FPCGContext* InContext) const
{
	FPCGSubgraphElement::PostExecuteInternal(InContext);

#if WITH_EDITORONLY_DATA
	const UPVSubgraphSettings* Settings = InContext->GetInputSettings<UPVSubgraphSettings>();
	check(Settings);

	for (FPCGTaggedData& OutputData : InContext->OutputData.TaggedData)
	{
		if (OutputData.Data && OutputData.Data.IsA<UPVData>())
		{
			if (const UPVData* ProceduralVegetationData = Cast<UPVData>(OutputData.Data))
			{
				FPVDebugSettings DebugSettings = ProceduralVegetationData->GetDebugSettings();
				DebugSettings.VisualizationSettings = Settings->GetDebugVisualizationSettings().VisualizationSettings;
				ProceduralVegetationData->SetDebugSettings(MoveTemp(DebugSettings));
			}
		}
	}
#endif
}

#if WITH_EDITOR
FLinearColor UPVSubgraphSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Subgraph;
}


void UPVSubgraphSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property && PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPVSubgraphSettings, SubgraphInstance))
	{
		// Also rebuild the overrides
		InitializeCachedOverridableParams(/*bReset=*/true);
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

EPCGChangeType UPVSubgraphSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);

	// Mark SubgraphInstance changes Structural so the base class rebinds OnGraphChangedDelegate when
	// the user retargets, undoes, or redoes the source PV graph reference.
	if ((InPropertyName == NAME_None) || (InPropertyName == GET_MEMBER_NAME_CHECKED(UPVSubgraphSettings, SubgraphInstance)))
	{
		ChangeType |= EPCGChangeType::Structural;
	}

	return ChangeType;
}

UObject* UPVSubgraphSettings::GetJumpTargetForDoubleClick() const
{
	return SubgraphInstance ? SubgraphInstance->GetProceduralVegetationAsset() : nullptr;
}

#endif

UPVSubgraphSettings::UPVSubgraphSettings(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	SubgraphInstance = InObjectInitializer.CreateDefaultSubobject<UProceduralVegetationInstance>(this, TEXT("ProceduralVegetationSubgraphInstance"));
}


#if WITH_EDITOR
void UPVSubgraphSettings::SetCurrentRenderType(TArray<EPVRenderType> InRenderTypes)
{
	Visualization.CurrentRenderType = InRenderTypes;

	PostEditChange();
}
#endif

UPCGNode* UPVSubgraphSettings::CreateNode() const
{
	return NewObject<UPCGSubgraphNode>();
}

FString UPVSubgraphSettings::GetAdditionalTitleInformation() const
{
	if (auto TargetSubgraph = SubgraphInstance ? SubgraphInstance->GetProceduralVegetationAsset() : nullptr)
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
	return MakeShared<FPVSubgraphElement>();
}

void UPVSubgraphSettings::SetSubgraphInternal(UPCGGraphInterface* InGraph)
{
	if (SubgraphInstance && SubgraphInstance->GraphInstance)
	{
		if (UProceduralVegetationGraph* ProceduralVegetationGraph = Cast<UProceduralVegetationGraph>(InGraph))
		{
			UProceduralVegetation* ProceduralVegetation = NewObject<UProceduralVegetation>(InGraph);
			ProceduralVegetation->SetGraph(ProceduralVegetationGraph);
		
			SubgraphInstance->SetProceduralVegetationAsset(ProceduralVegetation);
			SubgraphInstance->GraphInstance->SetGraph(InGraph);
		}
		else
		{
			SubgraphInstance->SetProceduralVegetationAsset(nullptr);
			SubgraphInstance->GraphInstance->SetGraph(nullptr);
		}
	}
}

#undef LOCTEXT_NAMESPACE
