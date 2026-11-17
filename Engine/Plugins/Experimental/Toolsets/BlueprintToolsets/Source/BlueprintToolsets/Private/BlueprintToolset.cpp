// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintToolset.h"

#include "Algo/LevenshteinDistance.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintEditorLibrary/BlueprintGraphEditor.h"
#include "BlueprintEditorLibrary/BlueprintGraphPin.h"
#include "BlueprintEditorLibrary/BlueprintReferences.h"
#include "BlueprintProbeScope.h"
#include "BlueprintReferences/BlueprintReferenceGrammar.h"
#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "GraphDiffControl.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_Variable.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "LayeredBlueprintLayoutLibrary.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SubobjectData.h"
#include "SubobjectDataBlueprintFunctionLibrary.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace
{
	// Type-id strings for fixed-role nodes. Must match blueprint_node.py's constants exactly:
	// blueprint_dsl.py (invoked through blueprint.py) parses and emits type_ids in this exact
	// format when calling into CreateNodeByPaletteId/GetNodeTypeId via their PythonCallable bindings.
	const FString EventPrefix = TEXT("AddEvent|");
	const FString CustomEventPrefix = EventPrefix + TEXT("Custom|");
	const FString ParentCallNode = TEXT("|CallParentFunction");
	const FString VariablePrefix = TEXT("Variables|");
	const FString DispatcherPrefix = TEXT("Default|EventDispatcher");
	const FString EngineMacrosPath = TEXT("/Engine/EditorBlueprintResources/StandardMacros");
	const FString EngineMacrosObject = TEXT("StandardMacros");

	FString StripWhitespace(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (TCHAR C : In)
		{
			if (!FChar::IsWhitespace(C))
			{
				Out.AppendChar(C);
			}
		}
		return Out;
	}

	FString RemoveSpaces(const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (TCHAR C : In)
		{
			if (C != TEXT(' '))
			{
				Out.AppendChar(C);
			}
		}
		return Out;
	}

	FString LastDotSegment(const FString& Name)
	{
		int32 DotIndex;
		if (Name.FindLastChar(TEXT('.'), DotIndex))
		{
			return Name.Mid(DotIndex + 1);
		}
		return Name;
	}

	bool MemberMatches(const TArray<FString>& Names, const FString& Decoded)
	{
		if (Names.Contains(Decoded))
		{
			return true;
		}
		for (const FString& N : Names)
		{
			if (N.Contains(TEXT(".")) && LastDotSegment(N) == Decoded)
			{
				return true;
			}
		}
		return false;
	}

	EBlueprintVariableScope DispatchFamily(EBlueprintVariableScope Scope)
	{
		return Scope == EBlueprintVariableScope::Local ? EBlueprintVariableScope::Local : EBlueprintVariableScope::Member;
	}

	FString ScopeName(EBlueprintVariableScope Scope)
	{
		switch (Scope)
		{
		case EBlueprintVariableScope::Member: return TEXT("member");
		case EBlueprintVariableScope::Local: return TEXT("local");
		case EBlueprintVariableScope::Component: return TEXT("component");
		default: return TEXT("");
		}
	}

	FString NodeTitleString(UEdGraphNode* Node)
	{
		// Uses the single-line ListView title, not the multi-line FullTitle (Name + subtitle,
		// e.g. a custom event's "Custom Event" line).
		return Node ? Node->GetNodeTitle(ENodeTitleType::ListView).ToString() : FString(TEXT("?"));
	}

	// Category -> macro node type_ids -> asset path, keyed by category for FindNodeCategories/
	// CanonicalizeTypeId lookups. Rebuilt per graph (structural signature) below.
	struct FNodeTypeCacheEntry
	{
		int64 Fingerprint = 0;
		TMap<FString, TArray<FString>> TypeIdsByCategory;
	};

	TMap<FString, FString>& MacrosCacheStorage()
	{
		static TMap<FString, FString> Macros;
		return Macros;
	}

	bool& MacrosBuiltFlag()
	{
		static bool bBuilt = false;
		return bBuilt;
	}

	TMap<FString, FNodeTypeCacheEntry>& GraphNodeTypeCacheStorage()
	{
		static TMap<FString, FNodeTypeCacheEntry> Cache;
		return Cache;
	}

	// The library's messages name its own functions; agents reach those through the toolset's tools. No tool declares
	// timelines or add-component nodes, so their refusals name the script functions that do.
	FString ToolsetSpelling(const FString& LibraryMessage)
	{
		FString Message = LibraryMessage;
		Message.ReplaceInline(*(GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, CreateEntryPoint).ToString() + TEXT("(")),
			*(GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, AddEvent).ToString() + TEXT("(")), ESearchCase::CaseSensitive);
		Message.ReplaceInline(*GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, CreateNodeFromReference).ToString(),
			*GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, CreateNode).ToString(), ESearchCase::CaseSensitive);
		struct FDeclaration
		{
			FName LibraryFunction;
			const TCHAR* PythonFunction;
			const TCHAR* What;
		};
		const FDeclaration Declarations[] = {
			{ GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, AddTimeline), TEXT("add_timeline"), TEXT("a timeline") },
			{ GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, AddComponentNode), TEXT("add_component_node"), TEXT("an add-component node") },
		};
		for (const FDeclaration& Declaration : Declarations)
		{
			const FString LibraryTail = FString::Printf(TEXT("is a declaration; create it with %s."), *Declaration.LibraryFunction.ToString());
			if (Message.EndsWith(LibraryTail, ESearchCase::CaseSensitive))
			{
				Message.LeftChopInline(LibraryTail.Len());
				Message += FString::Printf(TEXT("is a declaration, which CreateNode cannot create; from Python, unreal.BlueprintEditorLibrary.%s creates %s."),
					Declaration.PythonFunction, Declaration.What);
			}
		}
		return Message;
	}

	/**
	 * Raises and returns false when Type is a class, struct or enum that a Blueprint variable cannot hold. TypeName, when set,
	 * is the type text that named it.
	 */
	bool CheckBlueprintType(const UObject* Type, const FString& TypeName = FString())
	{
		const UClass* Class = Cast<UClass>(Type);
		const UScriptStruct* Struct = Cast<UScriptStruct>(Type);
		const UEnum* Enum = Cast<UEnum>(Type);
		const bool bAllowed = Class ? UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Class)
			: Struct ? UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Struct)
			: Enum ? UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Enum)
			: true;
		if (!bAllowed)
		{
			const FString Named = TypeName.IsEmpty() ? FString() : FString::Printf(TEXT("Type \"%s\" names "), *TypeName);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s%s, which is not a Blueprint type (it is not marked BlueprintType), so no variable or param can hold it."),
				*Named, *UE::BlueprintReferences::GetTypeReference(*Type)));
		}
		return bAllowed;
	}
}

// -------------------------------------------------------------------------
// FPreservePackageDirty
// -------------------------------------------------------------------------

UBlueprintToolset::FPreservePackageDirty::FPreservePackageDirty(UBlueprint* InBlueprint)
	: Blueprint(InBlueprint)
{
	if (Blueprint)
	{
		if (UPackage* Package = Blueprint->GetOutermost())
		{
			bWasDirty = Package->IsDirty();
		}
	}
}

UBlueprintToolset::FPreservePackageDirty::~FPreservePackageDirty()
{
	if (Blueprint)
	{
		if (UPackage* Package = Blueprint->GetOutermost())
		{
			Package->SetDirtyFlag(bWasDirty);
		}
	}
}

// -------------------------------------------------------------------------
// Pin helpers
// -------------------------------------------------------------------------

TArray<FBlueprintGraphPin> UBlueprintToolset::ListPins(UEdGraphNode* Node, EEdGraphPinDirection Direction)
{
	const UK2Node* K2Node = Cast<UK2Node>(Node);
	if (!K2Node)
	{
		return {};
	}
	return UBlueprintEditorLibrary::ListAllPins(K2Node, Direction);
}

FBlueprintGraphPin UBlueprintToolset::ResolvePin(const FBlueprintPinID& PinId)
{
	TArray<FBlueprintGraphPin> Pins = ListPins(PinId.Node, PinId.Direction);
	if (PinId.IndexId < 0 || PinId.IndexId >= Pins.Num())
	{
		const TCHAR* Tag = PinId.Direction == EGPD_Output ? TEXT("output") : TEXT("input");
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("No %s pin at index %d on node \"%s\"; it has %d %s pin(s). Pins on this node: %s"),
			Tag, PinId.IndexId, *NodeTitleString(PinId.Node), Pins.Num(), Tag, *DescribeNodePins(PinId.Node, &PinId)));
		return FBlueprintGraphPin();
	}
	return Pins[PinId.IndexId];
}

FBlueprintPinID UBlueprintToolset::PinToId(const FBlueprintGraphPin& Pin)
{
	FBlueprintPinID Id;
	UK2Node* OwningNode = UBlueprintGraphPinLibrary::GetOwningNode(Pin);
	Id.Node = OwningNode;
	Id.Direction = UBlueprintGraphPinLibrary::GetPinDirection(Pin);
	const FName PinName = UBlueprintGraphPinLibrary::GetPinName(Pin);
	TArray<FBlueprintGraphPin> Siblings = ListPins(OwningNode, Id.Direction);
	Id.IndexId = 0;
	for (int32 Index = 0; Index < Siblings.Num(); ++Index)
	{
		if (UBlueprintGraphPinLibrary::GetPinName(Siblings[Index]) == PinName)
		{
			Id.IndexId = Index;
			break;
		}
	}
	return Id;
}

FString UBlueprintToolset::PinLabel(const FBlueprintGraphPin& Pin, const FBlueprintPinID& PinId)
{
	const TCHAR* Tag = PinId.Direction == EGPD_Output ? TEXT("output") : TEXT("input");
	return FString::Printf(TEXT("%s[%d] %s (%s)"), Tag, PinId.IndexId,
		*UBlueprintGraphPinLibrary::GetPinName(Pin).ToString(),
		*UBlueprintGraphPinLibrary::GetPinTypeDisplayString(Pin).ToString());
}

FString UBlueprintToolset::DescribeNodePins(UEdGraphNode* Node, const FBlueprintPinID* Target)
{
	TArray<FBlueprintGraphPin> Pins;
	if (Target)
	{
		Pins = ListPins(Node, Target->Direction);
	}
	else
	{
		Pins = ListPins(Node, EGPD_Input);
		Pins.Append(ListPins(Node, EGPD_Output));
	}
	TArray<FBlueprintPinID> Ids;
	Ids.Reserve(Pins.Num());
	for (const FBlueprintGraphPin& P : Pins)
	{
		Ids.Add(PinToId(P));
	}
	if (Target)
	{
		TArray<int32> Order;
		for (int32 I = 0; I < Pins.Num(); ++I) { Order.Add(I); }
		Order.Sort([&Ids, Target](int32 A, int32 B)
		{
			return FMath::Abs(Ids[A].IndexId - Target->IndexId) < FMath::Abs(Ids[B].IndexId - Target->IndexId);
		});
		TArray<FString> Rendered;
		for (int32 I : Order) { Rendered.Add(PinLabel(Pins[I], Ids[I])); }
		return SummarizeOptions(Rendered, TEXT("call GetNodeInfos on the node to inspect its pins"));
	}
	TArray<FString> Rendered;
	for (int32 I = 0; I < Pins.Num(); ++I) { Rendered.Add(PinLabel(Pins[I], Ids[I])); }
	return SummarizeOptions(Rendered, TEXT("call GetNodeInfos on the node to inspect its pins"));
}

FString UBlueprintToolset::DescribeNodeConnections(UEdGraphNode* Node, const FBlueprintPinID* Target)
{
	TArray<FBlueprintGraphPin> Pins;
	if (Target)
	{
		Pins = ListPins(Node, Target->Direction);
	}
	else
	{
		Pins = ListPins(Node, EGPD_Input);
		Pins.Append(ListPins(Node, EGPD_Output));
	}

	struct FConn
	{
		FBlueprintGraphPin Pin;
		FBlueprintGraphPin Other;
		int32 SourceIndex;
	};
	TArray<FConn> Conns;
	for (int32 I = 0; I < Pins.Num(); ++I)
	{
		for (const FBlueprintGraphPin& Other : UBlueprintGraphPinLibrary::ListConnectedPins(Pins[I]))
		{
			Conns.Add({Pins[I], Other, I});
		}
	}
	if (Target)
	{
		TArray<FBlueprintPinID> Ids;
		for (const FConn& C : Conns) { Ids.Add(PinToId(C.Pin)); }
		TArray<int32> Order;
		for (int32 I = 0; I < Conns.Num(); ++I) { Order.Add(I); }
		Order.Sort([&Ids, Target](int32 A, int32 B)
		{
			return FMath::Abs(Ids[A].IndexId - Target->IndexId) < FMath::Abs(Ids[B].IndexId - Target->IndexId);
		});
		TArray<FString> Rendered;
		for (int32 I : Order)
		{
			const FConn& C = Conns[I];
			const FString ThisLabel = PinLabel(C.Pin, PinToId(C.Pin));
			const FString OtherLabel = FString::Printf(TEXT("\"%s\".%s"),
				*NodeTitleString(UBlueprintGraphPinLibrary::GetOwningNode(C.Other)), *PinLabel(C.Other, PinToId(C.Other)));
			Rendered.Add(UBlueprintGraphPinLibrary::GetPinDirection(C.Pin) == EGPD_Output
				? FString::Printf(TEXT("%s -> %s"), *ThisLabel, *OtherLabel)
				: FString::Printf(TEXT("%s -> %s"), *OtherLabel, *ThisLabel));
		}
		return SummarizeOptions(Rendered, TEXT("call GetNodeInfos on the node to inspect its connections"));
	}
	TArray<FString> Rendered;
	for (const FConn& C : Conns)
	{
		const FString ThisLabel = PinLabel(C.Pin, PinToId(C.Pin));
		const FString OtherLabel = FString::Printf(TEXT("\"%s\".%s"),
			*NodeTitleString(UBlueprintGraphPinLibrary::GetOwningNode(C.Other)), *PinLabel(C.Other, PinToId(C.Other)));
		Rendered.Add(UBlueprintGraphPinLibrary::GetPinDirection(C.Pin) == EGPD_Output
			? FString::Printf(TEXT("%s -> %s"), *ThisLabel, *OtherLabel)
			: FString::Printf(TEXT("%s -> %s"), *OtherLabel, *ThisLabel));
	}
	return SummarizeOptions(Rendered, TEXT("call GetNodeInfos on the node to inspect its connections"));
}

// -------------------------------------------------------------------------
// Node info / type_id
// -------------------------------------------------------------------------

FString UBlueprintToolset::VariableNodeName(UEdGraphNode* Node, bool bIsGetter)
{
	const EEdGraphPinDirection Want = bIsGetter ? EGPD_Output : EGPD_Input;
	for (const FBlueprintGraphPin& Pin : ListPins(Node, Want))
	{
		if (UBlueprintGraphPinLibrary::GetPinTypeDisplayString(Pin).ToString() == TEXT("Exec"))
		{
			continue;
		}
		const FString Name = UBlueprintGraphPinLibrary::GetPinName(Pin).ToString();
		if (!Name.Equals(TEXT("self"), ESearchCase::IgnoreCase))
		{
			return Name;
		}
	}
	return FString();
}

FString UBlueprintToolset::VariableNodeCategory(UEdGraphNode* Node, const FString& VarName)
{
	UBlueprint* Blueprint = Node ? Node->GetTypedOuter<UBlueprint>() : nullptr;
	if (!Blueprint)
	{
		return FString();
	}
	const FText Category = UBlueprintEditorLibrary::GetBlueprintVariableCategory(Blueprint, FName(*VarName), nullptr);
	return StripWhitespace(Category.ToString());
}

FString UBlueprintToolset::VariableOwnerClassPath(UEdGraphNode* Node)
{
	UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node);
	if (!VarNode)
	{
		return FString();
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Node->GetGraph());
	return Editor ? Editor->GetVariableNodeSourceClassPath(VarNode) : FString();
}

bool UBlueprintToolset::VariableIsSelf(UBlueprint* Blueprint, const FString& ClassPath)
{
	if (!Blueprint || ClassPath.IsEmpty())
	{
		return false;
	}
	FString ClassPackage, Dummy;
	if (!ClassPath.Split(TEXT("."), &ClassPackage, &Dummy))
	{
		ClassPackage = ClassPath;
	}
	FString BpPackage, Dummy2;
	const FString BpPath = Blueprint->GetPathName();
	if (!BpPath.Split(TEXT("."), &BpPackage, &Dummy2))
	{
		BpPackage = BpPath;
	}
	if (ClassPackage == BpPackage)
	{
		return true;
	}
	UClass* Owner = FindObject<UClass>(nullptr, *ClassPath);
	if (!Owner)
	{
		Owner = LoadObject<UClass>(nullptr, *ClassPath);
	}
	return Owner && Blueprint->GeneratedClass && Blueprint->GeneratedClass->IsChildOf(Owner);
}

FString UBlueprintToolset::GetNodeTypeId(UEdGraphNode* Node)
{
	if (!Node)
	{
		return FString();
	}
	if (Node->IsA<UK2Node_CustomEvent>())
	{
		return CustomEventPrefix + NodeTitleString(Node);
	}
	if (Node->IsA<UK2Node_CallParentFunction>())
	{
		return ParentCallNode;
	}
	if (Node->IsA<UK2Node_VariableGet>() || Node->IsA<UK2Node_VariableSet>())
	{
		const bool bIsGetter = Node->IsA<UK2Node_VariableGet>();
		const FString VarName = VariableNodeName(Node, bIsGetter);
		if (!VarName.IsEmpty())
		{
			const FString Prefix = bIsGetter ? TEXT("Get") : TEXT("Set");
			UBlueprint* Blueprint = Node->GetTypedOuter<UBlueprint>();
			const FString Owner = VariableOwnerClassPath(Node);
			if (!Owner.IsEmpty() && !VariableIsSelf(Blueprint, Owner))
			{
				return VariablePrefix + Owner + TEXT("|") + Prefix + VarName;
			}
			const FString Category = VariableNodeCategory(Node, VarName);
			const FString Mid = Category.IsEmpty() ? FString() : Category + TEXT("|");
			return VariablePrefix + Mid + Prefix + VarName;
		}
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Node->GetGraph());
	return Editor ? Editor->GetCreationNameForNode(Node) : FString();
}

