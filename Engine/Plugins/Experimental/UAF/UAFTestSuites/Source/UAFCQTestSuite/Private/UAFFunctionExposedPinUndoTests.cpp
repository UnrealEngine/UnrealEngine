// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "Editor.h"
#include "Factories/Factory.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "ObjectTools.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/Nodes/RigVMFunctionReferenceNode.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"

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

	// The UAF editor data does not request a recompile for a pin rename, so the rename and its undo and redo can compile zero times.
	TEST_METHOD(RenameExposedPin_WithReference_TransactionUndoRedo)
	{
		ASSERT_THAT(IsTrue(BuildFunctionWithReference(TEXT("SYS_ExposedPinRenameTransaction"))));
		ASSERT_THAT(IsTrue(FunctionController->RenameExposedPin(TEXT("In"), TEXT("Speed"), /*bSetupUndoRedo=*/true, /*bPrintPythonCommand=*/false)));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed"))));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In"))));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("In")), TEXT("Undo restores the old name on the function and the reference")));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("Speed")), TEXT("Undo removes the new name from the function and the reference")));
		ASSERT_THAT(IsTrue(CompileCount <= 1, *FString::Printf(TEXT("One undo compiles the System at most once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));

		CompileCount = 0;
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(AreEqual(FString(TEXT("float")), GetConsistentPinType(TEXT("Speed")), TEXT("Redo restores the new name on the function and the reference")));
		ASSERT_THAT(IsTrue(IsPinAbsent(TEXT("In")), TEXT("Redo removes the old name from the function and the reference")));
		ASSERT_THAT(IsTrue(CompileCount <= 1, *FString::Printf(TEXT("One redo compiles the System at most once (compiles: %d)"), CompileCount)));
		ASSERT_THAT(AreEqual(EAnimNextRigVMAssetState::CompiledWithSuccess, UUAFRigVMAssetLibrary::GetCompilationState(System)));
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
