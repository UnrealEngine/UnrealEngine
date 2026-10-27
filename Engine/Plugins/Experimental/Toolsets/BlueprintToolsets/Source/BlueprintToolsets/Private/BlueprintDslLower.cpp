// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslLower.h"

#include "BlueprintDslShared.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphSchema_K2.h"
#include "GraphDsl/DslMetaKeywords.h"
#include "GraphDsl/DslNames.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionResult.h"

namespace UE::GraphDsl::BlueprintDsl
{
	// Top-level forms

	TArray<FDslForm> SliceBody(const FDslForm& Form, int32 Start)
	{
		TArray<FDslForm> Body(Form.Items.GetData() + Start, Form.Items.Num() - Start);
		if (Start > 0 && !Body.IsEmpty() && !Form.Items[Start - 1].TrailingComment.IsEmpty())
		{
			Body[0].LeadingCommentLines.Insert(Form.Items[Start - 1].TrailingComment, 0);
		}
		return Body;
	}

	bool ContainsBreak(const TArray<FDslForm>& Forms)
	{
		for (const FDslForm& Item : Forms)
		{
			if (!IsListLike(Item) || Item.Items.IsEmpty())
			{
				continue;
			}
			const FDslForm& Head = Item.Items[0];
			if (IsSymbolNamed(Head, TEXT("break")))
			{
				return true;
			}
			if (IsSymbolNamed(Head, TEXT("for")) || IsSymbolNamed(Head, TEXT("while")))
			{
				continue;
			}
			if (ContainsBreak(Item.Items))
			{
				return true;
			}
		}
		return false;
	}

	void CollectBreakGotoLabels(const TArray<FDslForm>& Forms, TSet<FDslName>& OutLabels)
	{
		for (const FDslForm& Item : Forms)
		{
			if (!IsListLike(Item) || Item.Items.IsEmpty())
			{
				continue;
			}
			const FDslForm* Via = IsSymbolNamed(Item.Items[0], TEXT("goto")) ? Item.FindKeywordValue(Meta::ViaToken) : nullptr;
			FString Label;
			FString Pin;
			if (Via && Item.Items.Num() > 1 && Forms::TryNameText(Item.Items[1], Label) && Forms::TryNameText(*Via, Pin)
				&& Pin.Equals(TEXT("Break"), ESearchCase::CaseSensitive))
			{
				OutLabels.Add(FDslName(Label));
			}
			CollectBreakGotoLabels(Item.Items, OutLabels);
		}
	}

	bool IsExecContForm(const FDslForm& Item)
	{
		return IsListLike(Item) && !Item.Items.IsEmpty()
			&& IsSymbolForm(Item.Items[0])
			&& Item.Items[0].StringValue.StartsWith(TEXT(":"), ESearchCase::CaseSensitive);
	}

	bool UsesSymbol(const TArray<FDslForm>& Forms, const TCHAR* Name)
	{
		for (const FDslForm& Item : Forms)
		{
			if (IsSymbolNamed(Item, Name))
			{
				return true;
			}
			if (IsListLike(Item) && UsesSymbol(Item.Items, Name))
			{
				return true;
			}
		}
		return false;
	}

	// Node creation and execution wiring

	FBlueprintDslLower::FBlueprintDslLower(const FSetup& InSetup)
		: Setup(InSetup)
	{
	}

	UEdGraphNode* FBlueprintDslLower::Create(const FString& TypeId, EBpMemberOpKind MemberKind)
	{
		// Auto-layout owns placement unless :!pos overrides this origin.
		if (MemberKind != EBpMemberOpKind::CallOrGet)
		{
			if (bFailed)
			{
				return nullptr;
			}
			const FBlueprintDslNodeResult Result = Setup.Ops->CreateMemberNode(
				Setup.Graph, TypeId, MemberKind, FIntPoint(0, 0));
			if (!Result.bSuccess)
			{
				if (UEdGraphNode* Adopted = Result.bPlacementRefused ? AdoptPreexisting(TypeId, MemberKind) : nullptr)
				{
					return Adopted;
				}
				if (!bFailed)
				{
					Fail(ErrorCodes::NodeCreateFailed, EGraphDslErrorKind::ApplyFailed, Result.Error);
				}
				return nullptr;
			}
			RunCreatedNodes.Add(Result.Node);
			return Result.Node;
		}
		return OpCreateNode(TypeId, FIntPoint(0, 0));
	}

	TOptional<FBlueprintDslPinRef> FBlueprintDslLower::ExecOut(const FBlueprintDslNodeInfo& Info, const FString& Name)
	{
		for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
		{
			if (IsExecPin(Pin) && Pin.Name.Equals(Name, ESearchCase::CaseSensitive))
			{
				return Pin.PinId;
			}
		}
		return {};
	}

	bool FBlueprintDslLower::WireExec(const FBlueprintDslNodeInfo& Info, FLowerCtx& Ctx, const FString& ViaPin)
	{
		const FBlueprintDslPinInfo* ExecIn = nullptr;
		TArray<FString> Available;
		for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
		{
			if (!IsExecPin(Pin))
			{
				continue;
			}
			Available.Add(Pin.Name);
			if (!ExecIn && (ViaPin.IsEmpty() || Pin.Name.Equals(ViaPin, ESearchCase::CaseSensitive)))
			{
				ExecIn = &Pin;
			}
		}
		if (!ExecIn && !ViaPin.IsEmpty())
		{
			FailSchema(ErrorCodes::UnknownArrivalPin, FString::Printf(TEXT("%s names no exec input \"%s\" on %s. Available: %s"),
				Meta::ViaToken, *ViaPin, *Info.TypeId, *NameListText(Available)), Info);
			return false;
		}
		if (ExecIn && !Ctx.PendingExec.IsEmpty())
		{
			for (const FBlueprintDslPinRef& ExecPin : Ctx.PendingExec)
			{
				OpConnect(ExecPin, ExecIn->PinId);
			}
			return true;
		}
		return false;
	}

	TOptional<FBlueprintDslPinRef> FBlueprintDslLower::GrowExecOut(UEdGraphNode* Node, FBlueprintDslNodeInfo& Info, const FString& PinName)
	{
		// Upper bound on dynamic pins grown for one node.
		for (int32 Attempt = 0; Attempt < 64; ++Attempt)
		{
			if (!OpGrowNodePin(Node) || bFailed)
			{
				break;
			}
			Info = OpNodeInfo(Node);
			const TOptional<FBlueprintDslPinRef> PinId = ExecOut(Info, PinName);
			if (PinId.IsSet())
			{
				return PinId;
			}
		}
		return ExecOut(Info, PinName);
	}

	// Graph lookup

	UEdGraphNode* FBlueprintDslLower::FindEntryNode(const FString& Name)
	{
		for (UEdGraphNode* Node : OpGetNodes())
		{
			const FBlueprintDslNodeInfo Info = OpNodeInfo(Node);
			if (bFailed)
			{
				return nullptr;
			}
			/** An entry the library names, or a function entry; an entry shaped node the library cannot name reads
			 *  as unresolved and is left alone. */
			const bool bEntry = IsEntryTypeId(Info.TypeId) || (IsFunctionEntryInfo(Info) && IsEntryNode(Info));
			if (bEntry && Names::EqualsNoCase(EntryLabelFor(Info), Name))
			{
				return Node;
			}
		}
		/** Rebuilding dissolves collapsed graphs, so first adopt a nested custom event into the
		 *  containing graph without changing its name or identity. */
		if (UEdGraphNode* Adopted = bFailed ? nullptr : Setup.Ops->AdoptCollapsedEvent(Setup.Graph, Name))
		{
			PreexistingCustomEvents.Add(Adopted);
			return Adopted;
		}
		return nullptr;
	}

