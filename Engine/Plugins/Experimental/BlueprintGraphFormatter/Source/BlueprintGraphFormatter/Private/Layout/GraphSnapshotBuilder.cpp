// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GraphSnapshotBuilder.h"
#include "GraphGeometryProvider.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "K2Node.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_Composite.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_InputAction.h"
#include "K2Node_InputActionEvent.h"
#include "K2Node_InputAxisEvent.h"
#include "K2Node_InputAxisKeyEvent.h"
#include "K2Node_InputKey.h"
#include "K2Node_InputKeyEvent.h"
#include "K2Node_InputTouch.h"
#include "K2Node_InputTouchEvent.h"
#include "K2Node_Knot.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_Tunnel.h"
#include "K2Node_VariableGet.h"

namespace
{
	EFormatNodeKind Classify(const UEdGraphNode* Node)
	{
		if (Node->IsA<UEdGraphNode_Comment>())
		{
			return EFormatNodeKind::Comment;
		}
		if (Node->IsA<UK2Node_Knot>())
		{
			return EFormatNodeKind::Knot;
		}
		if (Node->IsA<UK2Node_Event>() || Node->IsA<UK2Node_FunctionEntry>()
			|| Node->IsA<UK2Node_InputKey>() || Node->IsA<UK2Node_InputAction>() || Node->IsA<UK2Node_InputTouch>())
		{
			return EFormatNodeKind::Entry;
		}
		if (const UK2Node_Tunnel* Tunnel = Cast<UK2Node_Tunnel>(Node))
		{
			const bool bIsInstance = Node->IsA<UK2Node_Composite>() || Node->IsA<UK2Node_MacroInstance>();
			if (!bIsInstance && Tunnel->bCanHaveOutputs && !Tunnel->bCanHaveInputs)
			{
				return EFormatNodeKind::Entry;
			}
		}
		if (const UK2Node* K2 = Cast<UK2Node>(Node))
		{
			if (K2->IsNodePure())
			{
				return EFormatNodeKind::Pure;
			}
		}
		// Any node that only starts execution (Enhanced Input actions, debug keys, plugin events) is an entry.
		int32 ExecIn = 0;
		int32 ExecOut = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin && !Pin->bHidden && UEdGraphSchema_K2::IsExecPin(*Pin))
			{
				(Pin->Direction == EGPD_Output ? ExecOut : ExecIn) += 1;
			}
		}
		if (ExecOut > 0 && ExecIn == 0)
		{
			return EFormatNodeKind::Entry;
		}
		if (ExecIn + ExecOut > 0)
		{
			return EFormatNodeKind::Exec;
		}
		return Node->Pins.IsEmpty() ? EFormatNodeKind::Other : EFormatNodeKind::Pure;
	}

	bool NameContainsAny(const FString& Name, std::initializer_list<const TCHAR*> Needles)
	{
		for (const TCHAR* Needle : Needles)
		{
			if (Name.Contains(Needle, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	/** Sorts an entry node into the team's event order (LAYOUT-009). Name patterns are the team's conventions. */
	void ClassifyEvent(const UEdGraphNode* Node, FFormatNode& Out)
	{
		Out.EventCategory = EEventCategory::NotAnEvent;
		Out.EventRank = 0;

		if (Node->IsA<UK2Node_InputKey>() || Node->IsA<UK2Node_InputAction>() || Node->IsA<UK2Node_InputTouch>()
			|| Node->IsA<UK2Node_InputKeyEvent>() || Node->IsA<UK2Node_InputActionEvent>()
			|| Node->IsA<UK2Node_InputAxisEvent>() || Node->IsA<UK2Node_InputAxisKeyEvent>() || Node->IsA<UK2Node_InputTouchEvent>())
		{
			Out.EventCategory = EEventCategory::InputOverride;
			return;
		}
		const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
		if (!Event)
		{
			// Function and macro entries have no category; a single-block graph never sorts anyway.
			// Other event-like nodes sort by their class name: input nodes with the input overrides, the rest as gameplay.
			if (Node->IsA<UK2Node_FunctionEntry>() || Node->IsA<UK2Node_Tunnel>())
			{
				Out.EventCategory = EEventCategory::Gameplay;
			}
			else
			{
				Out.EventCategory = Node->GetClass()->GetName().Contains(TEXT("Input")) ? EEventCategory::InputOverride : EEventCategory::Gameplay;
			}
			return;
		}

		const FString Name = Event->GetFunctionName().ToString();

		// Visualization events are marked by suffix wherever they come from.
		if (Name.EndsWith(TEXT("_VIZ"), ESearchCase::IgnoreCase) || Name.EndsWith(TEXT("VIZ"), ESearchCase::CaseSensitive))
		{
			Out.EventCategory = EEventCategory::Visualization;
			return;
		}

		if (Event->bOverrideFunction)
		{
			static const TCHAR* InitOrder[] = {
				TEXT("OnInitialized"), TEXT("PreConstruct"), TEXT("Construct"), TEXT("ReceiveBeginPlay"), TEXT("BeginPlay"),
				TEXT("Tick"), TEXT("ReceiveTick"), TEXT("Destruct"), TEXT("ReceiveEndPlay"), TEXT("EndPlay") };
			for (int32 Rank = 0; Rank < UE_ARRAY_COUNT(InitOrder); ++Rank)
			{
				if (Name.Equals(InitOrder[Rank], ESearchCase::IgnoreCase))
				{
					Out.EventCategory = EEventCategory::Initialization;
					Out.EventRank = Rank;
					return;
				}
			}
			if (NameContainsAny(Name, { TEXT("Mouse"), TEXT("Key"), TEXT("Focus"), TEXT("Navigation"), TEXT("Touch"),
				TEXT("Analog"), TEXT("Drag"), TEXT("Drop"), TEXT("Input"), TEXT("Gamepad"), TEXT("Cursor"), TEXT("Wheel"), TEXT("Motion") }))
			{
				Out.EventCategory = EEventCategory::InputOverride;
				return;
			}
			Out.EventCategory = EEventCategory::Gameplay;
			return;
		}

		// Events bound to a widget's own components (OnClicked, OnHovered, OnSelectionChanged) are user input.
		if (Node->IsA<UK2Node_ComponentBoundEvent>())
		{
			Out.EventCategory = EEventCategory::UserInput;
			return;
		}
		if (NameContainsAny(Name, { TEXT("Click"), TEXT("Press"), TEXT("Hover"), TEXT("Tap"), TEXT("Select"),
			TEXT("Toggle"), TEXT("Scroll"), TEXT("Release"), TEXT("Drag"), TEXT("Submit"), TEXT("Confirm"), TEXT("Cancel") }))
		{
			Out.EventCategory = EEventCategory::UserInput;
			return;
		}
		Out.EventCategory = EEventCategory::Gameplay;
	}

	/**
	 * A plain variable Get that may be copied beside a far consumer: one data output, no input pin shown or wired.
	 * A copy would not carry a disabled state, a BlueprintGetter call, a visible Target input or an orphaned pin.
	 */
	bool IsDuplicableGetter(const UEdGraphNode* Node)
	{
		if (Node->GetClass() != UK2Node_VariableGet::StaticClass() || Node->GetDesiredEnabledState() != ENodeEnabledState::Enabled)
		{
			return false;
		}
		const UK2Node_VariableGet* Get = CastChecked<UK2Node_VariableGet>(Node);
		// Looked up by name, since resolving can rewrite a redirected reference. A member that is not found is left alone.
		// That includes a variable in sparse class data, which the sparse-data struct declares, not the class: it is not copied.
		if (!Get->VariableReference.IsLocalScope())
		{
			const UClass* SourceClass = Get->GetVariableSourceClass();
			const FProperty* Property = SourceClass ? FindFProperty<FProperty>(SourceClass, Get->GetVarName()) : nullptr;
			if (!Property || !Property->GetMetaData(FBlueprintMetadata::MD_PropertyGetFunction).IsEmpty())
			{
				return false;
			}
		}
		int32 DataOutputs = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin)
			{
				continue;
			}
			if (Pin->bOrphanedPin || UEdGraphSchema_K2::IsExecPin(*Pin))
			{
				return false;
			}
			if (Pin->Direction == EGPD_Output)
			{
				++DataOutputs;
			}
			else if (!Pin->bHidden || !Pin->LinkedTo.IsEmpty())
			{
				return false;
			}
		}
		return DataOutputs == 1;
	}

	/** Compact and variable-get nodes draw without a title bar, which changes where pins sit. */
	bool HasTitleBar(const UEdGraphNode* Node)
	{
		if (Node->IsA<UK2Node_VariableGet>())
		{
			return false;
		}
		if (const UK2Node* K2 = Cast<UK2Node>(Node))
		{
			return !K2->ShouldDrawCompact();
		}
		return true;
	}
}

void FGraphSnapshotBuilder::Build(const UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection, IGraphGeometryProvider& Geometry, FGraphSnapshot& Out)
{
	Out = FGraphSnapshot();
	Out.bSelectionScope = !Selection.IsEmpty();

	TMap<const UEdGraphNode*, int32> NodeIndexOf;
	// Raw pointers for the pin pass below; the weak pointers in SourceNodes are for the applier later.
	TArray<const UEdGraphNode*> NodeAt;
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (!IsValid(Node))
		{
			continue;
		}
		const int32 Index = Out.Nodes.AddDefaulted();
		Out.SourceNodes.Add(Node);
		NodeAt.Add(Node);
		NodeIndexOf.Add(Node, Index);
		Out.NodeByGuid.Add(Node->NodeGuid, Index);

		FFormatNode& N = Out.Nodes[Index];
		N.Guid = Node->NodeGuid;
		N.Kind = Classify(Node);
		if (N.Kind == EFormatNodeKind::Entry)
		{
			ClassifyEvent(Node, N);
		}
		N.bDuplicableGetter = N.Kind == EFormatNodeKind::Pure && IsDuplicableGetter(Node);
		if (N.bDuplicableGetter)
		{
			N.GetterVariable = CastChecked<UK2Node_VariableGet>(Node)->GetVarName();
		}
		N.Pos = FVector2f(static_cast<float>(Node->NodePosX), static_cast<float>(Node->NodePosY));
		N.bSelected = Selection.Contains(Node);
		N.DebugTitle = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
		if (N.Kind == EFormatNodeKind::Comment && !Node->NodeComment.IsEmpty())
		{
			// Every comment box is titled "Comment" by the editor; its own text is what tells two boxes apart in the log.
			constexpr int32 MaxCommentTitle = 40;
			N.DebugTitle = Node->NodeComment.Len() > MaxCommentTitle ? Node->NodeComment.Left(MaxCommentTitle) + TEXT("...") : Node->NodeComment;
		}
	}

	// Pins, with links resolved in a second pass once every pin has an index.
	TMap<const UEdGraphPin*, int32> PinIndexOf;
	TArray<const UEdGraphPin*> PinAt;
	for (int32 NodeIndex = 0; NodeIndex < Out.Nodes.Num(); ++NodeIndex)
	{
		const UEdGraphNode* Node = NodeAt[NodeIndex];
		FFormatNode& N = Out.Nodes[NodeIndex];
		int32 VisibleInputs = 0;
		int32 VisibleOutputs = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin)
			{
				continue;
			}
			const int32 PinIndex = Out.Pins.AddDefaulted();
			PinIndexOf.Add(Pin, PinIndex);
			PinAt.Add(Pin);
			N.Pins.Add(PinIndex);

			FFormatPin& P = Out.Pins[PinIndex];
			P.OwnerNode = NodeIndex;
			P.bOutput = Pin->Direction == EGPD_Output;
			P.bExec = UEdGraphSchema_K2::IsExecPin(*Pin);
			// A collapsed advanced pin without a wire is not drawn: it takes no row and cannot be measured.
			const bool bCollapsedAdvanced = Pin->bAdvancedView && !Pin->bOrphanedPin && Pin->LinkedTo.IsEmpty() && Node->AdvancedPinDisplay == ENodeAdvancedPins::Hidden;
			P.bHidden = Pin->bHidden || bCollapsedAdvanced;
			P.bOrphaned = Pin->bOrphanedPin;
			if (!P.bHidden)
			{
				P.OrderInDirection = P.bOutput ? VisibleOutputs++ : VisibleInputs++;
			}
		}

		const bool bHasTitle = HasTitleBar(Node);
		if (N.Kind == EFormatNodeKind::Comment)
		{
			N.Size = FVector2f(static_cast<float>(Node->NodeWidth), static_cast<float>(Node->NodeHeight));
			const UEdGraphNode_Comment* Comment = CastChecked<UEdGraphNode_Comment>(Node);
			if (!Geometry.GetCommentTitleBarHeight(Comment, N.TitleBarHeight))
			{
				N.TitleBarHeight = FHeuristicGeometry::CommentTitleBarHeight;
				N.bUsedHeuristicGeometry = true;
			}
			else
			{
				N.TitleHeightAtWidth = Geometry.MakeCommentTitleHeightFunction(Comment, N.TitleBarHeight);
			}
			N.bBubbleVisible = Comment->bCommentBubbleVisible_InDetailsPanel || Comment->bCommentBubbleVisible;
			for (UObject* Contained : Comment->GetNodesUnderComment())
			{
				if (const int32* Found = NodeIndexOf.Find(Cast<UEdGraphNode>(Contained)))
				{
					N.ContainedNodes.Add(*Found);
				}
			}
		}
		else if (N.Kind == EFormatNodeKind::Knot)
		{
			FVector2f Size;
			N.Size = Geometry.GetNodeSize(Node, Size) ? Size : FHeuristicGeometry::KnotSize;
		}
		else if (!Geometry.GetNodeSize(Node, N.Size))
		{
			N.Size = FHeuristicGeometry::NodeSize(bHasTitle, VisibleInputs, VisibleOutputs, N.DebugTitle.Len());
			N.bUsedHeuristicGeometry = true;
		}

		if (N.Kind == EFormatNodeKind::Comment && !Node->NodeComment.IsEmpty())
		{
			// Measured whether or not the bubble shows yet: the formatter may turn it on, and the next press must agree.
			if (!Geometry.GetCommentBubbleHeight(CastChecked<UEdGraphNode_Comment>(Node), N.BubbleHeight))
			{
				N.BubbleHeight = FHeuristicGeometry::NodeBubbleHeight(Node->NodeComment.Len(), N.Size.X);
			}
		}
		else if (N.Kind != EFormatNodeKind::Comment && N.Kind != EFormatNodeKind::Knot && Node->bCommentBubbleVisible && !Node->NodeComment.IsEmpty())
		{
			// The widget knows its own height; the estimate stands in when the node has no widget.
			if (!Geometry.GetNodeBubbleHeight(Node, N.BubbleHeight))
			{
				N.BubbleHeight = FHeuristicGeometry::NodeBubbleHeight(Node->NodeComment.Len(), N.Size.X);
			}
		}

		for (int32 PinIndex : N.Pins)
		{
			FFormatPin& P = Out.Pins[PinIndex];
			const UEdGraphPin* Pin = PinAt[PinIndex];
			if (P.bHidden)
			{
				// A hidden pin can still carry a wire. It is not drawn, so it sits on the first row of its side.
				P.Offset = FHeuristicGeometry::PinOffset(bHasTitle, P.bOutput, 0, N.Size);
				continue;
			}
			if (N.Kind == EFormatNodeKind::Knot)
			{
				P.Offset = FHeuristicGeometry::KnotPinOffset(P.bOutput);
				FVector2f Measured;
				if (Geometry.GetPinOffset(Pin, Measured))
				{
					P.Offset = Measured;
				}
				else
				{
					P.Offset.Y = N.Size.Y * 0.5f;
				}
				// Reroute wires meet at the knot's center.
				P.Offset.X = N.Size.X * 0.5f;
			}
			else
			{
				if (!Geometry.GetPinOffset(Pin, P.Offset))
				{
					P.Offset = FHeuristicGeometry::PinOffset(bHasTitle, P.bOutput, P.OrderInDirection, N.Size);
					N.bUsedHeuristicGeometry = true;
				}
				// The measured offset is the pin widget's left edge, which for an output pin includes its label.
				// Wires leave and enter at the node edge, so anchor X there and keep only the measured row.
				P.Offset.X = P.bOutput ? N.Size.X : 0.f;
			}
		}
	}

	// Measuring the graph's own reroutes above has taught the provider the real reroute geometry when there is one.
	Geometry.GetKnotGeometry(Out.KnotSize, Out.KnotPinOffset);

	Out.SourcePins.Reserve(PinAt.Num());
	for (const UEdGraphPin* Pin : PinAt)
	{
		Out.SourcePins.Add(const_cast<UEdGraphPin*>(Pin));
	}
	for (const TPair<const UEdGraphPin*, int32>& Entry : PinIndexOf)
	{
		FFormatPin& P = Out.Pins[Entry.Value];
		for (const UEdGraphPin* Linked : Entry.Key->LinkedTo)
		{
			if (const int32* Found = PinIndexOf.Find(Linked))
			{
				P.LinkedTo.Add(*Found);
			}
		}
	}
}
