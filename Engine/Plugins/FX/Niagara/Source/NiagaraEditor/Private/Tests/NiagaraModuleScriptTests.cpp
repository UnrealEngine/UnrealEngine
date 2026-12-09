// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

TEST_CLASS_WITH_FLAGS(NiagaraModuleScriptTests, "Niagara.Editor.Scripts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	BEFORE_EACH()
	{
		ModuleScript.Reset(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		ModuleScript->Usage = ENiagaraScriptUsage::Module;
		UNiagaraScriptSource* ScriptSource = NewObject<UNiagaraScriptSource>(ModuleScript.Get(), NAME_None, RF_Transactional);
		Graph.Reset(NewObject<UNiagaraGraph>(ScriptSource, NAME_None, RF_Transactional));
		ScriptSource->NodeGraph = Graph.Get();
		ModuleScript->SetSource(ScriptSource, FGuid());
		FNiagaraStackGraphUtilities::ResetGraphForOutput(*Graph, ENiagaraScriptUsage::Module, FGuid());
	}

	// UE-TC-8733
	TEST_METHOD(MapNode_ChangeNamespace)
	{
		// Create Get and Set Nodes
		TestGetNode = CreateMapGetNode(Graph);
		TestSetNode = CreateMapSetNode(Graph);

		// Verify Get and Set Nodes
		ASSERT_THAT(IsNotNull(TestGetNode, TEXT("Failed to create Map Get Node")));
		ASSERT_THAT(IsNotNull(TestSetNode, TEXT("Failed to create Map Set Node")));

		// Add Float Parameter
		UEdGraphPin* GetParamPin = AddParameterToGetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("TestFloat"), TestGetNode);

		// Verify Float Parameter 
		ASSERT_THAT(IsNotNull(GetParamPin, TEXT("Failed to add Float param to Map Get Node.")));

		// Change Map Get namespace
		FName NewGetNamespace = TEXT("System");
		bool bNamespaceChange = ChangeParameterNamespace(GetParamPin, NewGetNamespace);
		ASSERT_THAT(IsTrue(bNamespaceChange, TEXT("Failed to change Map Get Float param namespace.")));

		// Verify namespace change on Map Get node
		FString FinalGetParamName = GetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalGetParamName.Contains(TEXT("System")), TEXT("Failed to change Map Get Float param namespace.")));

		// Undo
		GEditor->UndoTransaction();
		FinalGetParamName = GetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalGetParamName.Contains(TEXT("TestFloat")), TEXT("Failed to Undo Map Get Float param namespace.")));

		// Redo
		GEditor->RedoTransaction();
		FinalGetParamName = GetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalGetParamName.Contains(TEXT("System")), TEXT("Failed to Redo Map Get Float param namespace.")));

		// Add Float Parameter to Set Node
		UEdGraphPin* SetParamPin = AddParameterToSetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SetTestFloat"), TestSetNode);

		// Verify Float Parameter on Set Node
		ASSERT_THAT(IsNotNull(SetParamPin, TEXT("Failed to add Float param to Map Set Node.")));

		// Change Map Set namespace
		FName NewSetNamespace = TEXT("Particles");
		bNamespaceChange = ChangeParameterNamespace(SetParamPin, NewSetNamespace);
		ASSERT_THAT(IsTrue(bNamespaceChange, TEXT("Failed to change Map Get Float param namespace.")));

		// Verify namespace change on Map Get node
		FString FinalSetParamName = SetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalSetParamName.Contains(TEXT("Particles")), TEXT("Failed to change Map Get Float param namespace.")));

		// Undo
		GEditor->UndoTransaction();
		FinalSetParamName = SetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalSetParamName.Contains(TEXT("SetTestFloat")), TEXT("Failed to Undo Map Get Float param namespace.")));

		// Redo
		GEditor->RedoTransaction();
		FinalSetParamName = SetParamPin->PinName.ToString();
		ASSERT_THAT(IsTrue(FinalSetParamName.Contains(TEXT("Particles")), TEXT("Failed to Redo Map Get Float param namespace.")));
	}

	// UE-TC-8726
	TEST_METHOD(MapNode_RenameParameter)
	{
		// Create Get and Set Nodes
		TestGetNode = CreateMapGetNode(Graph);
		TestSetNode = CreateMapSetNode(Graph);

		// Verify Get and Set Nodes
		ASSERT_THAT(IsNotNull(TestGetNode, TEXT("Failed to create Map Get Node")));
		ASSERT_THAT(IsNotNull(TestSetNode, TEXT("Failed to create Map Set Node")));

		// Add Float Parameter
		UEdGraphPin* GetParamPin = AddParameterToGetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("GetParamPin"),TestGetNode);
		ASSERT_THAT(IsNotNull(GetParamPin, TEXT("Failed to add Float param to Map Get Node.")));

		// Add Float Parameter to Set Node
		UEdGraphPin* SetParamPin = AddParameterToSetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SetParamPin"), TestSetNode);
		ASSERT_THAT(IsNotNull(SetParamPin, TEXT("Failed to add Float param to Map Get Node.")));

		// Set initial Map Get Parameter Pin Name
		bool bPinNameChange = ChangePinName(GetParamPin, TEXT("TestFloat"));
		ASSERT_THAT(IsTrue(bPinNameChange, TEXT("Failed to set Map Get Float param Name.")));

		// Rename Map Get Parameter Pin
		bPinNameChange = ChangePinName(GetParamPin, TEXT("MyFloat"));
		ASSERT_THAT(IsTrue(bPinNameChange, TEXT("Failed to change Map Get Float param Name.")));

		// Undo
		bool bUndoSuccess = GEditor->UndoTransaction();
		ASSERT_THAT(AreEqual(FString(TEXT("TestFloat")), GetParamPin->PinName, TEXT("Failed to Undo Map Get Float param Name.")));

		// Redo
		GEditor->RedoTransaction();
		ASSERT_THAT(AreEqual(FString(TEXT("MyFloat")), GetParamPin->PinName, TEXT("Failed to Redo Map Get Float param Name.")));

		// Set initial Map Set Parameter Pin Name
		bPinNameChange = ChangePinName(SetParamPin, TEXT("SetTestFloat"));
		ASSERT_THAT(IsTrue(bPinNameChange, TEXT("Failed to set Map Get Float param Name.")));
		
		// Rename Map Set Parameter Pin
		bPinNameChange = ChangePinName(SetParamPin, TEXT("Renamed"));
		ASSERT_THAT(IsTrue(bPinNameChange, TEXT("Failed to change Map Set Float param Name.")));

		// Undo
		GEditor->UndoTransaction();
		ASSERT_THAT(AreEqual(FString(TEXT("SetTestFloat")), SetParamPin->PinName, TEXT("Failed to Undo Map Get Float param Name.")));

		// Redo
		GEditor->RedoTransaction();
		ASSERT_THAT(AreEqual(FString(TEXT("Renamed")), SetParamPin->PinName, TEXT("Failed to Redo Map Get Float param Name.")));
	}

	// UE-TC-8729
	TEST_METHOD(MapNode_RemoveParameters)
	{
		// Create Get Node
		TestGetNode = CreateMapGetNode(Graph);
		ASSERT_THAT(IsNotNull(TestGetNode, TEXT("Failed to create Map Get Node")));

		// Add Float Parameter
		UEdGraphPin* GetParamPin = AddParameterToGetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("GetParamPin"), TestGetNode);
		ASSERT_THAT(IsNotNull(GetParamPin, TEXT("Failed to add Float param to Map Get Node.")));

		// Remove Parameter
		bool bPinRemovalSuccess = TestGetNode->RemovePin(GetParamPin);
		ASSERT_THAT(IsTrue(bPinRemovalSuccess, TEXT("Failed to remove Parameter pin from Map Get Node.")));

		// Undo
		bool bUndoSuccess = GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(bUndoSuccess, TEXT("Failed to Undo Parameter pin removal from Map Get Node.")));

		// Redo
		bool bRedoSuccess = GEditor->RedoTransaction();
		ASSERT_THAT(IsTrue(bRedoSuccess, TEXT("Failed to Redo Parameter pin removal from Map Get Node.")));
	}

	// UE-TC-8724
	TEST_METHOD(MapNode_AddParameterMapSet)
	{
		// Create Set Node
		TestSetNode = CreateMapSetNode(Graph);
		ASSERT_THAT(IsNotNull(TestSetNode, TEXT("Failed to create Map Set Node")));

		// Add Float Parameter
		UEdGraphPin* SetParamPin = AddParameterToSetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("SetParamPin"), TestSetNode);
		ASSERT_THAT(IsNotNull(SetParamPin, TEXT("Failed to add Float param to Map Set Node.")));

		// Undo
		bool bUndoSuccess = GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(bUndoSuccess, TEXT("Failed to Undo Float pin creation from Map Set Node.")));

		// Redo
		bool bRedoSuccess = GEditor->RedoTransaction();
		ASSERT_THAT(IsTrue(bRedoSuccess, TEXT("Failed to Redo Float pin creation from Map Set Node.")));
	}

	// UE-TC-8722
	TEST_METHOD(MapNode_AddParameterMapGet)
	{
		// Create Get and Set Nodes
		TestGetNode = CreateMapGetNode(Graph);

		// Verify Get and Set Nodes
		ASSERT_THAT(IsNotNull(TestGetNode, TEXT("Failed to create Map Get Node")));

		// Add Float Parameter
		UEdGraphPin* GetParamPin = AddParameterToGetNode(FNiagaraTypeDefinition::GetFloatDef(), TEXT("GetParamPin"), TestGetNode);
		ASSERT_THAT(IsNotNull(GetParamPin, TEXT("Failed to add Float param to Map Get Node.")));

		// Undo
		bool bUndoSuccess = GEditor->UndoTransaction();
		ASSERT_THAT(IsTrue(bUndoSuccess, TEXT("Failed to Undo Float pin creation from Map Get Node.")));

		// Redo
		bool bRedoSuccess = GEditor->RedoTransaction();
		ASSERT_THAT(IsTrue(bRedoSuccess, TEXT("Failed to Redo Float pin creation from Map Get Node.")));
	}

	// UE-TC-8808
	TEST_METHOD(ModuleScript_Function)
	{
		// Load CaclulateRandomBool function script and to be used on CalculateRandomBool Node
		static const TCHAR* CalculateRandomBoolNodePath = TEXT("/Niagara/Functions/V2/CalculateRandomBool.CalculateRandomBool");
		UNiagaraScript* CalculateRandomBoolScript = LoadObject<UNiagaraScript>(nullptr, CalculateRandomBoolNodePath);
		ASSERT_THAT(IsNotNull(CalculateRandomBoolScript, TEXT("Failed to create CalculateRandomBool Script.")));

		// Add CalculateRandomBool function to the graph and give it the CaclculateRandomBoolScript
		FGraphNodeCreator<UNiagaraNodeFunctionCall> FunctionNodeCreator(*Graph);
		UNiagaraNodeFunctionCall* CalculateRandomBoolNode = FunctionNodeCreator.CreateNode();
		CalculateRandomBoolNode->FunctionScript = CalculateRandomBoolScript;
		CalculateRandomBoolNode->SelectedScriptVersion = FGuid();
		FunctionNodeCreator.Finalize();
		ASSERT_THAT(IsNotNull(CalculateRandomBoolNode, TEXT("Failed to create CalculateRandomBool Node.")));
		
		// Verify CaclculateRandomBool is present on the graph
		bool bFoundInGraph = false;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node == CalculateRandomBoolNode)
			{
				bFoundInGraph = true;
				break;
			}
		}
		ASSERT_THAT(IsTrue(bFoundInGraph, TEXT("Failed to find CalculateRandomBool Node on Graph.")));
	}

	// UE-TC-8829
	TEST_METHOD(ModuleScript_Versioning)
	{
		// Enable Versioning
		ModuleScript->Modify();
		ModuleScript->EnableVersioning();
		FNiagaraAssetVersion InitialVersion = ModuleScript->GetExposedVersion();
		ASSERT_THAT(IsTrue(ModuleScript->IsVersioningEnabled()));

		// Add minor version
		FGuid UpdatedFGuid = ModuleScript->AddNewVersion(InitialVersion.MajorVersion, InitialVersion.MinorVersion + 1);
		ModuleScript->ExposeVersion(UpdatedFGuid);
		FNiagaraAssetVersion MinorUpdatedVersion = ModuleScript->GetExposedVersion();
		ASSERT_THAT(IsTrue(MinorUpdatedVersion.VersionGuid.IsValid()));
		ASSERT_THAT(IsTrue(MinorUpdatedVersion.VersionGuid != InitialVersion.VersionGuid));

		// Add Major version
		UpdatedFGuid = ModuleScript->AddNewVersion(MinorUpdatedVersion.MajorVersion+1, MinorUpdatedVersion.MinorVersion);
		ModuleScript->ExposeVersion(UpdatedFGuid);
		FNiagaraAssetVersion MajorUpdatedVersion = ModuleScript->GetExposedVersion();
		ASSERT_THAT(IsTrue(MajorUpdatedVersion.VersionGuid.IsValid()));
		ASSERT_THAT(IsTrue(MajorUpdatedVersion.VersionGuid != MinorUpdatedVersion.VersionGuid));
	}

