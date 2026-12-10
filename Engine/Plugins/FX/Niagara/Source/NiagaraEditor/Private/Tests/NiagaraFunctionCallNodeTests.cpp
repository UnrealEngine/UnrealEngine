// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraScriptAssetOperations.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Templates/UnrealTemplate.h"
#include "EdGraphSchema_Niagara.h"
#include "Misc/ScopeExit.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UpgradeNiagaraScriptResults.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

/**
 * A function call node whose script is missing (deleted, or not loadable) must keep its parameter map pins and their links
 * when it is reconstructed. The pins are what thread the module into the stack chain; losing them drops the user's wiring
 * on load, and the next disconnect deletes the orphaned originals.
 */
BEGIN_DEFINE_SPEC(FNiagaraFunctionCallNodeSpec, "Niagara.Editor.Graph.FunctionCall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraScript> CallerScript;
	TStrongObjectPtr<UNiagaraScript> CalleeScript;

	static UNiagaraScript* CreateModuleScript(UNiagaraNodeOutput*& OutOutputNode)
	{
		UNiagaraScript* Script = NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transient);
		Script->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(Script, NAME_None, RF_Transient);
		UNiagaraGraph* Graph = NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transient);
		ScriptSource->NodeGraph = Graph;
		Script->SetSource(ScriptSource, FGuid());
		OutOutputNode = FNiagaraStackGraphUtilities::ResetGraphForOutput(*Graph, ENiagaraScriptUsage::Module, FGuid());
		return Script;
	}

	static UEdGraphPin* FindLiveParameterMapPin(UNiagaraNode& Node, EEdGraphPinDirection Direction)
	{
		const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
		for (UEdGraphPin* Pin : Node.Pins)
		{
			if (Pin != nullptr && Pin->Direction == Direction && !Pin->bOrphanedPin && Schema->PinToTypeDefinition(Pin) == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				return Pin;
			}
		}
		return nullptr;
	}
END_DEFINE_SPEC(FNiagaraFunctionCallNodeSpec)