FBlueprintNodeInfo UBlueprintToolset::GetNodeInfo(UEdGraphNode* Node)
{
	FBlueprintNodeInfo Info;
	if (!Node)
	{
		return Info;
	}
	Info.Reference = UBlueprintEditorLibrary::GetNodeReference(Node);
	Info.AnchorName = UBlueprintEditorLibrary::GetNodeAnchorName(Node);
	Info.Node = Node;
	Info.Position = UBlueprintEditorLibrary::GetNodePos(Node);
	for (int32 DirIdx = 0; DirIdx < 2; ++DirIdx)
	{
		const EEdGraphPinDirection Dir = DirIdx == 0 ? EGPD_Input : EGPD_Output;
		TArray<FBlueprintPinInfo>& Bucket = DirIdx == 0 ? Info.InputPins : Info.OutputPins;
		for (const FBlueprintGraphPin& Pin : ListPins(Node, Dir))
		{
			FBlueprintPinInfo PinInfo;
			PinInfo.Name = UBlueprintGraphPinLibrary::GetPinName(Pin).ToString();
			PinInfo.TypeId = UBlueprintGraphPinLibrary::GetPinTypeDisplayString(Pin).ToString();
			PinInfo.PinId = PinToId(Pin);
			for (const FBlueprintGraphPin& Connected : UBlueprintGraphPinLibrary::ListConnectedPins(Pin))
			{
				PinInfo.ConnectedPins.Add(PinToId(Connected));
			}
			PinInfo.Value = UBlueprintGraphPinLibrary::GetPinValue(Pin);
			Bucket.Add(MoveTemp(PinInfo));
		}
	}
	return Info;
}

TArray<FBlueprintNodeInfo> UBlueprintToolset::GetNodeInfos(const TArray<UEdGraphNode*>& Nodes)
{
	TArray<FBlueprintNodeInfo> Result;
	Result.Reserve(Nodes.Num());
	for (UEdGraphNode* Node : Nodes)
	{
		Result.Add(GetNodeInfo(Node));
	}
	return Result;
}

bool UBlueprintToolset::RejectCommentBox(UEdGraphNode* Node, const FString& Verb, const FString& Instead)
{
	UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node);
	if (!Comment)
	{
		return true;
	}
	const FString Label = UBlueprintEditorLibrary::GetCommentText(Comment);
	FString Reason;
	if (!Instead.IsEmpty())
	{
		Reason = FString::Printf(TEXT("A node note and a comment box label are the same field, so this would target the label. Call %s instead."), *Instead);
	}
	else
	{
		Reason = TEXT("A comment box has no note bubble.");
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s does not apply to the comment box \"%s\". %s"), *Verb, *Label, *Reason));
	return false;
}

UBlueprint* UBlueprintToolset::BlueprintForNode(UEdGraphNode* Node)
{
	UObject* Outer = Node ? Node->GetOuter() : nullptr;
	while (Outer)
	{
		if (UBlueprint* Bp = Cast<UBlueprint>(Outer))
		{
			return Bp;
		}
		Outer = Outer->GetOuter();
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" is not in a Blueprint graph."), *NodeTitleString(Node)));
	return nullptr;
}

bool UBlueprintToolset::IsDispatcherGraph(UEdGraph* Graph)
{
	UBlueprint* Blueprint = Graph ? Cast<UBlueprint>(Graph->GetOuter()) : nullptr;
	if (!Blueprint)
	{
		return false;
	}
	for (const FName& Name : UBlueprintEditorLibrary::ListEventDispatchers(Blueprint))
	{
		if (Name == FName(*Graph->GetName()))
		{
			return true;
		}
	}
	return false;
}

bool UBlueprintToolset::IsFunctionGraph(UEdGraph* Graph)
{
	if (!Graph || IsDispatcherGraph(Graph))
	{
		return false;
	}
	return FindNodes(Graph, FString(), UK2Node_FunctionEntry::StaticClass()).Num() == 1;
}

UBlueprintGraphEditor* UBlueprintToolset::FunctionGraphEditor(UEdGraph* Graph)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return nullptr;
	}
	if (IsDispatcherGraph(Graph))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" is an event dispatcher, not a function graph."), *Graph->GetName()));
		return nullptr;
	}
	if (!IsFunctionGraph(Graph))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" is not a function graph."), *Graph->GetName()));
		return nullptr;
	}
	return UBlueprintGraphEditor::GetGraphEditor(Graph);
}

// -------------------------------------------------------------------------
// SummarizeOptions / closest-match sorting
// -------------------------------------------------------------------------

void UBlueprintToolset::SortStringsClosestTo(TArray<FString>& Items, const FString& Target)
{
	Items.Sort([&Target](const FString& A, const FString& B)
	{
		return Algo::LevenshteinDistance(Target, A) < Algo::LevenshteinDistance(Target, B);
	});
}

FString UBlueprintToolset::SummarizeOptions(const TArray<FString>& Items, const FString& HowToList, int32 Threshold, int32 Show)
{
	if (Items.IsEmpty())
	{
		return TEXT("(none)");
	}
	if (Items.Num() <= Threshold)
	{
		return FString::Join(Items, TEXT(", "));
	}
	TArray<FString> Shown(Items.GetData(), FMath::Min(Show, Items.Num()));
	return FString::Printf(TEXT("%s (+%d more; %s)"), *FString::Join(Shown, TEXT(", ")), Items.Num() - Shown.Num(), *HowToList);
}

// -------------------------------------------------------------------------
// Blueprint creation, compilation, and graph listing
// -------------------------------------------------------------------------

bool UBlueprintToolset::RequirePaletteGraph(UEdGraph* Graph)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return false;
	}
	const UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
	if (Blueprint && !Blueprint->GeneratedClass)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s has no generated class, so graph %s has no node palette. Compile the Blueprint with %s first."),
			*Blueprint->GetName(), *Graph->GetName(), *GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, CompileBlueprint).ToString()));
		return false;
	}
	return true;
}

UBlueprint* UBlueprintToolset::Create(const FString& FolderPath, const FString& AssetName, UClass* AssetType)
{
	if (!AssetType || !AssetType->IsChildOf(UObject::StaticClass()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s cannot be stored in a Blueprint."), AssetType ? *AssetType->GetName() : TEXT("null")));
		return nullptr;
	}
	if (!UToolsetLibrary::ValidateAssetPath(FolderPath))
	{
		return nullptr;
	}
	// Sanitized to match the package path CreateBlueprintAssetWithParent actually creates below (it
	// sanitizes AssetPath itself, e.g. turning a space into '_'), so this check can't be bypassed by
	// an unsanitized name that collides with an already-sanitized asset.
	const FString AssetPath = UPackageTools::SanitizePackageName(FolderPath / AssetName);
	const FString SanitizedAssetName = FPackageName::GetShortName(AssetPath);
	const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *AssetPath, *SanitizedAssetName);
	// DoesPackageExist alone only catches an already-saved asset; a same-session, not-yet-saved
	// duplicate (the common case in a test, and for an agent creating several assets in a row)
	// is only visible as an in-memory object under that exact path.
	if (FPackageName::DoesPackageExist(AssetPath) || FindObject<UObject>(nullptr, *ObjectPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("create: %s at %s already exists"), *SanitizedAssetName, *FolderPath));
		return nullptr;
	}
	UBlueprint* Blueprint = UBlueprintEditorLibrary::CreateBlueprintAssetWithParent(AssetPath, AssetType);
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not create Blueprint %s."), *AssetName));
		return nullptr;
	}
	return Blueprint;
}

TArray<FString> UBlueprintToolset::CompileBlueprint(UBlueprint* Blueprint, bool bWarningsAsErrors)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	FCompilerResultsLog Results;
	UBlueprintEditorLibrary::CompileBlueprintWithResults(Blueprint, Results);
	// The skeleton and full passes report many messages twice, so each line is kept once.
	TArray<FString> Errors;
	TArray<FString> Warnings;
	for (const TSharedRef<FTokenizedMessage>& Message : Results.Messages)
	{
		const EMessageSeverity::Type Severity = Message->GetSeverity();
		if (Severity != EMessageSeverity::Error && Severity != EMessageSeverity::Warning)
		{
			continue;
		}
		// ToText spells the severity word when the message has no leading severity token, so the text is built from the other tokens; stripping
		// the word from ToText's result would also cut a message whose first word merely starts with it ("ErrorHandler ...").
		FString Text;
		const TArray<TSharedRef<IMessageToken>>& Tokens = Message->GetMessageTokens();
		for (int32 Index = 0; Index < Tokens.Num(); ++Index)
		{
			if (Index == 0 && Tokens[Index]->GetType() == EMessageToken::Severity)
			{
				continue;
			}
			Text += TEXT(" ") + Tokens[Index]->ToText().ToString();
		}
		TArray<FString> Words;
		Text.ParseIntoArrayWS(Words);
		const FString Line = FString::Join(Words, TEXT(" "));
		if (!Line.IsEmpty())
		{
			(Severity == EMessageSeverity::Error ? Errors : Warnings).AddUnique(Line);
		}
	}
	if (Errors.IsEmpty() && Blueprint->Status == BS_Error)
	{
		for (UEdGraph* Graph : UBlueprintEditorLibrary::ListGraphs(Blueprint))
		{
			if (UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph))
			{
				TArray<UK2Node*> ErrorNodes;
				Editor->ListNodesWithErrors(ErrorNodes);
				for (const UK2Node* Node : ErrorNodes)
				{
					Errors.AddUnique(Node->ErrorMsg);
				}
			}
		}
	}
	TArray<FString> Messages;
	Messages.Reserve(Errors.Num() + Warnings.Num());
	for (const FString& Error : Errors)
	{
		Messages.Add(TEXT("Error: ") + Error);
	}
	for (const FString& Warning : Warnings)
	{
		Messages.Add(TEXT("Warning: ") + Warning);
	}
	if (Blueprint->Status == BS_Error)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s failed to compile. Compile Errors: %s"),
			*Blueprint->GetName(), *FString::Join(Messages, TEXT("; "))));
	}
	else if (bWarningsAsErrors && (!Warnings.IsEmpty() || Blueprint->Status == BS_UpToDateWithWarnings))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s compiled with warnings, which bWarningsAsErrors treats as errors. Compile Warnings: %s"),
			*Blueprint->GetName(), *FString::Join(Messages, TEXT("; "))));
	}
	return Messages;
}

UObject* UBlueprintToolset::GetDefaultObject(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	return Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
}

TArray<UEdGraph*> UBlueprintToolset::ListGraphs(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	return UBlueprintEditorLibrary::ListGraphs(Blueprint);
}

UEdGraph* UBlueprintToolset::GetGraph(UBlueprint* Blueprint, const FString& GraphName)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	TArray<FString> Available;
	for (UEdGraph* Graph : ListGraphs(Blueprint)) { Available.Add(Graph->GetName()); }
	Available.Sort();
	if (!Available.Contains(GraphName))
	{
		TArray<FString> Suggestions = Available;
		SortStringsClosestTo(Suggestions, GraphName);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot find graph \"%s\" in \"%s\". Available graphs: %s"),
			*GraphName, *Blueprint->GetName(), *SummarizeOptions(Suggestions, TEXT("call ListGraphs"))));
		return nullptr;
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditorByName(Blueprint, FName(*GraphName));
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Graph \"%s\" exists but could not be opened."), *GraphName));
		return nullptr;
	}
	return Editor->GetGraph();
}

namespace
{
	TOptional<EBlueprintGraphDifferenceKind> ToDifferenceKind(EDiffType::Type DiffType)
	{
		switch (DiffType)
		{
		case EDiffType::NO_DIFFERENCE:
		case EDiffType::INFO_MESSAGE:
			return {};
		case EDiffType::NODE_ADDED:
			return EBlueprintGraphDifferenceKind::NodeAdded;
		case EDiffType::NODE_REMOVED:
			return EBlueprintGraphDifferenceKind::NodeRemoved;
		case EDiffType::NODE_MOVED:
			return EBlueprintGraphDifferenceKind::NodeMoved;
		case EDiffType::NODE_COMMENT:
			return EBlueprintGraphDifferenceKind::NodeCommentChanged;
		case EDiffType::PIN_LINKEDTO_NUM_DEC:
		case EDiffType::PIN_LINKEDTO_NUM_INC:
		case EDiffType::PIN_LINKEDTO_NODE:
		case EDiffType::PIN_LINKEDTO_PIN:
			return EBlueprintGraphDifferenceKind::PinLinksChanged;
		case EDiffType::PIN_DEFAULT_VALUE:
			return EBlueprintGraphDifferenceKind::PinDefaultChanged;
		case EDiffType::PIN_TYPE_CATEGORY:
		case EDiffType::PIN_TYPE_SUBCATEGORY:
		case EDiffType::PIN_TYPE_SUBCATEGORY_OBJECT:
		case EDiffType::PIN_TYPE_IS_ARRAY:
		case EDiffType::PIN_TYPE_IS_REF:
			return EBlueprintGraphDifferenceKind::PinTypeChanged;
		default:
			return EBlueprintGraphDifferenceKind::NodeChanged;
		}
	}
}

FBlueprintGraphDiff UBlueprintToolset::DiffGraphs(UEdGraph* OldGraph, UEdGraph* NewGraph)
{
	if (!OldGraph || !NewGraph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("OldGraph and NewGraph must not be null."));
		return {};
	}

	FBlueprintGraphDiff Diff;

	TArray<FGraphDiffControl::FNodeMatch> NodeMatches;
	for (UEdGraphNode* NewNode : NewGraph->Nodes)
	{
		if (!NewNode)
		{
			continue;
		}
		FGraphDiffControl::FNodeMatch NodeMatch = FGraphDiffControl::FindNodeMatch(OldGraph, NewNode, NodeMatches);
		if (NodeMatch.IsValid())
		{
			NodeMatches.Add(NodeMatch);
			FBlueprintGraphNodeMatch& Match = Diff.NodeMatches.AddDefaulted_GetRef();
			Match.OldNode = NodeMatch.OldNode;
			Match.NewNode = NodeMatch.NewNode;
		}
	}

	TArray<FDiffSingleResult> Results;
	FGraphDiffControl::DiffGraphs(OldGraph, NewGraph, Results);
	for (const FDiffSingleResult& Result : Results)
	{
		const TOptional<EBlueprintGraphDifferenceKind> Kind = ToDifferenceKind(Result.Diff);
		if (!Kind.IsSet())
		{
			continue;
		}

		FBlueprintGraphDifference& Difference = Diff.Differences.AddDefaulted_GetRef();
		Difference.Kind = *Kind;
		Difference.Description = Result.DisplayString.ToString();

		// The diff reports a lone added or removed node in Node1, not by old/new position.
		if (*Kind == EBlueprintGraphDifferenceKind::NodeAdded)
		{
			Difference.NewNode = Result.Node1;
		}
		else if (*Kind == EBlueprintGraphDifferenceKind::NodeRemoved)
		{
			Difference.OldNode = Result.Node1;
		}
		else
		{
			// For a moved link the diff's Node1 and Node2 are the nodes the pin linked to, not the pin's owner,
			// so a pin difference always names the node that owns the pin.
			Difference.OldNode = Result.Pin1 ? Result.Pin1->GetOwningNodeUnchecked() : Result.Node1;
			Difference.NewNode = Result.Pin2 ? Result.Pin2->GetOwningNodeUnchecked() : Result.Node2;
		}
		if (Result.Pin1)
		{
			Difference.OldPinName = Result.Pin1->PinName.ToString();
		}
		if (Result.Pin2)
		{
			Difference.NewPinName = Result.Pin2->PinName.ToString();
		}
	}
	return Diff;
}

TArray<FBlueprintFunctionInfo> UBlueprintToolset::ListFunctions(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	return UBlueprintEditorLibrary::ListFunctions(Blueprint);
}

TArray<FBlueprintFunctionInfo> UBlueprintToolset::ListEvents(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	return UBlueprintEditorLibrary::ListEvents(Blueprint);
}

UEdGraph* UBlueprintToolset::AddFunctionGraph(UBlueprint* Blueprint, const FString& GraphName, TOptional<FBlueprintFunctionFlags> Flags)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	auto Finish = [&Flags](UEdGraph* Graph) -> UEdGraph*
	{
		if (Graph && Flags.IsSet())
		{
			if (UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph))
			{
				ApplyFunctionFlags(Editor, Flags.GetValue());
			}
		}
		return Graph;
	};

	for (const FBlueprintFunctionInfo& Event : ListEvents(Blueprint))
	{
		if (Event.Name.ToString() == GraphName && !Event.bIsImplemented)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("\"%s\" is an inherited event-shape function on %s; it must be placed as an event node rather than a function graph."),
				*GraphName, *Blueprint->GetName()));
			return nullptr;
		}
	}
	const FBlueprintFunctionInfo* Matching = nullptr;
	TArray<FBlueprintFunctionInfo> Functions = ListFunctions(Blueprint);
	for (const FBlueprintFunctionInfo& F : Functions)
	{
		if (F.Name.ToString() == GraphName) { Matching = &F; break; }
	}
	if (Matching && Matching->bIsImplemented)
	{
		for (UEdGraph* G : ListGraphs(Blueprint))
		{
			if (G->GetName() == GraphName) { return Finish(G); }
		}
	}
	if (Matching)
	{
		if (UEdGraph* Graph = UBlueprintEditorLibrary::AddFunctionOverride(Blueprint, FName(*GraphName)))
		{
			InvalidateNodeTypeCache(Blueprint);
			return Finish(Graph);
		}
	}
	for (UEdGraph* G : ListGraphs(Blueprint))
	{
		if (G->GetName() == GraphName) { return Finish(G); }
	}
	UEdGraph* Graph = UBlueprintEditorLibrary::AddFunctionGraph(Blueprint, GraphName);
	InvalidateNodeTypeCache(Blueprint);
	return Finish(Graph);
}

