// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFAnimTreeEdGraphNode.h"

#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphSchema.h"
#include "AnimNode/UAFAnimTreeGraphTypes.h"
#include "AnimNode/UAFAnimTree_EditorData.h"
#include "EdGraph/EdGraphPin.h"
#include "Logging/TokenizedMessage.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimTreeEdGraphNode)

#define LOCTEXT_NAMESPACE "UAFAnimTreeEdGraphNode"

namespace UE::UAF::UncookedOnly::AnimTreeGraph::Private
{
	static const FUAFChildNodeEntry* FindEntryForPin(const UScriptStruct* DescStruct, const UEdGraphPin& Pin)
	{
		for (const FUAFChildNodeEntry& Entry : GetChildNodeEntries(DescStruct))
		{
			if (Entry.Name == Pin.PinName)
			{
				return &Entry;
			}
		}

		return nullptr;
	}
}

const FName UUAFAnimTreeEdGraphNode::PosePinName("Pose");

UUAFAnimTreeEdGraphNode::UUAFAnimTreeEdGraphNode()
{
	bDisableOrphanPinSaving = true;
}

UEdGraphPin* UUAFAnimTreeEdGraphNode::GetOutputPin() const
{
	return FindPin(PosePinName, EGPD_Output);
}

UEdGraphPin* UUAFAnimTreeEdGraphNode::GetInputPin(FName EntryName) const
{
	return FindPin(EntryName, EGPD_Input);
}

void UUAFAnimTreeEdGraphNode::GetInputPins(TArray<UEdGraphPin*>& OutPins) const
{
	using namespace UE::UAF::UncookedOnly::AnimTreeGraph;

	OutPins.Reset();

	// Driven by the entry list rather than the Pins array, so the order always matches the descriptor's property order
	for (const FUAFChildNodeEntry& Entry : GetChildNodeEntries(NodeData.GetScriptStruct()))
	{
		if (UEdGraphPin* Pin = FindPin(Entry.Name, EGPD_Input))
		{
			OutPins.Add(Pin);
		}
	}
}

void UUAFAnimTreeEdGraphNode::SanitizeChildNodeEntries()
{
	using namespace UE::UAF;
	using namespace UE::UAF::UncookedOnly::AnimTreeGraph;

	if (!NodeData.IsValid())
	{
		return;
	}

	uint8* DescMemory = NodeData.GetMutableMemory();
	for (const FUAFChildNodeEntry& Entry : GetChildNodeEntries(NodeData.GetScriptStruct()))
	{
		if (Entry.Kind == EUAFChildNodeEntryKind::DescEx)
		{
			*Entry.Property->ContainerPtrToValuePtr<FUAFAnimNodeDescEx>(DescMemory) = FUAFAnimNodeDescEx();
		}
		else
		{
			Entry.Property->ContainerPtrToValuePtr<FInstancedStruct>(DescMemory)->Reset();
		}
	}
}

void UUAFAnimTreeEdGraphNode::MarkGraphModifiedForCompile()
{
	if (UUAFAnimTreeEdGraph* Graph = GetAnimTreeGraph())
	{
		Graph->MarkModifiedForCompile();
	}
}

UUAFAnimTreeEdGraph* UUAFAnimTreeEdGraphNode::GetAnimTreeGraph() const
{
	return Cast<UUAFAnimTreeEdGraph>(GetGraph());
}

const UObject* UUAFAnimTreeEdGraphNode::GetNodeAsset() const
{
	if (const UE::UAF::FUAFAnimNodeDesc* Desc = NodeData.GetPtr<UE::UAF::FUAFAnimNodeDesc>())
	{
		if (const UE::UAF::IUAFAnimNodeDescHasAsset* HasAsset = Desc->GetInterface<UE::UAF::IUAFAnimNodeDescHasAsset>())
		{
			return HasAsset->GetAsset();
		}
	}

	return nullptr;
}

FName UUAFAnimTreeEdGraphNode::GetAssetPropertyName() const
{
	if (const UE::UAF::FUAFAnimNodeDesc* Desc = NodeData.GetPtr<UE::UAF::FUAFAnimNodeDesc>())
	{
		if (const UE::UAF::IUAFAnimNodeDescHasAsset* HasAsset = Desc->GetInterface<UE::UAF::IUAFAnimNodeDescHasAsset>())
		{
			return HasAsset->GetAssetPropertyName();
		}
	}

	return NAME_None;
}

