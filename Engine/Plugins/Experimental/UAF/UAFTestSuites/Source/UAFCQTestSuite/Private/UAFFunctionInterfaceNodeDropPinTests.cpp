// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "Editor.h"
#include "EdGraphSchema_K2.h"
#include "Factories/Factory.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "EdGraph/RigVMEdGraph.h"
#include "EdGraph/RigVMEdGraphNode.h"
#include "EdGraph/RigVMEdGraphSchema.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "ObjectTools.h"
#include "RigVMCore/RigVMExecuteContext.h"
#include "RigVMFunctions/Math/RigVMFunction_MathFloat.h"
#include "RigVMModel/Nodes/RigVMCollapseNode.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/Nodes/RigVMFunctionEntryNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMFunctionReturnNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "UncookedOnlyUtils.h"

// UE-337313: dropping a pin onto the Entry / Return node of a UAF function, or onto a reference to it, adds a function argument.
// UAF assets are not RigVM blueprints, so the schema has to resolve the RigVM client through the node's controller.
TEST_CLASS(FUAFFunctionInterfaceNodeDropPinTests, "Animation.UAF.Functional")
{
	UUAFSystem* System = nullptr;
	URigVMLibraryNode* Function = nullptr;

	AFTER_EACH()
	{
		if (IsValid(System))
		{
			ObjectTools::DeleteSingleObject(System, /*bPerformReferenceCheck=*/false);
		}
		System = nullptr;
		Function = nullptr;
	}

	// Builds a System with an empty function Fn
	// The System lives in a /Game package, because URigVMBuildData does not register references under /Temp/.
	bool BuildFunction(const TCHAR* InAssetName)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/__UAFTest/FunctionInterfaceNodeDropPin/%s"), InAssetName));
		UFactory* Factory = NewObject<UUAFSystemFactory>();
		System = Cast<UUAFSystem>(Factory->FactoryCreateNew(UUAFSystem::StaticClass(), Package, InAssetName, RF_Public | RF_Standalone, nullptr, GWarn));
		if (System == nullptr)
		{
			return false;
		}

		Function = UUAFRigVMAssetLibrary::AddFunction(System, TEXT("Fn"), /*bInMutable=*/true, /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false);
		return Function != nullptr;
	}

	IRigVMClientHost* GetClientHost() const
	{
		return UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(static_cast<UUAFRigVMAsset*>(System));
	}

	// Returns the editor node displaying the given model node
	URigVMEdGraphNode* FindEdGraphNode(const URigVMNode* InModelNode) const
	{
		IRigVMClientHost* ClientHost = GetClientHost();
		if (ClientHost == nullptr || InModelNode == nullptr)
		{
			return nullptr;
		}

		URigVMEdGraph* EdGraph = Cast<URigVMEdGraph>(ClientHost->GetEditorObjectForRigVMGraph(InModelNode->GetGraph()));
		if (EdGraph == nullptr)
		{
			return nullptr;
		}
		return Cast<URigVMEdGraphNode>(EdGraph->FindNodeForModelNodeName(InModelNode->GetFName()));
	}

	static const URigVMEdGraphSchema* GetSchema(const URigVMEdGraphNode* InEdGraphNode)
	{
		return InEdGraphNode ? Cast<URigVMEdGraphSchema>(InEdGraphNode->GetSchema()) : nullptr;
	}

	static FEdGraphPinType MakeIntPinType()
	{
		FEdGraphPinType PinType;
		PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
		return PinType;
	}

	TEST_METHOD(DropPinOnEntryNode_AddsFunctionInput)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropPinOnEntryNode"))));
		URigVMEdGraphNode* EntryEdNode = FindEdGraphNode(Function->GetEntryNode());
		ASSERT_THAT(IsNotNull(EntryEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(EntryEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		// A pin dragged from a node input can be dropped on the Entry node
		FText Message;
		ASSERT_THAT(IsTrue(Schema->SupportsDropPinOnNode(EntryEdNode, MakeIntPinType(), EGPD_Input, Message)));
		ASSERT_THAT(IsTrue(Message.ToString().Contains(TEXT("Fn")), *FString::Printf(TEXT("The hover text names the function (text: %s)"), *Message.ToString())));

		const UEdGraphPin* NewPin = Schema->DropPinOnNode(EntryEdNode, TEXT("Speed"), MakeIntPinType(), EGPD_Input);
		ASSERT_THAT(IsNotNull(NewPin, TEXT("Dropping the pin returns the new pin on the Entry node")));

		const URigVMPin* FunctionPin = Function->FindPin(TEXT("Speed"));
		ASSERT_THAT(IsNotNull(FunctionPin, TEXT("The function has the new argument")));
		ASSERT_THAT(AreEqual(ERigVMPinDirection::Input, FunctionPin->GetDirection()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), FunctionPin->GetCPPType()));

		// One undo removes the argument again
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsNull(Function->FindPin(TEXT("Speed")), TEXT("Undo removes the argument")));
	}

	TEST_METHOD(DropPinOnReturnNode_AddsFunctionOutput)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropPinOnReturnNode"))));
		URigVMEdGraphNode* ReturnEdNode = FindEdGraphNode(Function->GetReturnNode());
		ASSERT_THAT(IsNotNull(ReturnEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(ReturnEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		FText Message;
		ASSERT_THAT(IsTrue(Schema->SupportsDropPinOnNode(ReturnEdNode, MakeIntPinType(), EGPD_Output, Message)));

		const UEdGraphPin* NewPin = Schema->DropPinOnNode(ReturnEdNode, TEXT("Result"), MakeIntPinType(), EGPD_Output);
		ASSERT_THAT(IsNotNull(NewPin, TEXT("Dropping the pin returns the new pin on the Return node")));

		const URigVMPin* FunctionPin = Function->FindPin(TEXT("Result"));
		ASSERT_THAT(IsNotNull(FunctionPin, TEXT("The function has the new return value")));
		ASSERT_THAT(AreEqual(ERigVMPinDirection::Output, FunctionPin->GetDirection()));
	}

	TEST_METHOD(DropPinOnInterfaceNode_WrongDirection_IsRejected)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropPinWrongDirection"))));
		URigVMEdGraphNode* EntryEdNode = FindEdGraphNode(Function->GetEntryNode());
		URigVMEdGraphNode* ReturnEdNode = FindEdGraphNode(Function->GetReturnNode());
		ASSERT_THAT(IsNotNull(EntryEdNode));
		ASSERT_THAT(IsNotNull(ReturnEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(EntryEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		FText Message;
		ASSERT_THAT(IsFalse(Schema->SupportsDropPinOnNode(EntryEdNode, MakeIntPinType(), EGPD_Output, Message), TEXT("An output pin cannot be dropped on the Entry node")));
		ASSERT_THAT(IsFalse(Message.IsEmpty()));
		ASSERT_THAT(IsFalse(Schema->SupportsDropPinOnNode(ReturnEdNode, MakeIntPinType(), EGPD_Input, Message), TEXT("An input pin cannot be dropped on the Return node")));
		ASSERT_THAT(IsFalse(Message.IsEmpty()));
	}

	TEST_METHOD(DropPinOnNode_ExecutePin_IsRejected)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropExecutePin"))));
		URigVMController* MainController = UUAFRigVMAssetLibrary::GetController(System, UUAFRigVMAssetLibrary::GetDefaultModel(System));
		ASSERT_THAT(IsNotNull(MainController));
		URigVMFunctionReferenceNode* Reference = MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 300.0), TEXT("Call"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false);
		ASSERT_THAT(IsNotNull(Reference));

		URigVMEdGraphNode* EntryEdNode = FindEdGraphNode(Function->GetEntryNode());
		URigVMEdGraphNode* ReturnEdNode = FindEdGraphNode(Function->GetReturnNode());
		URigVMEdGraphNode* ReferenceEdNode = FindEdGraphNode(Reference);
		ASSERT_THAT(IsNotNull(EntryEdNode));
		ASSERT_THAT(IsNotNull(ReturnEdNode));
		ASSERT_THAT(IsNotNull(ReferenceEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(EntryEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		FEdGraphPinType ExecutePinType;
		ExecutePinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
		ExecutePinType.PinSubCategoryObject = FRigVMExecuteContext::StaticStruct();

		// The controller rejects each of the four drops
		TestRunner->AddExpectedError(TEXT("Execute pins cannot be manually added to functions"), EAutomationExpectedErrorFlags::Contains, 4);

		const int32 NumFunctionPins = Function->GetPins().Num();
		const TPair<URigVMEdGraphNode*, EEdGraphPinDirection> Drops[] = { { EntryEdNode, EGPD_Input }, { ReturnEdNode, EGPD_Output }, { ReferenceEdNode, EGPD_Output }, { ReferenceEdNode, EGPD_Input } };
		for (const TPair<URigVMEdGraphNode*, EEdGraphPinDirection>& Drop : Drops)
		{
			const FString NodeTitle = Drop.Key->GetModelNode()->GetNodeTitle();
			FText Message;
			ASSERT_THAT(IsFalse(Schema->SupportsDropPinOnNode(Drop.Key, ExecutePinType, Drop.Value, Message), *FString::Printf(TEXT("An execute pin cannot be dropped on '%s'"), *NodeTitle)));
			ASSERT_THAT(IsTrue(Message.ToString().Contains(TEXT("execute pin")), *FString::Printf(TEXT("The hover text on '%s' names the execute pin (text: %s)"), *NodeTitle, *Message.ToString())));
			ASSERT_THAT(IsNull(Schema->DropPinOnNode(Drop.Key, TEXT("Execute"), ExecutePinType, Drop.Value), *FString::Printf(TEXT("Dropping an execute pin on '%s' adds no pin"), *NodeTitle)));
			ASSERT_THAT(AreEqual(NumFunctionPins, Function->GetPins().Num(), *FString::Printf(TEXT("Dropping an execute pin on '%s' leaves the function arguments unchanged"), *NodeTitle)));
		}
	}

	TEST_METHOD(DropExecutePinOnCollapseNode_LinksEntryToReturn)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropExecutePinOnCollapse"))));
		URigVMController* MainController = UUAFRigVMAssetLibrary::GetController(System, UUAFRigVMAssetLibrary::GetDefaultModel(System));
		ASSERT_THAT(IsNotNull(MainController));

		// The execute type of this graph, taken from an existing execute pin
		const UScriptStruct* ExecuteStruct = [MainController]() -> const UScriptStruct*
		{
			for (const URigVMNode* Node : MainController->GetGraph()->GetNodes())
			{
				for (const URigVMPin* Pin : Node->GetPins())
				{
					if (Pin->IsExecuteContext())
					{
						return Pin->GetScriptStruct();
					}
				}
			}
			return nullptr;
		}();
		ASSERT_THAT(IsNotNull(ExecuteStruct, TEXT("The main graph has an execute pin")));

		// A collapse node of a pure node has no execute pin
		URigVMUnitNode* AddNode = MainController->AddUnitNode(FRigVMFunction_MathFloatAdd::StaticStruct(), TEXT("Execute"), FVector2D(200.0, 0.0), FString(), /*bSetupUndoRedo=*/true);
		ASSERT_THAT(IsNotNull(AddNode));
		URigVMCollapseNode* CollapseNode = MainController->CollapseNodes({ AddNode->GetFName() }, TEXT("Collapsed"), /*bSetupUndoRedo=*/true);
		ASSERT_THAT(IsNotNull(CollapseNode));
		ASSERT_THAT(IsFalse(CollapseNode->GetPins().ContainsByPredicate([](const URigVMPin* Pin) -> bool { return Pin->IsExecuteContext(); }), TEXT("The collapse node starts without an execute pin")));

		URigVMEdGraphNode* CollapseEdNode = FindEdGraphNode(CollapseNode);
		ASSERT_THAT(IsNotNull(CollapseEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(CollapseEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		FEdGraphPinType ExecutePinType;
		ExecutePinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
		ExecutePinType.PinSubCategoryObject = const_cast<UScriptStruct*>(ExecuteStruct);

		FText Message;
		ASSERT_THAT(IsTrue(Schema->SupportsDropPinOnNode(CollapseEdNode, ExecutePinType, EGPD_Output, Message), *FString::Printf(TEXT("An execute pin can be dropped on a collapse node without one (text: %s)"), *Message.ToString())));
		ASSERT_THAT(IsNotNull(Schema->DropPinOnNode(CollapseEdNode, TEXT("Execute"), ExecutePinType, EGPD_Output), TEXT("Dropping the execute pin returns the new pin on the collapse node")));

		const URigVMGraph* ContainedGraph = CollapseNode->GetContainedGraph();
		const URigVMPin* EntryExecutePin = ContainedGraph->GetEntryNode() ? ContainedGraph->GetEntryNode()->FindPin(FRigVMStruct::ExecuteContextName.ToString()) : nullptr;
		const URigVMPin* ReturnExecutePin = ContainedGraph->GetReturnNode() ? ContainedGraph->GetReturnNode()->FindPin(FRigVMStruct::ExecuteContextName.ToString()) : nullptr;
		ASSERT_THAT(IsNotNull(EntryExecutePin, TEXT("The Entry node has the execute pin")));
		ASSERT_THAT(IsNotNull(ReturnExecutePin, TEXT("The Return node has the execute pin")));
		ASSERT_THAT(IsTrue(EntryExecutePin && EntryExecutePin->IsLinkedTo(ReturnExecutePin), TEXT("The Entry execute pin is linked to the Return execute pin")));
	}

	TEST_METHOD(DropPinOnFunctionReferenceNode_AddsFunctionInput)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_DropPinOnFunctionReference"))));
		URigVMController* MainController = UUAFRigVMAssetLibrary::GetController(System, UUAFRigVMAssetLibrary::GetDefaultModel(System));
		ASSERT_THAT(IsNotNull(MainController));
		URigVMFunctionReferenceNode* Reference = MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 300.0), TEXT("Call"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false);
		ASSERT_THAT(IsNotNull(Reference));

		URigVMEdGraphNode* ReferenceEdNode = FindEdGraphNode(Reference);
		ASSERT_THAT(IsNotNull(ReferenceEdNode));
		const URigVMEdGraphSchema* Schema = GetSchema(ReferenceEdNode);
		ASSERT_THAT(IsNotNull(Schema));

		// A pin dragged from a node output (left of the call) becomes an input of the function
		FText Message;
		ASSERT_THAT(IsTrue(Schema->SupportsDropPinOnNode(ReferenceEdNode, MakeIntPinType(), EGPD_Output, Message)));
		const UEdGraphPin* NewPin = Schema->DropPinOnNode(ReferenceEdNode, TEXT("Count"), MakeIntPinType(), EGPD_Output);
		ASSERT_THAT(IsNotNull(NewPin, TEXT("Dropping the pin returns the new pin on the reference node")));

		const URigVMPin* FunctionPin = Function->FindPin(TEXT("Count"));
		ASSERT_THAT(IsNotNull(FunctionPin, TEXT("The function has the new argument")));
		ASSERT_THAT(AreEqual(ERigVMPinDirection::Input, FunctionPin->GetDirection()));
		const URigVMPin* ReferencePin = Reference->FindPin(TEXT("Count"));
		ASSERT_THAT(IsNotNull(ReferencePin, TEXT("The reference node has the new argument")));
		ASSERT_THAT(AreEqual(ERigVMPinDirection::Input, ReferencePin->GetDirection()));
	}

	// Removing a function and undoing / redoing that must leave valid editor graphs behind (no garbage graph in the function graphs)
	TEST_METHOD(RemoveFunction_TransactionUndoRedo_KeepsValidEdGraph)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_RemoveFunctionUndoRedo"))));
		IRigVMClientHost* ClientHost = GetClientHost();
		ASSERT_THAT(IsNotNull(ClientHost));
		URigVMController* LibraryController = UUAFRigVMAssetLibrary::GetController(System, Function->GetGraph());
		ASSERT_THAT(IsNotNull(LibraryController));

		const FName FunctionName = Function->GetFName();
		ASSERT_THAT(IsTrue(LibraryController->RemoveFunctionFromLibrary(FunctionName, /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(IsNull(ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName)));

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		Function = ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName);
		ASSERT_THAT(IsNotNull(Function, TEXT("Undo restores the function")));
		const UObject* EdGraph = ClientHost->GetEditorObjectForRigVMGraph(Function->GetContainedGraph());
		ASSERT_THAT(IsTrue(IsValid(EdGraph), TEXT("Undo restores a valid editor graph for the function")));
		ASSERT_THAT(IsNotNull(FindEdGraphNode(Function->GetEntryNode()), TEXT("The restored editor graph shows the Entry node")));

		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsNull(ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName), TEXT("Redo removes the function again")));

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		Function = ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName);
		ASSERT_THAT(IsNotNull(Function, TEXT("A second undo restores the function")));
		ASSERT_THAT(IsTrue(IsValid(ClientHost->GetEditorObjectForRigVMGraph(Function->GetContainedGraph())), TEXT("A second undo restores a valid editor graph")));
	}

	// Undoing the creation removes the editor graph while the transaction is applied, redo has to bring back a usable one
	TEST_METHOD(AddFunction_TransactionUndoGCRedo_KeepsValidEdGraph)
	{
		ASSERT_THAT(IsTrue(BuildFunction(TEXT("SYS_AddFunctionUndoRedo"))));
		IRigVMClientHost* ClientHost = GetClientHost();
		ASSERT_THAT(IsNotNull(ClientHost));
		const FName FunctionName = Function->GetFName();

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsNull(ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName), TEXT("Undo removes the function")));

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		Function = ClientHost->GetLocalFunctionLibrary()->FindFunction(FunctionName);
		ASSERT_THAT(IsNotNull(Function, TEXT("Redo restores the function")));
		UEdGraph* EdGraph = Cast<UEdGraph>(ClientHost->GetEditorObjectForRigVMGraph(Function->GetContainedGraph()));
		ASSERT_THAT(IsTrue(IsValid(EdGraph), TEXT("Redo restores a valid editor graph for the function")));
		UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(static_cast<UUAFRigVMAsset*>(System));
		ASSERT_THAT(IsTrue(EdGraph->GetOuter() == EditorData, TEXT("The restored editor graph is outered to the editor data")));
		ASSERT_THAT(IsNotNull(FindEdGraphNode(Function->GetEntryNode()), TEXT("The restored editor graph shows the Entry node")));	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