UEdGraphNode* UBlueprintToolset::AddEvent(UBlueprint* Blueprint, const FString& EventName, TOptional<FIntPoint> Position)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	UEdGraph* EventGraph = UBlueprintEditorLibrary::FindEventGraph(Blueprint);
	if (!EventGraph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s has no event graph."), *Blueprint->GetName()));
		return nullptr;
	}
	const FIntPoint Pos = Position.Get(FIntPoint::ZeroValue);

	FString Identity = EventName.TrimStartAndEnd();
	Identity.RemoveFromStart(FString(UE::BlueprintReferences::VerbWord(UE::BlueprintReferences::EReferenceVerb::Entry)) + TEXT(" "), ESearchCase::CaseSensitive);
	const bool bBareName = !Identity.Contains(UE::BlueprintReferences::MemberSeparator) && !Identity.Contains(UE::BlueprintReferences::PartSeparator)
		&& !Identity.Contains(UE::BlueprintReferences::AssetPathMark);
	const FString Spelled = UE::BlueprintReferences::MakeReference(UE::BlueprintReferences::EReferenceVerb::Entry, Identity);
	const FString MemberSuffix = FString(UE::BlueprintReferences::MemberSeparator) + Identity;
	const FString PartSuffix = FString(UE::BlueprintReferences::PartSeparator) + Identity;

	const TArray<FBlueprintFunctionReference> Functions = UE::BlueprintReferences::ListFunctionReferences(*Blueprint);
	const FBlueprintFunctionReference* Known = Functions.FindByPredicate([bBareName, &Spelled, &MemberSuffix, &PartSuffix](const FBlueprintFunctionReference& Function)
	{
		if (Function.EntryReference.IsEmpty())
		{
			return false;
		}
		return bBareName
			? Function.EntryReference.EndsWith(MemberSuffix, ESearchCase::CaseSensitive) || Function.EntryReference.EndsWith(PartSuffix, ESearchCase::CaseSensitive)
			: Function.EntryReference.Equals(Spelled, ESearchCase::CaseSensitive);
	});
	if (bBareName && !Known)
	{
		TArray<FString> Events;
		for (const FBlueprintFunctionReference& Function : Functions)
		{
			if (Function.ImplementedAs == EBlueprintImplementationForm::EventNode && !Function.EntryReference.IsEmpty())
			{
				int32 SeparatorIndex = INDEX_NONE;
				const bool bHasMember = Function.EntryReference.FindLastChar(UE::BlueprintReferences::MemberSeparatorChar, SeparatorIndex)
					|| Function.EntryReference.FindLastChar(UE::BlueprintReferences::PartSeparatorChar, SeparatorIndex);
				Events.AddUnique(bHasMember ? Function.EntryReference.Mid(SeparatorIndex + 1) : Function.EntryReference);
			}
		}
		Events.Sort();
		SortStringsClosestTo(Events, Identity);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("\"%s\" is not an inherited or interface event of %s; add a custom event with \"%s%s\". Events here: %s"),
			*Identity, *Blueprint->GetName(), UE::BlueprintReferences::CustomEventPrefix, *Identity,
			*SummarizeOptions(Events, TEXT("call ListEvents to list them"))));
		return nullptr;
	}
	if (Known && Known->ImplementedAs == EBlueprintImplementationForm::FunctionGraph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("\"%s\" is an inherited function-shape override on %s; it must be placed as a function graph rather than an event node. Add it with %s."),
			*Identity, *Blueprint->GetName(), *GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, AddFunctionGraph).ToString()));
		return nullptr;
	}

	const FString EntryReference = Known ? Known->EntryReference : Spelled;
	for (UEdGraph* Graph : Blueprint->UbergraphPages)
	{
		if (!Graph)
		{
			continue;
		}
		for (UEdGraphNode* Existing : Graph->Nodes)
		{
			if (Existing && UBlueprintEditorLibrary::GetNodeReference(Existing).Equals(EntryReference, ESearchCase::CaseSensitive))
			{
				return Existing;
			}
		}
	}

	FString Error;
	UEdGraphNode* Node = UE::BlueprintReferences::CreateEntryPoint(*EventGraph, EntryReference, FVector2D(Pos.X, Pos.Y), Error);
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(ToolsetSpelling(Error));
		return nullptr;
	}
	// Some spawners snap Location to the editor grid; the tool places nodes exactly where asked.
	if (Node->GetGraph() == EventGraph)
	{
		UBlueprintEditorLibrary::SetNodePos(Node, Pos);
	}
	InvalidateNodeTypeCache(Blueprint);
	return Node;
}

void UBlueprintToolset::RemoveFunctionGraph(UBlueprint* Blueprint, const FString& GraphName)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	TArray<FString> GraphNames;
	for (UEdGraph* G : ListGraphs(Blueprint)) { GraphNames.Add(G->GetName()); }
	if (!GraphNames.Contains(GraphName))
	{
		TArray<FString> Suggestions = GraphNames;
		Suggestions.Sort();
		SortStringsClosestTo(Suggestions, GraphName);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Graph \"%s\" does not exist in \"%s\". Available graphs: %s"),
			*GraphName, *Blueprint->GetName(), *SummarizeOptions(Suggestions, TEXT("call ListGraphs"))));
		return;
	}
	TArray<FName> Dispatchers = UBlueprintEditorLibrary::ListEventDispatchers(Blueprint);
	if (Dispatchers.Contains(FName(*GraphName)))
	{
		if (!UBlueprintEditorLibrary::RemoveEventDispatcher(Blueprint, FName(*GraphName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Event dispatcher \"%s\" not found in %s."), *GraphName, *Blueprint->GetName()));
			return;
		}
		InvalidateNodeTypeCache(Blueprint);
		return;
	}
	UBlueprintEditorLibrary::RemoveFunctionGraph(Blueprint, FName(*GraphName));
	InvalidateNodeTypeCache(Blueprint);
}

// -------------------------------------------------------------------------
// Function / event dispatcher parameters
// -------------------------------------------------------------------------

FEdGraphPinType UBlueprintToolset::ApplyContainer(const FEdGraphPinType& PinType, TOptional<EBlueprintContainerType> ContainerType)
{
	if (!ContainerType.IsSet())
	{
		return PinType;
	}
	switch (ContainerType.GetValue())
	{
	case EBlueprintContainerType::Array:
		return UBlueprintEditorLibrary::GetArrayType(PinType);
	case EBlueprintContainerType::Set:
		return UBlueprintEditorLibrary::GetSetType(PinType);
	case EBlueprintContainerType::Map:
	{
		const FEdGraphPinType KeyType = UBlueprintEditorLibrary::GetBasicTypeByName(TEXT("string"));
		return UBlueprintEditorLibrary::GetMapType(KeyType, PinType);
	}
	default:
		return PinType;
	}
}

TOptional<FEdGraphPinType> UBlueprintToolset::ApplyPassingMode(UEdGraph* Graph, const FEdGraphPinType& PinType, bool bInputParam, bool bPassByReference, bool bIsConst)
{
	if (!bPassByReference && !bIsConst)
	{
		return PinType;
	}
	if (bIsConst && !bPassByReference)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT(
			"is_const requires pass_by_reference; a by-value param is already a copy. Pass both flags to match a C++ delegate param declared 'const T&'."));
		return {};
	}
	if (!bInputParam)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT(
			"pass_by_reference is only valid on input params. An output param already matches a C++ delegate param declared 'T&'; add it with input_param=False and neither flag."));
		return {};
	}
	if (IsDispatcherGraph(Graph))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Event dispatcher \"%s\" params are passed by value; pass_by_reference is not supported on dispatchers."), *Graph->GetName()));
		return {};
	}
	return UBlueprintEditorLibrary::GetReferenceType(PinType, bPassByReference, bIsConst);
}

FString UBlueprintToolset::PinTypeLabel(const FEdGraphPinType& PinType)
{
	const FString Schema = UBlueprintEditorLibrary::PinTypeToJsonSchema(PinType, nullptr);
	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Schema);
	if (FJsonSerializer::Deserialize(Reader, JsonObject) && JsonObject.IsValid())
	{
		FString Title;
		if (JsonObject->TryGetStringField(TEXT("title"), Title) && !Title.IsEmpty())
		{
			return Title;
		}
	}
	FString Collapsed = Schema;
	Collapsed.ReplaceInline(TEXT("\r"), TEXT(" "));
	Collapsed.ReplaceInline(TEXT("\n"), TEXT(" "));
	Collapsed.ReplaceInline(TEXT("\t"), TEXT(" "));
	while (Collapsed.Contains(TEXT("  "))) { Collapsed.ReplaceInline(TEXT("  "), TEXT(" ")); }
	return Collapsed.TrimStartAndEnd();
}

FString UBlueprintToolset::PinTypeDescription(const FEdGraphPinType& PinType)
{
	const FString Label = PinTypeLabel(PinType);
	bool bPassByReference = false, bIsConst = false;
	UBlueprintEditorLibrary::GetPinTypeReferenceFlags(PinType, bPassByReference, bIsConst);
	if (!bPassByReference)
	{
		return Label;
	}
	return FString::Printf(TEXT("%s, pass_by_reference=True, is_const=%s"), *Label, bIsConst ? TEXT("True") : TEXT("False"));
}

TArray<FBlueprintPinInfo> UBlueprintToolset::ParamPinInfos(UEdGraph* FunctionGraph, bool bInputParam)
{
	TArray<FBlueprintPinInfo> Pins;
	for (UEdGraphNode* Node : FindNodes(FunctionGraph))
	{
		if (bInputParam ? Node->IsA<UK2Node_FunctionEntry>() : Node->IsA<UK2Node_FunctionResult>())
		{
			FBlueprintNodeInfo Info = GetNodeInfo(Node);
			Pins = bInputParam ? MoveTemp(Info.OutputPins) : MoveTemp(Info.InputPins);
			break;
		}
	}
	Pins.RemoveAll([](const FBlueprintPinInfo& P) { return P.TypeId == TEXT("Exec"); });
	return Pins;
}

bool UBlueprintToolset::ParamNameExists(UEdGraph* FunctionGraph, const FString& ParamName, bool bInputParam)
{
	for (const FBlueprintPinInfo& P : ParamPinInfos(FunctionGraph, bInputParam))
	{
		if (P.Name == ParamName) { return true; }
	}
	return false;
}

bool UBlueprintToolset::AssertDispatcherInputOnly(UEdGraph* Graph, bool bInputParam)
{
	if (bInputParam)
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Event dispatcher \"%s\" only supports input parameters."), *Graph->GetName()));
	return false;
}

TOptional<FBlueprintPinID> UBlueprintToolset::AddDispatcherParam(UEdGraph* Graph, const FString& ParamName, const FEdGraphPinType& PinType)
{
	UBlueprint* Blueprint = Cast<UBlueprint>(Graph->GetOuter());
	const FString DispatcherName = Graph->GetName();
	if (!UBlueprintEditorLibrary::AddEventDispatcherParameter(Blueprint, FName(*DispatcherName), FName(*ParamName), PinType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add parameter \"%s\" to dispatcher \"%s\"."), *ParamName, *DispatcherName));
		return {};
	}
	InvalidateNodeTypeCache(Blueprint);
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	TArray<UK2Node*> Nodes;
	if (Editor) { Editor->ListAllNodes(Nodes); }
	if (Nodes.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not find newly added pin \"%s\"."), *ParamName));
		return {};
	}
	for (const FBlueprintGraphPin& Pin : ListPins(Nodes[0], EGPD_Output))
	{
		if (UBlueprintGraphPinLibrary::GetPinName(Pin).ToString() == ParamName)
		{
			return PinToId(Pin);
		}
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not find newly added pin \"%s\"."), *ParamName));
	return {};
}

TOptional<FBlueprintPinID> UBlueprintToolset::ParamCollision(UEdGraph* Graph, const FString& ParamName, const FEdGraphPinType& RequestedType, bool bInputParam, bool& bOutRaised)
{
	bOutRaised = false;
	TArray<FBlueprintPinInfo> Infos = ParamPinInfos(Graph, bInputParam);
	const FBlueprintPinInfo* Existing = nullptr;
	for (const FBlueprintPinInfo& P : Infos)
	{
		if (P.Name == ParamName) { Existing = &P; break; }
	}
	if (!Existing)
	{
		return {};
	}
	const FEdGraphPinType ExistingType = UBlueprintGraphPinLibrary::GetPinType(ResolvePin(Existing->PinId));
	bool bExistingRef = false, bExistingConst = false, bRequestedRef = false, bRequestedConst = false;
	UBlueprintEditorLibrary::GetPinTypeReferenceFlags(ExistingType, bExistingRef, bExistingConst);
	UBlueprintEditorLibrary::GetPinTypeReferenceFlags(RequestedType, bRequestedRef, bRequestedConst);
	const bool bSameShape = UBlueprintEditorLibrary::PinTypeToJsonSchema(ExistingType, nullptr) == UBlueprintEditorLibrary::PinTypeToJsonSchema(RequestedType, nullptr);
	if (bSameShape && bExistingRef == bRequestedRef && (!bExistingRef || bExistingConst == bRequestedConst))
	{
		return Existing->PinId;
	}
	TArray<FString> Names;
	for (const FBlueprintPinInfo& P : Infos) { Names.Add(P.Name); }
	Names.Sort();
	SortStringsClosestTo(Names, ParamName);
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("Param \"%s\" already exists as %s, and %s was requested. Reuse it as-is, or add a param with a unique name. Names already in use: %s"),
		*ParamName, *PinTypeDescription(ExistingType), *PinTypeDescription(RequestedType),
		*SummarizeOptions(Names, TEXT("call GetNodeInfos on the function entry/return node"))));
	bOutRaised = true;
	return {};
}

FBlueprintPinID UBlueprintToolset::AddFunctionParamWithType(UEdGraph* Graph, const FString& ParamName, FEdGraphPinType PinType, bool bInputParam, const FBlueprintFunctionParamOptions& Options)
{
	PinType = ApplyContainer(PinType, Options.ContainerType);
	TOptional<FEdGraphPinType> Passed = ApplyPassingMode(Graph, PinType, bInputParam, Options.bPassByReference.Get(false), Options.bIsConst.Get(false));
	if (!Passed.IsSet())
	{
		return FBlueprintPinID();
	}
	PinType = Passed.GetValue();
	bool bRaised = false;
	if (IsDispatcherGraph(Graph))
	{
		if (!AssertDispatcherInputOnly(Graph, bInputParam))
		{
			return FBlueprintPinID();
		}
		TOptional<FBlueprintPinID> Existing = ParamCollision(Graph, ParamName, PinType, true, bRaised);
		if (bRaised) { return FBlueprintPinID(); }
		if (Existing.IsSet()) { return Existing.GetValue(); }
		TOptional<FBlueprintPinID> Added = AddDispatcherParam(Graph, ParamName, PinType);
		return Added.Get(FBlueprintPinID());
	}
	TOptional<FBlueprintPinID> Existing = ParamCollision(Graph, ParamName, PinType, bInputParam, bRaised);
	if (bRaised) { return FBlueprintPinID(); }
	if (Existing.IsSet()) { return Existing.GetValue(); }

	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Could not get graph editor."));
		return FBlueprintPinID();
	}
	if (bInputParam)
	{
		FBlueprintGraphPin Pin = Editor->AddGraphInputParameter(FName(*ParamName), PinType, FString());
		return PinToId(Pin);
	}
	UK2Node_FunctionResult* ResultNode = Editor->AddGraphOutputParameter(FName(*ParamName), PinType);
	if (!ResultNode)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add output param \"%s\"."), *ParamName));
		return FBlueprintPinID();
	}
	FBlueprintNodeInfo NodeInfo = GetNodeInfo(ResultNode);
	for (const FBlueprintPinInfo& P : NodeInfo.InputPins)
	{
		if (P.Name == ParamName) { return P.PinId; }
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("Added output param \"%s\", but could not find a pin by that name afterward."), *ParamName));
	return FBlueprintPinID();
}

FBlueprintPinID UBlueprintToolset::AddFunctionParam(UEdGraph* Graph, const FString& ParamName, const FString& ParamType, bool bInputParam, const FBlueprintFunctionParamOptions& Options)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return FBlueprintPinID();
	}
	TOptional<FEdGraphPinType> PinType = MakeVariableType(ParamType, Options.ContainerType, true);
	if (!PinType.IsSet())
	{
		return FBlueprintPinID();
	}
	return AddFunctionParamWithType(Graph, ParamName, PinType.GetValue(), bInputParam, Options);
}

void UBlueprintToolset::RemoveFunctionParam(UEdGraph* Graph, const FString& ParamName, bool bInputParam)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return;
	}
	if (IsDispatcherGraph(Graph))
	{
		if (!AssertDispatcherInputOnly(Graph, bInputParam)) { return; }
		if (!ParamNameExists(Graph, ParamName, true))
		{
			TArray<FString> Names;
			for (const FBlueprintPinInfo& P : ParamPinInfos(Graph, true)) { Names.Add(P.Name); }
			SortStringsClosestTo(Names, ParamName);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Param \"%s\" does not exist on dispatcher \"%s\". Available params: %s"),
				*ParamName, *Graph->GetName(), *SummarizeOptions(Names, TEXT("call GetNodeInfos on the dispatcher signature node"))));
			return;
		}
		UBlueprint* Blueprint = Cast<UBlueprint>(Graph->GetOuter());
		if (!UBlueprintEditorLibrary::RemoveEventDispatcherParameter(Blueprint, FName(*Graph->GetName()), FName(*ParamName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove parameter \"%s\" from dispatcher \"%s\"."), *ParamName, *Graph->GetName()));
		}
		return;
	}
	if (!ParamNameExists(Graph, ParamName, bInputParam))
	{
		TArray<FString> Names;
		for (const FBlueprintPinInfo& P : ParamPinInfos(Graph, bInputParam)) { Names.Add(P.Name); }
		SortStringsClosestTo(Names, ParamName);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Param \"%s\" does not exist. Available %s params: %s"),
			*ParamName, bInputParam ? TEXT("input") : TEXT("output"),
			*SummarizeOptions(Names, TEXT("call GetNodeInfos on the function entry/return node"))));
		return;
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (bInputParam)
	{
		if (!Editor || !Editor->RemoveGraphInputParameter(FName(*ParamName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove input param \"%s\"."), *ParamName));
		}
	}
	else
	{
		if (!Editor || !Editor->RemoveGraphOutputParameter(FName(*ParamName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove output param \"%s\"."), *ParamName));
		}
	}
}

FBlueprintPinID UBlueprintToolset::AddStructFunctionParam(UEdGraph* Graph, const FString& ParamName, UScriptStruct* StructType, bool bInputParam, const FBlueprintFunctionParamOptions& Options)
{
	if (!Graph || !StructType)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph and StructType must not be null."));
		return FBlueprintPinID();
	}
	if (!CheckBlueprintType(StructType))
	{
		return FBlueprintPinID();
	}
	return AddFunctionParamWithType(Graph, ParamName, UBlueprintEditorLibrary::GetStructType(StructType), bInputParam, Options);
}

FBlueprintPinID UBlueprintToolset::AddObjectFunctionParam(UEdGraph* Graph, const FString& ParamName, UClass* ObjectClass, bool bInputParam, const FBlueprintFunctionParamOptions& Options)
{
	if (!Graph || !ObjectClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph and ObjectClass must not be null."));
		return FBlueprintPinID();
	}
	if (!CheckBlueprintType(ObjectClass))
	{
		return FBlueprintPinID();
	}
	return AddFunctionParamWithType(Graph, ParamName, UBlueprintEditorLibrary::GetObjectReferenceType(ObjectClass), bInputParam, Options);
}