	TSet<FString> FBlueprintDslLower::ReachableNodePaths(UEdGraphNode* StartNode)
	{
		// Object paths remain stable keys for snapshot cleanup.
		const TSet<const UEdGraphNode*> Nodes = UndirectedReachableNodes(StartNode,
			[this](const UEdGraphNode* Node) { return OpNodeInfo(const_cast<UEdGraphNode*>(Node)); });
		TSet<FString> Visited;
		for (const UEdGraphNode* Node : Nodes)
		{
			Visited.Add(Node->GetPathName());
		}
		return Visited;
	}

	bool FBlueprintDslLower::OtherEntryIn(const TSet<FString>& SubgraphPaths, UEdGraphNode* Target)
	{
		const FString TargetPath = Target->GetPathName();
		for (UEdGraphNode* Node : OpGetNodes())
		{
			const FString Path = Node->GetPathName();
			if (Path.Equals(TargetPath, ESearchCase::CaseSensitive) || !SubgraphPaths.Contains(Path))
			{
				continue;
			}
			if (IsEntryNode(OpNodeInfo(Node)))
			{
				return true;
			}
		}
		return false;
	}

	TArray<UEdGraphNode*> FBlueprintDslLower::CommentBoxMembers(UEdGraphNode* Box)
	{
		// Registered membership is authoritative when available; loaded assets fall back to geometry.
		TArray<UEdGraphNode*> Members = OpNodesInCommentBox(Box);
		if (!Members.IsEmpty())
		{
			return Members;
		}
		TSet<const UEdGraphNode*> BoxSet;
		for (UEdGraphNode* Other : OpListCommentBoxes())
		{
			BoxSet.Add(Other);
		}
		return NodesInBoxRect(Box, OpGetNodes(), [&BoxSet](const UEdGraphNode* Node)
		{
			return BoxSet.Contains(Node);
		});
	}

	TSet<FString> FBlueprintDslLower::OwnedBoxPaths(const TSet<FString>& NodePaths)
	{
		TSet<FString> Owned;
		if (!Setup.bWithCommentBoxes)
		{
			return Owned;
		}
		const TArray<UEdGraphNode*> Boxes = OpListCommentBoxes();
		TSet<UEdGraphNode*> BoxSet(Boxes);
		for (UEdGraphNode* Box : Boxes)
		{
			TSet<FString> MemberPaths;
			for (UEdGraphNode* Member : CommentBoxMembers(Box))
			{
				// Child boxes are not graph nodes in the entry footprint; ignore them for ownership.
				if (BoxSet.Contains(Member))
				{
					continue;
				}
				MemberPaths.Add(Member->GetPathName());
			}
			// Subset test: a box with any member outside this entry is never claimed.
			if (!MemberPaths.IsEmpty() && MemberPaths.Difference(NodePaths).IsEmpty())
			{
				Owned.Add(Box->GetPathName());
			}
		}
		return Owned;
	}

	UEdGraphNode* FBlueprintDslLower::FindReturnNode()
	{
		for (UEdGraphNode* Node : OpGetNodes())
		{
			if (NodeIsFixedKind(OpNodeInfo(Node), *UK2Node_FunctionResult::StaticClass()))
			{
				return Node;
			}
			if (bFailed)
			{
				return nullptr;
			}
		}
		return nullptr;
	}

	// Cross-scope pin references

	void FBlueprintDslLower::RegisterBinding(FBindings& Bindings, const FString& Name, const FBlueprintDslPinRef& Pin)
	{
		Bindings.Add(FDslName(Name), Pin);
		if (CurrentLedgerKey.IsEmpty() || Name.Equals(TEXT("_"), ESearchCase::CaseSensitive))
		{
			return;
		}
		TMap<FDslName, FStaleSource>& Ledger = StaleLedgers.FindOrAdd(CurrentLedgerKey);
		if (FStaleSource* Existing = Ledger.Find(FDslName(Name)))
		{
			// A stale reference cannot choose between duplicate names from sibling scopes.
			Existing->bAmbiguous = true;
			return;
		}
		FStaleSource Source;
		Source.Node = ToRawPtr(Pin.Node);
		// Store the pin name because reshaping can change its index.
		const FBlueprintDslNodeInfo Info = OpNodeInfo(ToRawPtr(Pin.Node));
		if (Pin.Direction == EGPD_Output && Info.OutputPins.IsValidIndex(Pin.IndexId))
		{
			Source.PinName = Info.OutputPins[Pin.IndexId].Name;
		}
		Ledger.Add(FDslName(Name), MoveTemp(Source));
	}