private:
	TStrongObjectPtr<UNiagaraNodeParameterMapGet> CreateMapGetNode(const TStrongObjectPtr<UNiagaraGraph>& InGraph)
	{
		// Create Map Get Node
		FGraphNodeCreator<UNiagaraNodeParameterMapGet> GetNodeCreator(*InGraph);
		UNiagaraNodeParameterMapGet* NewGetNode = GetNodeCreator.CreateNode();
		GetNodeCreator.Finalize();
		return TStrongObjectPtr<UNiagaraNodeParameterMapGet>(NewGetNode);
	}

	TStrongObjectPtr<UNiagaraNodeParameterMapSet> CreateMapSetNode(const TStrongObjectPtr<UNiagaraGraph>& InGraph)
	{
		// Create Map Set Node
		FGraphNodeCreator<UNiagaraNodeParameterMapSet> SetNodeCreator(*InGraph);
		UNiagaraNodeParameterMapSet* NewSetNode = SetNodeCreator.CreateNode();
		SetNodeCreator.Finalize();
		return TStrongObjectPtr<UNiagaraNodeParameterMapSet>(NewSetNode);
	}

	UEdGraphPin* AddParameterToGetNode(FNiagaraTypeDefinition TypeDef, const FString& ParamName, const TStrongObjectPtr<UNiagaraNodeParameterMapGet>& Node)
	{
		FNiagaraVariable FloatParam = FNiagaraVariable(TypeDef, *ParamName);
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Node.Get(), false, FloatParam);
		FPinCollectorArray OutputPins;
		Node->GetOutputPins(OutputPins);
		for (UEdGraphPin* Pin : OutputPins)
		{
			if (Pin->PinName.ToString().Contains(ParamName))
			{
				return Pin;
			}
		}

		return nullptr;
	}

	UEdGraphPin* AddParameterToSetNode(FNiagaraTypeDefinition TypeDef, const FString& ParamName, const TStrongObjectPtr<UNiagaraNodeParameterMapSet>& Node)
	{
		FNiagaraVariable FloatParam = FNiagaraVariable(TypeDef, *ParamName);
		FNiagaraStackGraphUtilities::AddNewVariableToParameterMapNode(Node.Get(), true, FloatParam);
		FPinCollectorArray InputPins;
		Node->GetInputPins(InputPins);
		for (UEdGraphPin* Pin : InputPins)
		{
			if (Pin->PinName.ToString().Contains(ParamName))
			{
				return Pin;
			}
		}

		return nullptr;
	}

	bool ChangeParameterNamespace(UEdGraphPin* Pin, const FName& TargetNamespace)
	{
		FNiagaraNamespaceMetadata NamespaceMetadata;
		NamespaceMetadata.Namespaces = { TargetNamespace };
		NamespaceMetadata.DisplayName = FText::FromName(TargetNamespace);
		NamespaceMetadata.Options = { ENiagaraNamespaceMetadataOptions::PreventEditingNamespaceModifier };

		FName NewName = FNiagaraParameterUtilities::ChangeNamespace(Pin->PinName, NamespaceMetadata);
		if (NewName != NAME_None)
		{
			UNiagaraNodeParameterMapBase* MapNode = Cast<UNiagaraNodeParameterMapBase>(Pin->GetOwningNode());
			if (MapNode)
			{
				return MapNode->CommitEditablePinName(FText::FromName(NewName), Pin);
			}
		}

		return false;
	}

	bool ChangePinName(UEdGraphPin* Pin, const FString& NewName)
	{
		if (Pin == nullptr)
		{
			return false;
		}

		UNiagaraNodeParameterMapBase* MapNode = Cast<UNiagaraNodeParameterMapBase>(Pin->GetOwningNode());
		if (MapNode)
		{
			return MapNode->CommitEditablePinName(FText::FromString(NewName), Pin);
		}

		return false;
	}

	TStrongObjectPtr<UNiagaraScript> ModuleScript;
	TStrongObjectPtr<UNiagaraGraph> Graph;
	TStrongObjectPtr<UNiagaraNodeParameterMapGet> TestGetNode;
	TStrongObjectPtr<UNiagaraNodeParameterMapSet> TestSetNode;
};

#endif