FBlueprintFunctionFlags UBlueprintToolset::GetFunctionFlags(UEdGraph* Graph)
{
	FBlueprintFunctionFlags Flags;
	UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph);
	if (!Editor)
	{
		return Flags;
	}
	if (Editor->IsFunctionPrivate()) { Flags.Access = EBlueprintFunctionAccessSpecifier::Private; }
	else if (Editor->IsFunctionProtected()) { Flags.Access = EBlueprintFunctionAccessSpecifier::Protected; }
	else { Flags.Access = EBlueprintFunctionAccessSpecifier::Public; }
	Flags.bIsPure = Editor->IsPureFunction();
	Flags.bIsConst = Editor->IsConstFunction();
	Flags.bIsExec = Editor->IsExecFunction();
	Flags.bIsThreadSafe = Editor->IsThreadSafeFunction();
	Flags.bIsCallInEditor = Editor->IsCallInEditorFunction();
	Flags.bIsUnsafeDuringActorConstruction = Editor->IsUnsafeDuringActorConstructionFunction();
	Flags.bIsDeprecated = Editor->IsDeprecatedFunction();
	Flags.DeprecationMessage = Editor->GetDeprecationMessageOnFunction().ToString();
	Flags.Category = Editor->GetFunctionCategory().ToString();
	Flags.Tooltip = Editor->GetFunctionTooltip().ToString();
	Flags.Keywords = Editor->GetFunctionKeywords().ToString();
	Flags.CompactNodeTitle = Editor->GetFunctionCompactNodeTitle().ToString();
	return Flags;
}

void UBlueprintToolset::ApplyFunctionFlags(UBlueprintGraphEditor* GraphEditor, const FBlueprintFunctionFlags& Flags)
{
	if (!GraphEditor) { return; }
	if (Flags.Access.IsSet())
	{
		switch (Flags.Access.GetValue())
		{
		case EBlueprintFunctionAccessSpecifier::Public: GraphEditor->SetFunctionIsPublic(); break;
		case EBlueprintFunctionAccessSpecifier::Protected: GraphEditor->SetFunctionIsProtected(); break;
		case EBlueprintFunctionAccessSpecifier::Private: GraphEditor->SetFunctionIsPrivate(); break;
		}
	}
	if (Flags.bIsPure.IsSet()) { GraphEditor->SetIsPureFunction(Flags.bIsPure.GetValue()); }
	if (Flags.bIsConst.IsSet()) { GraphEditor->SetIsConstFunction(Flags.bIsConst.GetValue()); }
	if (Flags.bIsExec.IsSet()) { GraphEditor->SetIsExecFunction(Flags.bIsExec.GetValue()); }
	if (Flags.bIsThreadSafe.IsSet()) { GraphEditor->SetIsThreadSafeFunction(Flags.bIsThreadSafe.GetValue()); }
	if (Flags.bIsCallInEditor.IsSet()) { GraphEditor->SetIsCallInEditorFunction(Flags.bIsCallInEditor.GetValue()); }
	if (Flags.bIsUnsafeDuringActorConstruction.IsSet()) { GraphEditor->SetIsUnsafeDuringActorConstructionFunction(Flags.bIsUnsafeDuringActorConstruction.GetValue()); }
	if (Flags.bIsDeprecated.IsSet()) { GraphEditor->SetIsDeprecatedFunction(Flags.bIsDeprecated.GetValue()); }
	if (Flags.DeprecationMessage.IsSet()) { GraphEditor->SetDeprecationMessageOnFunction(FText::FromString(Flags.DeprecationMessage.GetValue())); }
	if (Flags.Category.IsSet()) { GraphEditor->SetFunctionCategory(FText::FromString(Flags.Category.GetValue())); }
	if (Flags.Tooltip.IsSet()) { GraphEditor->SetFunctionTooltip(FText::FromString(Flags.Tooltip.GetValue())); }
	if (Flags.Keywords.IsSet()) { GraphEditor->SetFunctionKeywords(FText::FromString(Flags.Keywords.GetValue())); }
	if (Flags.CompactNodeTitle.IsSet()) { GraphEditor->SetFunctionCompactNodeTitle(FText::FromString(Flags.CompactNodeTitle.GetValue())); }
}

void UBlueprintToolset::SetFunctionFlags(UEdGraph* Graph, const FBlueprintFunctionFlags& Flags)
{
	if (UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph))
	{
		ApplyFunctionFlags(Editor, Flags);
	}
}

// -------------------------------------------------------------------------
// Delegate / Create Event nodes
// -------------------------------------------------------------------------

FString UBlueprintToolset::GetCreateEventFunction(UK2Node_CreateDelegate* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return FString();
	}
	const FName Name = UBlueprintEditorLibrary::GetCreateDelegateFunction(Node);
	return Name.IsNone() ? FString() : Name.ToString();
}

FString UBlueprintToolset::NameInUseHint(const FString& RequestedName)
{
	if (RequestedName.IsEmpty()) { return FString(); }
	return FString::Printf(TEXT("The name \"%s\" may already be in use by another member. "), *RequestedName);
}

FString UBlueprintToolset::DelegateBindingError(UK2Node_CreateDelegate* Node, const FString& FunctionName, const FString& Remedy)
{
	const FString Signature = GetDelegateSignature(Node);
	if (Signature.IsEmpty())
	{
		return FString::Printf(TEXT(
			"Cannot bind \"%s\": this Create Event node has no delegate signature to match against. Connect its OutputDelegate pin to a delegate input pin, then bind."),
			*FunctionName);
	}
	TArray<FString> Compatible;
	for (const FName& N : UBlueprintEditorLibrary::ListCompatibleFunctionsForDelegate(Node)) { Compatible.Add(N.ToString()); }
	Compatible.Sort();
	SortStringsClosestTo(Compatible, FunctionName);
	const FString Actual = UBlueprintEditorLibrary::DescribeFunctionInDelegateScope(Node, FName(*FunctionName));
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("\"%s\" is not a compatible function for this Create Event node."), *FunctionName));
	Lines.Add(FString::Printf(TEXT("Required signature:\n%s"), *Signature));
	if (!Actual.IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("\"%s\" has signature:\n%s"), *FunctionName, *Actual));
	}
	Lines.Add(FString::Printf(TEXT("Compatible functions: %s"), *SummarizeOptions(Compatible, TEXT("call ListCompatibleEventFunctions"))));
	Lines.Add(!Remedy.IsEmpty() ? Remedy : FString(TEXT(
		"To have a matching handler authored for you, call AddMatchingDelegateFunction, or AddMatchingDelegateEvent when the signature has no [output] or [return value] params.")));
	return FString::Join(Lines, TEXT("\n"));
}

void UBlueprintToolset::SetCreateEventFunction(UK2Node_CreateDelegate* Node, const FString& FunctionName)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	TArray<FString> Compatible = ListCompatibleEventFunctions(Node);
	if (!Compatible.Contains(FunctionName))
	{
		UKismetSystemLibrary::RaiseScriptError(DelegateBindingError(Node, FunctionName));
		return;
	}
	UBlueprintEditorLibrary::SetCreateDelegateFunction(Node, FName(*FunctionName));
	if (UBlueprintEditorLibrary::GetCreateDelegateFunction(Node).IsNone())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to bind \"%s\" to the Create Event node."), *FunctionName));
	}
}

bool UBlueprintToolset::EnsureDelegateConnected(UEdGraphNode* Node)
{
	for (const FBlueprintGraphPin& Pin : ListPins(Node, EGPD_Output))
	{
		if (UBlueprintGraphPinLibrary::GetPinName(Pin) == FName(TEXT("OutputDelegate")))
		{
			if (!UBlueprintGraphPinLibrary::ListConnectedPins(Pin).IsEmpty())
			{
				return true;
			}
			break;
		}
	}
	UKismetSystemLibrary::RaiseScriptError(TEXT("Connect the OutputDelegate pin to a delegate input pin first."));
	return false;
}

bool UBlueprintToolset::EnsureDelegateSignatureResolved(UK2Node_CreateDelegate* Node)
{
	if (!GetDelegateSignature(Node).IsEmpty())
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(TEXT(
		"The delegate signature could not be read from the OutputDelegate pin. Check that it reaches a delegate input pin, and that the delegate it refers to still exists."));
	return false;
}

bool UBlueprintToolset::EnsureDelegateBindsHere(UK2Node_CreateDelegate* Node)
{
	if (UBlueprintEditorLibrary::DoesDelegateBindInOwningBlueprint(Node))
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(TEXT(
		"This Create Event node does not resolve against this Blueprint, so a handler authored here cannot implement it. Author the handler on the class wired to the node's self pin, or disconnect that pin to bind against this Blueprint. If this Blueprint has never been compiled, compile it and retry."));
	return false;
}

UEdGraph* UBlueprintToolset::AddMatchingDelegateFunction(UK2Node_CreateDelegate* Node, const FString& FunctionName)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return nullptr;
	}
	if (!EnsureDelegateConnected(Node) || !EnsureDelegateBindsHere(Node) || !EnsureDelegateSignatureResolved(Node))
	{
		return nullptr;
	}
	UBlueprint* Blueprint = BlueprintForNode(Node);
	if (!Blueprint) { return nullptr; }
	const FString Bound = GetCreateEventFunction(Node);
	const FString TargetName = !FunctionName.IsEmpty() ? FunctionName : Bound;
	if (!TargetName.IsEmpty())
	{
		UEdGraph* Existing = nullptr;
		for (UEdGraph* G : ListGraphs(Blueprint)) { if (G->GetName() == TargetName) { Existing = G; break; } }
		if (Existing)
		{
			if (!ListCompatibleEventFunctions(Node).Contains(TargetName))
			{
				UKismetSystemLibrary::RaiseScriptError(DelegateBindingError(Node, TargetName, FString::Printf(TEXT(
					"A graph named \"%s\" already exists and does not match, so this tool will not overwrite it. Pass a different function_name, or edit \"%s\" to match the required signature."),
					*TargetName, *TargetName)));
				return nullptr;
			}
			SetCreateEventFunction(Node, TargetName);
			return Existing;
		}
		if (FunctionName.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
				"This Create Event node is already bound to \"%s\", which is not a function graph of this Blueprint. Pass function_name to author one anyway."), *Bound));
			return nullptr;
		}
	}
	UEdGraph* Graph = UBlueprintEditorLibrary::CreateMatchingFunctionForDelegate(Node, FName(*FunctionName));
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Failed to create a matching function for the Create Event node. %sRequired signature:\n%s"),
			*NameInUseHint(FunctionName), *GetDelegateSignature(Node)));
		return nullptr;
	}
	InvalidateNodeTypeCache(Blueprint);
	return Graph;
}

UEdGraphNode* UBlueprintToolset::AddMatchingDelegateEvent(UK2Node_CreateDelegate* Node, const FString& EventName)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return nullptr;
	}
	if (!EnsureDelegateConnected(Node) || !EnsureDelegateBindsHere(Node))
	{
		return nullptr;
	}
	UBlueprint* Blueprint = BlueprintForNode(Node);
	if (!Blueprint) { return nullptr; }
	UEdGraph* EventGraph = UBlueprintEditorLibrary::FindEventGraph(Blueprint);
	if (!EventGraph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Blueprint %s has no event graph."), *Blueprint->GetName()));
		return nullptr;
	}
	if (!EnsureDelegateSignatureResolved(Node))
	{
		return nullptr;
	}
	const FString Signature = GetDelegateSignature(Node);
	if (!UBlueprintEditorLibrary::CanCreateMatchingEventForDelegate(Node))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"This delegate signature has params marked [output] or [return value], which only a function graph can implement. Call AddMatchingDelegateFunction instead. Required signature:\n%s"),
			*Signature));
		return nullptr;
	}
	const FString Bound = GetCreateEventFunction(Node);
	const FString TargetName = !EventName.IsEmpty() ? EventName : Bound;
	if (!TargetName.IsEmpty())
	{
		for (const FBlueprintFunctionInfo& E : ListEvents(Blueprint))
		{
			if (E.Name.ToString() == TargetName && E.bIsImplemented)
			{
				if (UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(EventGraph))
				{
					if (UK2Node_Event* Existing = Editor->FindEventNode(FName(*TargetName)))
					{
						if (!ListCompatibleEventFunctions(Node).Contains(TargetName))
						{
							UKismetSystemLibrary::RaiseScriptError(DelegateBindingError(Node, TargetName, FString::Printf(TEXT(
								"An event named \"%s\" already exists and does not match, so this tool will not overwrite it. Pass a different event_name, or edit \"%s\" to match the required signature."),
								*TargetName, *TargetName)));
							return nullptr;
						}
						SetCreateEventFunction(Node, TargetName);
						return Existing;
					}
				}
			}
		}
		if (EventName.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
				"This Create Event node is already bound to \"%s\", which is not an event of this Blueprint. Pass event_name to author one anyway."), *Bound));
			return nullptr;
		}
	}
	UEdGraphNode* EventNode = UBlueprintEditorLibrary::CreateMatchingEventForDelegate(Node, FName(*EventName));
	if (!EventNode)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Failed to create a matching event for the Create Event node. %sRequired signature:\n%s"), *NameInUseHint(EventName), *Signature));
		return nullptr;
	}
	InvalidateNodeTypeCache(Blueprint);
	return EventNode;
}

FString UBlueprintToolset::GetDelegateSignature(UK2Node_CreateDelegate* Node)
{
	if (!Node) { return FString(); }
	return UBlueprintEditorLibrary::GetDelegateSignatureDescription(Node);
}

TArray<FString> UBlueprintToolset::ListCompatibleEventFunctions(UK2Node_CreateDelegate* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return {};
	}
	if (!EnsureDelegateConnected(Node))
	{
		return {};
	}
	TArray<FString> Result;
	for (const FName& N : UBlueprintEditorLibrary::ListCompatibleFunctionsForDelegate(Node)) { Result.Add(N.ToString()); }
	return Result;
}

// -------------------------------------------------------------------------
// Node queries
// -------------------------------------------------------------------------

TArray<UEdGraphNode*> UBlueprintToolset::FindNodes(UEdGraph* Graph, const FString& Title, UClass* NodeClass, bool bEntryPointsOnly)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return {};
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor) { return {}; }
	TArray<UK2Node*> AllNodes;
	Editor->ListAllNodes(AllNodes);
	const FString TitleLower = Title.ToLower();
	TArray<UEdGraphNode*> Results;
	for (UK2Node* Node : AllNodes)
	{
		if (!Node) { continue; }
		if (!TitleLower.IsEmpty() && !Node->GetNodeTitle(ENodeTitleType::ListView).ToString().ToLower().Contains(TitleLower))
		{
			continue;
		}
		if (NodeClass && !Node->GetClass()->IsChildOf(NodeClass))
		{
			continue;
		}
		if (bEntryPointsOnly)
		{
			const FBlueprintGraphPin ThenPin = UBlueprintEditorLibrary::FindThenPin(Node);
			const FBlueprintGraphPin ExecPin = UBlueprintEditorLibrary::FindExecutePin(Node);
			if (!(UBlueprintGraphPinLibrary::IsValid(ThenPin) && !UBlueprintGraphPinLibrary::IsValid(ExecPin)))
			{
				continue;
			}
		}
		Results.Add(Node);
	}
	return Results;
}

TArray<FBlueprintNodeInfo> UBlueprintToolset::GetConnectedSubgraph(UEdGraphNode* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return {};
	}
	TMap<FString, UEdGraphNode*> Visited;
	TArray<UEdGraphNode*> Queue { Node };
	while (!Queue.IsEmpty())
	{
		UEdGraphNode* Current = Queue.Pop();
		const FString Key = Current->GetPathName();
		if (Visited.Contains(Key)) { continue; }
		Visited.Add(Key, Current);
		TArray<FBlueprintGraphPin> AllPins = ListPins(Current, EGPD_Input);
		AllPins.Append(ListPins(Current, EGPD_Output));
		for (const FBlueprintGraphPin& Pin : AllPins)
		{
			for (const FBlueprintGraphPin& ConnectedPin : UBlueprintGraphPinLibrary::ListConnectedPins(Pin))
			{
				UEdGraphNode* Neighbor = UBlueprintGraphPinLibrary::GetOwningNode(ConnectedPin);
				if (Neighbor && !Visited.Contains(Neighbor->GetPathName()))
				{
					Queue.Add(Neighbor);
				}
			}
		}
	}
	TArray<FBlueprintNodeInfo> Result;
	for (const auto& Pair : Visited) { Result.Add(GetNodeInfo(Pair.Value)); }
	return Result;
}

// -------------------------------------------------------------------------
// Node type cache (available node type_ids / categories / macros)
// -------------------------------------------------------------------------

const TMap<FString, FString>& UBlueprintToolset::GetMacros(UEdGraph* Graph)
{
	if (MacrosBuiltFlag())
	{
		return MacrosCacheStorage();
	}
	MacrosBuiltFlag() = true;
	UBlueprint* MacroBp = Cast<UBlueprint>(StaticLoadObject(UBlueprint::StaticClass(), nullptr, *EngineMacrosPath));
	if (!MacroBp)
	{
		return MacrosCacheStorage();
	}
	UBlueprintGraphEditor* Editor = Graph ? UBlueprintGraphEditor::GetGraphEditor(Graph) : nullptr;
	if (!Editor)
	{
		return MacrosCacheStorage();
	}
	TArray<FName> GraphNames;
	UBlueprintEditorLibrary::ListGraphNames(MacroBp, GraphNames);
	for (const FName& Name : GraphNames)
	{
		const FString Path = FString::Printf(TEXT("%s.%s.%s"), *EngineMacrosPath, *EngineMacrosObject, *Name.ToString());
		if (UK2Node_MacroInstance* Node = Editor->AddMacroNode(Path))
		{
			MacrosCacheStorage().Add(GetNodeTypeId(Node), Path);
			TArray<UK2Node*> ToRemove { Node };
			Editor->RemoveNodes(ToRemove);
		}
	}
	return MacrosCacheStorage();
}

TArray<FString> UBlueprintToolset::ListNodeTypes(UEdGraph* Graph, const TArray<FBlueprintGraphPin>& ResolvedPins)
{
	UBlueprint* Blueprint = Graph ? Cast<UBlueprint>(Graph->GetOuter()) : nullptr;
	FPreservePackageDirty Guard(Blueprint);
	UBlueprintGraphEditor* Editor = Graph ? UBlueprintGraphEditor::GetGraphEditor(Graph) : nullptr;
	TArray<FString> Result;
	if (Editor)
	{
		Editor->ListAvailableNodes(Result, ResolvedPins);
	}
	TArray<FString> MacroKeys;
	GetMacros(Graph).GenerateKeyArray(MacroKeys);
	Result.Append(MacroKeys);
	return Result;
}