bool UUAFAnimTreeEdGraphNode::IsAssetBacked() const
{
	if (const UE::UAF::FUAFAnimNodeDesc* Desc = NodeData.GetPtr<UE::UAF::FUAFAnimNodeDesc>())
	{
		return Desc->GetInterface<UE::UAF::IUAFAnimNodeDescHasAsset>() != nullptr;
	}

	return false;
}

void UUAFAnimTreeEdGraphNode::AddCompilerMessage(EMessageSeverity::Type Severity, FString Message)
{
	CompilerMessages.Emplace(Severity, MoveTemp(Message));
	RefreshInheritedCompilerMessage();
}

void UUAFAnimTreeEdGraphNode::ClearCompilerMessages()
{
	CompilerMessages.Reset();
	RefreshInheritedCompilerMessage();
}

void UUAFAnimTreeEdGraphNode::RefreshInheritedCompilerMessage()
{
	bHasCompilerMessage = !CompilerMessages.IsEmpty();

	if (CompilerMessages.IsEmpty())
	{
		ErrorType = EMessageSeverity::Info;
		ErrorMsg.Reset();
		return;
	}

	int32 WorstSeverity = CompilerMessages[0].Severity;
	TArray<FString> Lines;
	Lines.Reserve(CompilerMessages.Num());

	for (const FUAFAnimTreeNodeMessage& CompilerMessage : CompilerMessages)
	{
		WorstSeverity = FMath::Min(WorstSeverity, CompilerMessage.Severity); // Low Severity is "worse"
		Lines.Add(CompilerMessage.Message);
	}

	ErrorType = WorstSeverity;
	ErrorMsg = FString::Join(Lines, TEXT("\n"));
}

void UUAFAnimTreeEdGraphNode::PostLoad()
{
	Super::PostLoad();

	SanitizeChildNodeEntries();
}

void UUAFAnimTreeEdGraphNode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(UUAFAnimTreeEdGraphNode, NodeData))
	{
		return;
	}

	SanitizeChildNodeEntries();

	MarkGraphModifiedForCompile();
}

void UUAFAnimTreeEdGraphNode::PostEditUndo()
{
	Super::PostEditUndo();

	SanitizeChildNodeEntries();
	MarkGraphModifiedForCompile();

	if (UEdGraph* Graph = GetGraph())
	{
		Graph->NotifyGraphChanged();
	}
}

void UUAFAnimTreeEdGraphNode::AllocateDefaultPins()
{
	using namespace UE::UAF::UncookedOnly::AnimTreeGraph;

	const FEdGraphPinType PosePinType = UUAFAnimTreeEdGraphSchema::MakePosePinType();

	for (const FUAFChildNodeEntry& Entry : GetChildNodeEntries(NodeData.GetScriptStruct()))
	{
		CreatePin(EGPD_Input, PosePinType, Entry.Name);
	}

	CreatePin(EGPD_Output, PosePinType, PosePinName);
}

void UUAFAnimTreeEdGraphNode::ReconstructNode()
{
	// Drop links to pins their own node has already forgotten about.
	for (UEdGraphPin* Pin : Pins)
	{
		for (int32 LinkIndex = Pin->LinkedTo.Num() - 1; LinkIndex >= 0; --LinkIndex)
		{
			const UEdGraphPin* OtherPin = Pin->LinkedTo[LinkIndex];
			const UEdGraphNode* OtherPinNode = OtherPin ? OtherPin->GetOwningNodeUnchecked() : nullptr;
			if (OtherPin == nullptr || OtherPinNode == nullptr || !OtherPinNode->Pins.Contains(OtherPin))
			{
				Pin->LinkedTo.RemoveAt(LinkIndex);
			}
		}
	}

	TArray<UEdGraphPin*> OldPins(Pins);
	Pins.Reset();

	AllocateDefaultPins();

	// Match pins by name and direction
	TArray<UEdGraphPin*> UnmatchedOldPins;
	for (UEdGraphPin* OldPin : OldPins)
	{
		UEdGraphPin* NewPin = FindPin(OldPin->PinName, OldPin->Direction);
		if (NewPin != nullptr)
		{
			NewPin->MovePersistentDataFromOldPin(*OldPin);
		}
		else if (OldPin->Direction == EGPD_Input && OldPin->LinkedTo.Num() > 0)
		{
			UnmatchedOldPins.Add(OldPin);
		}
	}

	// A single renamed entry is the common case - a descriptor swapped for another single-child type - so carry the
	// connection across rather than making the user redo it.
	if (UnmatchedOldPins.Num() == 1)
	{
		TArray<UEdGraphPin*> FreeInputPins;
		for (UEdGraphPin* Pin : Pins)
		{
			if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0)
			{
				FreeInputPins.Add(Pin);
			}
		}

		if (FreeInputPins.Num() == 1)
		{
			FreeInputPins[0]->MovePersistentDataFromOldPin(*UnmatchedOldPins[0]);
			UnmatchedOldPins.Reset();
		}
	}

	for (const UEdGraphPin* DroppedPin : UnmatchedOldPins)
	{
		AddCompilerMessage(EMessageSeverity::Warning,
			FText::Format(
				LOCTEXT("DroppedChildConnectionFormat", "Input '{0}' no longer exists; its connection was dropped."),
				FText::FromName(DroppedPin->PinName)).ToString());
	}

	for (UEdGraphPin* OldPin : OldPins)
	{
		OldPin->Modify();
		UEdGraphNode::DestroyPin(OldPin);
	}
}

FText UUAFAnimTreeEdGraphNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	if (const UScriptStruct* DescStruct = NodeData.GetScriptStruct())
	{
		return DescStruct->GetDisplayNameText();
	}

	return LOCTEXT("EmptyNodeTitle", "Anim Node");
}

FText UUAFAnimTreeEdGraphNode::GetTooltipText() const
{
	if (const UScriptStruct* DescStruct = NodeData.GetScriptStruct())
	{
		return DescStruct->GetToolTipText();
	}

	return LOCTEXT("EmptyNodeTooltip", "An anim node with no descriptor type chosen.");
}

FText UUAFAnimTreeEdGraphNode::GetPinDisplayName(const UEdGraphPin* Pin) const
{
	using namespace UE::UAF::UncookedOnly::AnimTreeGraph;

	if (Pin == nullptr || Pin->Direction == EGPD_Output)
	{
		return FText::GetEmpty();
	}

	// With a single child there is nothing to disambiguate, so the pin reads better bare.
	const TConstArrayView<FUAFChildNodeEntry> Entries = GetChildNodeEntries(NodeData.GetScriptStruct());
	if (Entries.Num() <= 1)
	{
		return FText::GetEmpty();
	}

	if (const FUAFChildNodeEntry* Entry = Private::FindEntryForPin(NodeData.GetScriptStruct(), *Pin))
	{
		return Entry->Property->GetDisplayNameText();
	}

	return FText::FromName(Pin->PinName);
}

bool UUAFAnimTreeEdGraphNode::CanDuplicateNode() const
{
	return true;
}

void UUAFAnimTreeEdGraphNode::PinConnectionListChanged(UEdGraphPin* Pin)
{
	Super::PinConnectionListChanged(Pin);

	MarkGraphModifiedForCompile();
}

void UUAFAnimTreeEdGraphNode::AutowireNewNode(UEdGraphPin* FromPin)
{
	if (FromPin == nullptr)
	{
		return;
	}

	const UEdGraphSchema* Schema = GetSchema();
	if (Schema == nullptr)
	{
		return;
	}

	// Cache what FromPin was already connected to
	UEdGraphPin* DisplacedPin = !FromPin->LinkedTo.IsEmpty() ? FromPin->LinkedTo[0] : nullptr;

	if (FromPin->Direction == EGPD_Output)
	{
		TArray<UEdGraphPin*> InputPins;
		GetInputPins(InputPins);
		if (InputPins.IsEmpty())
		{
			return;
		}

		Schema->TryCreateConnection(FromPin, InputPins[0]);

		// FromPin fed DisplacedPin; now we do.
		if (DisplacedPin != nullptr)
		{
			Schema->TryCreateConnection(GetOutputPin(), DisplacedPin);
		}
	}
	else
	{
		Schema->TryCreateConnection(GetOutputPin(), FromPin);

		// DisplacedPin fed FromPin; now it feeds us instead.
		if (DisplacedPin != nullptr)
		{
			TArray<UEdGraphPin*> InputPins;
			GetInputPins(InputPins);
			if (!InputPins.IsEmpty())
			{
				Schema->TryCreateConnection(DisplacedPin, InputPins[0]);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