void FNiagaraFunctionCallNodeSpec::Define()
{
	AfterEach([this]()
	{
		for (TStrongObjectPtr<UNiagaraScript>* Script : { &CallerScript, &CalleeScript })
		{
			if (Script->IsValid())
			{
				(*Script)->MarkAsGarbage();
			}
			Script->Reset();
		}
	});

	It(TEXT("MissingScriptKeepsParameterMapPins"), [this]()
	{
		// Keep fixture graph edits out of an unrelated editor transaction.
		TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
		TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
		TestBuffer->Initialize(1024 * 1024);
		TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
		TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
		UNiagaraNodeOutput* CalleeOutputNode = nullptr;
		CalleeScript.Reset(CreateModuleScript(CalleeOutputNode));
		UNiagaraNodeOutput* CallerOutputNode = nullptr;
		CallerScript.Reset(CreateModuleScript(CallerOutputNode));
		UNiagaraGraph* CallerGraph = CastChecked<UNiagaraScriptSource>(CallerScript->GetLatestSource())->NodeGraph;

		// Caller graph: input map -> function call (module script) -> output map, as in a script stack.
		UEdGraphPin* OutputMapPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*CallerOutputNode);
		if (!TestNotNull(TEXT("The caller output node has a parameter map input"), OutputMapPin) ||
			!TestEqual(TEXT("The caller output node is linked to the input node"), OutputMapPin->LinkedTo.Num(), 1))
		{
			return;
		}
		UEdGraphPin* InputMapPin = OutputMapPin->LinkedTo[0];
		OutputMapPin->BreakAllPinLinks();

		FGraphNodeCreator<UNiagaraNodeFunctionCall> CallNodeCreator(*CallerGraph);
		UNiagaraNodeFunctionCall* CallNode = CallNodeCreator.CreateNode();
		CallNode->FunctionScript = CalleeScript.Get();
		CallNodeCreator.Finalize();

		UEdGraphPin* CallInputPin = FindLiveParameterMapPin(*CallNode, EGPD_Input);
		UEdGraphPin* CallOutputPin = FindLiveParameterMapPin(*CallNode, EGPD_Output);
		if (!TestNotNull(TEXT("The call node gets a parameter map input from its module script"), CallInputPin) ||
			!TestNotNull(TEXT("The call node gets a parameter map output from its module script"), CallOutputPin))
		{
			return;
		}
		const FName InputPinName = CallInputPin->PinName;
		const FName OutputPinName = CallOutputPin->PinName;
		CallInputPin->MakeLinkTo(InputMapPin);
		CallOutputPin->MakeLinkTo(OutputMapPin);

		// The script goes missing and the node reallocates its pins, as when the script reference is cleared or cannot be resolved.
		CallNode->FunctionScript = nullptr;
		FPropertyChangedEvent FunctionScriptChanged(UNiagaraNodeFunctionCall::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNiagaraNodeFunctionCall, FunctionScript)));
		CallNode->PostEditChangeProperty(FunctionScriptChanged);

		UEdGraphPin* NewInputPin = FindLiveParameterMapPin(*CallNode, EGPD_Input);
		UEdGraphPin* NewOutputPin = FindLiveParameterMapPin(*CallNode, EGPD_Output);
		if (TestNotNull(TEXT("With its script missing the node keeps a (non-orphaned) parameter map input pin"), NewInputPin))
		{
			TestEqual(TEXT("The kept parameter map input pin keeps its name"), NewInputPin->PinName.ToString(), InputPinName.ToString());
			TestTrue(TEXT("The kept parameter map input pin stays linked to the stack chain"), NewInputPin->LinkedTo.Contains(InputMapPin));
			TestTrue(TEXT("The upstream pin links back to the kept input pin"), InputMapPin->LinkedTo.Contains(NewInputPin));
		}
		if (TestNotNull(TEXT("With its script missing the node keeps a (non-orphaned) parameter map output pin"), NewOutputPin))
		{
			TestEqual(TEXT("The kept parameter map output pin keeps its name"), NewOutputPin->PinName.ToString(), OutputPinName.ToString());
			TestTrue(TEXT("The kept parameter map output pin stays linked to the stack chain"), NewOutputPin->LinkedTo.Contains(OutputMapPin));
			TestTrue(TEXT("The downstream pin links back to the kept output pin"), OutputMapPin->LinkedTo.Contains(NewOutputPin));
		}
	});

	/**
	 * When the called script no longer has an input, updating the node's override pins removes the obsolete override and
	 * the nodes that fed it. A removed data interface input must be announced through OnDataInterfacesRemoved, once, with
	 * the owning graph and only the removed data interfaces, so that open views (curve selection and other shared-input
	 * users) drop their references to the removed objects instead of keeping stale ones.
	 */
	It(TEXT("ObsoleteDataInterfaceInputRemovalNotifies"), [this]()
	{
		TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
		TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
		TestBuffer->Initialize(1024 * 1024);
		TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
		TGuardValue<ITransaction*> TransactionGuard(GUndo, nullptr);
		UNiagaraNodeOutput* CalleeOutputNode = nullptr;
		CalleeScript.Reset(CreateModuleScript(CalleeOutputNode));
		UNiagaraNodeOutput* CallerOutputNode = nullptr;
		CallerScript.Reset(CreateModuleScript(CallerOutputNode));
		UNiagaraGraph* CallerGraph = CastChecked<UNiagaraScriptSource>(CallerScript->GetLatestSource())->NodeGraph;

		// Caller graph: input map -> function call (module script without inputs) -> output map, as in a script stack.
		UEdGraphPin* OutputMapPin = FNiagaraStackGraphUtilities::GetParameterMapInputPin(*CallerOutputNode);
		if (!TestNotNull(TEXT("The caller output node has a parameter map input"), OutputMapPin) ||
			!TestEqual(TEXT("The caller output node is linked to the input node"), OutputMapPin->LinkedTo.Num(), 1))
		{
			return;
		}
		UEdGraphPin* InputMapPin = OutputMapPin->LinkedTo[0];
		OutputMapPin->BreakAllPinLinks();

		FGraphNodeCreator<UNiagaraNodeFunctionCall> CallNodeCreator(*CallerGraph);
		UNiagaraNodeFunctionCall* CallNode = CallNodeCreator.CreateNode();
		CallNode->FunctionScript = CalleeScript.Get();
		CallNodeCreator.Finalize();

		UEdGraphPin* CallInputPin = FindLiveParameterMapPin(*CallNode, EGPD_Input);
		UEdGraphPin* CallOutputPin = FindLiveParameterMapPin(*CallNode, EGPD_Output);
		if (!TestNotNull(TEXT("The call node gets a parameter map input from its module script"), CallInputPin) ||
			!TestNotNull(TEXT("The call node gets a parameter map output from its module script"), CallOutputPin))
		{
			return;
		}
		CallInputPin->MakeLinkTo(InputMapPin);
		CallOutputPin->MakeLinkTo(OutputMapPin);

		// Overrides left behind for inputs the script no longer has: a curve data interface and a plain float.
		const FNiagaraParameterHandle CurveHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(TEXT("ObsoleteCurve")), CallNode);
		UEdGraphPin& CurveOverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(
			*CallNode, CurveHandle, FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()), FGuid(), FGuid());
		UNiagaraDataInterface* CurveDataInterface = nullptr;
		FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(CurveOverridePin, UNiagaraDataInterfaceCurve::StaticClass(), TEXT("ObsoleteCurve"), CurveDataInterface);
		const FNiagaraParameterHandle FloatHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle::CreateModuleParameterHandle(TEXT("ObsoleteFloat")), CallNode);
		FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*CallNode, FloatHandle, FNiagaraTypeDefinition::GetFloatDef(), FGuid(), FGuid());

		UNiagaraNodeInput* CurveInputNode = CurveDataInterface != nullptr ? Cast<UNiagaraNodeInput>(CurveDataInterface->GetOuter()) : nullptr;
		UNiagaraNodeParameterMapSet* OverrideNode = FNiagaraStackGraphUtilities::GetStackFunctionOverrideNode(*CallNode);
		if (!TestNotNull(TEXT("The curve override has a data interface"), CurveDataInterface) ||
			!TestNotNull(TEXT("The curve data interface belongs to an input node"), CurveInputNode) ||
			!TestTrue(TEXT("The curve input node is in the caller graph"), CallerGraph->Nodes.Contains(CurveInputNode)) ||
			!TestNotNull(TEXT("The call node has an override node"), OverrideNode))
		{
			return;
		}

		int32 Notifications = 0;
		const UNiagaraGraph* NotifiedGraph = nullptr;
		TArray<UNiagaraDataInterface*> NotifiedDataInterfaces;
		bool bInputNodeGoneAtNotification = false;
		const FDelegateHandle RemovalHandle = UE::Niagara::AssetOperations::OnDataInterfacesRemoved().AddLambda(
			[&Notifications, &NotifiedGraph, &NotifiedDataInterfaces, &bInputNodeGoneAtNotification, CallerGraph, CurveInputNode](const UNiagaraGraph& ChangedGraph, const TArray<UNiagaraDataInterface*>& RemovedDataInterfaces)
			{
				++Notifications;
				NotifiedGraph = &ChangedGraph;
				NotifiedDataInterfaces = RemovedDataInterfaces;
				bInputNodeGoneAtNotification = !CallerGraph->Nodes.Contains(CurveInputNode);
			});
		ON_SCOPE_EXIT
		{
			UE::Niagara::AssetOperations::OnDataInterfacesRemoved().Remove(RemovalHandle);
		};

		CallNode->UpdateOverridePins(FNiagaraScriptVersionUpgradeContext());

		TestFalse(TEXT("The obsolete curve input node is removed from the graph"), CallerGraph->Nodes.Contains(CurveInputNode));
		TestEqual(TEXT("Removing the obsolete data interface input notifies exactly once"), Notifications, 1);
		TestTrue(TEXT("The notification names the caller graph"), NotifiedGraph == CallerGraph);
		TestTrue(TEXT("The notification lists only the removed curve data interface"), NotifiedDataInterfaces == TArray<UNiagaraDataInterface*>{ CurveDataInterface });
		TestTrue(TEXT("The notification follows the removal of the input node"), bInputNodeGoneAtNotification);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
