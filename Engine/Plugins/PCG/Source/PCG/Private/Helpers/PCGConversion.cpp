// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PCGConversion.h"

#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGSettings.h"

namespace PCGConversion
{
#if WITH_EDITOR
	namespace Helpers
	{
		FText GetDefaultNodeTitle(TSubclassOf<UPCGSettings> Class)
		{
			if (IsValid(Class))
			{
				return CastChecked<UPCGSettings>(Class->ClassDefaultObject)->GetDefaultNodeTitle();
			}

			return {};
		}
	}
#endif // WITH_EDITOR

	namespace Node::Helpers
	{
		bool RewireEdges(UPCGPin* OldPin, UPCGPin* NewPin)
		{
			if (!OldPin || !NewPin || OldPin == NewPin)
			{
				return false;
			}

			while (!OldPin->Edges.IsEmpty())
			{
				UPCGEdge* Edge = OldPin->Edges[0];
				UPCGPin* OtherPin = Edge->InputPin == OldPin ? Edge->OutputPin : Edge->InputPin;
				check(OtherPin);
				OtherPin->BreakEdgeTo(OldPin);
				OtherPin->AddEdgeTo(NewPin);
			}

			return true;
		}
	}
}

FPCGConverterBase::FPCGConverterBase(UPCGGraph* InOutGraph)
	: SourceGraph(InOutGraph)
{
	if (SourceGraph)
	{
		// Mark the graph as initialized.
		CurrentStatus |= EPCGConversionStatus::InitializedGraph;

#if WITH_EDITOR
		SourceGraph->DisableNotificationsForEditor();
		SourceGraph->Modify(/*bAlwaysMarkDirty=*/false);
#endif // WITH_EDITOR
	}
}

FPCGConverterBase::~FPCGConverterBase()
{
#if WITH_EDITOR
	if (bGraphIsDirty)
	{
		SourceGraph->MarkPackageDirty();
	}
	SourceGraph->EnableNotificationsForEditor();
#endif // WITH_EDITOR
}

void FPCGConverterBase::PrepareData()
{
	bool bMarkGraphAsDirty = false;
	if (ExecutePrepareData(bMarkGraphAsDirty))
	{
		bGraphIsDirty |= bMarkGraphAsDirty;
		// Mark that the data was prepared.
		CurrentStatus |= EPCGConversionStatus::DataPrepared;
	}
}

void FPCGConverterBase::ApplyStructural()
{
	bool bMarkGraphAsDirty = false;
	if (ExecuteApplyStructural(bMarkGraphAsDirty))
	{
		bGraphIsDirty |= bMarkGraphAsDirty;
		CurrentStatus |= EPCGConversionStatus::StructuralChangesApplied;
	}
}

FPCGSingleNodeConverter::FPCGSingleNodeConverter(UPCGNode* InNode, TSubclassOf<UPCGSettings> InTargetSettingsClass)
	: FPCGConverterBase(InNode ? InNode->GetGraph() : nullptr)
	, SourceNode(InNode)
	, TargetSettingsClass(InTargetSettingsClass)
{
	if (SourceNode && SourceNode->GetSettings())
	{
		SetSourceInitialized();
	}
}

bool FPCGSingleNodeConverter::ExecutePrepareData(bool& bOutMarkGraphAsDirty)
{
	if (ensure(IsValid()))
	{
		GeneratedNode = SourceGraph->AddNodeOfType(TargetSettingsClass, GeneratedSettings);
		bOutMarkGraphAsDirty = true;

		if (GeneratedNode && GeneratedSettings)
		{
			if (GeneratedNode->HasAuthoredTitle())
			{
				GeneratedNode->NodeTitle = SourceNode->NodeTitle;
			}
#if WITH_EDITOR
			SourceNode->TransferEditorProperties(GeneratedNode);
#endif // WITH_EDITOR
			GeneratedSettings->bEnabled = SourceNode->GetSettings()->bEnabled;

			return true;
		}
	}

	return false;
}

bool FPCGSingleNodeConverter::ExecuteApplyStructural(bool& bOutMarkGraphAsDirty)
{
	if (!ensure(IsValid()))
	{
		return false;
	}

	bool bResult = true;
	// TODO: Could have better ways to match pins: based on the same name, etc.
	// For now, the assumption is that the pins should just match ordered 1:1. Do the best to fit them, otherwise discard the rest.
	const TArray<TObjectPtr<UPCGPin>>& SourceInputPins = SourceNode->GetInputPins();
	const TArray<TObjectPtr<UPCGPin>>& GeneratedInputPins = GeneratedNode->GetInputPins();
	for (int32 InputIndex = 0; InputIndex < GeneratedInputPins.Num() && InputIndex < SourceInputPins.Num(); ++InputIndex)
	{
		bResult &= PCGConversion::Node::Helpers::RewireEdges(SourceInputPins[InputIndex], GeneratedInputPins[InputIndex]);
	}

	const TArray<TObjectPtr<UPCGPin>>& SourceOutputPins = SourceNode->GetOutputPins();
	const TArray<TObjectPtr<UPCGPin>>& GeneratedOutputPins = GeneratedNode->GetOutputPins();
	for (int32 OutputIndex = 0; OutputIndex < GeneratedOutputPins.Num() && OutputIndex < SourceOutputPins.Num(); ++OutputIndex)
	{
		bResult &= PCGConversion::Node::Helpers::RewireEdges(SourceOutputPins[OutputIndex], GeneratedOutputPins[OutputIndex]);
	}

	SourceGraph->RemoveNode(SourceNode);

	return bResult;
}

void FPCGSingleNodeConverter::Finalize()
{
	if (ensure(IsValid()))
	{
		GeneratedNode->UpdateAfterSettingsChangeDuringCreation();
	}
}