const TMap<FString, TArray<FString>>& UBlueprintToolset::GetNodeTypeCache(UEdGraph* Graph)
{
	static const TMap<FString, TArray<FString>> Empty;
	if (!Graph) { return Empty; }
	const FString GraphKey = Graph->GetPathName();
	UBlueprint* Blueprint = Cast<UBlueprint>(Graph->GetOuter());
	const int64 Fingerprint = Blueprint ? UBlueprintEditorLibrary::GetSkeletonStructureSignature(Blueprint) : 0;
	TMap<FString, FNodeTypeCacheEntry>& Cache = GraphNodeTypeCacheStorage();
	if (FNodeTypeCacheEntry* Existing = Cache.Find(GraphKey))
	{
		if (Existing->Fingerprint == Fingerprint)
		{
			return Existing->TypeIdsByCategory;
		}
		if (Blueprint)
		{
			InvalidateNodeTypeCache(Blueprint);
		}
	}
	FNodeTypeCacheEntry Entry;
	Entry.Fingerprint = Fingerprint;
	for (const FString& TypeId : ListNodeTypes(Graph, {}))
	{
		FString Category;
		int32 LastPipe;
		if (TypeId.FindLastChar(TEXT('|'), LastPipe))
		{
			Category = TypeId.Left(LastPipe);
		}
		Entry.TypeIdsByCategory.FindOrAdd(Category).Add(TypeId);
	}
	if (Blueprint)
	{
		for (const FName& Name : UBlueprintEditorLibrary::ListEventDispatchers(Blueprint))
		{
			Entry.TypeIdsByCategory.FindOrAdd(TEXT("Default")).Add(DispatcherPrefix + Name.ToString());
		}
	}
	return Cache.Add(GraphKey, MoveTemp(Entry)).TypeIdsByCategory;
}

void UBlueprintToolset::InvalidateNodeTypeCache(UBlueprint* Blueprint)
{
	if (!Blueprint) { return; }
	const FString Prefix = Blueprint->GetPathName();
	TMap<FString, FNodeTypeCacheEntry>& Cache = GraphNodeTypeCacheStorage();
	for (auto It = Cache.CreateIterator(); It; ++It)
	{
		if (It->Key.StartsWith(Prefix))
		{
			It.RemoveCurrent();
		}
	}
}

FString UBlueprintToolset::CanonicalizeTypeId(UEdGraph* Graph, const FString& TypeId)
{
	const FString Lower = TypeId.ToLower();
	for (const auto& Pair : GetMacros(Graph))
	{
		if (Pair.Key.ToLower() == Lower) { return Pair.Key; }
	}
	const TMap<FString, TArray<FString>>& Cache = GetNodeTypeCache(Graph);
	TArray<const TArray<FString>*> Buckets;
	if (Lower.Contains(TEXT("|")))
	{
		int32 LastPipe;
		Lower.FindLastChar(TEXT('|'), LastPipe);
		const FString CatHint = Lower.Left(LastPipe);
		for (const auto& Pair : Cache)
		{
			if (Pair.Key.ToLower().Contains(CatHint)) { Buckets.Add(&Pair.Value); }
		}
	}
	else
	{
		for (const auto& Pair : Cache) { Buckets.Add(&Pair.Value); }
	}
	for (const TArray<FString>* Bucket : Buckets)
	{
		for (const FString& N : *Bucket)
		{
			if (N.ToLower() == Lower) { return N; }
		}
	}
	return TypeId;
}

TArray<FString> UBlueprintToolset::FindNodeTypes(UEdGraph* Graph, const FString& TypeIdFilter, TOptional<TArray<FBlueprintPinID>> ContextPins)
{
	if (!RequirePaletteGraph(Graph))
	{
		return {};
	}
	const FString FilterLower = TypeIdFilter.ToLower();
	if (ContextPins.IsSet() && !ContextPins.GetValue().IsEmpty())
	{
		TArray<FBlueprintGraphPin> Resolved;
		for (const FBlueprintPinID& P : ContextPins.GetValue()) { Resolved.Add(ResolvePin(P)); }
		TArray<FString> Result;
		for (const FString& N : ListNodeTypes(Graph, Resolved))
		{
			if (N.ToLower().Contains(FilterLower)) { Result.Add(N); }
		}
		return Result;
	}
	const TMap<FString, TArray<FString>>& Cache = GetNodeTypeCache(Graph);
	TArray<const TArray<FString>*> Buckets;
	if (FilterLower.Contains(TEXT("|")))
	{
		int32 LastPipe;
		FilterLower.FindLastChar(TEXT('|'), LastPipe);
		const FString CatHint = FilterLower.Left(LastPipe);
		for (const auto& Pair : Cache)
		{
			if (Pair.Key.ToLower().Contains(CatHint)) { Buckets.Add(&Pair.Value); }
		}
	}
	else
	{
		for (const auto& Pair : Cache) { Buckets.Add(&Pair.Value); }
	}
	TArray<FString> Result;
	for (const TArray<FString>* Bucket : Buckets)
	{
		for (const FString& N : *Bucket)
		{
			if (N.ToLower().Contains(FilterLower)) { Result.Add(N); }
		}
	}
	return Result;
}

FBlueprintNodeInfo UBlueprintToolset::ProbeNodePins(UEdGraph* Graph, TFunctionRef<UEdGraphNode*()> Create)
{
	UBlueprint* Blueprint = Graph->GetTypedOuter<UBlueprint>();
	TOptional<UE::BlueprintToolsets::FBlueprintProbeScope> ProbeScope;
	if (Blueprint)
	{
		ProbeScope.Emplace(*Blueprint);
	}
	UEdGraphNode* Node = Create();
	if (!Node)
	{
		return {};
	}
	return GetNodeInfo(Node);
}

TArray<FBlueprintNodeReferenceMatch> UBlueprintToolset::FindNodeReferences(UEdGraph* Graph, const FString& Query, TOptional<TArray<FBlueprintPinID>> ContextPins)
{
	if (!RequirePaletteGraph(Graph))
	{
		return {};
	}
	if (Query.TrimStartAndEnd().IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Query must not be empty; pass part of a node's name, e.g. \"print string\"."));
		return {};
	}
	if (!ContextPins.IsSet() || ContextPins->IsEmpty())
	{
		return UE::BlueprintReferences::FindNodeReferences(*Graph, Query);
	}
	TArray<UEdGraphPin*> Pins;
	for (const FBlueprintPinID& PinId : *ContextPins)
	{
		UEdGraphPin* Pin = UBlueprintGraphPinLibrary::GetNativePinSafe(ResolvePin(PinId));
		if (!Pin)
		{
			return {};
		}
		const UEdGraphNode* OwningNode = Pin->GetOwningNode();
		if (!OwningNode || OwningNode->GetGraph() != Graph)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Context pin \"%s\" belongs to node %s, which is not in graph %s; pass pins from nodes in the graph being searched."),
				*Pin->GetName(), OwningNode ? *OwningNode->GetName() : TEXT("<none>"), *Graph->GetName()));
			return {};
		}
		Pins.Add(Pin);
	}
	return UE::BlueprintReferences::FindNodeReferences(*Graph, Query, Pins);
}

TArray<FBlueprintNodeReferenceMatch> UBlueprintToolset::FindReferencesForPaletteEntry(UEdGraph* Graph, const FString& MenuText)
{
	if (!RequirePaletteGraph(Graph))
	{
		return {};
	}
	return UE::BlueprintReferences::FindReferencesForPaletteEntry(*Graph, MenuText);
}

FBlueprintNodeInfo UBlueprintToolset::GetNodeTypePins(UEdGraph* Graph, const FString& Reference)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return {};
	}
	return ProbeNodePins(Graph, [Graph, &Reference]() { return CreateNode(Graph, Reference, FIntPoint::ZeroValue); });
}

FBlueprintNodeInfo UBlueprintToolset::GetNodeTypePinsByPaletteId(UEdGraph* Graph, const FString& TypeId)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return {};
	}
	return ProbeNodePins(Graph, [Graph, &TypeId]() { return CreateNodeByPaletteId(Graph, TypeId, FIntPoint::ZeroValue, nullptr); });
}

TArray<FString> UBlueprintToolset::FindNodeCategories(UEdGraph* Graph, TOptional<FString> CategoryFilter, TOptional<TArray<FBlueprintPinID>> ContextPins)
{
	if (!RequirePaletteGraph(Graph))
	{
		return {};
	}
	const FString FilterLower = CategoryFilter.Get(FString()).ToLower();
	if (ContextPins.IsSet() && !ContextPins.GetValue().IsEmpty())
	{
		TArray<FBlueprintGraphPin> Resolved;
		for (const FBlueprintPinID& P : ContextPins.GetValue()) { Resolved.Add(ResolvePin(P)); }
		TArray<FString> AllNodeTypes = ListNodeTypes(Graph, Resolved);
		TSet<FString> Seen;
		TArray<FString> Categories;
		for (const FString& N : AllNodeTypes)
		{
			FString Category;
			int32 LastPipe;
			if (N.FindLastChar(TEXT('|'), LastPipe)) { Category = N.Left(LastPipe); }
			if (!Seen.Contains(Category))
			{
				Seen.Add(Category);
				if (Category.ToLower().Contains(FilterLower)) { Categories.Add(Category); }
			}
		}
		return Categories;
	}
	const TMap<FString, TArray<FString>>& Cache = GetNodeTypeCache(Graph);
	TArray<FString> Result;
	for (const auto& Pair : Cache)
	{
		if (Pair.Key.ToLower().Contains(FilterLower)) { Result.Add(Pair.Key); }
	}
	return Result;
}

TArray<FString> UBlueprintToolset::ListComponentEvents(UActorComponent* Component)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return {};
	}
	UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Component->GetOuter());
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not owned by a Blueprint."), *Component->GetName()));
		return {};
	}
	UEdGraph* EventGraph = UBlueprintEditorLibrary::FindEventGraph(Blueprint);
	UBlueprintGraphEditor* Editor = EventGraph ? UBlueprintGraphEditor::GetGraphEditor(EventGraph) : nullptr;
	if (!Editor) { return {}; }
	TArray<FString> Result;
	for (const FName& N : Editor->ListComponentEvents(Component)) { Result.Add(N.ToString()); }
	return Result;
}

UEdGraphNode* UBlueprintToolset::AddComponentBoundEvent(UActorComponent* Component, const FString& EventName, UEdGraph* Graph)
{
	if (!Component || !Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component and Graph must not be null."));
		return nullptr;
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	UEdGraphNode* Node = Editor ? Editor->AddComponentBoundEventNode(Component, FName(*EventName)) : nullptr;
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create bound event %s for %s."), *EventName, *Component->GetName()));
		return nullptr;
	}
	return Node;
}

// -------------------------------------------------------------------------
// Node creation, deletion, layout
// -------------------------------------------------------------------------

FString UBlueprintToolset::GenericNodeCreationMessage(const FString& TypeId)
{
	return FString::Printf(TEXT(
		"Could not create a node of type \"%s\"; it may not be a valid type in this graph. Use FindNodeReferences to find the nodes this graph can create; a node's type id is its Category and PaletteName joined by '|', with spaces removed."),
		*TypeId);
}

FString UBlueprintToolset::VariableTypeIdClassPath(const FString& TypeId)
{
	TArray<FString> Segments;
	TypeId.ParseIntoArray(Segments, TEXT("|"), false);
	if (Segments.Num() < 2) { return FString(); }
	TArray<FString> Middle;
	for (int32 I = 1; I < Segments.Num() - 1; ++I) { Middle.Add(Segments[I]); }
	if (Middle.Num() == 1 && Middle[0].StartsWith(TEXT("/"))) { return Middle[0]; }
	return FString();
}

FString UBlueprintToolset::InaccessibleVariableMessage(const FString& TypeId, const FString& Owner, const FString& Name, bool bIsSet)
{
	return FString::Printf(TEXT("Could not create a node of type \"%s\": \"%s\" exists on \"%s\" but is not %s from a Blueprint graph."),
		*TypeId, *Name, *Owner, bIsSet ? TEXT("writable") : TEXT("readable"));
}

bool UBlueprintToolset::VariableAccessAllowed(UBlueprint* Blueprint, EBlueprintVariableScope Scope, const FString& Name, bool bForWrite)
{
	if (Scope == EBlueprintVariableScope::Local) { return true; }
	return UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(*Name), bForWrite);
}

TArray<FString> UBlueprintToolset::ComponentVariableNames(UBlueprint* Blueprint)
{
	// Gathers every subobject (including inherited native components, which
	// ListMemberVariableNames does not report) via SubobjectDataSubsystem, taking each
	// non-actor entry's SCS variable name once per name.
	TArray<FString> Result;
	TSet<FString> Seen;
	USubobjectDataSubsystem* Subsystem = USubobjectDataSubsystem::Get();
	if (!Subsystem)
	{
		return Result;
	}
	TArray<FSubobjectDataHandle> Handles;
	Subsystem->K2_GatherSubobjectDataForBlueprint(Blueprint, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		const FSubobjectData* Data = Handle.GetData();
		if (!Data || USubobjectDataBlueprintFunctionLibrary::IsActor(*Data))
		{
			continue;
		}
		const FString Name = USubobjectDataBlueprintFunctionLibrary::GetVariableName(*Data).ToString();
		if (!Name.IsEmpty() && !Seen.Contains(Name))
		{
			Seen.Add(Name);
			Result.Add(Name);
		}
	}
	return Result;
}

TOptional<TArray<FString>> UBlueprintToolset::VariableNames(UBlueprint* Blueprint, EBlueprintVariableScope Scope, UEdGraph* Graph, bool bIncludeInherited)
{
	if (Scope == EBlueprintVariableScope::Local)
	{
		if (!Graph)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT(
				"list_variables with scope LOCAL needs the function graph whose local variables to list."));
			return {};
		}
		UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph);
		if (!Editor) { return {}; }
		TArray<FString> Result;
		Editor->ListLocalVariableNames(Result);
		return Result;
	}
	if (Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"list_variables with scope %s does not take a graph. Pass scope LOCAL to list the local variables of \"%s\"."),
			*ScopeName(Scope), *Graph->GetName()));
		return {};
	}
	if (Scope == EBlueprintVariableScope::Component)
	{
		return ComponentVariableNames(Blueprint);
	}
	TArray<FString> Result;
	UBlueprintEditorLibrary::ListMemberVariableNames(Blueprint, Result, bIncludeInherited);
	return Result;
}

void UBlueprintToolset::SelfVariableNames(UBlueprint* Blueprint, UEdGraph* Graph, TArray<TPair<EBlueprintVariableScope, TArray<FString>>>& OutByScope)
{
	OutByScope.Reset();
	TArray<FString> Members;
	UBlueprintEditorLibrary::ListMemberVariableNames(Blueprint, Members, true);
	TArray<FString> Locals;
	if (IsFunctionGraph(Graph))
	{
		Locals = VariableNames(Blueprint, EBlueprintVariableScope::Local, Graph).Get(TArray<FString>());
	}
	OutByScope.Add({EBlueprintVariableScope::Member, Members});
	OutByScope.Add({EBlueprintVariableScope::Component, ComponentVariableNames(Blueprint)});
	OutByScope.Add({EBlueprintVariableScope::Local, Locals});
}

TOptional<UBlueprintToolset::FSelfVariableMatch> UBlueprintToolset::ResolveSelfVariable(UBlueprint* Blueprint, UEdGraph* Graph, const FString& Decoded, bool& bOutRaised)
{
	bOutRaised = false;
	TArray<TPair<EBlueprintVariableScope, TArray<FString>>> ByScope;
	SelfVariableNames(Blueprint, Graph, ByScope);

	TArray<FSelfVariableMatch> Exact;
	for (const auto& Pair : ByScope)
	{
		const bool bMatch = (Pair.Key == EBlueprintVariableScope::Member)
			? MemberMatches(Pair.Value, Decoded)
			: Pair.Value.Contains(Decoded);
		if (bMatch)
		{
			Exact.Add({Decoded, Pair.Key});
		}
	}
	TSet<EBlueprintVariableScope> Families;
	for (const FSelfVariableMatch& M : Exact) { Families.Add(DispatchFamily(M.Scope)); }
	if (Families.Num() > 1)
	{
		TArray<FString> Names;
		for (const FSelfVariableMatch& M : Exact) { Names.AddUnique(ScopeName(M.Scope)); }
		Names.Sort();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("\"%s\" is ambiguous: it names a %s variable. Rename one of them, or create the node with the node-level API."),
			*Decoded, *FString::Join(Names, TEXT(" and a "))));
		bOutRaised = true;
		return {};
	}
	if (Exact.Num() > 0)
	{
		return Exact[0];
	}
	const FString Target = RemoveSpaces(Decoded).ToLower();
	TArray<FSelfVariableMatch> Loose;
	for (const auto& Pair : ByScope)
	{
		for (const FString& Name : Pair.Value)
		{
			if (RemoveSpaces(Name).ToLower() == Target)
			{
				Loose.Add({Name, Pair.Key});
			}
		}
	}
	if (Loose.Num() == 1)
	{
		return Loose[0];
	}
	TArray<FSelfVariableMatch> SpaceFree;
	for (const FSelfVariableMatch& M : Loose)
	{
		if (M.Name.ToLower() == Target) { SpaceFree.Add(M); }
	}
	if (SpaceFree.Num() == 1)
	{
		return SpaceFree[0];
	}
	if (!Loose.IsEmpty())
	{
		TArray<FString> Names;
		for (const FSelfVariableMatch& M : Loose) { Names.AddUnique(M.Name); }
		Names.Sort();
		SortStringsClosestTo(Names, Decoded);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("\"%s\" matches several variables once spaces are ignored: %s. Use the exact name."),
			*Decoded, *SummarizeOptions(Names, TEXT("call ListVariables"))));
		bOutRaised = true;
		return {};
	}
	return {};
}

