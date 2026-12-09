// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2Node_SubsonicParameterNodeBase.h"

#include "BlueprintActionDatabaseRegistrar.h"
#include "BlueprintNodeSpawner.h"
#include "CoreGlobals.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "KismetCompiler.h"
#include "Styling/AppStyle.h"
#include "SubsonicEventCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(K2Node_SubsonicParameterNodeBase)

#define LOCTEXT_NAMESPACE "K2Node_SubsonicParameterNodeBase"

namespace UE::Subsonic::Editor
{
	namespace SubsonicParameterNodeBasePrivate
	{
		const FName TargetPinName = TEXT("Target");
		const FName ParametersPinName = TEXT("Parameters");
		const FName SucceededPinName = TEXT("Succeeded");
		const FName FailedPinName = TEXT("Failed");

		// Name of the by-ref parameter store argument on every executor entry point the nodes expand
		// into.
		const FName OverrideArgumentName = TEXT("Override");
	} // namespace SubsonicParameterNodeBasePrivate

	void UK2Node_SubsonicParameterNodeBase::AddAllParameterPins()
	{
#if WITH_EDITORONLY_DATA
		if (!HasParameterSurface())
		{
			return;
		}

		bool bChanged = false;
		for (const FSubsonicParameterSignature& ParamSig : GetResolvedParameters())
		{
			if (!ActiveParameterPinNames.Contains(ParamSig.Name))
			{
				if (!bChanged)
				{
					Modify();
					bChanged = true;
				}
				ActiveParameterPinNames.Add(ParamSig.Name);
			}
		}

		if (!bChanged)
		{
			return;
		}

		OnParameterPinsChanged();
		ReconstructNode();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::AddParameterPin(FName ParameterName)
	{
#if WITH_EDITORONLY_DATA
		if (!HasParameterSurface() || ParameterName.IsNone() || ActiveParameterPinNames.Contains(ParameterName))
		{
			return;
		}

		const bool bIsValid = GetResolvedParameters().ContainsByPredicate(
			[ParameterName](const FSubsonicParameterSignature& Candidate) { return Candidate.Name == ParameterName; });
		if (!bIsValid)
		{
			return;
		}

		Modify();
		ActiveParameterPinNames.Add(ParameterName);
		OnParameterPinsChanged();
		ReconstructNode();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::AllocateDefaultPins()
	{
		using namespace SubsonicParameterNodeBasePrivate;

		CreatePin(EGPD_Input, UEdGraphSchema_K2::PC_Exec, UEdGraphSchema_K2::PN_Execute);

		// Succeeded / Failed exec outs, modelled after UK2Node_GetDataTableRow's "Row Found / Row Not
		// Found" pattern, so a stale executor is branchable rather than silently dropped.
		UEdGraphPin* SucceededPin = CreatePin(EGPD_Output, UEdGraphSchema_K2::PC_Exec, SucceededPinName);
		SucceededPin->PinFriendlyName = LOCTEXT("SucceededPinFriendly", "Succeeded");
		UEdGraphPin* FailedPin = CreatePin(EGPD_Output, UEdGraphSchema_K2::PC_Exec, FailedPinName);
		FailedPin->PinFriendlyName = LOCTEXT("FailedPinFriendly", "Failed");

		UEdGraphPin* TargetPin = CreatePin(
			EGPD_Input,
			UEdGraphSchema_K2::PC_Object,
			USubsonicEventCollectionExecutor::StaticClass(),
			TargetPinName);
		TargetPin->PinToolTip = GetTargetPinTooltip().ToString();

		CreateNodeSpecificPins();

		// Layout decision: with a Collection bound, per-parameter pins are opt-in and no store pin
		// appears. Without one, the whole payload flows through the FSubsonicParameterStore pin.
		if (IsCollectionResolved())
		{
			CreateParameterPins();
		}
		else
		{
			CreateUnresolvedLayoutPins();
		}

		Super::AllocateDefaultPins();
	}

	void UK2Node_SubsonicParameterNodeBase::AutowireNewNode(UEdGraphPin* FromPin)
	{
		Super::AutowireNewNode(FromPin);

		// The drag-from-pin flow autowires the Target pin after PostPlacedNewNode has already run, so
		// the seed there saw an unwired Target. Re-seed now that the connection exists.
		SeedInterfaceCollectionFromGraph();
	}

	void UK2Node_SubsonicParameterNodeBase::BreakLinksOnStaleParameterPins()
	{
#if WITH_EDITORONLY_DATA
		// Pin reconstruction matches old pins to new ones by name and transfers connections verbatim
		// once a pin is wired, so a parameter that changed type keeps a link the schema rejects. Break
		// those links here, while the old pins are still live.
		TMap<FName, const FSubsonicParameterSignature*> ParamByName;
		for (const FSubsonicParameterSignature& ParamSig : GetResolvedParameters())
		{
			ParamByName.Add(ParamSig.Name, &ParamSig);
		}

		for (UEdGraphPin* Pin : Pins)
		{
			const FName ParamName = K2NodeUtils::GetParameterNameFromPin(Pin);
			if (ParamName.IsNone() || Pin->LinkedTo.IsEmpty())
			{
				continue;
			}

			const FSubsonicParameterSignature* const* ParamSig = ParamByName.Find(ParamName);
			if (ParamSig == nullptr || (*ParamSig)->PinType != Pin->PinType)
			{
				Pin->Modify();
				Pin->BreakAllPinLinks();
			}
		}
#endif // WITH_EDITORONLY_DATA
	}

	bool UK2Node_SubsonicParameterNodeBase::CanSplitPin(const UEdGraphPin* Pin) const
	{
		// Splitting a per-parameter pin would add sub-pins the expansion cannot map back to a single
		// named parameter value.
		if (!K2NodeUtils::GetParameterNameFromPin(Pin).IsNone())
		{
			return false;
		}

		return Super::CanSplitPin(Pin);
	}

	void UK2Node_SubsonicParameterNodeBase::CreateParameterPins()
	{
#if WITH_EDITORONLY_DATA
		if (!HasParameterSurface() || ActiveParameterPinNames.IsEmpty())
		{
			return;
		}

		const TArray<FSubsonicParameterSignature>& Parameters = GetResolvedParameters();
		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();

		// Iterate ActiveParameterPinNames in stored order so pin order on the graph node mirrors add
		// order from the Details panel. Entries that no longer resolve to a parameter are skipped --
		// DiagnosePinSignature surfaces those so the user can rebuild.
		for (const FName& ActiveName : ActiveParameterPinNames)
		{
			const FSubsonicParameterSignature* ParamSig = Parameters.FindByPredicate(
				[ActiveName](const FSubsonicParameterSignature& Candidate) { return Candidate.Name == ActiveName; });
			if (!ParamSig)
			{
				continue;
			}

			UEdGraphPin* ParamPin = CreatePin(EGPD_Input, ParamSig->PinType, K2NodeUtils::MakeParameterPinName(ActiveName));
			ParamPin->PinFriendlyName = FText::FromName(ActiveName);

			if (!ParamSig->DefaultValueString.IsEmpty())
			{
				Schema->SetPinAutogeneratedDefaultValue(ParamPin, ParamSig->DefaultValueString);
			}
			else
			{
				Schema->SetPinAutogeneratedDefaultValueBasedOnType(ParamPin);
			}
		}
#endif // WITH_EDITORONLY_DATA
	}

	FPinSignatureDiagnostic UK2Node_SubsonicParameterNodeBase::DiagnosePinSignature() const
	{
		FPinSignatureDiagnostic Result;

		// Unresolved-mode authoring: no per-parameter pins are expected and the Rebuild button has
		// nothing to do. Skip without flagging stale.
		if (!IsCollectionResolved())
		{
			return Result;
		}

#if WITH_EDITORONLY_DATA
		Result = DiagnoseParameterSource();
		if (Result.bIsStale || !HasParameterSurface())
		{
			return Result;
		}

		TMap<FName, const FSubsonicParameterSignature*> ParamByName;
		for (const FSubsonicParameterSignature& ParamSig : GetResolvedParameters())
		{
			ParamByName.Add(ParamSig.Name, &ParamSig);
		}

		// Walk the user's opt-in list. Each entry must still exist on the parameter surface and have a
		// live pin of the matching type.
		for (const FName& ActiveName : ActiveParameterPinNames)
		{
			const FSubsonicParameterSignature* const* ParamSig = ParamByName.Find(ActiveName);
			if (!ParamSig)
			{
				Result.bIsStale = true;
				Result.Reason = FText::Format(
					LOCTEXT("PinDiag_ActiveStaleFmt", "Active parameter '{0}' is no longer defined by {1}."),
					FText::FromName(ActiveName),
					GetParameterSourceDescription());
				return Result;
			}

			const UEdGraphPin* MatchingPin = FindPin(K2NodeUtils::MakeParameterPinName(ActiveName), EGPD_Input);
			if (!MatchingPin)
			{
				Result.bIsStale = true;
				Result.Reason = FText::Format(
					LOCTEXT("PinDiag_MissingActivePinFmt", "Active parameter '{0}' has no pin on the node."),
					FText::FromName(ActiveName));
				return Result;
			}

			if ((*ParamSig)->PinType != MatchingPin->PinType)
			{
				Result.bIsStale = true;
				Result.Reason = FText::Format(
					LOCTEXT("PinDiag_TypeMismatchFmt", "Pin '{0}' type does not match parameter '{1}' on {2}."),
					MatchingPin->PinFriendlyName.IsEmpty() ? FText::FromName(MatchingPin->PinName) : MatchingPin->PinFriendlyName,
					FText::FromName(ActiveName),
					GetParameterSourceDescription());
				return Result;
			}
		}

		// Walk the live pin set for parameter pins that were not opted in. A stale reconstruction can
		// leave one behind.
		const TSet<FName> ActiveSet(ActiveParameterPinNames);
		for (const UEdGraphPin* Pin : Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Input)
			{
				continue;
			}

			const FName ParamName = K2NodeUtils::GetParameterNameFromPin(Pin);
			if (ParamName.IsNone() || ActiveSet.Contains(ParamName))
			{
				continue;
			}

			Result.bIsStale = true;
			Result.Reason = FText::Format(
				LOCTEXT("PinDiag_ExtraPinFmt", "Pin '{0}' is not in the active parameter set on this node."),
				Pin->PinFriendlyName.IsEmpty() ? FText::FromName(Pin->PinName) : Pin->PinFriendlyName);
			return Result;
		}
#endif // WITH_EDITORONLY_DATA

		return Result;
	}

	void UK2Node_SubsonicParameterNodeBase::EarlyValidation(FCompilerResultsLog& MessageLog) const
	{
		Super::EarlyValidation(MessageLog);

		const UEdGraphPin* TargetPin = GetTargetPin();
		if (!TargetPin)
		{
			MessageLog.Error(*FText::Format(
				LOCTEXT("MissingPinsFmt", "{0} node is missing required pins: @@"), GetNodeDisplayLabel()).ToString(), this);
			return;
		}

		if (TargetPin->LinkedTo.IsEmpty() && TargetPin->DefaultObject == nullptr)
		{
			MessageLog.Error(*FText::Format(
				LOCTEXT("NoTargetFmt", "{0}: Target executor is not connected. @@"), GetNodeDisplayLabel()).ToString(), this);
			return;
		}

		ValidateNodeSpecific(MessageLog);

		const FPinSignatureDiagnostic Diagnosis = DiagnosePinSignature();
		if (Diagnosis.bIsStale)
		{
			MessageLog.Error(*FText::Format(
				LOCTEXT("StaleSignatureFmt", "{0}: {1} Click 'Rebuild Node' in the Details panel to update. @@"),
				GetNodeDisplayLabel(),
				Diagnosis.Reason).ToString(), this);
		}
	}

	void UK2Node_SubsonicParameterNodeBase::ExpandNode(FKismetCompilerContext& CompilerContext, UEdGraph* SourceGraph)
	{
		using namespace SubsonicParameterNodeBasePrivate;

		Super::ExpandNode(CompilerContext, SourceGraph);

		const UEdGraphSchema_K2* Schema = CompilerContext.GetSchema();

		UEdGraphPin* OriginalExecPin = GetExecPin();
		UEdGraphPin* OriginalTargetPin = GetTargetPin();
		UEdGraphPin* OriginalParametersPin = GetParametersPin();
		UEdGraphPin* OriginalSucceededPin = GetSucceededPin();
		UEdGraphPin* OriginalFailedPin = GetFailedPin();

		// OriginalParametersPin is permitted to be nullptr -- the per-parameter layout omits it. The
		// others are required for the node to compile.
		const UFunction* ExpansionFunction = GetExpansionFunction();
		if (!OriginalExecPin || !OriginalTargetPin || !OriginalSucceededPin || !OriginalFailedPin || !ExpansionFunction)
		{
			CompilerContext.MessageLog.Error(*FText::Format(
				LOCTEXT("ExpansionMissingPinsFmt", "{0}: internal pins missing during expansion. @@"), GetNodeDisplayLabel()).ToString(), this);
			BreakAllNodeLinks();
			return;
		}

		// Spawn a single intermediate UK2Node_CallFunction targeting the executor entry point. Declared
		// arguments are wired below; opted-in per-parameter pins are appended as variadic Name/Value arg
		// pairs after AllocateDefaultPins. Variadic UFUNCTION metadata tells the BP compiler's
		// CallFunctionHandler to collect the unmatched pins as arguments, emitted in pin order.
		UK2Node_CallFunction* CallNode = CompilerContext.SpawnIntermediateNode<UK2Node_CallFunction>(this, SourceGraph);
		CallNode->SetFromFunction(ExpansionFunction);
		CallNode->AllocateDefaultPins();

		if (UEdGraphPin* CallSelfPin = Schema->FindSelfPin(*CallNode, EGPD_Input))
		{
			if (OriginalTargetPin->LinkedTo.Num() > 0)
			{
				CompilerContext.MovePinLinksToIntermediate(*OriginalTargetPin, *CallSelfPin);
			}
			else
			{
				CallSelfPin->DefaultObject = OriginalTargetPin->DefaultObject;
			}
		}

		// Thread the parameter store into the Override argument. Absent in the per-parameter layout,
		// where AutoCreateRefTerm on the UFUNCTION supplies an empty store for the unconnected pin.
		if (OriginalParametersPin)
		{
			UEdGraphPin* CallOverridePin = CallNode->FindPinChecked(OverrideArgumentName);
			if (OriginalParametersPin->LinkedTo.Num() > 0)
			{
				CompilerContext.MovePinLinksToIntermediate(*OriginalParametersPin, *CallOverridePin);
			}
			else
			{
				CallOverridePin->DefaultValue = OriginalParametersPin->DefaultValue;
			}
		}

		BindExpansionArguments(CompilerContext, *CallNode);

		// Append variadic (Name, Value) arg-pin pairs for each per-parameter pin the node emits. The pin
		// set is already shape-correct from edit-time CreateParameterPins, so no Collection
		// re-resolution happens at compile time -- pins are the authoritative contract.
		int32 VariadicIndex = 0;
		for (UEdGraphPin* SourcePin : Pins)
		{
			if (!SourcePin || SourcePin->Direction != EGPD_Input)
			{
				continue;
			}

			const FName SourceParamName = K2NodeUtils::GetParameterNameFromPin(SourcePin);
			if (SourceParamName.IsNone() || !ShouldEmitParameterPin(*SourcePin))
			{
				continue;
			}

			// The parameter's display name, recovered once; reused for the FName default and the
			// friendly-name on both variadic pins so compile errors and the inspector reference the
			// parameter the user actually authored ("Freq" / "Freq Name" instead of "Param Value 0" /
			// "Param Name 0").
			const FString ParamNameStr = SourceParamName.ToString();

			// CallFunctionHandler rejects unwired variadic pins, so every Name/Value pair has to flow in
			// through a wire. Spawn a literal-providing intermediate for any literal default so the
			// variadic pin sees a connection.
			const FName VariadicNamePinName(*FString::Printf(TEXT("ParamName_%d"), VariadicIndex));
			UEdGraphPin* VariadicNamePin = CallNode->CreatePin(EGPD_Input, K2NodeUtils::GetNamePinType(), VariadicNamePinName);
			VariadicNamePin->PinFriendlyName = FText::FromString(FString::Printf(TEXT("%s Name"), *ParamNameStr));

			const FEdGraphPinType NamePinType = K2NodeUtils::GetNamePinType();
			if (UEdGraphPin* NameLiteralOutput = K2NodeUtils::SpawnLiteralProvidingOutput(
					CompilerContext, SourceGraph, this, NamePinType, ParamNameStr, /*InDefaultObject=*/ nullptr, FText::GetEmpty()))
			{
				Schema->TryCreateConnection(NameLiteralOutput, VariadicNamePin);
			}
			else
			{
				CompilerContext.MessageLog.Error(*FText::Format(
					LOCTEXT("LiteralNameSpawnFailedFmt", "{0}: failed to synthesize literal name for parameter '{1}'. @@"),
					GetNodeDisplayLabel(),
					FText::FromString(ParamNameStr)).ToString(), this);
			}

			// Value arg: typed from the source pin, whose concrete type was baked in at edit time.
			const FName VariadicValuePinName(*FString::Printf(TEXT("ParamValue_%d"), VariadicIndex));
			UEdGraphPin* VariadicValuePin = CallNode->CreatePin(EGPD_Input, SourcePin->PinType, VariadicValuePinName);
			VariadicValuePin->PinFriendlyName = FText::FromString(ParamNameStr);

			if (SourcePin->LinkedTo.Num() > 0)
			{
				// Forward the wire so the BP VM evaluates the runtime-computed value at execution time.
				CompilerContext.MovePinLinksToIntermediate(*SourcePin, *VariadicValuePin);
			}
			else if (UEdGraphPin* ValueLiteralOutput = K2NodeUtils::SpawnLiteralProvidingOutput(
						CompilerContext, SourceGraph, this, SourcePin->PinType,
						SourcePin->DefaultValue, SourcePin->DefaultObject, SourcePin->DefaultTextValue))
			{
				Schema->TryCreateConnection(ValueLiteralOutput, VariadicValuePin);
			}
			else
			{
				CompilerContext.MessageLog.Error(*FText::Format(
					LOCTEXT("UnsupportedLiteralPinTypeFmt",
						"{0}: parameter '{1}' has type '{2}' which can't be synthesized as a literal. Wire a value into the pin or change the parameter to a supported type. @@"),
					GetNodeDisplayLabel(),
					FText::FromString(ParamNameStr),
					FText::FromName(SourcePin->PinType.PinCategory)).ToString(), this);
			}

			++VariadicIndex;
		}

		// Splice the upstream exec into the call and branch its boolean return to Succeeded / Failed.
		CompilerContext.MovePinLinksToIntermediate(*OriginalExecPin, *CallNode->GetExecPin());

		UK2Node_IfThenElse* BranchNode = CompilerContext.SpawnIntermediateNode<UK2Node_IfThenElse>(this, SourceGraph);
		BranchNode->AllocateDefaultPins();

		Schema->TryCreateConnection(CallNode->GetThenPin(), BranchNode->GetExecPin());
		Schema->TryCreateConnection(CallNode->GetReturnValuePin(), BranchNode->GetConditionPin());

		CompilerContext.MovePinLinksToIntermediate(*OriginalSucceededPin, *BranchNode->GetThenPin());
		CompilerContext.MovePinLinksToIntermediate(*OriginalFailedPin, *BranchNode->GetElsePin());

		BreakAllNodeLinks();
	}

	UEdGraphPin* UK2Node_SubsonicParameterNodeBase::GetFailedPin() const
	{
		return FindPin(SubsonicParameterNodeBasePrivate::FailedPinName, EGPD_Output);
	}

	FSlateIcon UK2Node_SubsonicParameterNodeBase::GetIconAndTint(FLinearColor& OutColor) const
	{
		OutColor = GetNodeTitleColor();
		static const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), TEXT("Kismet.AllClasses.FunctionIcon"));
		return Icon;
	}

	void UK2Node_SubsonicParameterNodeBase::GetMenuActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const
	{
		UClass* ActionKey = GetClass();
		if (ActionRegistrar.IsOpenForRegistration(ActionKey))
		{
			UBlueprintNodeSpawner* NodeSpawner = UBlueprintNodeSpawner::Create(GetClass());
			check(NodeSpawner != nullptr);
			ActionRegistrar.AddBlueprintAction(ActionKey, NodeSpawner);
		}
	}

	UEdGraphPin* UK2Node_SubsonicParameterNodeBase::GetParametersPin() const
	{
		return FindPin(SubsonicParameterNodeBasePrivate::ParametersPinName, EGPD_Input);
	}

	const TArray<FSubsonicParameterSignature>& UK2Node_SubsonicParameterNodeBase::GetResolvedParameters() const
	{
		// Resolution walks the collection's effective parameter set and stringifies every authored
		// default, and the Details panel queries it several times per tick. Hold the result for the
		// frame that produced it.
		if (CachedParameterSignaturesFrame != GFrameCounter)
		{
			CachedParameterSignatures = ComputeResolvedParameters();
			CachedParameterSignatures.Sort(
				[](const FSubsonicParameterSignature& Left, const FSubsonicParameterSignature& Right)
				{
					return Left.Name.LexicalLess(Right.Name);
				});
			CachedParameterSignaturesFrame = GFrameCounter;
		}

		return CachedParameterSignatures;
	}

	TArray<FSubsonicParameterSignature> UK2Node_SubsonicParameterNodeBase::GetSelectableParameterSignatures() const
	{
		TArray<FSubsonicParameterSignature> Result;

#if WITH_EDITORONLY_DATA
		if (!HasParameterSurface())
		{
			return Result;
		}

		const TSet<FName> Active(ActiveParameterPinNames);
		for (const FSubsonicParameterSignature& ParamSig : GetResolvedParameters())
		{
			if (!Active.Contains(ParamSig.Name))
			{
				Result.Add(ParamSig);
			}
		}
#endif // WITH_EDITORONLY_DATA

		return Result;
	}

	UEdGraphPin* UK2Node_SubsonicParameterNodeBase::GetSucceededPin() const
	{
		return FindPin(SubsonicParameterNodeBasePrivate::SucceededPinName, EGPD_Output);
	}

	UEdGraphPin* UK2Node_SubsonicParameterNodeBase::GetTargetPin() const
	{
		return FindPin(SubsonicParameterNodeBasePrivate::TargetPinName, EGPD_Input);
	}

	bool UK2Node_SubsonicParameterNodeBase::HasParameterSurface() const
	{
		return IsCollectionResolved();
	}

	void UK2Node_SubsonicParameterNodeBase::InvalidateParameterCaches()
	{
		CachedParameterSignaturesFrame = TNumericLimits<uint64>::Max();
		CachedGraphCollectionFrame = TNumericLimits<uint64>::Max();
	}

	bool UK2Node_SubsonicParameterNodeBase::IsCollectionResolved() const
	{
#if WITH_EDITORONLY_DATA
		return InterfaceCollection != nullptr;
#else
		return false;
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::MarkBlueprintModified()
	{
		if (UBlueprint* Blueprint = GetBlueprint())
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
	}

	void UK2Node_SubsonicParameterNodeBase::MoveParameterPin(FName ParameterName, int32 Delta)
	{
#if WITH_EDITORONLY_DATA
		const int32 OldIndex = ActiveParameterPinNames.IndexOfByKey(ParameterName);
		if (OldIndex == INDEX_NONE)
		{
			return;
		}

		const int32 NewIndex = FMath::Clamp(OldIndex + Delta, 0, ActiveParameterPinNames.Num() - 1);
		if (NewIndex == OldIndex)
		{
			return;
		}

		Modify();

		// Remove + Insert preserves the relative order of every other entry, which Swap would not.
		const FName Saved = ActiveParameterPinNames[OldIndex];
		ActiveParameterPinNames.RemoveAt(OldIndex);
		ActiveParameterPinNames.Insert(Saved, NewIndex);

		OnParameterPinsChanged();
		ReconstructNode();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
	{
#if WITH_EDITORONLY_DATA
		// Edits routed through IPropertyHandle can report Property and MemberProperty differently, so
		// match on either so the branch fires regardless of how the value was set.
		const FName PropertyName = (PropertyChangedEvent.Property != nullptr)
			? PropertyChangedEvent.Property->GetFName()
			: NAME_None;
		const FName MemberName = (PropertyChangedEvent.MemberProperty != nullptr)
			? PropertyChangedEvent.MemberProperty->GetFName()
			: PropertyName;

		const FName InterfaceCollectionName = GET_MEMBER_NAME_CHECKED(UK2Node_SubsonicParameterNodeBase, InterfaceCollection);
		if (PropertyName == InterfaceCollectionName || MemberName == InterfaceCollectionName)
		{
			// Swapping or clearing the bound Collection invalidates every opted-in parameter pin.
			InvalidateParameterCaches();
			ActiveParameterPinNames.Empty();
			OnInterfaceCollectionReplaced();
			ReconstructWithoutOrphanPins();
			MarkBlueprintModified();
		}
#endif // WITH_EDITORONLY_DATA

		Super::PostEditChangeProperty(PropertyChangedEvent);
	}

	void UK2Node_SubsonicParameterNodeBase::PostPlacedNewNode()
	{
		Super::PostPlacedNewNode();

		// The initial AllocateDefaultPins saw InterfaceCollection == nullptr and built the unresolved
		// layout. Try the graph-trace seed now; if it lands on a Collection, reshape into the
		// per-parameter layout.
		SeedInterfaceCollectionFromGraph();
	}

	void UK2Node_SubsonicParameterNodeBase::PreloadRequiredAssets()
	{
#if WITH_EDITORONLY_DATA
		if (InterfaceCollection != nullptr)
		{
			PreloadObject(InterfaceCollection);
		}
#endif // WITH_EDITORONLY_DATA

		Super::PreloadRequiredAssets();
	}

	void UK2Node_SubsonicParameterNodeBase::PruneInvalidActiveParameters()
	{
#if WITH_EDITORONLY_DATA
		if (!HasParameterSurface())
		{
			ActiveParameterPinNames.Empty();
			return;
		}

		TSet<FName> ValidNames;
		for (const FSubsonicParameterSignature& ParamSig : GetResolvedParameters())
		{
			ValidNames.Add(ParamSig.Name);
		}
		ActiveParameterPinNames.RemoveAll([&ValidNames](const FName& Name) { return !ValidNames.Contains(Name); });
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::ReallocatePinsDuringReconstruction(TArray<UEdGraphPin*>& OldPins)
	{
		// InterfaceCollection is a UPROPERTY that duplicates cleanly across reconstruction, so no
		// snapshot from OldPins is required -- AllocateDefaultPins reads it directly.
#if WITH_EDITORONLY_DATA
		if (InterfaceCollection != nullptr)
		{
			PreloadObject(InterfaceCollection);
		}
#endif // WITH_EDITORONLY_DATA

		Super::ReallocatePinsDuringReconstruction(OldPins);
	}

	void UK2Node_SubsonicParameterNodeBase::RebuildNode()
	{
#if WITH_EDITORONLY_DATA
		Modify();

		InvalidateParameterCaches();
		BreakLinksOnStaleParameterPins();
		PruneInvalidActiveParameters();
		OnParameterPinsChanged();
		ReconstructWithoutOrphanPins();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::ReconstructWithoutOrphanPins()
	{
		// Orphan-pin saving off: a pin the refreshed parameter surface no longer defines should
		// disappear along with its connections, rather than persisting as an orphan.
		const bool bCurDisableOrphanSaving = bDisableOrphanPinSaving;
		bDisableOrphanPinSaving = true;
		ReconstructNode();
		bDisableOrphanPinSaving = bCurDisableOrphanSaving;
	}

	void UK2Node_SubsonicParameterNodeBase::RefreshInterfaceCollection()
	{
#if WITH_EDITORONLY_DATA
		Modify();

		InvalidateParameterCaches();

		// Adopt the traced Collection when the graph resolves one, mirroring the placement-time seed. A
		// failed trace leaves a manually-assigned Collection alone -- refresh re-syncs the node against
		// its Collection, it does not discard an explicit choice (the reset-to-default arrow does that).
		if (USubsonicEventCollection* Traced = ResolveCollectionFromGraph())
		{
			InterfaceCollection = Traced;
			InvalidateParameterCaches();
		}

		OnInterfaceCollectionRefreshed();
		BreakLinksOnStaleParameterPins();
		PruneInvalidActiveParameters();
		ReconstructWithoutOrphanPins();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	void UK2Node_SubsonicParameterNodeBase::RemoveParameterPin(FName ParameterName)
	{
#if WITH_EDITORONLY_DATA
		if (!ActiveParameterPinNames.Contains(ParameterName))
		{
			return;
		}

		Modify();
		ActiveParameterPinNames.Remove(ParameterName);
		OnParameterPinsChanged();
		ReconstructWithoutOrphanPins();
		MarkBlueprintModified();
#endif // WITH_EDITORONLY_DATA
	}

	USubsonicEventCollection* UK2Node_SubsonicParameterNodeBase::ResolveCollectionFromGraph() const
	{
		// The trace walks every node in the graph for a variable getter, and the Details panel queries
		// it on tick to decide whether the reset-to-default arrow is visible. Hold the result for the
		// frame that produced it.
		if (CachedGraphCollectionFrame != GFrameCounter)
		{
			CachedGraphCollection = K2NodeUtils::ResolveCollectionFromExecutorPin(GetTargetPin());
			CachedGraphCollectionFrame = GFrameCounter;
		}

		return CachedGraphCollection.Get();
	}

	void UK2Node_SubsonicParameterNodeBase::SeedInterfaceCollectionFromGraph()
	{
#if WITH_EDITORONLY_DATA
		if (InterfaceCollection != nullptr)
		{
			return;
		}

		InvalidateParameterCaches();
		if (USubsonicEventCollection* Resolved = ResolveCollectionFromGraph())
		{
			InterfaceCollection = Resolved;
			InvalidateParameterCaches();
			ReconstructNode();
		}
#endif // WITH_EDITORONLY_DATA
	}

	bool UK2Node_SubsonicParameterNodeBase::ShouldEmitParameterPin(const UEdGraphPin& Pin) const
	{
		return K2NodeUtils::IsPinSetByUser(&Pin);
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
