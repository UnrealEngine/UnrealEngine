// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/MVVMConversionHelper.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_Knot.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMBlueprintFunctionReference.h"
#include "WidgetBlueprint.h"

#define LOCTEXT_NAMESPACE "BindingListView_Helper"

namespace UE::MVVM
{

FString FConversionHelper::GetBindToDestinationStringFromConversionFunction(UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintViewConversionFunction* ConversionFunction)
{
	static const FName NAME_MVVMBindToDestination(TEXT("MVVMBindToDestination"));
	FString MVVMBindToDestinationString;
	if (const UFunction* Function = ConversionFunction->GetConversionFunction().GetFunction(WidgetBlueprint))
	{
		MVVMBindToDestinationString = Function->GetMetaData(NAME_MVVMBindToDestination);
	}
	else if (ConversionFunction->GetConversionFunction().GetType() == EMVVMBlueprintFunctionReferenceType::Node)
	{
		if (TSubclassOf<UK2Node> Node = ConversionFunction->GetConversionFunction().GetNode())
		{
			MVVMBindToDestinationString = Node->GetMetaData(NAME_MVVMBindToDestination);
		}
	}
	return MVVMBindToDestinationString;
}

bool FNodeConnectionVeto::IsDisallowed(const UEdGraphPin& InputPin, const FEdGraphPinType& SourcePinType)
{
	const UK2Node* OwningNode = Cast<const UK2Node>(InputPin.GetOwningNodeUnchecked());
	if (OwningNode == nullptr)
	{
		return false;
	}

	if (SourceNode == nullptr)
	{
		SourceNode = NewObject<UK2Node_Knot>(GetTransientPackage(), NAME_None, RF_Transient);
		SourceNode->CreatePin(EGPD_Output, SourcePinType, TEXT("Source"));
	}
	UEdGraphPin* SourcePin = SourceNode->Pins[0];
	SourcePin->PinType = SourcePinType;

	// Pin type compatibility accepts a container on a single wildcard input.
	if (SourcePinType.IsContainer() && InputPin.PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard && !InputPin.PinType.IsContainer())
	{
		const bool bHasWildcardOutput = OwningNode->Pins.ContainsByPredicate([](const UEdGraphPin* Pin)
			{
				return Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard;
			});
		// Stricter than the K2 schema for the nodes converting a wildcard input to a fixed output type:
		// they do not override UK2Node's wildcard container hooks, which default to true, but only convert single values,
		// eg. K2Node_GenericToText turns an int array into an empty text at runtime.
		if (!bHasWildcardOutput)
		{
			return true;
		}
		// A node with a wildcard output passes the value through (eg. K2Node_Select): the K2 schema rule applies to it (FWildcardArrayPinHelper::CheckArrayCompatibility),
		// eg. K2Node_ConvertAsset refuses arrays through its hooks.
		if (SourcePinType.IsArray() && !OwningNode->DoesInputWildcardPinAcceptArray(&InputPin) && !OwningNode->DoesOutputWildcardPinAcceptContainer(SourcePin))
		{
			return true;
		}
	}

	FString Reason;
	return OwningNode->IsConnectionDisallowed(&InputPin, SourcePin, Reason);
}

void FNodeConnectionVeto::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(SourceNode);
}

FString FNodeConnectionVeto::GetReferencerName() const
{
	return TEXT("UE::MVVM::FNodeConnectionVeto");
}

const UEdGraphPin* FUnlinkedPinTemplate::Get(const UEdGraphPin& LivePin)
{
	UK2Node* LiveNode = Cast<UK2Node>(LivePin.GetOwningNodeUnchecked());
	UEdGraph* Graph = LiveNode ? LiveNode->GetGraph() : nullptr;
	if (LivePin.LinkedTo.IsEmpty() || Graph == nullptr)
	{
		return &LivePin;
	}
	for (const UEdGraphPin* OtherPin : LiveNode->Pins)
	{
		if (OtherPin != &LivePin && OtherPin->Direction == EGPD_Input && OtherPin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec && !OtherPin->LinkedTo.IsEmpty())
		{
			return &LivePin;
		}
	}

	if (TemplateNode == nullptr || TemplateNode->GetClass() != LiveNode->GetClass() || TemplateNode->GetOuter() != Graph)
	{
		// Outered to the graph without being added to it: the schema finds the Blueprint (calling context, conversion nodes) through the outer.
		TemplateNode = NewObject<UK2Node>(Graph, LiveNode->GetClass(), NAME_None, RF_Transient);
		TemplateNode->AllocateDefaultPins();
	}
	const UEdGraphPin* TemplatePin = TemplateNode->FindPin(LivePin.PinName, LivePin.Direction);
	if (TemplatePin == nullptr)
	{
		return &LivePin;
	}

	// A linked output that is a wildcard on the template has given its type to the live node, which can constrain the wildcard input too,
	// eg. K2Node_Select options take the type of its linked return value.
	for (const UEdGraphPin* OtherPin : LiveNode->Pins)
	{
		if (OtherPin->Direction == EGPD_Output && OtherPin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec && !OtherPin->LinkedTo.IsEmpty())
		{
			const UEdGraphPin* TemplateOutputPin = TemplateNode->FindPin(OtherPin->PinName, EGPD_Output);
			if (TemplateOutputPin == nullptr || TemplateOutputPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
			{
				return &LivePin;
			}
		}
	}
	return TemplatePin;
}

void FUnlinkedPinTemplate::Reset()
{
	TemplateNode = nullptr;
}

void FUnlinkedPinTemplate::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(TemplateNode);
}

FString FUnlinkedPinTemplate::GetReferencerName() const
{
	return TEXT("UE::MVVM::FUnlinkedPinTemplate");
}


} // namespace UE::MVVM::BindingEntry

#undef LOCTEXT_NAMESPACE
