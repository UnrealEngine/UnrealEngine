// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNode/UAFAnimTree_EditorData.h"
#include "AnimNode/UAFAnimTreeController.h"
#include "AnimNode/UAFAnimTreeLibrary.h"
#include "BindableValue/UAFOutputPropertyBinding.h"
#include "BindingPropertyUtils.h"
#include "Entries/AnimNextVariableEntry.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMFunctions/RigVMDispatch_Array.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/Nodes/RigVMRerouteNode.h"
#include "RigVMModel/Nodes/RigVMTemplateNode.h"
#include "RigVMModel/Nodes/RigVMVariableNode.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UncookedOnlyUtils.h"
#include "UObject/Package.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::AnimNode::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_DeclarableOnAnimTrees, "Animation.AnimNext.Editor.AnimTree.ParameterScope.DeclarableOnAnimTrees", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_DeclarableOnAnimTrees::RunTest(const FString& InParameters)
	{
		// The CQTest suite covers Shared Variables and System assets.
		const UUAFAnimTree_EditorData* AnimTreeEditorData = NewObject<UUAFAnimTree_EditorData>(GetTransientPackage(), NAME_None, RF_Transient);

		TestTrue(TEXT("Anim Trees can declare Parameter variables"), AnimTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Parameter));
		TestTrue(TEXT("Anim Trees can still declare Internal variables"), AnimTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Internal));
		TestTrue(TEXT("Anim Trees can still declare Local variables"), AnimTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Local));
		TestFalse(TEXT("Anim Trees cannot declare Input variables"), AnimTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Input));

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_NotDeclarableOnModifierTrees, "Animation.AnimNext.Editor.AnimTree.ParameterScope.NotDeclarableOnModifierTrees", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_NotDeclarableOnModifierTrees::RunTest(const FString& InParameters)
	{
		// The Modifier Tree node plays a modifier tree, and it has no parameter bindings.
		UUAFAnimTree* ModifierTree = NewObject<UUAFAnimTree>(GetTransientPackage(), NAME_None, RF_Transient);
		ModifierTree->InputKind = EUAFAnimTreeInputKind::Modifier;
		const UUAFAnimTree_EditorData* ModifierTreeEditorData = NewObject<UUAFAnimTree_EditorData>(ModifierTree, NAME_None, RF_Transient);

		UUAFAnimTree* StandaloneTree = NewObject<UUAFAnimTree>(GetTransientPackage(), NAME_None, RF_Transient);
		StandaloneTree->InputKind = EUAFAnimTreeInputKind::Standalone;
		const UUAFAnimTree_EditorData* StandaloneTreeEditorData = NewObject<UUAFAnimTree_EditorData>(StandaloneTree, NAME_None, RF_Transient);

		TestFalse(TEXT("Modifier trees cannot declare Parameter variables"), ModifierTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Parameter));
		TestTrue(TEXT("Modifier trees can still declare Internal variables"), ModifierTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Internal));
		TestTrue(TEXT("Standalone trees can declare Parameter variables"), StandaloneTreeEditorData->CanDeclareVariableScope(EUAFVariableScope::Parameter));

		return true;
	}

	namespace
	{
		/** A transient anim tree that plays one clip, with a Parameter variable Speed. */
		struct FParameterScopeTestTree
		{
			UUAFAnimTree* Asset = nullptr;
			UUAFAnimTreeController* Controller = nullptr;
			UUAFRigVMAssetEditorData* EditorData = nullptr;
			IUAFRigVMVariableInterface* Speed = nullptr;

			FParameterScopeTestTree()
			{
				Asset = UUAFAnimTreeLibrary::CreateAnimTreeAsset(FString(), TEXT("ParameterScopeTestTree"));
				Controller = Asset != nullptr ? UUAFAnimTreeLibrary::GetAnimTreeController(Asset) : nullptr;
				EditorData = Asset != nullptr ? UE::UAF::UncookedOnly::FUtils::GetEditorData(Asset) : nullptr;
				if (Controller == nullptr || EditorData == nullptr)
				{
					return;
				}

				Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), FVector2D::ZeroVector, TEXT("Clip"),
					EUAFAnimTreeNameClash::MakeUnique, /*bSetupUndoRedo*/ false);
				Controller->SetOutputPose(TEXT("Clip"), /*bSetupUndoRedo*/ false);
				Speed = Cast<IUAFRigVMVariableInterface>(EditorData->AddVariable(TEXT("Speed"), FAnimNextParamType::GetType<float>(), TEXT("1.0"),
					/*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false, EUAFVariableScope::Parameter));
			}

			bool IsValid() const
			{
				return Speed != nullptr && Speed->GetVariableScope() == EUAFVariableScope::Parameter;
			}
		};
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_SetNodeFailsCompile, "Animation.AnimNext.Editor.AnimTree.ParameterScope.SetNodeFailsCompile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_SetNodeFailsCompile::RunTest(const FString& InParameters)
	{
		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("The tree compiles before anything writes the Parameter"), Tree.Controller->Compile());

		URigVMLibraryNode* FunctionNode = Tree.EditorData->AddFunction(TEXT("WriteSpeed"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* RigVMController = FunctionNode != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, FunctionNode->GetContainedGraph()) : nullptr;
		if (!TestNotNull(TEXT("Function controller"), RigVMController))
		{
			return false;
		}

		// Adding and linking the node can already recompile, so expect the error before authoring.
		AddExpectedError(TEXT("which has Parameter scope"), EAutomationExpectedErrorFlags::Contains, 0);

		URigVMVariableNode* SetSpeed = RigVMController->AddVariableNode(TEXT("Speed"), TEXT("float"), nullptr, /*bIsGetter*/ false, TEXT("2.0"), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
		const FString ExecuteContextName = FRigVMStruct::ExecuteContextName.ToString();
		URigVMPin* EntryExecute = FunctionNode->GetEntryNode()->FindPin(ExecuteContextName);
		URigVMPin* ReturnExecute = FunctionNode->GetReturnNode()->FindPin(ExecuteContextName);
		if (!TestNotNull(TEXT("Set node"), SetSpeed) || !TestNotNull(TEXT("Entry execute pin"), EntryExecute) || !TestNotNull(TEXT("Return execute pin"), ReturnExecute))
		{
			return false;
		}
		RigVMController->AddLink(EntryExecute, SetSpeed->FindPin(ExecuteContextName), /*bSetupUndoRedo*/ false);
		RigVMController->AddLink(SetSpeed->FindPin(ExecuteContextName), ReturnExecute, /*bSetupUndoRedo*/ false);

		TestFalse(TEXT("A Set node on a Parameter fails the compile"), Tree.Controller->Compile());

		TestTrue(TEXT("Make the variable Internal"), Tree.Speed->SetVariableScope(EUAFVariableScope::Internal, /*bSetupUndoRedo*/ false));
		TestTrue(TEXT("A Set node on an Internal variable compiles"), Tree.Controller->Compile());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_OutputBindingRejected, "Animation.AnimNext.Editor.AnimTree.ParameterScope.OutputBindingRejected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_OutputBindingRejected::RunTest(const FString& InParameters)
	{
		using namespace UE::UAF::UncookedOnly;

		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}
		TestTrue(TEXT("The tree compiles"), Tree.Controller->Compile());

		const FAnimNextVariableReference SpeedReference = FAnimNextVariableReference::FromName(TEXT("Speed"), Tree.Asset);
		const FUAFOutputPropertyBinding Binding = FUAFOutputPropertyBinding::Make(SpeedReference);
		TestTrue(TEXT("A Parameter is read-only"), FUtils::IsReadOnlyScopeVariable(SpeedReference));
		TestTrue(TEXT("An output binding can't write a Parameter"),
			BindingPropertyUtils::Validation::ValidateOutputPropertyBinding(Binding, FAnimNextParamType::GetType<float>(), Tree.Asset) == EBindingValidationResult::VariableNotWritable);

		TestTrue(TEXT("Make the variable Internal"), Tree.Speed->SetVariableScope(EUAFVariableScope::Internal, /*bSetupUndoRedo*/ false));
		TestFalse(TEXT("An Internal variable is writable"), FUtils::IsReadOnlyScopeVariable(SpeedReference));
		TestTrue(TEXT("An output binding can write an Internal variable"),
			BindingPropertyUtils::Validation::ValidateOutputPropertyBinding(Binding, FAnimNextParamType::GetType<float>(), Tree.Asset) == EBindingValidationResult::Valid);

		return true;
	}

	namespace
	{
		/** Links the function's entry, InNode and return in execution order. */
		void LinkExecution(URigVMController& InController, const URigVMLibraryNode& InFunction, const URigVMNode& InNode)
		{
			const FString ExecuteContextName = FRigVMStruct::ExecuteContextName.ToString();
			InController.AddLink(InFunction.GetEntryNode()->FindPin(ExecuteContextName), InNode.FindPin(ExecuteContextName), /*bSetupUndoRedo*/ false);
			InController.AddLink(InNode.FindPin(ExecuteContextName), InFunction.GetReturnNode()->FindPin(ExecuteContextName), /*bSetupUndoRedo*/ false);
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_InPlaceWriteFailsCompile, "Animation.AnimNext.Editor.AnimTree.ParameterScope.InPlaceWriteFailsCompile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_InPlaceWriteFailsCompile::RunTest(const FString& InParameters)
	{
		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}

		IUAFRigVMVariableInterface* Values = Cast<IUAFRigVMVariableInterface>(Tree.EditorData->AddVariable(TEXT("Values"), FAnimNextParamType::GetType<TArray<float>>(), TEXT(""),
			/*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false, EUAFVariableScope::Parameter));
		URigVMLibraryNode* FunctionNode = Tree.EditorData->AddFunction(TEXT("AddValue"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* RigVMController = FunctionNode != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, FunctionNode->GetContainedGraph()) : nullptr;
		if (!TestNotNull(TEXT("Array Parameter"), Values) || !TestNotNull(TEXT("Function controller"), RigVMController))
		{
			return false;
		}

		// Adding and linking the nodes can already recompile, so expect the error before authoring.
		AddExpectedError(TEXT("changes it in place"), EAutomationExpectedErrorFlags::Contains, 0);

		URigVMVariableNode* GetValues = RigVMController->AddVariableNode(TEXT("Values"), TEXT("TArray<float>"), nullptr, /*bIsGetter*/ true, FString(), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
		URigVMTemplateNode* AddNode = RigVMController->AddTemplateNode(FRigVMDispatch_ArrayAdd().GetTemplateNotation(), FVector2D(300.0, 0.0), FString(), /*bSetupUndoRedo*/ false);
		if (!TestNotNull(TEXT("Get node"), GetValues) || !TestNotNull(TEXT("Array Add node"), AddNode))
		{
			return false;
		}
		TestTrue(TEXT("The getter feeds the array Add's in-place pin"),
			RigVMController->AddLink(GetValues->GetValuePin(), AddNode->FindPin(TEXT("Array")), /*bSetupUndoRedo*/ false));
		LinkExecution(*RigVMController, *FunctionNode, *AddNode);

		TestFalse(TEXT("An in-place write to a Parameter fails the compile"), Tree.Controller->Compile());

		TestTrue(TEXT("Make the variable Internal"), Values->SetVariableScope(EUAFVariableScope::Internal, /*bSetupUndoRedo*/ false));
		TestTrue(TEXT("An in-place write to an Internal variable compiles"), Tree.Controller->Compile());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_RerouteChecksWhereItLeads, "Animation.AnimNext.Editor.AnimTree.ParameterScope.RerouteChecksWhereItLeads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_RerouteChecksWhereItLeads::RunTest(const FString& InParameters)
	{
		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}

		IUAFRigVMVariableInterface* Values = Cast<IUAFRigVMVariableInterface>(Tree.EditorData->AddVariable(TEXT("Values"), FAnimNextParamType::GetType<TArray<float>>(), TEXT(""),
			/*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false, EUAFVariableScope::Parameter));
		URigVMLibraryNode* FunctionNode = Tree.EditorData->AddFunction(TEXT("CountValues"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* RigVMController = FunctionNode != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, FunctionNode->GetContainedGraph()) : nullptr;
		if (!TestNotNull(TEXT("Array Parameter"), Values) || !TestNotNull(TEXT("Function controller"), RigVMController))
		{
			return false;
		}

		URigVMVariableNode* GetValues = RigVMController->AddVariableNode(TEXT("Values"), TEXT("TArray<float>"), nullptr, /*bIsGetter*/ true, FString(), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
		URigVMRerouteNode* Reroute = RigVMController->AddFreeRerouteNode(TEXT("TArray<float>"), NAME_None, /*bIsConstant*/ false, NAME_None, FString(), FVector2D(150.0, 0.0), FString(), /*bSetupUndoRedo*/ false);
		URigVMTemplateNode* NumNode = RigVMController->AddTemplateNode(FRigVMDispatch_ArrayGetNum().GetTemplateNotation(), FVector2D(300.0, 0.0), FString(), /*bSetupUndoRedo*/ false);
		URigVMPin* RerouteValuePin = Reroute != nullptr ? Reroute->FindPin(TEXT("Value")) : nullptr;
		if (!TestNotNull(TEXT("Get node"), GetValues) || !TestNotNull(TEXT("Reroute value pin"), RerouteValuePin) || !TestNotNull(TEXT("Array Num node"), NumNode))
		{
			return false;
		}
		TestTrue(TEXT("The getter feeds the reroute"), RigVMController->AddLink(GetValues->GetValuePin(), RerouteValuePin, /*bSetupUndoRedo*/ false));
		TestTrue(TEXT("The reroute feeds the array Num's read-only pin"), RigVMController->AddLink(RerouteValuePin, NumNode->FindPin(TEXT("Array")), /*bSetupUndoRedo*/ false));

		TestTrue(TEXT("A read through a reroute compiles"), Tree.Controller->Compile());

		// Adding and linking the node can already recompile, so expect the error before authoring.
		AddExpectedError(TEXT("changes it in place"), EAutomationExpectedErrorFlags::Contains, 0);

		URigVMTemplateNode* AddNode = RigVMController->AddTemplateNode(FRigVMDispatch_ArrayAdd().GetTemplateNotation(), FVector2D(300.0, 200.0), FString(), /*bSetupUndoRedo*/ false);
		if (!TestNotNull(TEXT("Array Add node"), AddNode))
		{
			return false;
		}
		TestTrue(TEXT("The reroute feeds the array Add's in-place pin"), RigVMController->AddLink(RerouteValuePin, AddNode->FindPin(TEXT("Array")), /*bSetupUndoRedo*/ false));
		LinkExecution(*RigVMController, *FunctionNode, *AddNode);

		TestFalse(TEXT("An in-place write through a reroute fails the compile"), Tree.Controller->Compile());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_FunctionInputVariableWriteFailsCompile, "Animation.AnimNext.Editor.AnimTree.ParameterScope.FunctionInputVariableWriteFailsCompile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_FunctionInputVariableWriteFailsCompile::RunTest(const FString& InParameters)
	{
		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}

		// WriteArg sets its input variable Arg.
		URigVMLibraryNode* WriteArg = Tree.EditorData->AddFunction(TEXT("WriteArg"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* WriteController = WriteArg != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, WriteArg->GetContainedGraph()) : nullptr;
		if (!TestNotNull(TEXT("WriteArg controller"), WriteController))
		{
			return false;
		}
		TestFalse(TEXT("Add the input variable Arg"), WriteController->AddExposedPin(TEXT("Arg"), ERigVMPinDirection::Input, TEXT("float"), NAME_None, TEXT("0.0"),
			/*bSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false, /*bIsInputVariable*/ true).IsNone());
		URigVMVariableNode* SetArg = WriteController->AddVariableNode(TEXT("Arg"), TEXT("float"), nullptr, /*bIsGetter*/ false, TEXT("2.0"), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
		if (!TestNotNull(TEXT("Set Arg node"), SetArg))
		{
			return false;
		}
		LinkExecution(*WriteController, *WriteArg, *SetArg);

		// CallWriteArg calls WriteArg with Speed bound to Arg.
		URigVMLibraryNode* Caller = Tree.EditorData->AddFunction(TEXT("CallWriteArg"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* CallerController = Caller != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, Caller->GetContainedGraph()) : nullptr;
		URigVMFunctionReferenceNode* Call = CallerController != nullptr ? CallerController->AddFunctionReferenceNode(WriteArg, FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false) : nullptr;
		URigVMPin* ArgPin = Call != nullptr ? Call->FindPin(TEXT("Arg")) : nullptr;
		if (!TestNotNull(TEXT("Function reference Arg pin"), ArgPin))
		{
			return false;
		}
		LinkExecution(*CallerController, *Caller, *Call);

		// Binding the pin can already recompile, so expect the error before binding.
		AddExpectedError(TEXT("through its input variable"), EAutomationExpectedErrorFlags::Contains, 0);
		TestTrue(TEXT("Bind Speed to Arg"), CallerController->BindPinToVariable(ArgPin->GetPinPath(), TEXT("Speed"), /*bSetupUndoRedo*/ false));

		TestFalse(TEXT("A function writing a bound Parameter fails the compile"), Tree.Controller->Compile());

		TestTrue(TEXT("Make the variable Internal"), Tree.Speed->SetVariableScope(EUAFVariableScope::Internal, /*bSetupUndoRedo*/ false));
		TestTrue(TEXT("A function writing a bound Internal variable compiles"), Tree.Controller->Compile());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeParameterScope_LocalVariableNamedLikeParameterCompiles, "Animation.AnimNext.Editor.AnimTree.ParameterScope.LocalVariableNamedLikeParameterCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeParameterScope_LocalVariableNamedLikeParameterCompiles::RunTest(const FString& InParameters)
	{
		FParameterScopeTestTree Tree;
		if (!TestTrue(TEXT("Build a tree with a Parameter"), Tree.IsValid()))
		{
			return false;
		}

		URigVMLibraryNode* FunctionNode = Tree.EditorData->AddFunction(TEXT("WriteLocal"), /*bInMutable*/ true, /*bInSetupUndoRedo*/ false, /*bPrintPythonCommand*/ false);
		URigVMController* RigVMController = FunctionNode != nullptr ? UUAFRigVMAssetLibrary::GetController(Tree.Asset, FunctionNode->GetContainedGraph()) : nullptr;
		if (!TestNotNull(TEXT("Function controller"), RigVMController))
		{
			return false;
		}

		RigVMController->AddLocalVariable(TEXT("Speed"), TEXT("float"), nullptr, TEXT("0.0"), /*bSetupUndoRedo*/ false);
		URigVMVariableNode* SetLocal = RigVMController->AddVariableNode(TEXT("Speed"), TEXT("float"), nullptr, /*bIsGetter*/ false, TEXT("3.0"), FVector2D::ZeroVector, FString(), /*bSetupUndoRedo*/ false);
		if (!TestTrue(TEXT("The Set node targets the local variable"), SetLocal != nullptr && SetLocal->IsLocalVariable()))
		{
			return false;
		}
		LinkExecution(*RigVMController, *FunctionNode, *SetLocal);

		TestTrue(TEXT("A Set node on a local variable named like a Parameter compiles"), Tree.Controller->Compile());

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
