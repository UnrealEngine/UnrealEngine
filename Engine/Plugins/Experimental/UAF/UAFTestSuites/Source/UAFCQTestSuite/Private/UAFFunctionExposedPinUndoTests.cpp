// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Factories/Factory.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Graph/RigVMDispatch_GetUAFLabelValue.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/ScopeExit.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "ObjectTools.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMCore/RigVMRegistry.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UAFTestBlueprintLibrary.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

// UE-410581: one undo of an exposed pin edit on a function with a reference node runs several model steps.
// Until the last step, the function and its reference node disagree on the pin layout.
// A recompile between the steps asserted in URigVMCompiler::CompileCallable.
// These tests check that one undo or redo compiles the System at most once, at the end, and that the result is consistent.
TEST_CLASS(FUAFFunctionExposedPinUndoTests, "Animation.UAF.Functional")
{
	UUAFSystem* System = nullptr;
	URigVMLibraryNode* Function = nullptr;
	URigVMController* FunctionController = nullptr;
	URigVMFunctionReferenceNode* Reference = nullptr;
	FDelegateHandle CompileFinishedHandle;
	int32 CompileCount = 0;

	BEFORE_EACH()
	{
		CompileFinishedHandle = UUAFRigVMAsset::OnCompileJobFinished().AddLambda([this](UUAFRigVMAsset* InAsset)
		{
			if (InAsset != nullptr && InAsset == System)
			{
				++CompileCount;
			}
		});
	}

	AFTER_EACH()
	{
		UUAFRigVMAsset::OnCompileJobFinished().Remove(CompileFinishedHandle);
		if (IsValid(System))
		{
			ObjectTools::DeleteSingleObject(System, /*bPerformReferenceCheck=*/false);
		}
		System = nullptr;
		Function = nullptr;
		FunctionController = nullptr;
		Reference = nullptr;
	}

	// Builds a System with the function Fn (In: float, Out: int32) and one reference node to Fn in the main graph.
	// Every edit has undo enabled, so each edit is one editor transaction.
	// The System lives in a /Game package, because URigVMBuildData does not register references under /Temp/.
	// Without that registration, the function edits do not refresh the reference node.
	bool BuildFunctionWithReference(const TCHAR* InAssetName)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/__UAFTest/FunctionExposedPinUndo/%s"), InAssetName));
		UFactory* Factory = NewObject<UUAFSystemFactory>();
		System = Cast<UUAFSystem>(Factory->FactoryCreateNew(UUAFSystem::StaticClass(), Package, InAssetName, RF_Public | RF_Standalone, nullptr, GWarn));
		if (System == nullptr)
		{
			return false;
		}

		Function = UUAFRigVMAssetLibrary::AddFunction(System, TEXT("Fn"), /*bInMutable=*/true, /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false);
		if (Function == nullptr)
		{
			return false;
		}

		FunctionController = UUAFRigVMAssetLibrary::GetController(System, Function->GetContainedGraph());
		if (FunctionController == nullptr)
		{
			return false;
		}

		if (FunctionController->AddExposedPin(TEXT("In"), ERigVMPinDirection::Input, TEXT("float"), NAME_None, TEXT("0.0"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false).IsNone()
			|| FunctionController->AddExposedPin(TEXT("Out"), ERigVMPinDirection::Output, TEXT("int32"), NAME_None, TEXT("0"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false).IsNone())
		{
			return false;
		}

		URigVMController* MainController = UUAFRigVMAssetLibrary::GetController(System, UUAFRigVMAssetLibrary::GetDefaultModel(System));
		if (MainController == nullptr)
		{
			return false;
		}

		Reference = MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 300.0), TEXT("Call"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false);
		return Reference != nullptr;
	}

	// Returns the CPP type of the pin when the function definition, its entry node and the reference node all agree.
	// Returns an empty string if one of them has no such pin or if the types differ.
	FString GetConsistentPinType(const TCHAR* InPinName) const
	{
		const URigVMPin* DefinitionPin = Function->FindPin(InPinName);
		const URigVMNode* EntryNode = Function->GetEntryNode();
		const URigVMPin* EntryPin = EntryNode ? EntryNode->FindPin(InPinName) : nullptr;
		const URigVMPin* ReferencePin = Reference->FindPin(InPinName);
		if (DefinitionPin == nullptr || EntryPin == nullptr || ReferencePin == nullptr)
		{
			return FString();
		}
		if (DefinitionPin->GetCPPType() != EntryPin->GetCPPType() || DefinitionPin->GetCPPType() != ReferencePin->GetCPPType())
		{
			return FString();
		}
		return DefinitionPin->GetCPPType();
	}

	// True when the function definition and the reference node have no pin of this name.
	bool IsPinAbsent(const TCHAR* InPinName) const
	{
		return Function->FindPin(InPinName) == nullptr && Reference->FindPin(InPinName) == nullptr;
	}

	// True when the first pin comes before the second pin on the function definition and on the reference node.
	bool IsPinBeforeOnFunctionAndReference(const TCHAR* InFirstPinName, const TCHAR* InSecondPinName) const
	{
		for (const URigVMNode* Node : { static_cast<const URigVMNode*>(Function), static_cast<const URigVMNode*>(Reference) })
		{
			const URigVMPin* FirstPin = Node->FindPin(InFirstPinName);
			const URigVMPin* SecondPin = Node->FindPin(InSecondPinName);
			if (FirstPin == nullptr || SecondPin == nullptr || FirstPin->GetPinIndex() >= SecondPin->GetPinIndex())
			{
				return false;
			}
		}
		return true;
	}

	bool ChangeInPinToInt32()
	{
		bool bSetupUndoRedo = true;
		return FunctionController->ChangeExposedPinType(TEXT("In"), TEXT("int32"), NAME_None, bSetupUndoRedo, /*bSetupOrphanPins=*/true, /*bPrintPythonCommand=*/false);
	}

	TEST_METHOD(ChangeExposedPinType_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRetypeTransaction"))));
		ASSERT_THAT(IsTrue(ChangeInPinToInt32()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), GetConsistentPinType(TEXT("In"))));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores float on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), GetConsistentPinType(TEXT("In")), TEXT("Redo restores int32 on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// URigVMController::Undo and Redo go to the action stack directly, without an editor transaction.
	TEST_METHOD(ChangeExposedPinType_WithReference_ControllerUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRetypeController"))));
		ASSERT_THAT(IsTrue(ChangeInPinToInt32()));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FunctionController->Undo()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores float on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FunctionController->Redo()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), GetConsistentPinType(TEXT("In")), TEXT("Redo restores int32 on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	TEST_METHOD(RemoveExposedPin_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRemoveTransaction"))));
		ASSERT_THAT(IsTrue(FunctionController->RemoveExposedPin(TEXT("In"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In"))));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores the pin on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In")), TEXT("Redo removes the pin from the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	TEST_METHOD(AddExposedPin_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinAddTransaction"))));
		ASSERT_THAT(IsTrue(!FunctionController->AddExposedPin(TEXT("Extra"), ERigVMPinDirection::Input, TEXT("int32"), NAME_None, TEXT("0"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false).IsNone()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), GetConsistentPinType(TEXT("Extra"))));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("Extra")), TEXT("Undo removes the pin from the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("int32")), GetConsistentPinType(TEXT("Extra")), TEXT("Redo adds the pin to the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// A rename must add the new argument name and remove the old one.
	bool IsCompiledArgumentNamed(const TCHAR* InPresentName, const TCHAR* InAbsentName) const
	{
		return UUAFTestBlueprintLibrary::HasCompiledFunctionArgument(System, TEXT("Fn"), InPresentName)
			&& !UUAFTestBlueprintLibrary::HasCompiledFunctionArgument(System, TEXT("Fn"), InAbsentName);
	}

	IRigVMClientHost* GetHost() const
	{
		return Cast<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(System));
	}

	URigVMController* GetMainController() const
	{
		return UUAFRigVMAssetLibrary::GetController(System, UUAFRigVMAssetLibrary::GetDefaultModel(System));
	}

	// True when the pin on the function definition, its entry node and the reference node has a sub-pin for each member of the struct.
	bool HasSubPinForEachStructMember(const TCHAR* InPinName, const UStruct* InStruct) const
	{
		for (const URigVMNode* Node : { static_cast<const URigVMNode*>(Function), static_cast<const URigVMNode*>(Function->GetEntryNode()), static_cast<const URigVMNode*>(Reference) })
		{
			const URigVMPin* Pin = Node ? Node->FindPin(InPinName) : nullptr;
			if (Pin == nullptr)
			{
				return false;
			}
			for (TFieldIterator<FProperty> It(InStruct); It; ++It)
			{
				if (Pin->FindSubPin(It->GetName()) == nullptr)
				{
					return false;
				}
			}
		}
		return true;
	}

	// The compile writes argument names to FunctionData.
	// FUAFRigVMComponent::CallFunction matches arguments by name.
	// So the rename, its undo and its redo must each compile the System once.
	TEST_METHOD(RenameExposedPin_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRenameTransaction"))));

		// A public function gets a wrapper event, so the compile writes its argument names to FunctionData.
		UUAFTestBlueprintLibrary::MarkFunctionAsPublic(System, TEXT("Fn"));
		UUAFRigVMAssetLibrary::RecompileVM(System);
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("In"), TEXT("Speed")), TEXT("The compiled function has the argument In")));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FunctionController->RenameExposedPin(TEXT("In"), TEXT("Speed"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed"))));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In"))));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One rename compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("Speed"), TEXT("In")), TEXT("The rename gives the compiled function the argument Speed")));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores the old name on the function and the reference")));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("Speed")), TEXT("Undo removes the new name from the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("In"), TEXT("Speed")), TEXT("Undo gives the compiled function the argument In")));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed")), TEXT("Redo restores the new name on the function and the reference")));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In")), TEXT("Redo removes the old name from the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("Speed"), TEXT("In")), TEXT("Redo gives the compiled function the argument Speed")));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// A private function that nothing binds gets no wrapper event, so no reference node outside the System's graphs follows the rename.
	// The System must still compile once for the rename, its undo and its redo, so the VM matches the model.
	TEST_METHOD(RenameExposedPin_PrivateFunction_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRenamePrivate"))));
		UUAFTestBlueprintLibrary::MarkFunctionAsPrivate(System, TEXT("Fn"));
		UUAFRigVMAssetLibrary::RecompileVM(System);

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FunctionController->RenameExposedPin(TEXT("In"), TEXT("Speed"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed"))));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One rename compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores the old name on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One undo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed")), TEXT("Redo restores the new name on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One redo compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// A cancel of an undo bracket undoes every action in the bracket, and each undo step closes its own compile bracket.
	// The System must compile once, after the cancel restores the whole model.
	TEST_METHOD(CancelUndoBracket_WithTwoAddedNodes_CompilesOnce)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_CancelUndoBracket"))));
		URigVMController* MainController = GetMainController();
		ASSERT_THAT(IsNotNull(MainController));
		const URigVMGraph* Model = MainController->GetGraph();

		ASSERT_THAT(IsTrue(MainController->OpenUndoBracket(TEXT("Add two calls"))));
		ASSERT_THAT(IsNotNull(MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 500.0), TEXT("CallB"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(IsNotNull(MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 700.0), TEXT("CallC"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));

		// The count alone cannot show that the compile ran on the restored model.
		bool bCompiledAddedNodes = false;
		const FDelegateHandle ModelCheckHandle = UUAFRigVMAsset::OnCompileJobFinished().AddLambda([this, Model, &bCompiledAddedNodes](UUAFRigVMAsset* InAsset)
		{
			if (InAsset == System && (Model->FindNodeByName(TEXT("CallB")) != nullptr || Model->FindNodeByName(TEXT("CallC")) != nullptr))
			{
				bCompiledAddedNodes = true;
			}
		});
		ON_SCOPE_EXIT
		{
			UUAFRigVMAsset::OnCompileJobFinished().Remove(ModelCheckHandle);
		};

		CompileCount = 0;
		ASSERT_THAT(IsTrue(MainController->CancelUndoBracket()));
		ASSERT_THAT(IsTrue(Model->FindNodeByName(TEXT("CallB")) == nullptr && Model->FindNodeByName(TEXT("CallC")) == nullptr, TEXT("The cancel removes both added nodes")));
		ASSERT_THAT(IsTrue(Model->FindNodeByName(TEXT("Call")) != nullptr, TEXT("The cancel keeps the node from before the bracket")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One cancel compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsFalse(bCompiledAddedNodes, TEXT("The compile runs after the cancel removes both added nodes")));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// With auto compile off, the cancel must not compile.
	// The model changed inside the bracket, so the next manual compile compiles the System.
	TEST_METHOD(CancelUndoBracket_AutoRecompileOff_DoesNotCompile)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_CancelUndoBracketManual"))));
		URigVMController* MainController = GetMainController();
		ASSERT_THAT(IsNotNull(MainController));
		IRigVMClientHost* Host = GetHost();
		ASSERT_THAT(IsNotNull(Host));
		Host->SetAutoVMRecompile(false);

		ASSERT_THAT(IsTrue(MainController->OpenUndoBracket(TEXT("Add a call"))));
		ASSERT_THAT(IsNotNull(MainController->AddFunctionReferenceNode(Function, FVector2D(800.0, 500.0), TEXT("CallB"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(MainController->CancelUndoBracket()));
		ASSERT_THAT(IsTrue(MainController->GetGraph()->FindNodeByName(TEXT("CallB")) == nullptr, TEXT("The cancel removes the added node")));
		ASSERT_THAT(AreEqual(0, CompileCount, *FString::Printf(TEXT("A cancel with auto compile off does not compile (compiles: %d)"), CompileCount)));

		Host->RecompileVMIfRequired();
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("The manual compile compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// With auto compile off, a rename must not compile, and the compiled function keeps the old argument name.
	// The next manual compile writes the new name.
	TEST_METHOD(RenameExposedPin_AutoRecompileOff_DoesNotCompile)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRenameManual"))));
		UUAFTestBlueprintLibrary::MarkFunctionAsPublic(System, TEXT("Fn"));
		UUAFRigVMAssetLibrary::RecompileVM(System);
		IRigVMClientHost* Host = GetHost();
		ASSERT_THAT(IsNotNull(Host));
		Host->SetAutoVMRecompile(false);

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FunctionController->RenameExposedPin(TEXT("In"), TEXT("Speed"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(AreEqual(0, CompileCount, *FString::Printf(TEXT("A rename with auto compile off does not compile (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("In"), TEXT("Speed")), TEXT("Without a compile the compiled function keeps the argument In")));

		Host->RecompileVMIfRequired();
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("The manual compile compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(IsTrue(IsCompiledArgumentNamed(TEXT("Speed"), TEXT("In")), TEXT("The manual compile gives the compiled function the argument Speed")));
	}

	// A member rename of a user-defined struct renames the sub-pins of every pin of that struct type.
	// The function definition, its entry node and the reference node each have such a pin, and each pin is in another controller.
	// The System must compile once, after the struct change updates all of them.
	TEST_METHOD(RenameStructMember_ExposedStructPin_CompilesOnce)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinStructMemberRename"))));

		// The RigVM registry keeps the struct type after the test, so the struct package is unique and the struct is rooted.
		// The function header drops a type in the transient package, so the struct lives in a /Game package.
		// The registry admits only public types.
		UPackage* StructPackage = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Game/__UAFTest/FunctionExposedPinUndo/UDS_ExposedPinStruct")).ToString());
		UUserDefinedStruct* UserStruct = FStructureEditorUtils::CreateUserDefinedStruct(StructPackage, TEXT("UDS_ExposedPinStruct"), RF_Public | RF_Standalone);
		ASSERT_THAT(IsNotNull(UserStruct));
		UserStruct->AddToRoot();
		ASSERT_THAT(IsTrue(FStructureEditorUtils::AddVariable(UserStruct, FEdGraphPinType(UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()))));
		const FGuid MemberGuid = FStructureEditorUtils::GetVarDesc(UserStruct).Last().VarGuid;

		const TRigVMTypeIndex StructTypeIndex = FRigVMRegistry::Get().FindOrAddType(FRigVMTemplateArgumentType(UserStruct));
		ASSERT_THAT(IsTrue(StructTypeIndex != INDEX_NONE, TEXT("The RigVM registry admits the struct")));
		const FString StructCPPType = FRigVMRegistry::Get().GetType(StructTypeIndex).CPPType.ToString();
		ASSERT_THAT(IsFalse(FunctionController->AddExposedPin(TEXT("Data"), ERigVMPinDirection::Input, StructCPPType, *UserStruct->GetPathName(), FString(), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false).IsNone()));
		ASSERT_THAT(IsTrue(HasSubPinForEachStructMember(TEXT("Data"), UserStruct), TEXT("The struct pin has a sub-pin for each member")));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(FStructureEditorUtils::RenameVariable(UserStruct, MemberGuid, TEXT("Renamed"))));
		ASSERT_THAT(IsTrue(HasSubPinForEachStructMember(TEXT("Data"), UserStruct), TEXT("The struct change renames the sub-pins on the function and the reference")));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One struct change compiles the System once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// The controller can rename the pins of a new template node for display before it adds the node to the graph.
	// The add must still compile the System once.
	TEST_METHOD(AddTemplateNode_CompilesOnce)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_AddTemplateNode"))));
		URigVMController* MainController = GetMainController();
		ASSERT_THAT(IsNotNull(MainController));

		CompileCount = 0;
		ASSERT_THAT(IsNotNull(MainController->AddTemplateNode(FRigVMDispatch_GetUAFBoneTransformLabelValue().GetTemplateNotation(), FVector2D(800.0, 600.0), FString(), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(AreEqual(1, CompileCount, *FString::Printf(TEXT("One node add compiles the System once (compiles: %d)"), CompileCount)));
	}

	TEST_METHOD(SetExposedPinIndex_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinIndexTransaction"))));
		ASSERT_THAT(IsTrue(IsPinBeforeOnFunctionAndReference(TEXT("In"), TEXT("Out"))));
		const URigVMPin* OutPin = Function->FindPin(TEXT("Out"));
		ASSERT_THAT(IsNotNull(OutPin));
		ASSERT_THAT(IsTrue(FunctionController->SetExposedPinIndex(TEXT("In"), OutPin->GetPinIndex(), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(IsTrue(IsPinBeforeOnFunctionAndReference(TEXT("Out"), TEXT("In")), TEXT("The move puts In after Out on the function and the reference")));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsTrue(IsPinBeforeOnFunctionAndReference(TEXT("In"), TEXT("Out")), TEXT("Undo restores the pin order on the function and the reference")));
		ASSERT_THAT(IsTrue(CompileCount <= 1, *FString::Printf(TEXT("One undo compiles the System at most once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsTrue(IsPinBeforeOnFunctionAndReference(TEXT("Out"), TEXT("In")), TEXT("Redo restores the new pin order on the function and the reference")));
		ASSERT_THAT(IsTrue(CompileCount <= 1, *FString::Printf(TEXT("One redo compiles the System at most once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