	void FBlueprintDslLower::ResolveStaleWires(bool bScopedWrite)
	{
		for (const FPendingStaleWire& Wire : PendingStaleWires)
		{
			if (bFailed)
			{
				return;
			}
			const FString Spelled = Wire.Qualifier.IsEmpty()
				? FString::Printf(TEXT("(stale %s)"), *Wire.Name)
				: FString::Printf(TEXT("(stale %s %s)"), *Wire.Qualifier, *Wire.Name);
			// Re-locate by name after any argument-driven pin reshaping.
			const FBlueprintDslNodeInfo DstInfo = OpNodeInfo(Wire.DstNode);
			if (bFailed)
			{
				return;
			}
			const FBlueprintDslPinInfo* Dst = nullptr;
			for (const FBlueprintDslPinInfo& Pin : DstInfo.InputPins)
			{
				if (Pin.Name.Equals(Wire.DstPinName, ESearchCase::CaseSensitive))
				{
					Dst = &Pin;
					break;
				}
			}
			if (!Dst)
			{
				Fail(ErrorCodes::ReshapeLostPin, EGraphDslErrorKind::Internal, FString::Printf(
					TEXT("%s: the consuming pin \"%s\" no longer exists after its node reshaped"),
					*Spelled, *Wire.DstPinName), Wire.Line);
				return;
			}
			// OutputDelegate uses (delegate EntryName), not stale-reference syntax.
			auto ConnectFromOutput = [this, Dst](UEdGraphNode* Node, const FString& PinName) -> bool
			{
				const FBlueprintDslNodeInfo SrcInfo = OpNodeInfo(Node);
				for (const FBlueprintDslPinInfo& Pin : SrcInfo.OutputPins)
				{
					if (!IsExecPin(Pin) && !Pin.Name.Equals(OutputDelegatePin, ESearchCase::CaseSensitive)
						&& Pin.Name.Equals(PinName, ESearchCase::CaseSensitive))
					{
						OpConnect(Pin.PinId, Dst->PinId);
						return true;
					}
				}
				return false;
			};
			const FString TargetKey = (Wire.Qualifier.IsEmpty() ? Wire.OwnerEntryKey : Wire.Qualifier).ToLower();
			if (const TMap<FDslName, FStaleSource>* Ledger = StaleLedgers.Find(TargetKey))
			{
				const FStaleSource* Source = Ledger->Find(FDslName(Wire.Name));
				if (!Source)
				{
					TArray<FString> Known;
					for (const TPair<FDslName, FStaleSource>& Pair : *Ledger)
					{
						Known.Add(Pair.Key.Value);
					}
					Fail(ErrorCodes::StaleUnknownBinding, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("%s: no binding named \"%s\" in %s. Available: %s"),
						*Spelled, *Wire.Name,
						Wire.Qualifier.IsEmpty()
							? TEXT("this entry")
							: *FString::Printf(TEXT("entry \"%s\""), *Wire.Qualifier),
						*NameListText(Known)), Wire.Line);
					return;
				}
				if (Source->bAmbiguous)
				{
					Fail(ErrorCodes::StaleAmbiguousBinding, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("%s: \"%s\" is bound more than once in the entry (sibling scopes); a (stale ...) reference needs a unique name"),
						*Spelled, *Wire.Name), Wire.Line);
					return;
				}
				if (!ConnectFromOutput(Source->Node, Source->PinName) && !bFailed)
				{
					Fail(ErrorCodes::ReshapeLostPin, EGraphDslErrorKind::Internal, FString::Printf(
						TEXT("%s: the bound pin \"%s\" no longer exists after its node reshaped"),
						*Spelled, *Source->PinName), Wire.Line);
				}
				if (bFailed)
				{
					return;
				}
				continue;
			}
			// Entries outside this document expose parameters but not body bindings.
			if (Wire.Qualifier.IsEmpty())
			{
				Fail(ErrorCodes::InternalInvariant, EGraphDslErrorKind::Internal, FString::Printf(
					TEXT("%s: the owning entry has no bind ledger - lower bookkeeping bug"), *Spelled), Wire.Line);
				return;
			}
			UEdGraphNode* EntryNode = FindEntryNode(Wire.Qualifier);
			if (bFailed)
			{
				return;
			}
			if (!EntryNode)
			{
				Fail(ErrorCodes::UnknownEntry, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("%s: no entry named \"%s\" in this graph"), *Spelled, *Wire.Qualifier), Wire.Line);
				return;
			}
			if (ConnectFromOutput(EntryNode, Wire.Name))
			{
				if (bFailed)
				{
					return;
				}
				continue;
			}
			if (bFailed)
			{
				return;
			}
			if (bScopedWrite)
			{
				// Whole-document lowering can resolve body bindings outside the requested entry.
				bScopedEntryOverlap = true;
				Fail(ErrorCodes::StaleEntryOutsideScope, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("%s: entry \"%s\" is outside this scoped write and \"%s\" is not one of its parameters; only a whole-graph write can wire this reference"),
					*Spelled, *Wire.Qualifier, *Wire.Name), Wire.Line);
			}
			else
			{
				Fail(ErrorCodes::StaleNotAParameter, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("%s: \"%s\" is not a parameter of entry \"%s\", and the entry's body is not part of this document - include the (event/fn %s ...) form so its binds are in scope"),
					*Spelled, *Wire.Name, *Wire.Qualifier, *Wire.Qualifier), Wire.Line);
			}
			return;
		}
	}

	// Statement labels and (goto ...) wires

	void FBlueprintDslLower::RegisterLabel(UEdGraphNode* Node, const FString& Name, int32 Line)
	{
		if (!Node || CurrentLedgerKey.IsEmpty())
		{
			Fail(ErrorCodes::InternalInvariant, EGraphDslErrorKind::Internal,
				TEXT("':!label' registered outside an entry body - lower bookkeeping bug"), Line);
			return;
		}
		if (Labels.Contains(FDslName(Name)))
		{
			Fail(ErrorCodes::DuplicateLabel, EGraphDslErrorKind::BadArgs, FString::Printf(
				TEXT("':!label %s' appears more than once; labels must be unique within the graph"),
				*Name), Line);
			return;
		}
		Labels.Add(FDslName(Name), Node);
	}

	FString FBlueprintDslLower::ConsumeStmtMeta(UEdGraphNode* Node)
	{
		if (!PendingStmtLabel.IsEmpty() && !bFailed)
		{
			RegisterLabel(Node, PendingStmtLabel, PendingStmtLabelLine);
		}
		PendingStmtLabel.Reset();
		FString Via = MoveTemp(PendingStmtVia);
		PendingStmtVia.Reset();
		return Via;
	}

	void FBlueprintDslLower::ResolveGotoWires()
	{
		for (const FPendingGotoWire& Wire : PendingGotoWires)
		{
			if (bFailed)
			{
				return;
			}
			const FString Spelled = Wire.PinName.IsEmpty()
				? FString::Printf(TEXT("(goto %s)"), *Wire.Label)
				: FString::Printf(TEXT("(goto %s %s `%s`)"), *Wire.Label, Meta::ViaToken, *Wire.PinName);
			UEdGraphNode* const* Target = Labels.Find(FDslName(Wire.Label));
			if (!Target)
			{
				TArray<FString> Known;
				for (const TPair<FDslName, UEdGraphNode*>& Pair : Labels)
				{
					Known.Add(Pair.Key.Value);
				}
				Fail(ErrorCodes::GotoUnknownLabel, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("%s: no statement carries ':!label %s'. Available: %s"),
					*Spelled, *Wire.Label, *NameListText(Known)), Wire.Line);
				return;
			}
			// Re-read the target because argument-driven reshaping can change pin indices.
			const FBlueprintDslNodeInfo DstInfo = OpNodeInfo(*Target);
			if (bFailed)
			{
				return;
			}
			const FBlueprintDslPinInfo* Dst = nullptr;
			for (const FBlueprintDslPinInfo& Pin : DstInfo.InputPins)
			{
				if (!IsExecPin(Pin))
				{
					continue;
				}
				if (Wire.PinName.IsEmpty() || Pin.Name.Equals(Wire.PinName, ESearchCase::CaseSensitive))
				{
					Dst = &Pin;
					break;
				}
			}
			if (!Dst)
			{
				TArray<FString> Available;
				for (const FBlueprintDslPinInfo& Pin : DstInfo.InputPins)
				{
					if (IsExecPin(Pin))
					{
						Available.Add(Pin.Name);
					}
				}
				Fail(ErrorCodes::GotoNoExecInput, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("%s: the labeled statement's node has no exec input%s%s. Available: %s"),
					*Spelled,
					Wire.PinName.IsEmpty() ? TEXT("") : TEXT(" named "),
					Wire.PinName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("\"%s\""), *Wire.PinName),
					*NameListText(Available)), Wire.Line);
				return;
			}
			for (const FPendingGotoWire::FSrc& Src : Wire.Sources)
			{
				const FBlueprintDslNodeInfo SrcInfo = OpNodeInfo(Src.Node);
				if (bFailed)
				{
					return;
				}
				const FBlueprintDslPinInfo* Out = nullptr;
				for (const FBlueprintDslPinInfo& Pin : SrcInfo.OutputPins)
				{
					if (IsExecPin(Pin) && Pin.Name.Equals(Src.PinName, ESearchCase::CaseSensitive))
					{
						Out = &Pin;
						break;
					}
				}
				if (!Out)
				{
					Fail(ErrorCodes::ReshapeLostPin, EGraphDslErrorKind::Internal, FString::Printf(
						TEXT("%s: the pending exec output \"%s\" no longer exists after its node reshaped"),
						*Spelled, *Src.PinName), Wire.Line);
					return;
				}
				OpConnect(Out->PinId, Dst->PinId);
				if (bFailed)
				{
					return;
				}
			}
		}
	}

	void FBlueprintDslLower::VerifyParamsSection(const FDslForm& ParamsForm, const FString& EntryHead,
		const FString& EntryName, const TMap<FDslName, const FBlueprintDslPinInfo*>& DataPins)
	{
		// Compare numeric defaults by value across Int and Float forms.
		auto NumericValue = [](const FDslForm& Form, double& Out) -> bool
		{
			if (Form.Kind == EDslFormKind::Int)
			{
				Out = static_cast<double>(Form.IntValue);
				return true;
			}
			if (Form.Kind == EDslFormKind::Float)
			{
				Out = Form.FloatValue;
				return true;
			}
			return false;
		};

		TArray<FString> Missing;
		for (int32 Index = 1; Index < ParamsForm.Items.Num(); ++Index)
		{
			FString Name;
			TMap<FDslName, const FDslForm*> Spec;
			TSet<FDslName> Flags;
			Forms::ParseDecl(ParamsForm.Items[Index], Name, Spec, Flags);
			const FBlueprintDslPinInfo* const* Pin = DataPins.Find(FDslName(Name));
			if (!Pin)
			{
				Missing.Add(Name);
				continue;
			}
			const FString Context = FString::Printf(TEXT("(%s %s) parameter \"%s\""), *EntryHead, *EntryName, *Name);
			// Keyword keys compare case-insensitively (FString equality ignores case).
			for (const TPair<FDslName, const FDslForm*>& Pair : Spec)
			{
				FString ValueText;
				if (Pair.Key.Value == TEXT("type"))
				{
					if (!Forms::TryValueText(*Pair.Value, ValueText)
						|| !ValueText.Equals((*Pin)->TypeId, ESearchCase::IgnoreCase))
					{
						Diags.Warn(FString::Printf(
							TEXT("%s declares :type %s but the entry has %s; the graph wins (parameter types are not editable from text yet)"),
							*Context, *DescribeForm(*Pair.Value), *(*Pin)->TypeId));
					}
				}
				else if (Pair.Key.Value == TEXT("default"))
				{
					// Compare normalized forms rather than serialized pin text.
					const FDslForm Live = PinDefaultForm((*Pin)->Value, (*Pin)->TypeId, (*Pin)->Facts);
					FDslForm Declared = *Pair.Value;
					if (Forms::TryValueText(*Pair.Value, ValueText))
					{
						FString Why;
						ValueText = ReferencePinText((*Pin)->Facts, ValueText, Why).Get(ValueText);
						Declared = PinDefaultForm(ValueText, (*Pin)->TypeId, (*Pin)->Facts);
					}
					else if (IsPinValueForm(*Pair.Value))
					{
						// Render value forms before comparison; an invalid form remains a mismatch.
						FString Rendered;
						FString Why;
						if (PinValueFormText(*Pair.Value, (*Pin)->Facts, (*Pin)->TypeId, Rendered, Why))
						{
							Declared = PinDefaultForm(Rendered, (*Pin)->TypeId, (*Pin)->Facts);
						}
					}
					double DeclaredNumber = 0.0;
					double LiveNumber = 0.0;
					const bool bMatches = Declared.Equals(Live)
						|| (NumericValue(Declared, DeclaredNumber) && NumericValue(Live, LiveNumber)
							&& DeclaredNumber == LiveNumber);
					if (!bMatches)
					{
						Diags.Warn(FString::Printf(
							TEXT("%s declares :default %s but the entry's default is %s; the graph wins (parameter defaults are not editable from text yet)"),
							*Context, *DescribeForm(*Pair.Value), *DescribeForm(Live)));
					}
				}
				else
				{
					Diags.Warn(FString::Printf(TEXT("%s: unknown declaration keyword ':%s' ignored"),
						*Context, *Pair.Key.Value));
				}
			}
			for (const FDslName& Flag : Flags)
			{
				Diags.Warn(FString::Printf(TEXT("%s: unknown declaration flag ':%s' ignored"),
					*Context, *Flag.Value));
			}
		}
		if (!Missing.IsEmpty())
		{
			Fail(ErrorCodes::UnknownParameter, EGraphDslErrorKind::Schema, FString::Printf(
				TEXT("Parameter(s) not found on (%s %s): %s. Parameters cannot be added from text yet - declare only parameters the entry already has."),
				*EntryHead, *EntryName, *NameListText(Missing)), ParamsForm.Line);
		}
	}

	bool FBlueprintDslLower::IsCustomEventNode(UEdGraphNode* Node)
	{
		/** The class, read straight off the node: the type id carries the event's name, and going
		 *  through the ops seam for this would cost a full pin read per node and could fail before
		 *  the rollback snapshot exists. */
		return Node != nullptr && Node->GetClass() == UK2Node_CustomEvent::StaticClass();
	}

	void FBlueprintDslLower::ReconcileAfterLower()
	{
		if (bFailed)
		{
			return;
		}
		/** Wiring can retype an operator after its defaults were set. Revalidate affected nodes so
		 * an incompatible final value fails this write. */
		for (UEdGraphNode* Valued : RunValuedNodes)
		{
			OpRevalidateNodeDefaults(Valued);
			if (bFailed)
			{
				return;
			}
		}

		/** Delegate-assignment actions create provisional custom events. Remove any that were not
		 * present before the write or explicitly created by the document. */
		for (UEdGraphNode* Node : OpGetNodes())
		{
			if (bFailed)
			{
				return;
			}
			if (Node == nullptr || RunCreatedNodes.Contains(Node) || PreexistingCustomEvents.Contains(Node)
				|| !IsCustomEventNode(Node))
			{
				continue;
			}
			OpDeleteNode(Node);
		}
	}

	bool FBlueprintDslLower::LowerForms(const TArray<FDslForm>& Forms, const FString& EntryName, FGraphDslError& OutError)
	{
		check(Setup.Ops);
		bFailed = false;
		FirstError = FGraphDslError();
		PlacedEntries.Reset();
		AuthoredPosPaths.Reset();
		Warnings.Reset();
		bScopedEntryOverlap = false;
		DeferredCreateDelegate.Reset();
		DeferredLiterals.Reset();
		StaleLedgers.Reset();
		CurrentLedgerKey.Reset();
		PendingStaleWires.Reset();
		Labels.Reset();
		PendingGotoWires.Reset();
		PendingStmtLabel.Reset();
		PendingStmtVia.Reset();
		LabelsEnteredViaBreak.Reset();
		CollectBreakGotoLabels(Forms, LabelsEnteredViaBreak);
		RunCreatedNodes.Reset();
		RunValuedNodes.Reset();
		PreexistingCustomEvents.Reset();
		AdoptedNodes.Reset();
		ReusableByEntry.Reset();
		CurrentEntryNode = nullptr;
		PreexistingNodes = OpGetNodes();
		for (UEdGraphNode* Existing : PreexistingNodes)
		{
			if (IsCustomEventNode(Existing))
			{
				PreexistingCustomEvents.Add(Existing);
			}
		}

		// Top-level comments cannot represent statement-run boxes and are dropped explicitly.
		for (const FDslForm& Form : Forms)
		{
			WarnDroppedComments(Form,
				TEXT("sits on a top-level form and was dropped - own-line comments label statement runs inside a body"));
		}

		TOptional<FGraphSnapshot> Snapshot;
		if (Setup.bWithDeleteNode)
		{
			Snapshot.Emplace();
			BuildSnapshot(Snapshot.GetValue());
		}

		/** For a scoped single-entry write, capture the target's existing footprint before
		 *  processing so cleanup can be restricted to it. */
		TOptional<TSet<FString>> RestrictPaths;
		TOptional<TSet<FString>> RestrictBoxPaths;
		if (!EntryName.IsEmpty() && Snapshot.IsSet())
		{
			UEdGraphNode* Target = FindEntryNode(EntryName);
			if (Target)
			{
				RestrictPaths = ReachableNodePaths(Target);
				if (OtherEntryIn(RestrictPaths.GetValue(), Target))
				{
					bScopedEntryOverlap = true; // typed flag: LowerEntry escalates on this
					OutError = FGraphDslError::Make(ErrorCodes::EntrySharesNodes, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("Entry \"%s\" shares nodes with another entry in this graph, so a scoped per-entry write is not safe. Write the whole graph (drop the entry from the scope) instead."),
						*EntryName));
					return false;
				}
				RestrictBoxPaths = OwnedBoxPaths(RestrictPaths.GetValue());
			}
			else
			{
				RestrictPaths.Emplace();
				RestrictBoxPaths.Emplace();
			}
			if (bFailed)
			{
				OutError = FirstError;
				return false;
			}
		}

		struct FPreparedEntry
		{
			FString Head;
			FString Name;
			TArray<FDslForm> BodyStmts;
			FDslForm Form;
			UEdGraphNode* EventNode = nullptr;
			int32 ParamsIndex = INDEX_NONE;
			// Entry keyword arguments; applied as node configuration on every write.
			TArray<TPair<FString, FString>> Config;
		};

		auto FailAndRollback = [this, &Snapshot, &OutError]()
		{
			if (Snapshot.IsSet())
			{
				RollbackSnapshot(Snapshot.GetValue());
			}
			AppendRefusalHint();
			OutError = FirstError;
			return false;
		};

		// Create every entry before processing bodies so forward references are available.
		TArray<FPreparedEntry> Prepared;
		int32 EventY = 0;
		for (const FDslForm& Form : Forms)
		{
			if (!IsListLike(Form) || Form.Items.Num() < 2)
			{
				Fail(ErrorCodes::UnknownTopLevelForm, EGraphDslErrorKind::UnknownHead, FString::Printf(TEXT("Top-level form must be (event ...) or (fn ...): %s"), *DescribeForm(Form)), Form.Line);
				return FailAndRollback();
			}
			const FDslForm& Head = Form.Items[0];
			if (!IsSymbolNamed(Head, TEXT("event")) && !IsSymbolNamed(Head, TEXT("fn")))
			{
				Fail(ErrorCodes::UnknownTopLevelForm, EGraphDslErrorKind::UnknownHead, FString::Printf(TEXT("Top-level form must start with \"event\" or \"fn\", got: %s"), *DescribeForm(Head)), Form.Line);
				return FailAndRollback();
			}

			// Entry names accept symbols or quoted strings only.
			FString Name;
			if (!Forms::TryNameText(Form.Items[1], Name))
			{
				Fail(ErrorCodes::InvalidDocumentName, EGraphDslErrorKind::BadArgs, FString::Printf(TEXT("(%s ...) name must be a name, got: %s"),
					*Form.Items[0].StringValue, *DescribeForm(Form.Items[1])), Form.Line);
				return FailAndRollback();
			}
			if (!EntryName.IsEmpty() && !Names::EqualsNoCase(Name, EntryName))
			{
				Fail(ErrorCodes::ScopedWriteRenamed, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("entry_name \"%s\" does not match the form (%s %s). A scoped write must contain only that one entry."),
					*EntryName, *Head.StringValue, *Name), Form.Line);
				return FailAndRollback();
			}
			/** Entry metadata sits between the label and the keyword arguments. :!signature names
			 *  the function whose parameters the entry borrows; it is what makes a dotted label the
			 *  handler's own function name rather than a member path. */
			FString SignatureSpelling;
			int32 AfterMeta = 2;
			while (Form.Items.Num() > AfterMeta && Form.Items[AfterMeta].IsMetaKeyword())
			{
				const FString MetaName = Form.Items[AfterMeta].MetaName();
				if (Form.Items.Num() <= AfterMeta + 1)
				{
					Fail(ErrorCodes::MalformedMeta, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("(%s %s ...): metadata :!%s has no value"), *Head.StringValue, *Name, *MetaName),
						Form.Items[AfterMeta].Line);
					return FailAndRollback();
				}
				Meta::FDslMetaValue Value;
				FString Issue;
				const Meta::EDslMetaExtract Outcome = Meta::ExtractPair(
					MetaName, Form.Items[AfterMeta + 1], Meta::Keywords(), EntryMetaKeywords(), Value, Issue);
				if (Outcome == Meta::EDslMetaExtract::Error)
				{
					Fail(ErrorCodes::MalformedMeta, EGraphDslErrorKind::BadArgs,
						FString::Printf(TEXT("(%s %s ...): %s"), *Head.StringValue, *Name, *Issue), Form.Line);
					return FailAndRollback();
				}
				if (Outcome == Meta::EDslMetaExtract::Ignored)
				{
					Diags.Warn(FString::Printf(TEXT("(%s %s ...): %s"), *Head.StringValue, *Name, *Issue));
				}
				if (Value.Is(Meta::SignatureToken))
				{
					if (!SignatureSpelling.IsEmpty())
					{
						Fail(ErrorCodes::MalformedMeta, EGraphDslErrorKind::BadArgs, FString::Printf(
							TEXT("(%s %s ...) carries more than one %s"),
							*Head.StringValue, *Name, Meta::SignatureToken), Form.Line);
						return FailAndRollback();
					}
					SignatureSpelling = Value.Name;
				}
				AfterMeta += 2;
			}
			if (!SignatureSpelling.IsEmpty()
				&& !Head.StringValue.Equals(TEXT("event"), ESearchCase::CaseSensitive))
			{
				Fail(ErrorCodes::MalformedMeta, EGraphDslErrorKind::BadArgs, FString::Printf(
					TEXT("(%s %s ...): %s belongs to an (event ...) entry; a function's parameters are its own."),
					*Head.StringValue, *Name, Meta::SignatureToken), Form.Line);
				return FailAndRollback();
			}
			/** Keyword arguments after the entry name write node configuration (input event
			 *  flags). They precede any (params ...) section. */
			TArray<TPair<FString, FString>> ConfigPairs;
			int32 AfterConfig = AfterMeta;
			while (Form.Items.Num() > AfterConfig
				&& Form.Items[AfterConfig].Kind == EDslFormKind::Symbol
				&& Form.Items[AfterConfig].IsKeyword() && !Form.Items[AfterConfig].IsMetaKeyword())
			{
				const FString Key = Form.Items[AfterConfig].KeywordBody();
				if (Form.Items.Num() <= AfterConfig + 1)
				{
					Fail(ErrorCodes::EntryConfigInvalid, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("entry keyword :%s has no value"), *Key), Form.Items[AfterConfig].Line);
					return FailAndRollback();
				}
				const FDslForm& Value = Form.Items[AfterConfig + 1];
				FString ValueText;
				if (Value.Kind == EDslFormKind::Bool)
				{
					ValueText = Value.bBoolValue ? TEXT("true") : TEXT("false");
				}
				else if (!Forms::TryNameText(Value, ValueText))
				{
					Fail(ErrorCodes::EntryConfigInvalid, EGraphDslErrorKind::BadArgs, FString::Printf(
						TEXT("entry keyword :%s takes a plain value, got: %s"), *Key, *DescribeForm(Value)),
						Value.Line > 0 ? Value.Line : Form.Line);
					return FailAndRollback();
				}
				ConfigPairs.Emplace(Key, ValueText);
				AfterConfig += 2;
			}
			// A declarative (params ...) section may appear only after the entry keywords.
			int32 ParamsIndex = INDEX_NONE;
			if (Form.Items.Num() > AfterConfig && Form.Items[AfterConfig].Kind == EDslFormKind::List
				&& Form.Items[AfterConfig].Head().Equals(TEXT("params"), ESearchCase::CaseSensitive))
			{
				const FDslForm& Section = Form.Items[AfterConfig];
				TSet<FDslName> DeclNames;
				for (int32 DeclIndex = 1; DeclIndex < Section.Items.Num(); ++DeclIndex)
				{
					const FDslForm& Decl = Section.Items[DeclIndex];
					FString DeclName;
					if (Decl.Kind != EDslFormKind::List || Decl.Items.IsEmpty()
						|| Decl.Items[0].IsKeyword() || !Forms::TryNameText(Decl.Items[0], DeclName))
					{
						Fail(ErrorCodes::MalformedParamDecl, EGraphDslErrorKind::BadArgs, FString::Printf(
							TEXT("(params ...) entries must be (Name :type T :default V) declarations, got: %s"),
							*DescribeForm(Decl)), Decl.Line > 0 ? Decl.Line : Section.Line);
						return FailAndRollback();
					}
					if (DeclNames.Contains(FDslName(DeclName)))
					{
						Fail(ErrorCodes::DuplicateParam, EGraphDslErrorKind::BadArgs, FString::Printf(
							TEXT("duplicate parameter declaration \"%s\""), *DeclName),
							Decl.Line > 0 ? Decl.Line : Section.Line);
						return FailAndRollback();
					}
					DeclNames.Add(FDslName(DeclName));
					// ParseDecl ignores positional tokens, so warn about them explicitly.
					for (int32 TokIndex = 1; TokIndex < Decl.Items.Num(); ++TokIndex)
					{
						if (Decl.Items[TokIndex].IsKeyword())
						{
							if (TokIndex + 1 < Decl.Items.Num() && !Decl.Items[TokIndex + 1].IsKeyword())
							{
								++TokIndex;
							}
						}
						else
						{
							Diags.Warn(FString::Printf(
								TEXT("(params ...) declaration \"%s\": stray token %s ignored (declarations are (Name :type T :default V) - did you forget a ':'?)"),
								*DeclName, *DescribeForm(Decl.Items[TokIndex])));
						}
					}
					// Parameter sections are regenerated from pins and cannot retain comments.
					WarnDroppedComments(Decl,
						TEXT("is attached to a parameter declaration and was dropped - the raise regenerates the section from the live pins"));
					for (const FDslForm& DeclItem : Decl.Items)
					{
						WarnDroppedComments(DeclItem,
							TEXT("is attached to a parameter declaration and was dropped - the raise regenerates the section from the live pins"));
					}
				}
				// SliceBody preserves a section's trailing comment; leading comments drop.
				for (const FString& Line : Section.LeadingCommentLines)
				{
					Diags.Warn(FString::Printf(
						TEXT("comment \"; %s\" labels a (params ...) section and was dropped - own-line comments label statement runs inside a body"),
						*Line));
				}
				// A comment on the params symbol is separate from the section's own comment.
				WarnDroppedComments(Section.Items[0],
					TEXT("is attached inside a (params ...) section and was dropped - the raise regenerates the section from the live pins"));
				ParamsIndex = AfterConfig;
			}
			const int32 BodyStart = ParamsIndex == INDEX_NONE ? AfterConfig : ParamsIndex + 1;
			// params is reserved and cannot be a node call elsewhere in the body.
			for (int32 Index = BodyStart; Index < Form.Items.Num(); ++Index)
			{
				if (Form.Items[Index].Kind == EDslFormKind::List
					&& Form.Items[Index].Head().Equals(TEXT("params"), ESearchCase::CaseSensitive))
				{
					Fail(ErrorCodes::ParamsMisplaced, EGraphDslErrorKind::BadArgs,
						TEXT("(params ...) must be the single section immediately after the entry name"),
						Form.Items[Index].Line);
					return FailAndRollback();
				}
			}
			TArray<FDslForm> BodyStmts = SliceBody(Form, BodyStart);

			UEdGraphNode* EventNode = FindEntryNode(Name);
			if (EventNode && !bFailed)
			{
				/** One spelling per node: the entry and the node it adopts must agree on the
				 *  borrowed signature, so a missing key never edits a handler and a present one
				 *  never edits another entry kind that happens to share the label. */
				FString FoundSpelling, FoundName;
				const FBlueprintDslNodeInfo FoundInfo = OpNodeInfo(EventNode);
				const bool bFoundSignature = SplitSignatureEntry(FoundInfo.TypeId, FoundSpelling, FoundName);
				/** A dispatcher's handler is a custom event whose pins happen to match the dispatcher, so the
				 *  plain custom event text describes the same node and may edit it. */
				const bool bPlainCustomEvent = bFoundSignature && SignatureSpelling.IsEmpty()
					&& FoundInfo.NodeClass.Equals(UK2Node_CustomEvent::StaticClass()->GetName(), ESearchCase::CaseSensitive);
				if (!bFailed && !bPlainCustomEvent && bFoundSignature == SignatureSpelling.IsEmpty())
				{
					Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::Schema, bFoundSignature
						? FString::Printf(
							TEXT("the entry \"%s\" borrows the signature `%s`; write (event `%s` %s `%s` ...)."),
							*Name, *FoundSpelling, *Name, Meta::SignatureToken, *FoundSpelling)
						: FString::Printf(
							TEXT("the entry \"%s\" borrows no signature, so it takes no %s."),
							*Name, Meta::SignatureToken), Form.Line);
				}
				else if (!bFailed && !bPlainCustomEvent && bFoundSignature
					&& !Names::EqualsNoCase(FoundSpelling, SignatureSpelling))
				{
					Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::Schema, FString::Printf(
						TEXT("the entry \"%s\" borrows the signature `%s`, not `%s`; a signature is not editable from text."),
						*Name, *FoundSpelling, *SignatureSpelling), Form.Line);
				}
				if (bFailed)
				{
					WrapEntryContext(Head.StringValue, Name);
					return FailAndRollback();
				}
			}
			if (!EventNode && !bFailed)
			{
				const FString MarkedName = Name.StartsWith(UE::BlueprintReferences::CustomEventPrefix, ESearchCase::CaseSensitive)
					? Name.Mid(FCString::Strlen(UE::BlueprintReferences::CustomEventPrefix)) : FString();
				if (!Head.StringValue.Equals(TEXT("event"), ESearchCase::CaseSensitive))
				{
					// A function graph exists before its text is written, so its entry is never created here.
					Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::ApplyFailed, FString::Printf(
						TEXT("(fn `%s` ...) found no entry node in its function graph."), *Name));
				}
				else if (!MarkedName.IsEmpty() && SignatureSpelling.IsEmpty() && !NeedsCustomEventMarker(MarkedName))
				{
					Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::Schema, FString::Printf(
						TEXT("custom event labels are bare; write (event `%s` ...)"), *MarkedName));
				}
				else
				{
					const FBlueprintDslNodeResult Result = Setup.Ops->CreateMemberNode(Setup.Graph,
						EntryIdentityForLabel(Name, SignatureSpelling), EBpMemberOpKind::EntryPoint, FIntPoint(0, EventY));
					if (!Result.bSuccess)
					{
						Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::ApplyFailed, Result.Error);
					}
					else
					{
						RunCreatedNodes.Add(Result.Node);
						EventNode = Result.Node;
					}
				}
			}
			if (!bFailed && !EventNode)
			{
				Fail(ErrorCodes::EntryCreateFailed, EGraphDslErrorKind::ApplyFailed, FString::Printf(TEXT("Could not find or create entry node for \"%s\""), *Name));
			}
			if (!bFailed)
			{
				const FBlueprintDslNodeInfo EventInfo = OpNodeInfo(EventNode);
				// Remember where this entry sits so the caller can restore it after compiling.
				PlacedEntries.Emplace(EventNode, EventInfo.Position);
			}
			if (bFailed)
			{
				WrapEntryContext(Head.StringValue, Name);
				return FailAndRollback();
			}

			FPreparedEntry Entry;
			Entry.Head = Head.StringValue;
			Entry.Name = Name;
			Entry.BodyStmts = MoveTemp(BodyStmts);
			Entry.Form = Form;
			Entry.EventNode = EventNode;
			Entry.ParamsIndex = ParamsIndex;
			Entry.Config = MoveTemp(ConfigPairs);
			Prepared.Add(MoveTemp(Entry));
			EventY += 600; // vertical stride between newly created entry nodes
		}

		/** The held nodes a form may take over are those of its own entry, found before any body severs a link: never another
		 *  entry's, and never one that an existing root the document leaves out also reaches, since the write keeps that root and
		 *  taking the node over would cut it off. */
		TSet<UEdGraphNode*> KeptReach;
		{
			TSet<UEdGraphNode*> Written;
			for (const FPreparedEntry& Entry : Prepared)
			{
				Written.Add(Entry.EventNode);
			}
			for (UEdGraphNode* Node : PreexistingNodes)
			{
				if (!Written.Contains(Node) && IsRootNode(Node))
				{
					KeptReach.Append(DirectedFootprint(Node));
				}
			}
			if (bFailed)
			{
				return FailAndRollback();
			}
		}
		for (const FPreparedEntry& Entry : Prepared)
		{
			TSet<UEdGraphNode*> Footprint;
			if (RestrictPaths.IsSet())
			{
				for (UEdGraphNode* Node : PreexistingNodes)
				{
					if (RestrictPaths->Contains(Node->GetPathName()))
					{
						Footprint.Add(Node);
					}
				}
			}
			else if (PreexistingNodes.Contains(Entry.EventNode))
			{
				Footprint = DirectedFootprint(Entry.EventNode);
			}
			CollectReusableNodes(Entry.EventNode, Footprint.Difference(KeptReach));
			if (bFailed)
			{
				return FailAndRollback();
			}
		}

		// Re-read entry pins because skeleton compilation may reconstruct them.
		for (const FPreparedEntry& Entry : Prepared)
		{
			// An entry present in the document owns a binding table even when it is empty.
			CurrentLedgerKey = Entry.Name.ToLower();
			CurrentEntryNode = Entry.EventNode;
			StaleLedgers.FindOrAdd(CurrentLedgerKey);

			const FBlueprintDslNodeInfo EventInfo = OpNodeInfo(Entry.EventNode);
			const FIntPoint EventPos = EventInfo.Position;

			// Configuration applies on every write: unnamed keys return to their defaults.
			if (!bFailed)
			{
				const FBlueprintDslOpResult ConfigResult = Setup.Ops->SetNodeConfig(Entry.EventNode, Entry.Config);
				if (!ConfigResult.bSuccess)
				{
					Fail(ErrorCodes::EntryConfigInvalid, EGraphDslErrorKind::BadArgs, ConfigResult.Error);
				}
			}

			const TOptional<FBlueprintDslPinRef> ThenPin = ExecOut(EventInfo, PinThen);
			FLowerCtx ChildCtx;
			if (ThenPin.IsSet())
			{
				ChildCtx.PendingExec.Add(ThenPin.GetValue());
			}

			// Parameter bindings use the decoded live pin names.
			FBindings Bindings;
			TMap<FDslName, const FBlueprintDslPinInfo*> DataPins;
			for (const FBlueprintDslPinInfo& Pin : EventInfo.OutputPins)
			{
				if (!IsExecPin(Pin) && !Pin.Name.Equals(OutputDelegatePin, ESearchCase::CaseSensitive))
				{
					RegisterBinding(Bindings, Pin.Name, Pin.PinId);
					DataPins.Add(FDslName(Pin.Name), &Pin);
				}
			}

			if (!bFailed && Entry.ParamsIndex != INDEX_NONE)
			{
				VerifyParamsSection(Entry.Form.Items[Entry.ParamsIndex], Entry.Head, Entry.Name, DataPins);
			}

			if (!bFailed && !Bindings.Contains(FDslName(TEXT("self"))) && UsesSymbol(Entry.BodyStmts, TEXT("self")))
			{
				UEdGraphNode* SelfNode = OpCreateNode(SelfRefType(), FIntPoint(EventPos.X, EventPos.Y - 80));
				if (SelfNode && !bFailed)
				{
					const FBlueprintDslNodeInfo SelfInfo = OpNodeInfo(SelfNode);
					for (const FBlueprintDslPinInfo& Pin : SelfInfo.OutputPins)
					{
						if (Pin.Name.Equals(TEXT("self"), ESearchCase::CaseSensitive))
						{
							Bindings.Add(FDslName(TEXT("self")), Pin.PinId);
							break;
						}
					}
				}
			}

			if (!bFailed)
			{
				if (ThenPin.IsSet())
				{
					ProcessStmts(Entry.BodyStmts, Bindings, ChildCtx);
				}
				else
				{
					// A then-less entry (input events) takes its flow in named sections.
					ProcessSectionedEntryBody(Entry.BodyStmts, EventInfo, Bindings, ChildCtx);
				}
			}
			if (!bFailed)
			{
				// Nothing after this entry can resolve its remaining deferred literals.
				DrainDeferredLiterals(/*bForce*/ true);
			}
			if (bFailed)
			{
				WrapEntryContext(Entry.Head, Entry.Name);
				return FailAndRollback();
			}
		}
		CurrentLedgerKey.Reset();
		CurrentEntryNode = nullptr;

		// Resolve deferred wires after all producer bindings are known.
		ResolveStaleWires(/*bScopedWrite*/ !EntryName.IsEmpty());
		if (bFailed)
		{
			return FailAndRollback();
		}

		// Goto wires resolve once every labeled statement's node exists.
		ResolveGotoWires();
		if (bFailed)
		{
			return FailAndRollback();
		}

		// Create Event binding requires OutputDelegate wiring to exist first.
		for (const TPair<UEdGraphNode*, FString>& Deferred : DeferredCreateDelegate)
		{
			OpSetCreateDelegateEvent(Deferred.Key, CustomEventFuncNameForLabel(Deferred.Value));
			if (bFailed)
			{
				return FailAndRollback();
			}
		}

		ReconcileAfterLower();
		if (bFailed)
		{
			return FailAndRollback();
		}

		if (Snapshot.IsSet())
		{
			DeleteStale(Snapshot.GetValue(), RestrictPaths.IsSet() ? &RestrictPaths.GetValue() : nullptr);
			if (Setup.bWithCommentBoxes && !Snapshot->PreExistingCommentPaths.IsEmpty())
			{
				DeleteStaleComments(Snapshot.GetValue(), RestrictBoxPaths.IsSet() ? &RestrictBoxPaths.GetValue() : nullptr);
			}
			if (bFailed)
			{
				OutError = FirstError;
				return false;
			}
		}
		return true;
	}

	// Snapshot

	void FBlueprintDslLower::BuildSnapshot(FGraphSnapshot& OutSnapshot)
	{
		for (UEdGraphNode* Node : OpGetNodes())
		{
			const FString Path = Node->GetPathName();
			OutSnapshot.PreExistingPaths.Add(Path);
			const FBlueprintDslNodeInfo Info = OpNodeInfo(Node);
			// Capture exec and data links because anchored nodes are rewired in place.
			for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
			{
				if (!Pin.ConnectedPins.IsEmpty())
				{
					FGraphSnapshot::FExecConnection Connection;
					Connection.SrcNodePath = Path;
					Connection.SrcPinName = Pin.Name;
					for (const FBlueprintDslPinRef& Connected : Pin.ConnectedPins)
					{
						FGraphSnapshot::FStablePinRef Target;
						Target.NodePath = Connected.Node ? Connected.Node->GetPathName() : FString();
						Target.IndexId = Connected.IndexId;
						Target.bIsInput = true;
						Connection.Targets.Add(MoveTemp(Target));
					}
					OutSnapshot.Connections.Add(MoveTemp(Connection));
				}
			}
			// An anchor has its pin defaults rewritten in place, and a node a form takes over is reset first.
			for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
			{
				if (!IsExecPin(Pin))
				{
					FGraphSnapshot::FAnchorPinValue Value;
					Value.NodePath = Path;
					Value.IndexId = Pin.PinId.IndexId;
					Value.Value = Pin.Value;
					OutSnapshot.AnchorPinValues.Add(MoveTemp(Value));
				}
			}
			OutSnapshot.NodeNotes.Add(Path, { Info.Note, Info.bNotePinned });
		}
		if (Setup.bWithCommentBoxes)
		{
			for (UEdGraphNode* Box : OpListCommentBoxes())
			{
				OutSnapshot.PreExistingCommentPaths.Add(Box->GetPathName());
			}
		}
	}

	void FBlueprintDslLower::RollbackSnapshot(const FGraphSnapshot& Snapshot)
	{
		// Temporarily clear the first failure so wrappers can perform rollback; restore it after.
		const bool bWasFailed = bFailed;
		const FGraphDslError SavedError = FirstError;
		bFailed = false;
		FirstError = FGraphDslError();
		for (UEdGraphNode* Node : OpGetNodes())
		{
			if (!Snapshot.PreExistingPaths.Contains(Node->GetPathName()))
			{
				/** A refused delete must not abort the remaining restores. The failed write drops
				 * its warnings, so report through the log instead. */
				const FBlueprintDslOpResult Deleted = Setup.Ops->DeleteNode(Node);
				if (!Deleted.bSuccess)
				{
					UE_LOGF(LogTemp, Warning,
						"BlueprintDsl: rollback could not delete a node created by the failed write: %ls",
						*Deleted.Error);
				}
			}
		}
		TMap<FString, UEdGraphNode*> PathToNode;
		for (UEdGraphNode* Node : OpGetNodes())
		{
			PathToNode.Add(Node->GetPathName(), Node);
		}
		for (const FGraphSnapshot::FExecConnection& Connection : Snapshot.Connections)
		{
			UEdGraphNode* const* SrcNode = PathToNode.Find(Connection.SrcNodePath);
			if (!SrcNode)
			{
				continue;
			}
			const FBlueprintDslNodeInfo SrcInfo = Setup.Ops->GetNodeInfo(*SrcNode);
			const FBlueprintDslPinInfo* SrcPin = nullptr;
			for (const FBlueprintDslPinInfo& Pin : SrcInfo.OutputPins)
			{
				if (Pin.Name.Equals(Connection.SrcPinName, ESearchCase::CaseSensitive))
				{
					SrcPin = &Pin;
					break;
				}
			}
			if (!SrcPin)
			{
				continue;
			}
			for (const FGraphSnapshot::FStablePinRef& Target : Connection.Targets)
			{
				UEdGraphNode* const* TgtNode = PathToNode.Find(Target.NodePath);
				if (!TgtNode)
				{
					continue;
				}
				// Reconnecting a live link would duplicate it.
				bool bStillLinked = false;
				for (const FBlueprintDslPinRef& Live : SrcPin->ConnectedPins)
				{
					bStillLinked |= Live.Node == *TgtNode && Live.IndexId == Target.IndexId;
				}
				if (bStillLinked)
				{
					continue;
				}
				const FBlueprintDslNodeInfo TgtInfo = Setup.Ops->GetNodeInfo(*TgtNode);
				const TArray<FBlueprintDslPinInfo>& TgtPins = Target.bIsInput ? TgtInfo.InputPins : TgtInfo.OutputPins;
				for (const FBlueprintDslPinInfo& Pin : TgtPins)
				{
					if (Pin.PinId.IndexId == Target.IndexId)
					{
						Setup.Ops->ConnectPins(SrcPin->PinId, Pin.PinId);
						break;
					}
				}
			}
		}
		for (const TPair<FString, FGraphSnapshot::FNodeNote>& Saved : Snapshot.NodeNotes)
		{
			UEdGraphNode* const* Node = PathToNode.Find(Saved.Key);
			if (Node && AdoptedNodes.Contains(*Node))
			{
				Setup.Ops->SetNodeNote(*Node, Saved.Value.Text);
				Setup.Ops->SetNodeNotePinned(*Node, Saved.Value.bPinned);
			}
		}
		// Restore defaults an anchor rewrote in place or a taken-over node was reset from.
		for (const FGraphSnapshot::FAnchorPinValue& Saved : Snapshot.AnchorPinValues)
		{
			UEdGraphNode* const* Node = PathToNode.Find(Saved.NodePath);
			if (!Node)
			{
				continue;
			}
			const FBlueprintDslNodeInfo Info = Setup.Ops->GetNodeInfo(*Node);
			if (!AdoptedNodes.Contains(*Node) && AnchorKindOfClass(Info.NodeClass) == EBpAnchorKind::None)
			{
				continue;
			}
			for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
			{
				if (Pin.PinId.IndexId == Saved.IndexId)
				{
					if (!Pin.Value.Equals(Saved.Value, ESearchCase::CaseSensitive))
					{
						Setup.Ops->SetPinValue(Pin.PinId, Saved.Value);
					}
					break;
				}
			}
		}
		bFailed = bWasFailed;
		FirstError = SavedError;
	}

	void FBlueprintDslLower::DeleteStaleComments(const FGraphSnapshot& Snapshot, const TSet<FString>* RestrictBoxPaths)
	{
		for (UEdGraphNode* Box : OpListCommentBoxes())
		{
			const FString Path = Box->GetPathName();
			if (!Snapshot.PreExistingCommentPaths.Contains(Path))
			{
				continue;
			}
			if (RestrictBoxPaths && !RestrictBoxPaths->Contains(Path))
			{
				continue;
			}
			OpRemoveCommentBox(Box);
		}
	}

	void FBlueprintDslLower::DeleteStale(const FGraphSnapshot& Snapshot, const TSet<FString>* RestrictPaths)
	{
		// Directed reachability: exec outputs forward, data inputs back to their producers.
		TMap<FString, FString> TypeIdByPath;
		TMap<FString, bool> IsRootByPath;
		TMap<FString, TArray<FString>> NeighborsByPath;
		TSet<FString> AnchorPaths;
		for (UEdGraphNode* Node : OpGetNodes())
		{
			const FString Path = Node->GetPathName();
			const FBlueprintDslNodeInfo Info = OpNodeInfo(Node);
			TypeIdByPath.Add(Path, Info.TypeId);
			/** Anchors cannot be recreated, so they are never deleted. They are not roots: an anchor
			 *  the document omits keeps none of its old producers or successors. */
			if (AnchorKindOfClass(Info.NodeClass) != EBpAnchorKind::None)
			{
				AnchorPaths.Add(Path);
			}
			bool bHasExecOut = false;
			for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
			{
				bHasExecOut |= IsExecPin(Pin);
			}
			bool bHasExecIn = false;
			for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
			{
				bHasExecIn |= IsExecPin(Pin);
			}
			IsRootByPath.Add(Path, bHasExecOut && !bHasExecIn);
			TArray<FString>& Neighbors = NeighborsByPath.Add(Path);
			for (const FBlueprintDslPinInfo& Pin : Info.OutputPins)
			{
				if (IsExecPin(Pin))
				{
					for (const FBlueprintDslPinRef& Connected : Pin.ConnectedPins)
					{
						if (Connected.Node)
						{
							Neighbors.Add(Connected.Node->GetPathName());
						}
					}
				}
			}
			for (const FBlueprintDslPinInfo& Pin : Info.InputPins)
			{
				if (!IsExecPin(Pin))
				{
					for (const FBlueprintDslPinRef& Connected : Pin.ConnectedPins)
					{
						if (Connected.Node)
						{
							Neighbors.Add(Connected.Node->GetPathName());
						}
					}
				}
			}
		}

		// Exclude existing entry nodes whose type this lowerer has just recreated.
		TSet<FDslName> NewRootTypeIds;
		for (const TPair<FString, bool>& Pair : IsRootByPath)
		{
			if (Pair.Value && !Snapshot.PreExistingPaths.Contains(Pair.Key))
			{
				NewRootTypeIds.Add(FDslName(TypeIdByPath.FindChecked(Pair.Key)));
			}
		}
		TArray<FString> RootPaths;
		for (const TPair<FString, bool>& Pair : IsRootByPath)
		{
			if (Pair.Value && !(Snapshot.PreExistingPaths.Contains(Pair.Key)
				&& NewRootTypeIds.Contains(FDslName(TypeIdByPath.FindChecked(Pair.Key)))))
			{
				RootPaths.Add(Pair.Key);
			}
		}

		TSet<FString> Visited;
		TArray<FString> Queue = RootPaths; // Pop() takes from the end: depth-first order
		while (!Queue.IsEmpty())
		{
			const FString Path = Queue.Pop();
			if (Visited.Contains(Path))
			{
				continue;
			}
			Visited.Add(Path);
			if (const TArray<FString>* Neighbors = NeighborsByPath.Find(Path))
			{
				Queue.Append(*Neighbors);
			}
		}

		TSet<FString> StalePaths;
		for (const FString& Path : Snapshot.PreExistingPaths)
		{
			if (!Visited.Contains(Path) && !AnchorPaths.Contains(Path) && TypeIdByPath.Contains(Path))
			{
				StalePaths.Add(Path);
			}
		}
		if (RestrictPaths)
		{
			StalePaths = StalePaths.Intersect(*RestrictPaths);
		}

		for (UEdGraphNode* Node : OpGetNodes())
		{
			if (!StalePaths.Contains(Node->GetPathName()))
			{
				continue;
			}
			/** Keep undeletable nodes, such as a function Return Node, without treating them as roots.
			 *  Omitted upstream producers can then be removed, leaving their inputs disconnected. */
			if (!Node->CanUserDeleteNode())
			{
				Diags.Warn(FString::Printf(
					TEXT("node \"%s\" is not referenced by the document but cannot be deleted, so it was kept"),
					*Node->GetName()));
				continue;
			}
			OpDeleteNode(Node);
		}
	}
}