FString UBlueprintToolset::UnresolvedVariableMessage(const FString& TypeId, UBlueprint* Blueprint, UEdGraph* Graph)
{
	FString Segment = TypeId;
	int32 LastPipe;
	if (TypeId.FindLastChar(TEXT('|'), LastPipe)) { Segment = TypeId.Mid(LastPipe + 1); }
	if (!Segment.StartsWith(TEXT("Get")) && !Segment.StartsWith(TEXT("Set")))
	{
		return GenericNodeCreationMessage(TypeId);
	}
	const bool bIsSet = Segment.StartsWith(TEXT("Set"));
	const FString Decoded = Segment.Mid(3);
	if (!Blueprint)
	{
		return FString::Printf(TEXT("Could not create a node of type \"%s\": \"%s\" is not a member variable, component, or local variable of \"%s\"."),
			*TypeId, *Decoded, Graph ? *Graph->GetName() : TEXT(""));
	}
	TArray<TPair<EBlueprintVariableScope, TArray<FString>>> ByScope;
	SelfVariableNames(Blueprint, Graph, ByScope);
	TSet<FString> Candidates;
	for (const auto& Pair : ByScope)
	{
		for (const FString& Name : Pair.Value)
		{
			if (Pair.Key == EBlueprintVariableScope::Member && Name.StartsWith(TEXT("/"))) { continue; }
			if (VariableAccessAllowed(Blueprint, Pair.Key, Name, bIsSet)) { Candidates.Add(Name); }
		}
	}
	TArray<FString> Sorted = Candidates.Array();
	Sorted.Sort();
	SortStringsClosestTo(Sorted, Decoded);
	const FString HowToList = TEXT("call FindNodeReferences(graph, '<partial name>') to search for it");
	return FString::Printf(TEXT("Could not create a node of type \"%s\": \"%s\" is not a member variable, component, or local variable of \"%s\". Available: %s"),
		*TypeId, *Decoded, *Blueprint->GetName(), *SummarizeOptions(Sorted, HowToList));
}

UEdGraphNode* UBlueprintToolset::CreateVariableNode(UBlueprintGraphEditor* GraphEditor, const FString& TypeId, UBlueprint* Blueprint, UEdGraph* Graph, bool& bOutRaised)
{
	bOutRaised = false;
	FString Segment = TypeId;
	int32 LastPipe;
	if (TypeId.FindLastChar(TEXT('|'), LastPipe)) { Segment = TypeId.Mid(LastPipe + 1); }
	bool bIsSet;
	if (Segment.StartsWith(TEXT("Set"))) { bIsSet = true; }
	else if (Segment.StartsWith(TEXT("Get"))) { bIsSet = false; }
	else { return nullptr; }
	const FString ClassPath = VariableTypeIdClassPath(TypeId);
	const FString Decoded = Segment.Mid(3);

	auto AddMember = [&](const FString& Name, const FString& OwnerPath) -> UEdGraphNode*
	{
		return bIsSet ? (UEdGraphNode*)GraphEditor->AddSetMemberVariableNode(FName(*Name), OwnerPath)
			: (UEdGraphNode*)GraphEditor->AddGetMemberVariableNode(FName(*Name), OwnerPath);
	};

	if (!ClassPath.IsEmpty())
	{
		UClass* Owner = FindObject<UClass>(nullptr, *ClassPath);
		if (!Owner) { Owner = LoadObject<UClass>(nullptr, *ClassPath); }
		if (Owner)
		{
			TOptional<bool> CanAccess = UBlueprintEditorLibrary::CanUserAccessClassVariable(Owner, FName(*Decoded), bIsSet);
			if (CanAccess.IsSet() && !CanAccess.GetValue())
			{
				UKismetSystemLibrary::RaiseScriptError(InaccessibleVariableMessage(TypeId, Owner->GetName(), Decoded, bIsSet));
				bOutRaised = true;
				return nullptr;
			}
		}
		return AddMember(Decoded, ClassPath);
	}
	if (!Blueprint)
	{
		return nullptr;
	}
	bool bResolveRaised = false;
	TOptional<FSelfVariableMatch> Match = ResolveSelfVariable(Blueprint, Graph, Decoded, bResolveRaised);
	if (bResolveRaised) { bOutRaised = true; return nullptr; }
	if (!Match.IsSet())
	{
		return nullptr;
	}
	if (!VariableAccessAllowed(Blueprint, Match->Scope, Match->Name, bIsSet))
	{
		UKismetSystemLibrary::RaiseScriptError(InaccessibleVariableMessage(TypeId, Blueprint->GetName(), Match->Name, bIsSet));
		bOutRaised = true;
		return nullptr;
	}
	if (Match->Scope == EBlueprintVariableScope::Local)
	{
		return bIsSet ? (UEdGraphNode*)GraphEditor->AddSetLocalVariableNode(FName(*Match->Name))
			: (UEdGraphNode*)GraphEditor->AddGetLocalVariableNode(FName(*Match->Name));
	}
	if (Match->Name.StartsWith(TEXT("/")) && Match->Name.Contains(TEXT(".")))
	{
		FString OwnerPath, MemberName;
		Match->Name.Split(TEXT("."), &OwnerPath, &MemberName, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		return AddMember(MemberName, OwnerPath);
	}
	return AddMember(Match->Name, FString());
}

FString UBlueprintToolset::CreateNodeRefusal(UEdGraph* Graph, const FString& Reference, const FString& LibraryError)
{
	const FString Trimmed = Reference.TrimStartAndEnd();
	if (LibraryError.Contains(GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, CreateEntryPoint).ToString() + TEXT("("), ESearchCase::CaseSensitive))
	{
		return ToolsetSpelling(LibraryError);
	}
	const FString AddEventName = GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, AddEvent).ToString();
	const FString FindNodeReferencesName = GET_FUNCTION_NAME_CHECKED(UBlueprintToolset, FindNodeReferences).ToString();
	if (Trimmed.StartsWith(CustomEventPrefix, ESearchCase::CaseSensitive))
	{
		return FString::Printf(TEXT("Palette type ids are not accepted; \"%s\" is a custom event, so add it with %s, passing \"%s\"."),
			*Trimmed, *AddEventName, *Trimmed.Mid(EventPrefix.Len()));
	}
	if (Trimmed.StartsWith(EventPrefix, ESearchCase::CaseSensitive))
	{
		return FString::Printf(TEXT("Palette type ids are not accepted; \"%s\" is an event, so add it with %s, passing the event's name (for example \"ReceiveBeginPlay\") or the entry reference that %s returns."),
			*Trimmed, *AddEventName, *FindNodeReferencesName);
	}
	if (Trimmed.StartsWith(DispatcherPrefix, ESearchCase::CaseSensitive))
	{
		return FString::Printf(TEXT("Palette type ids are not accepted; \"%s\" is a dispatcher event, so add it with %s, passing the entry reference that %s returns for the dispatcher's event."),
			*Trimmed, *AddEventName, *FindNodeReferencesName);
	}
	if (Trimmed.StartsWith(TEXT("Timeline|"), ESearchCase::CaseSensitive))
	{
		return ToolsetSpelling(FString::Printf(TEXT("\"%s\" is a declaration; create it with %s."), *Trimmed, *GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, AddTimeline).ToString()));
	}
	if (Trimmed.StartsWith(TEXT("AddComponent|"), ESearchCase::CaseSensitive))
	{
		return ToolsetSpelling(FString::Printf(TEXT("\"%s\" is a declaration; create it with %s."), *Trimmed, *GET_FUNCTION_NAME_CHECKED(UBlueprintEditorLibrary, AddComponentNode).ToString()));
	}
	if (Trimmed.StartsWith(VariablePrefix, ESearchCase::CaseSensitive))
	{
		FString Segment = Trimmed;
		int32 LastPipe;
		if (Trimmed.FindLastChar(TEXT('|'), LastPipe)) { Segment = Trimmed.Mid(LastPipe + 1); }
		const bool bIsSet = Segment.StartsWith(TEXT("Set"));
		const FString Name = (bIsSet || Segment.StartsWith(TEXT("Get"))) ? Segment.Mid(3) : TEXT("<Variable>");
		const FString Suggested = UE::BlueprintReferences::MakeReference(bIsSet ? UE::BlueprintReferences::EReferenceVerb::Set : UE::BlueprintReferences::EReferenceVerb::None,
			FString(UE::BlueprintReferences::SelfOwner) + UE::BlueprintReferences::MemberSeparator + Name);
		return FString::Printf(TEXT("Palette type ids are not accepted; spell a variable as a reference such as \"%s\"."), *Suggested);
	}
	if (Trimmed == ParentCallNode)
	{
		return FString::Printf(TEXT("Palette type ids are not accepted; call the parent function with \"%s%s%s\"."),
			UE::BlueprintReferences::ParentOwner, UE::BlueprintReferences::MemberSeparator, *Graph->GetName());
	}
	int32 PipeIndex = INDEX_NONE;
	if (Trimmed.FindChar(TEXT('|'), PipeIndex))
	{
		TArray<FString> Matches;
		for (const FBlueprintNodeReferenceMatch& Match : UE::BlueprintReferences::FindReferencesForPaletteEntry(*Graph, Trimmed))
		{
			Matches.AddUnique(Match.Reference);
		}
		if (!Matches.IsEmpty())
		{
			return FString::Printf(TEXT("Palette type ids are not accepted; matching references: %s"),
				*SummarizeOptions(Matches, FString::Printf(TEXT("call %s to search them"), *FindNodeReferencesName)));
		}
		// A palette id leads with a category; a member reference's owner holds a '.' or an asset path's '/' before any '|'.
		const FString Leading = Trimmed.Left(PipeIndex);
		if (PipeIndex > 0 && !Leading.Contains(UE::BlueprintReferences::MemberSeparator) && !Leading.Contains(UE::BlueprintReferences::AssetPathMark))
		{
			return FString::Printf(TEXT("No reference matches the palette id \"%s\"; use %s to find the node's reference. Read as a reference: %s"),
				*Trimmed, *FindNodeReferencesName, *ToolsetSpelling(LibraryError));
		}
	}
	return ToolsetSpelling(LibraryError);
}

UEdGraphNode* UBlueprintToolset::CreateNode(UEdGraph* Graph, const FString& Reference, const FIntPoint& Pos)
{
	if (!RequirePaletteGraph(Graph))
	{
		return nullptr;
	}
	// The library goes first: a family reference such as "InstancedStruct|<Function>" is shaped like a palette id.
	FString Error;
	UEdGraphNode* Node = UE::BlueprintReferences::CreateNodeFromReference(*Graph, Reference, FVector2D(Pos.X, Pos.Y), Error);
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(CreateNodeRefusal(Graph, Reference, Error));
		return nullptr;
	}
	// Some spawners snap Location to the editor grid; the tool places nodes exactly where asked.
	UBlueprintEditorLibrary::SetNodePos(Node, Pos);
	return Node;
}

UEdGraphNode* UBlueprintToolset::CreateNodeByPaletteId(UEdGraph* Graph, const FString& TypeId, const FIntPoint& Pos, UClass* DeclaringClass)
{
	if (!RequirePaletteGraph(Graph))
	{
		return nullptr;
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Could not create graph editor."));
		return nullptr;
	}
	UEdGraphNode* Node = nullptr;
	const FVector2D Location(Pos.X, Pos.Y);
	if (TypeId.StartsWith(DispatcherPrefix))
	{
		const FString DispatcherName = TypeId.Mid(DispatcherPrefix.Len());
		Node = Editor->AddDispatcherEventNode(FName(*DispatcherName), DeclaringClass);
	}
	else if (TypeId.StartsWith(CustomEventPrefix))
	{
		const FString CustomName = TypeId.Mid(CustomEventPrefix.Len());
		Node = Editor->AddCustomEventNode(CustomName);
	}
	else if (TypeId == ParentCallNode)
	{
		Node = Editor->AddParentFunctionCallNode(Location);
	}
	else if (TypeId.StartsWith(VariablePrefix))
	{
		UBlueprint* Blueprint = Cast<UBlueprint>(Graph->GetOuter());
		bool bRaised = false;
		Node = CreateVariableNode(Editor, TypeId, Blueprint, Graph, bRaised);
		if (bRaised) { return nullptr; }
		if (!Node)
		{
			Node = Editor->CreateNodeFromName(TypeId, Location, {}, DeclaringClass);
		}
		if (!Node)
		{
			if (!VariableTypeIdClassPath(TypeId).IsEmpty())
			{
				UKismetSystemLibrary::RaiseScriptError(GenericNodeCreationMessage(TypeId));
			}
			else
			{
				UKismetSystemLibrary::RaiseScriptError(UnresolvedVariableMessage(TypeId, Blueprint, Graph));
			}
			return nullptr;
		}
	}
	else
	{
		const FString ResolvedTypeId = CanonicalizeTypeId(Graph, TypeId);
		const FString* MacroPath = GetMacros(Graph).Find(ResolvedTypeId);
		if (MacroPath)
		{
			Node = Editor->AddMacroNode(*MacroPath);
		}
		else
		{
			Node = Editor->CreateNodeFromName(ResolvedTypeId, Location, {}, DeclaringClass);
		}
	}
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(GenericNodeCreationMessage(TypeId));
		return nullptr;
	}
	UBlueprintEditorLibrary::SetNodePos(Node, Pos);
	return Node;
}

void UBlueprintToolset::DeleteNode(UEdGraphNode* Node)
{
	UK2Node* K2Node = Cast<UK2Node>(Node);
	if (!K2Node)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Node %s is not a valid node."), *NodeTitleString(Node)));
		return;
	}
	UEdGraph* Graph = Node->GetGraph();
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not create graph editor for graph: %s"), Graph ? *Graph->GetName() : TEXT("")));
		return;
	}
	TArray<UK2Node*> ToRemove { K2Node };
	Editor->RemoveNodes(ToRemove);
}

FBlueprintPinID UBlueprintToolset::AddNodePin(UEdGraphNode* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return FBlueprintPinID();
	}
	UEdGraph* Graph = Node->GetGraph();
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not get graph editor for node: %s"), *NodeTitleString(Node)));
		return FBlueprintPinID();
	}
	TSet<FName> PinsBefore;
	for (const FBlueprintGraphPin& P : ListPins(Node, EGPD_Input)) { PinsBefore.Add(UBlueprintGraphPinLibrary::GetPinName(P)); }
	for (const FBlueprintGraphPin& P : ListPins(Node, EGPD_Output)) { PinsBefore.Add(UBlueprintGraphPinLibrary::GetPinName(P)); }
	if (!Editor->AddNodePin(Node))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Node \"%s\" does not support adding pins."), *NodeTitleString(Node)));
		return FBlueprintPinID();
	}
	TArray<FBlueprintGraphPin> AllPins = ListPins(Node, EGPD_Input);
	AllPins.Append(ListPins(Node, EGPD_Output));
	for (const FBlueprintGraphPin& P : AllPins)
	{
		if (!PinsBefore.Contains(UBlueprintGraphPinLibrary::GetPinName(P)))
		{
			return PinToId(P);
		}
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("add_node_pin succeeded but no new pin found on node \"%s\""), *NodeTitleString(Node)));
	return FBlueprintPinID();
}

void UBlueprintToolset::RemoveNodePin(UEdGraphNode* Node, const FBlueprintPinID& Pin)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	UEdGraph* Graph = Node->GetGraph();
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not get graph editor for node: %s"), *NodeTitleString(Node)));
		return;
	}
	FBlueprintGraphPin Resolved = ResolvePin(Pin);
	if (!Editor->RemoveNodePin(Node, Resolved))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Could not remove pin from node \"%s\" -- node type may not support removal, or minimum pin count reached."), *NodeTitleString(Node)));
	}
}

void UBlueprintToolset::RetargetNodeClass(UEdGraphNode* Node, UClass* OldClass, UClass* NewClass)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	UEdGraph* Graph = Node->GetGraph();
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Could not get graph editor."));
		return;
	}
	if (!Editor->RetargetNodeClass(Node, OldClass, NewClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Could not retarget %s: node type is unsupported or does not reference old_class."), *Node->GetClass()->GetName()));
	}
}

void UBlueprintToolset::SetNodePosition(UEdGraphNode* Node, const FIntPoint& Pos)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	UBlueprintEditorLibrary::SetNodePos(Node, Pos);
	if (UBlueprintEditorLibrary::GetNodePos(Node) != Pos)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set position of node %s to (%d, %d)."), *NodeTitleString(Node), Pos.X, Pos.Y));
	}
}

void UBlueprintToolset::ArrangeGraphLayered(UEdGraph* Graph, TOptional<TArray<UEdGraphNode*>> PinnedNodes, UEdGraphNode* RestrictToIslandOf)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return;
	}
	TArray<UEdGraphNode*> Entries;
	for (UEdGraphNode* Node : FindNodes(Graph))
	{
		bool bHasExecOutput = false;
		bool bHasExecInput = false;
		TArray<FBlueprintGraphPin> AllPins = ListPins(Node, EGPD_Input);
		AllPins.Append(ListPins(Node, EGPD_Output));
		for (const FBlueprintGraphPin& Pin : AllPins)
		{
			if (UBlueprintGraphPinLibrary::GetPinTypeDisplayString(Pin).ToString() != TEXT("Exec")) { continue; }
			if (UBlueprintGraphPinLibrary::GetPinDirection(Pin) == EGPD_Output) { bHasExecOutput = true; }
			else { bHasExecInput = true; break; }
		}
		if (bHasExecOutput && !bHasExecInput) { Entries.Add(Node); }
	}
	TArray<FString> PinnedPaths;
	const TArray<UEdGraphNode*> PinnedNodesArray = PinnedNodes.Get(TArray<UEdGraphNode*>());
	for (UEdGraphNode* Node : PinnedNodesArray)
	{
		if (Node) { PinnedPaths.Add(Node->GetPathName()); }
	}
	const FString Error = UEditorToolsetBlueprintLayoutLibrary::ArrangeGraphLayered(Graph, Entries, PinnedPaths, RestrictToIslandOf);
	if (!Error.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not arrange the graph: %s"), *Error));
	}
}

void UBlueprintToolset::ArrangeNodes(UEdGraph* Graph, const TArray<UEdGraphNode*>& Nodes)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return;
	}
	if (Nodes.Num() <= 1)
	{
		return;
	}
	const TSet<UEdGraphNode*> ToArrange(Nodes);
	TArray<UEdGraphNode*> Pinned;
	for (UEdGraphNode* Node : FindNodes(Graph))
	{
		if (!ToArrange.Contains(Node))
		{
			Pinned.Add(Node);
		}
	}

	// A selection disconnected from every other node has no anchor to place it near, so the layout
	// engine plants it at a fresh band position instead of near its current one. Re-anchor the
	// result to Nodes[0]'s original position afterward in that case, preserving the relative
	// layout just computed for the rest of the selection.
	TOptional<FIntPoint> OriginalAnchor;
	if (!Pinned.IsEmpty() && !Nodes.ContainsByPredicate([&ToArrange](UEdGraphNode* Node)
		{
			TArray<FBlueprintGraphPin> AllPins = ListPins(Node, EGPD_Input);
			AllPins.Append(ListPins(Node, EGPD_Output));
			for (const FBlueprintGraphPin& Pin : AllPins)
			{
				for (const FBlueprintGraphPin& Connected : UBlueprintGraphPinLibrary::ListConnectedPins(Pin))
				{
					if (!ToArrange.Contains(UBlueprintGraphPinLibrary::GetOwningNode(Connected)))
					{
						return true;
					}
				}
			}
			return false;
		}))
	{
		OriginalAnchor = GetNodeInfo(Nodes[0]).Position;
	}

	ArrangeGraphLayered(Graph, TOptional<TArray<UEdGraphNode*>>(MoveTemp(Pinned)), nullptr);

	if (OriginalAnchor.IsSet())
	{
		const FIntPoint Offset = OriginalAnchor.GetValue() - GetNodeInfo(Nodes[0]).Position;
		for (UEdGraphNode* Node : Nodes)
		{
			SetNodePosition(Node, GetNodeInfo(Node).Position + Offset);
		}
	}
}

// -------------------------------------------------------------------------
// Comment boxes
// -------------------------------------------------------------------------

UEdGraphNode_Comment* UBlueprintToolset::AddCommentBox(UEdGraph* Graph, const FString& CommentText, TOptional<TArray<UEdGraphNode*>> Nodes, TOptional<FBox2D> Rect, int32 Padding)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return nullptr;
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Could not get graph editor."));
		return nullptr;
	}
	UEdGraphNode_Comment* Comment = nullptr;
	const TArray<UEdGraphNode*> NodeArray = Nodes.Get(TArray<UEdGraphNode*>());
	if (!NodeArray.IsEmpty())
	{
		TArray<UK2Node*> K2Nodes;
		for (UEdGraphNode* Node : NodeArray)
		{
			if (UK2Node* K2Node = Cast<UK2Node>(Node)) { K2Nodes.Add(K2Node); }
		}
		Comment = Editor->AddCommentToNodes(CommentText, K2Nodes, Padding);
	}
	else
	{
		if (!Rect.IsSet())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("add_comment_box needs either nodes to wrap or a rect for a standalone box"));
			return nullptr;
		}
		const FBox2D& R = Rect.GetValue();
		const double Width = R.Max.X - R.Min.X;
		const double Height = R.Max.Y - R.Min.Y;
		const FVector2D Size(Width > 0 ? Width : 400.0, Height > 0 ? Height : 200.0);
		Comment = Editor->AddCommentNode(CommentText, FVector2D(R.Min.X, R.Min.Y), Size);
	}
	if (!Comment)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to create comment box"));
	}
	return Comment;
}

TArray<UEdGraphNode*> UBlueprintToolset::GetNodesInCommentBox(UEdGraphNode_Comment* CommentBox)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return {};
	}
	TArray<UEdGraphNode*> Result;
	for (UK2Node* Node : UBlueprintEditorLibrary::GetNodesInComment(CommentBox)) { Result.Add(Node); }
	return Result;
}

TArray<UEdGraphNode_Comment*> UBlueprintToolset::ListCommentBoxes(UEdGraph* Graph)
{
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Graph must not be null."));
		return {};
	}
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph);
	return Editor ? Editor->ListCommentNodes() : TArray<UEdGraphNode_Comment*>();
}

void UBlueprintToolset::RemoveCommentBox(UEdGraphNode_Comment* CommentBox)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return;
	}
	UEdGraph* Graph = CommentBox->GetGraph();
	if (UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditor(Graph))
	{
		Editor->RemoveCommentNode(CommentBox);
	}
}

FString UBlueprintToolset::GetCommentBoxText(UEdGraphNode_Comment* CommentBox)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return FString();
	}
	return UBlueprintEditorLibrary::GetCommentText(CommentBox);
}

void UBlueprintToolset::SetCommentBoxText(UEdGraphNode_Comment* CommentBox, const FString& Text)
{
	if (!CommentBox)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CommentBox must not be null."));
		return;
	}
	UBlueprintEditorLibrary::SetCommentText(CommentBox, Text);
}

// -------------------------------------------------------------------------
// Node notes
// -------------------------------------------------------------------------

FString UBlueprintToolset::GetNodeNote(UEdGraphNode* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return FString();
	}
	if (!RejectCommentBox(Node, TEXT("get_node_note"), TEXT("get_comment_box_text")))
	{
		return FString();
	}
	return UBlueprintEditorLibrary::GetNodeComment(Node);
}

void UBlueprintToolset::SetNodeNote(UEdGraphNode* Node, const FString& Text)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	if (!RejectCommentBox(Node, TEXT("set_node_note"), TEXT("set_comment_box_text")))
	{
		return;
	}
	UBlueprintEditorLibrary::SetNodeComment(Node, Text);
}

bool UBlueprintToolset::IsNodeNotePinned(UEdGraphNode* Node)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return false;
	}
	if (!RejectCommentBox(Node, TEXT("is_node_note_pinned")))
	{
		return false;
	}
	return UBlueprintEditorLibrary::IsNodeCommentPinned(Node);
}

void UBlueprintToolset::SetNodeNotePinned(UEdGraphNode* Node, bool bPinned)
{
	if (!Node)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Node must not be null."));
		return;
	}
	if (!RejectCommentBox(Node, TEXT("set_node_note_pinned")))
	{
		return;
	}
	UBlueprintEditorLibrary::SetNodeCommentPinned(Node, bPinned);
}

// -------------------------------------------------------------------------
// Pins
// -------------------------------------------------------------------------

void UBlueprintToolset::ConnectPins(const FBlueprintPinID& OutputPin, const FBlueprintPinID& InputPin)
{
	FBlueprintGraphPin Out = ResolvePin(OutputPin);
	FBlueprintGraphPin In = ResolvePin(InputPin);
	if (UBlueprintGraphPinLibrary::TryCreateConnection(Out, In))
	{
		return;
	}
	UEdGraphNode* OutNode = UBlueprintGraphPinLibrary::GetOwningNode(Out);
	UEdGraphNode* InNode = UBlueprintGraphPinLibrary::GetOwningNode(In);
	const auto ObjectClass = [](const FBlueprintGraphPin& Pin) -> const UClass*
	{
		const FEdGraphPinType Type = UBlueprintGraphPinLibrary::GetPinType(Pin);
		const bool bObject = Type.PinCategory == UEdGraphSchema_K2::PC_Object || Type.PinCategory == UEdGraphSchema_K2::PC_Interface;
		return bObject && !Type.IsContainer() ? Cast<UClass>(Type.PinSubCategoryObject.Get()) : nullptr;
	};
	const UClass* Produced = ObjectClass(Out);
	const UClass* Needed = ObjectClass(In);
	if (Produced && Needed && Needed != Produced && Needed->IsChildOf(Produced))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not connect \"%s\".%s to \"%s\".%s: the input needs a %s, a subclass of the output's class. ")
			TEXT("Insert a cast between them: CreateNode with the reference \"%s\", then connect the output to its Object input and its typed output to the input."),
			*NodeTitleString(OutNode), *PinLabel(Out, OutputPin), *NodeTitleString(InNode), *PinLabel(In, InputPin), *UE::BlueprintReferences::GetTypeReference(*Needed),
			*UE::BlueprintReferences::MakeReference(UE::BlueprintReferences::EReferenceVerb::Cast, UE::BlueprintReferences::GetTypeReference(*Needed))));
		return;
	}
	const bool bOutIsExec = UBlueprintGraphPinLibrary::GetPinTypeDisplayString(Out).ToString() == TEXT("Exec");
	const bool bInIsExec = UBlueprintGraphPinLibrary::GetPinTypeDisplayString(In).ToString() == TEXT("Exec");
	FString Reason;
	if (bOutIsExec != bInIsExec)
	{
		Reason = TEXT("One pin carries execution flow and the other carries data; execution pins connect only to execution pins, and data pins only to data pins.");
	}
	else
	{
		Reason = TEXT("The pins exist but cannot be connected: their types are incompatible, or both pins are the same direction (a connection needs one output and one input).");
	}
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Could not connect \"%s\".%s to \"%s\".%s. %s"),
		*NodeTitleString(OutNode), *PinLabel(Out, OutputPin), *NodeTitleString(InNode), *PinLabel(In, InputPin), *Reason));
	Lines.Add(FString::Printf(TEXT("Pins on \"%s\": %s"), *NodeTitleString(OutNode), *DescribeNodePins(OutNode, &OutputPin)));
	if (InNode != OutNode)
	{
		Lines.Add(FString::Printf(TEXT("Pins on \"%s\": %s"), *NodeTitleString(InNode), *DescribeNodePins(InNode, &InputPin)));
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Join(Lines, TEXT("\n")));
}

void UBlueprintToolset::DisconnectPins(const FBlueprintPinID& OutputPin, const FBlueprintPinID& InputPin)
{
	FBlueprintGraphPin Out = ResolvePin(OutputPin);
	FBlueprintGraphPin In = ResolvePin(InputPin);
	bool bConnected = false;
	for (const FBlueprintGraphPin& Connected : UBlueprintGraphPinLibrary::ListConnectedPins(Out))
	{
		if (UBlueprintGraphPinLibrary::IsSameNativePin(Connected, In)) { bConnected = true; break; }
	}
	if (!bConnected)
	{
		UEdGraphNode* OutNode = UBlueprintGraphPinLibrary::GetOwningNode(Out);
		UEdGraphNode* InNode = UBlueprintGraphPinLibrary::GetOwningNode(In);
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("\"%s\".%s and \"%s\".%s are not connected."),
			*NodeTitleString(OutNode), *PinLabel(Out, OutputPin), *NodeTitleString(InNode), *PinLabel(In, InputPin)));
		Lines.Add(FString::Printf(TEXT("Connections on \"%s\": %s"), *NodeTitleString(OutNode), *DescribeNodeConnections(OutNode, &OutputPin)));
		if (InNode != OutNode)
		{
			Lines.Add(FString::Printf(TEXT("Connections on \"%s\": %s"), *NodeTitleString(InNode), *DescribeNodeConnections(InNode, &InputPin)));
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Join(Lines, TEXT("\n")));
		return;
	}
	UBlueprintGraphPinLibrary::BreakSinglePinLink(Out, In);
}

void UBlueprintToolset::SetPinValue(const FBlueprintPinID& Pin, const FString& Value)
{
	FBlueprintGraphPin P = ResolvePin(Pin);
	if (!UBlueprintGraphPinLibrary::SetPinValue(P, Value))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not set value \"%s\" on pin %s."), *Value, *UBlueprintGraphPinLibrary::GetPinName(P).ToString()));
	}
}

FString UBlueprintToolset::GetPinValue(const FBlueprintPinID& Pin)
{
	return UBlueprintGraphPinLibrary::GetPinValue(ResolvePin(Pin));
}

// -------------------------------------------------------------------------
// Parent class / interfaces
// -------------------------------------------------------------------------

UClass* UBlueprintToolset::GetParent(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	return UBlueprintEditorLibrary::GetBlueprintParentClass(Blueprint);
}

void UBlueprintToolset::SetParent(UBlueprint* Blueprint, UClass* ParentClass)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!UBlueprintEditorLibrary::CanReparentBlueprint(Blueprint, ParentClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"%s is not a valid parent for %s. A parent must be compatible with the Blueprint type (Actor, component, anim, etc.) and be a non-interface, non-deprecated base class."),
			ParentClass ? *ParentClass->GetName() : TEXT("null"), *Blueprint->GetName()));
		return;
	}
	UBlueprintEditorLibrary::ReparentBlueprint(Blueprint, ParentClass);
	InvalidateNodeTypeCache(Blueprint);
}

void UBlueprintToolset::AddInterface(UBlueprint* Blueprint, UClass* InterfaceClass)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (ListInterfaces(Blueprint, false).Contains(InterfaceClass))
	{
		return;
	}
	if (!UBlueprintEditorLibrary::ImplementInterface(Blueprint, InterfaceClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Could not implement interface \"%s\" on %s. It may not be a Blueprint-implementable interface."),
			InterfaceClass ? *InterfaceClass->GetName() : TEXT("null"), *Blueprint->GetName()));
		return;
	}
	InvalidateNodeTypeCache(Blueprint);
}

void UBlueprintToolset::RemoveInterface(UBlueprint* Blueprint, UClass* InterfaceClass, bool bPreserveFunctions)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!UBlueprintEditorLibrary::RemoveImplementedInterface(Blueprint, InterfaceClass, bPreserveFunctions))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s does not implement interface \"%s\"."),
			*Blueprint->GetName(), InterfaceClass ? *InterfaceClass->GetName() : TEXT("null")));
		return;
	}
	InvalidateNodeTypeCache(Blueprint);
}

TArray<UClass*> UBlueprintToolset::ListInterfaces(UBlueprint* Blueprint, bool bIncludeInherited)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	return UBlueprintEditorLibrary::ListImplementedInterfaces(Blueprint, bIncludeInherited);
}

// -------------------------------------------------------------------------
// Variables
// -------------------------------------------------------------------------

UObject* UBlueprintToolset::ResolveEnumOrStruct(const FString& TypeName)
{
	if (TypeName.StartsWith(TEXT("/")))
	{
		UObject* Obj = StaticLoadObject(UObject::StaticClass(), nullptr, *TypeName);
		if (Cast<UEnum>(Obj) || Cast<UScriptStruct>(Obj)) { return Obj; }
		return nullptr;
	}
	if (UEnum* Enum = FindFirstObject<UEnum>(*TypeName)) { return Enum; }
	if (UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*TypeName)) { return Struct; }

	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	for (const TCHAR* ClassName : { TEXT("UserDefinedEnum"), TEXT("UserDefinedStruct") })
	{
		const FTopLevelAssetPath ClassPath(TEXT("/Script/Engine"), ClassName);
		TArray<FAssetData> Assets;
		Registry.GetAssetsByClass(ClassPath, Assets, false);
		for (const FAssetData& Asset : Assets)
		{
			if (Asset.AssetName.ToString() == TypeName)
			{
				UObject* Loaded = Asset.GetAsset();
				if (Cast<UEnum>(Loaded) || Cast<UScriptStruct>(Loaded)) { return Loaded; }
			}
		}
	}
	return nullptr;
}

TOptional<FEdGraphPinType> UBlueprintToolset::MakeVariableType(const FString& TypeName, TOptional<EBlueprintContainerType> ContainerType, bool bForParam)
{
	const auto RefuseByRef = [&TypeName, bForParam]()
	{
		UKismetSystemLibrary::RaiseScriptError(bForParam
			? FString::Printf(TEXT("Type \"%s\" ends in \" (by ref)\". Spell the type without it, and set Options.bPassByReference to pass the param by reference."), *TypeName)
			: FString::Printf(TEXT("Type \"%s\" ends in \" (by ref)\", which a variable cannot be. Spell the type without it."), *TypeName));
	};

	// Recognised before either parsing path, so a shorthand that only the fallback reads, such as "int (by ref)", is refused the same way as type words.
	if (TypeName.EndsWith(TEXT(" (by ref)"), ESearchCase::IgnoreCase))
	{
		RefuseByRef();
		return {};
	}

	FEdGraphPinType Read;
	FString WordingError;
	if (UE::BlueprintReferences::PinTypeFromText(TypeName, Read, WordingError))
	{
		if (Read.bIsReference)
		{
			RefuseByRef();
			return {};
		}
		if (Read.IsContainer() && ContainerType.IsSet())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
				"Type \"%s\" already names a container, and Options.ContainerType asks for another. Leave ContainerType unset, or spell only the element type."),
				*TypeName));
			return {};
		}
		if (!CheckBlueprintType(Read.PinSubCategoryObject.Get(), TypeName) || !CheckBlueprintType(Read.PinValueType.TerminalSubCategoryObject.Get(), TypeName))
		{
			return {};
		}
		return Read;
	}

	FString Normalized = TypeName.ToLower();
	if (Normalized == TEXT("float")) { Normalized = TEXT("real"); }

	static const TSet<FString> BasicTypes = { TEXT("bool"), TEXT("int"), TEXT("byte"), TEXT("real"), TEXT("name"), TEXT("string"), TEXT("text") };
	if (BasicTypes.Contains(Normalized))
	{
		return UBlueprintEditorLibrary::GetBasicTypeByName(FName(*Normalized));
	}

	if (Normalized == TEXT("vector")) { return UBlueprintEditorLibrary::GetStructType(TBaseStructure<FVector>::Get()); }
	if (Normalized == TEXT("rotator")) { return UBlueprintEditorLibrary::GetStructType(TBaseStructure<FRotator>::Get()); }
	if (Normalized == TEXT("transform")) { return UBlueprintEditorLibrary::GetStructType(TBaseStructure<FTransform>::Get()); }
	if (Normalized == TEXT("vector2d")) { return UBlueprintEditorLibrary::GetStructType(TBaseStructure<FVector2D>::Get()); }
	if (Normalized == TEXT("linearcolor")) { return UBlueprintEditorLibrary::GetStructType(TBaseStructure<FLinearColor>::Get()); }

	UObject* Resolved = ResolveEnumOrStruct(TypeName);
	if (Resolved)
	{
		FEdGraphPinType PinType = Cast<UEnum>(Resolved)
			? UBlueprintEditorLibrary::GetEnumType(Cast<UEnum>(Resolved))
			: UBlueprintEditorLibrary::GetStructType(Cast<UScriptStruct>(Resolved));
		if (PinType.PinSubCategoryObject.Get() == Resolved)
		{
			return PinType;
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Type \"%s\" resolves to %s but is not usable as a Blueprint variable type (it is not marked BlueprintType)."),
			*TypeName, *Resolved->GetName()));
		return {};
	}
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
		"Unknown type \"%s\". Spell a type as the Blueprint editor words it, such as \"Integer\", \"Float\", \"Boolean\", \"String\", \"Vector Structure\", "
		"\"Actor Object Reference\", \"Pawn Class Reference\", \"Actor Soft Object Reference\", \"Array of Integer\" or \"Map of Name to Float\"; "
		"a native class, struct or enum by its native name, such as \"SceneComponent Object Reference\", and an asset by its /Package/Asset path. "
		"The shorthands bool, int, float, byte, name, string, text, Vector, Rotator, Transform, Vector2D and LinearColor, and the name or object path "
		"of a UEnum or UScriptStruct, are also accepted. Reading it as type words: %s"),
		*TypeName, *WordingError));
	return {};
}

bool UBlueprintToolset::AssertVariableExists(UBlueprint* Blueprint, const FString& VariableName, UEdGraph* Graph)
{
	TOptional<TArray<FString>> NamesOpt = VariableNames(Blueprint, Graph ? EBlueprintVariableScope::Local : EBlueprintVariableScope::Member, Graph);
	if (!NamesOpt.IsSet())
	{
		// VariableNames already raised (e.g. an invalid non-function Graph); stop instead of
		// building a second, misleading "not found" message on top of a fake empty result.
		return false;
	}
	const TArray<FString>& Names = NamesOpt.GetValue();
	if (Names.Contains(VariableName))
	{
		return true;
	}
	TArray<FString> Sorted = Names;
	Sorted.Sort();
	SortStringsClosestTo(Sorted, VariableName);
	const FString Scope = Graph ? FString::Printf(TEXT("graph \"%s\""), *Graph->GetName()) : FString::Printf(TEXT("\"%s\""), *Blueprint->GetName());
	const FString HowToList = Graph ? TEXT("call ListVariables") : TEXT("call ListVariables and ListEventDispatchers");
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Variable \"%s\" not found in %s. Available variables: %s"),
		*VariableName, *Scope, *SummarizeOptions(Sorted, HowToList)));
	return false;
}

bool UBlueprintToolset::VariableCollision(UBlueprint* Blueprint, const FString& Name, const FEdGraphPinType& RequestedType, UEdGraph* Graph, bool& bOutRaised)
{
	bOutRaised = false;
	TOptional<TArray<FString>> NamesOpt = VariableNames(Blueprint, Graph ? EBlueprintVariableScope::Local : EBlueprintVariableScope::Member, Graph);
	if (!NamesOpt.IsSet())
	{
		// VariableNames already raised (e.g. an invalid non-function Graph); surface that as
		// "already raised" so AddVariableWithType stops instead of calling FunctionGraphEditor
		// again and producing a second, redundant raise for the same problem.
		bOutRaised = true;
		return false;
	}
	const TArray<FString>& Names = NamesOpt.GetValue();
	if (!Names.Contains(Name))
	{
		return false;
	}
	TOptional<FEdGraphPinType> ExistingType;
	if (Graph)
	{
		if (UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph))
		{
			ExistingType = Editor->GetLocalVariableType(Name);
		}
	}
	else
	{
		ExistingType = UBlueprintEditorLibrary::GetMemberVariableType(Blueprint, Name);
	}
	if (ExistingType.IsSet() && UBlueprintEditorLibrary::PinTypeToJsonSchema(ExistingType.GetValue(), nullptr) == UBlueprintEditorLibrary::PinTypeToJsonSchema(RequestedType, nullptr))
	{
		return true;
	}
	const FString ExistingDesc = ExistingType.IsSet() ? PinTypeLabel(ExistingType.GetValue()) : FString(TEXT("unknown"));
	TArray<FString> Sorted = Names;
	Sorted.Sort();
	SortStringsClosestTo(Sorted, Name);
	const FString HowToList = Graph ? TEXT("call ListVariables") : TEXT("call ListVariables and ListEventDispatchers");
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
		"Variable \"%s\" already exists as %s, and %s was requested. Reuse it as-is, or add a variable with a unique name. Names already in use: %s"),
		*Name, *ExistingDesc, *PinTypeLabel(RequestedType), *SummarizeOptions(Sorted, HowToList)));
	bOutRaised = true;
	return false;
}

void UBlueprintToolset::AddVariableWithType(UBlueprint* Blueprint, const FString& Name, FEdGraphPinType VarType, const FBlueprintAddVariableOptions& Options)
{
	VarType = ApplyContainer(VarType, Options.ContainerType);
	UEdGraph* Graph = Options.Graph.IsSet() ? Options.Graph.GetValue().Get() : nullptr;
	if (!Graph)
	{
		const TCHAR* Kind = Blueprint->BlueprintType == BPTYPE_FunctionLibrary ? TEXT("Blueprint Function Library")
			: Blueprint->BlueprintType == BPTYPE_Interface ? TEXT("Blueprint Interface")
			: Blueprint->BlueprintType == BPTYPE_MacroLibrary ? TEXT("Blueprint Macro Library")
			: nullptr;
		if (Kind)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" is a %s, which cannot hold member variables.%s"),
				*Blueprint->GetName(), Kind, Blueprint->BlueprintType == BPTYPE_FunctionLibrary
					? TEXT(" Set Options.Graph to add a local variable to one of its functions.") : TEXT("")));
			return;
		}
	}
	const bool bReadOnly = Options.bReadOnly.Get(false);
	if (bReadOnly && Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("bReadOnly is only supported for member variables, not local variables. Omit Graph, or omit bReadOnly."));
		return;
	}
	bool bRaised = false;
	if (VariableCollision(Blueprint, Name, VarType, Graph, bRaised))
	{
		return;
	}
	if (bRaised) { return; }
	if (Graph)
	{
		UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph);
		if (!Editor) { return; }
		if (!Editor->AddLocalVariable(FName(*Name), VarType, FString()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add local variable \"%s\" to graph \"%s\""), *Name, *Graph->GetName()));
			return;
		}
	}
	else if (!UBlueprintEditorLibrary::AddMemberVariable(Blueprint, FName(*Name), VarType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add variable \"%s\" to %s"), *Name, *Blueprint->GetName()));
		return;
	}
	InvalidateNodeTypeCache(Blueprint);
	if (Options.Tooltip.IsSet() && !Options.Tooltip.GetValue().IsEmpty())
	{
		SetVariableTooltip(Blueprint, Name, Options.Tooltip.GetValue(), Graph);
	}
	if (Options.Category.IsSet() && !Options.Category.GetValue().IsEmpty())
	{
		SetVariableCategory(Blueprint, Name, Options.Category.GetValue(), Graph);
	}
	if (bReadOnly)
	{
		SetVariableReadOnly(Blueprint, Name, true);
	}
}

void UBlueprintToolset::AddVariable(UBlueprint* Blueprint, const FString& VariableName, const FString& TypeName, const FBlueprintAddVariableOptions& Options)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	TOptional<FEdGraphPinType> VarType = MakeVariableType(TypeName, Options.ContainerType, false);
	if (!VarType.IsSet()) { return; }
	AddVariableWithType(Blueprint, VariableName, VarType.GetValue(), Options);
}

void UBlueprintToolset::AddStructVariable(UBlueprint* Blueprint, const FString& VariableName, UScriptStruct* StructType, const FBlueprintAddVariableOptions& Options)
{
	if (!Blueprint || !StructType)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint and StructType must not be null."));
		return;
	}
	if (!CheckBlueprintType(StructType))
	{
		return;
	}
	AddVariableWithType(Blueprint, VariableName, UBlueprintEditorLibrary::GetStructType(StructType), Options);
}

void UBlueprintToolset::AddObjectVariable(UBlueprint* Blueprint, const FString& VariableName, UClass* ObjectClass, const FBlueprintAddVariableOptions& Options)
{
	if (!Blueprint || !ObjectClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint and ObjectClass must not be null."));
		return;
	}
	if (!CheckBlueprintType(ObjectClass))
	{
		return;
	}
	AddVariableWithType(Blueprint, VariableName, UBlueprintEditorLibrary::GetObjectReferenceType(ObjectClass), Options);
}

void UBlueprintToolset::ChangeVariableType(UBlueprint* Blueprint, const FString& VariableName, const FString& TypeText)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName))
	{
		return;
	}
	const FName VarName(*VariableName);
	const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, VarName);
	if (VarIndex == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"\"%s\" in \"%s\" is a component, not a member variable, so ChangeVariableType cannot retype it. Pass a member variable from ListVariables that is not a component."),
			*VariableName, *Blueprint->GetName()));
		return;
	}
	if (Blueprint->NewVariables[VarIndex].VarType.PinCategory == UEdGraphSchema_K2::PC_MCDelegate)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"\"%s\" in \"%s\" is an event dispatcher, not a member variable, so ChangeVariableType cannot retype it. Pass a member variable from ListVariables that is not an event dispatcher."),
			*VariableName, *Blueprint->GetName()));
		return;
	}
	const TOptional<FEdGraphPinType> NewType = MakeVariableType(TypeText, {}, false);
	if (!NewType.IsSet())
	{
		return;
	}
	if (Blueprint->NewVariables[VarIndex].VarType == NewType.GetValue())
	{
		return;
	}

	// Loaded Blueprints that inherit the variable hold getters and setters of it too.
	TArray<UBlueprint*> ChildBlueprints;
	for (TObjectIterator<UBlueprint> BlueprintIt; BlueprintIt; ++BlueprintIt)
	{
		if (*BlueprintIt == Blueprint || !BlueprintIt->ParentClass)
		{
			continue;
		}
		TArray<UBlueprint*> Ancestors;
		UBlueprint::GetBlueprintHierarchyFromClass(BlueprintIt->ParentClass, Ancestors);
		if (Ancestors.Contains(Blueprint))
		{
			ChildBlueprints.Add(*BlueprintIt);
		}
	}
	TArray<UBlueprint*> Holders = ChildBlueprints;
	Holders.Add(Blueprint);
	TArray<UK2Node*> VariableNodes;
	for (const UBlueprint* Holder : Holders)
	{
		TArray<UK2Node*> Nodes;
		FBlueprintEditorUtils::GetAllNodesOfClass<UK2Node>(Holder, Nodes);
		VariableNodes.Append(Nodes.FilterByPredicate([&VarName](const UK2Node* Node) { return Node->ReferencesVariable(VarName, nullptr); }));
	}

	UBlueprintEditorLibrary::ChangeMemberVariableType(Blueprint, VarName, NewType.GetValue());
	// The library regenerates the skeleton class before it stores the new type, so regenerate it again
	// for the nodes below to read the new type from it.
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	for (UBlueprint* ChildBlueprint : ChildBlueprints)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(ChildBlueprint);
	}
	const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
	for (UK2Node* VariableNode : VariableNodes)
	{
		Schema->ReconstructNode(*VariableNode, /*bIsBatchRequest=*/true);
	}
	InvalidateNodeTypeCache(Blueprint);
}

TArray<FBlueprintVariableInfo> UBlueprintToolset::ListVariables(UBlueprint* Blueprint, TOptional<EBlueprintVariableScope> Scope, UEdGraph* Graph, bool bIncludeInherited)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	const EBlueprintVariableScope ResolvedScope = Scope.Get(EBlueprintVariableScope::Member);
	if (bIncludeInherited && ResolvedScope != EBlueprintVariableScope::Member)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"list_variables with scope %s does not take include_inherited; MEMBER is the only scope that leaves inherited variables out, so the only one that can be asked for them."),
			*ScopeName(ResolvedScope)));
		return {};
	}
	TOptional<TArray<FString>> NamesOpt = VariableNames(Blueprint, ResolvedScope, Graph, bIncludeInherited);
	if (!NamesOpt.IsSet())
	{
		return {};
	}
	const TArray<FString>& Names = NamesOpt.GetValue();
	TArray<FBlueprintVariableInfo> Result;
	if (ResolvedScope == EBlueprintVariableScope::Local)
	{
		for (const FString& Name : Names)
		{
			FBlueprintVariableInfo Info;
			Info.Name = Name;
			Info.bWritable = true;
			Result.Add(Info);
		}
		return Result;
	}
	for (const FString& Name : Names)
	{
		if (!UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(*Name), false)) { continue; }
		FBlueprintVariableInfo Info;
		Info.Name = Name;
		Info.bWritable = UBlueprintEditorLibrary::CanUserAccessMemberVariable(Blueprint, FName(*Name), true);
		Result.Add(Info);
	}
	return Result;
}

void UBlueprintToolset::SetVariableInstanceEditable(UBlueprint* Blueprint, const FString& VariableName, bool bInstanceEditable)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName)) { return; }
	UBlueprintEditorLibrary::SetBlueprintVariableInstanceEditable(Blueprint, FName(*VariableName), bInstanceEditable);
}

bool UBlueprintToolset::GetVariableReadOnly(UBlueprint* Blueprint, const FString& VariableName)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return false;
	}
	if (!AssertVariableExists(Blueprint, VariableName))
	{
		return false;
	}
	return UBlueprintEditorLibrary::GetBlueprintVariableReadOnly(Blueprint, FName(*VariableName));
}

void UBlueprintToolset::SetVariableReadOnly(UBlueprint* Blueprint, const FString& VariableName, bool bReadOnly)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName))
	{
		return;
	}
	UBlueprintEditorLibrary::SetBlueprintVariableReadOnly(Blueprint, FName(*VariableName), bReadOnly);
	// Whether a setter node is offered depends on this flag, which the cache fingerprint doesn't cover.
	InvalidateNodeTypeCache(Blueprint);
}

EBlueprintVariableReplication UBlueprintToolset::GetVariableReplication(UBlueprint* Blueprint, const FString& VariableName)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return EBlueprintVariableReplication::None;
	}
	if (!AssertVariableExists(Blueprint, VariableName)) { return EBlueprintVariableReplication::None; }
	return UBlueprintEditorLibrary::GetBlueprintVariableReplication(Blueprint, FName(*VariableName));
}

void UBlueprintToolset::SetVariableReplication(UBlueprint* Blueprint, const FString& VariableName, EBlueprintVariableReplication Replication)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName)) { return; }
	UBlueprintEditorLibrary::SetBlueprintVariableReplication(Blueprint, FName(*VariableName), Replication);
	if (Replication == EBlueprintVariableReplication::RepNotify)
	{
		InvalidateNodeTypeCache(Blueprint);
	}
}

FString UBlueprintToolset::GetVariableCategory(UBlueprint* Blueprint, const FString& VariableName, UEdGraph* Graph)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return FString();
	}
	if (!AssertVariableExists(Blueprint, VariableName, Graph)) { return FString(); }
	return UBlueprintEditorLibrary::GetBlueprintVariableCategory(Blueprint, FName(*VariableName), Graph).ToString();
}

void UBlueprintToolset::SetVariableCategory(UBlueprint* Blueprint, const FString& VariableName, const FString& Category, UEdGraph* Graph)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName, Graph)) { return; }
	UBlueprintEditorLibrary::SetBlueprintVariableCategory(Blueprint, FName(*VariableName), FText::FromString(Category), Graph);
}

FString UBlueprintToolset::GetVariableTooltip(UBlueprint* Blueprint, const FString& VariableName, UEdGraph* Graph)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return FString();
	}
	if (!AssertVariableExists(Blueprint, VariableName, Graph)) { return FString(); }
	return UBlueprintEditorLibrary::GetBlueprintVariableTooltip(Blueprint, FName(*VariableName), Graph);
}

void UBlueprintToolset::SetVariableTooltip(UBlueprint* Blueprint, const FString& VariableName, const FString& Tooltip, UEdGraph* Graph)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName, Graph)) { return; }
	UBlueprintEditorLibrary::SetBlueprintVariableTooltip(Blueprint, FName(*VariableName), Tooltip, Graph);
}

void UBlueprintToolset::RemoveVariable(UBlueprint* Blueprint, const FString& VariableName, UEdGraph* Graph)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (Graph)
	{
		UBlueprintGraphEditor* Editor = FunctionGraphEditor(Graph);
		if (!Editor) { return; }
		if (!Editor->RemoveLocalVariable(FName(*VariableName)))
		{
			TArray<FString> Names = VariableNames(Blueprint, EBlueprintVariableScope::Local, Graph).Get(TArray<FString>());
			Names.Sort();
			SortStringsClosestTo(Names, VariableName);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
				"Local variable \"%s\" not found in graph \"%s\". Available local variables: %s"),
				*VariableName, *Graph->GetName(), *SummarizeOptions(Names, TEXT("call ListVariables"))));
			return;
		}
		InvalidateNodeTypeCache(Blueprint);
		return;
	}
	if (FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(*VariableName)) == INDEX_NONE)
	{
		TArray<FString> Names = VariableNames(Blueprint, EBlueprintVariableScope::Member, nullptr).Get(TArray<FString>());
		Names.Sort();
		SortStringsClosestTo(Names, VariableName);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Member variable \"%s\" not found in \"%s\". Available variables: %s"),
			*VariableName, *Blueprint->GetName(), *SummarizeOptions(Names, TEXT("call ListVariables and ListEventDispatchers"))));
		return;
	}
	FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, FName(*VariableName));
	InvalidateNodeTypeCache(Blueprint);
}

void UBlueprintToolset::MoveVariable(UBlueprint* Blueprint, const FString& VariableName, const FString& RelativeToName, bool bAbove)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	if (VariableName == RelativeToName)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("VariableName and RelativeToName must differ."));
		return;
	}
	if (!AssertVariableExists(Blueprint, VariableName) || !AssertVariableExists(Blueprint, RelativeToName))
	{
		return;
	}

	// The engine move does not call Modify, so register the Blueprint for undo here.
	Blueprint->Modify();
	const bool bMoved = bAbove
		? FBlueprintEditorUtils::MoveVariableBeforeVariable(Blueprint, Blueprint->GetClass(), FName(*VariableName), FName(*RelativeToName), /*bDontRecompile=*/false)
		: FBlueprintEditorUtils::MoveVariableAfterVariable(Blueprint, Blueprint->GetClass(), FName(*VariableName), FName(*RelativeToName), /*bDontRecompile=*/false);
	if (!bMoved)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to move variable \"%s\" %s \"%s\"."),
			*VariableName, bAbove ? TEXT("above") : TEXT("below"), *RelativeToName));
		return;
	}
	InvalidateNodeTypeCache(Blueprint);
}

FString UBlueprintToolset::GetBlueprintDescription(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return FString();
	}
	return Blueprint->BlueprintDescription;
}

void UBlueprintToolset::SetBlueprintDescription(UBlueprint* Blueprint, const FString& Description)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return;
	}
	Blueprint->Modify();
	Blueprint->BlueprintDescription = Description;
	FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
}

// -------------------------------------------------------------------------
// Event dispatchers
// -------------------------------------------------------------------------

UEdGraph* UBlueprintToolset::AddEventDispatcher(UBlueprint* Blueprint, const FString& Name)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return nullptr;
	}
	if (!UBlueprintEditorLibrary::AddEventDispatcher(Blueprint, FName(*Name)))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add event dispatcher \"%s\" to %s. It may already exist."), *Name, *Blueprint->GetName()));
		return nullptr;
	}
	InvalidateNodeTypeCache(Blueprint);
	UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditorByName(Blueprint, FName(*Name));
	if (!Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Dispatcher \"%s\" was created but its signature graph could not be found."), *Name));
		return nullptr;
	}
	return Editor->GetGraph();
}

TArray<UEdGraph*> UBlueprintToolset::ListEventDispatchers(UBlueprint* Blueprint)
{
	if (!Blueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Blueprint must not be null."));
		return {};
	}
	TArray<UEdGraph*> Result;
	for (const FName& Name : UBlueprintEditorLibrary::ListEventDispatchers(Blueprint))
	{
		if (UBlueprintGraphEditor* Editor = UBlueprintGraphEditor::GetGraphEditorByName(Blueprint, Name))
		{
			Result.Add(Editor->GetGraph());
		}
	}
	return Result;
}

// -------------------------------------------------------------------------
// UToolsetDefinition
// -------------------------------------------------------------------------

bool UBlueprintToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
