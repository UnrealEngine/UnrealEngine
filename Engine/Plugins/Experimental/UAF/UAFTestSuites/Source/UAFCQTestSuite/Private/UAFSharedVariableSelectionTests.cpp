// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextTest.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CQTest.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Entries/AnimNextSharedVariablesEntry.h"
#include "Entries/AnimNextVariableEntry.h"
#include "Module/AnimNextModule.h"
#include "Module/AnimNextModuleFactory.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UncookedOnlyUtils.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextSharedVariablesFactory.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests::SharedVariableSelection
{
	static UUAFRigVMAssetEditorData* GetEditorData(UUAFRigVMAsset* InAsset)
	{
		return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset);
	}

	// True when the variable is listed directly under the asset in the Variables tab
	static bool HasVariable(UUAFRigVMAsset* InOwner, FName InVariableName)
	{
		return Cast<IUAFRigVMVariableInterface>(GetEditorData(InOwner)->FindEntry(InVariableName)) != nullptr;
	}

	// True when the asset shows the shared variables lozenge for InSharedVariables
	static bool HasSharedReference(UUAFRigVMAsset* InOwner, const UUAFSharedVariables* InSharedVariables)
	{
		return Cast<UUAFSharedVariablesEntry>(GetEditorData(InOwner)->FindEntry(InSharedVariables->GetFName())) != nullptr;
	}

	static UAnimNextVariableEntry* FindVariableEntry(UUAFRigVMAsset* InOwner, FName InVariableName)
	{
		return Cast<UAnimNextVariableEntry>(GetEditorData(InOwner)->FindEntry(InVariableName));
	}

	static EUAFVariableScope GetScope(UUAFRigVMAsset* InOwner, FName InVariableName)
	{
		const IUAFRigVMVariableInterface* Variable = Cast<IUAFRigVMVariableInterface>(GetEditorData(InOwner)->FindEntry(InVariableName));
		return Variable ? Variable->GetVariableScope() : EUAFVariableScope::Local;
	}
}

TEST_CLASS(FSharedVariableSelectionTests, "Animation.UAF.Functional")
{
	TArray<UObject*> OpenedAssets;

	// The factories create standalone assets, so garbage collection alone never frees them
	TArray<UObject*> CreatedAssets;

	// Shared variables assets made by Create Shared Variables From Selection; the assets in CreatedAssets import them, so
	// they are deleted last
	TArray<UObject*> SelectionAssets;

	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	AFTER_EACH()
	{
		for (UObject* Asset : OpenedAssets)
		{
			AssetEditorSubsystem->CloseAllEditorsForAsset(Asset);
		}
		OpenedAssets.Reset();

		// The undo buffer references every asset these tests touched, which would make the deletes below fail as "in use"
		if (GEditor->Trans)
		{
			GEditor->Trans->Reset(NSLOCTEXT("UAFSharedVariableSelectionTests", "Cleanup", "Clean up shared variable selection tests"));
		}

		// Reverse creation order deletes importers before the assets they import
		for (int32 Index = CreatedAssets.Num() - 1; Index >= 0; --Index)
		{
			ObjectTools::DeleteSingleObject(CreatedAssets[Index]);
		}
		CreatedAssets.Reset();

		for (int32 Index = SelectionAssets.Num() - 1; Index >= 0; --Index)
		{
			UObject* Asset = SelectionAssets[Index];
			if (IsValid(Asset))
			{
				ObjectTools::DeleteSingleObject(Asset);
			}
			else if (Asset != nullptr)
			{
				// An undone creation leaves the asset marked as garbage; dropping the flags lets garbage collection free it
				Asset->ClearFlags(RF_Public | RF_Standalone);
			}
		}
		SelectionAssets.Reset();

		UE::UAF::Tests::FUtils::CleanupAfterTests();
	}

	UUAFSystem* CreateOpenSystem(const FString& InName)
	{
		UObject* Created = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSystemFactory>(), UUAFSystem::StaticClass(), InName);
		UUAFSystem* System = Cast<UUAFSystem>(Created);
		if (System != nullptr)
		{
			CreatedAssets.Add(System);

			// Undo only restores objects flagged transactional; set it rather than rely on the factory
			System->SetFlags(RF_Transactional);
			AssetEditorSubsystem->OpenEditorForAsset(System);
			OpenedAssets.Add(System);
		}
		return System;
	}

	UUAFSharedVariables* CreateSharedVariables(const FString& InName, const TArray<FName>& InFloatVariableNames)
	{
		UObject* Created = UAFTestsUtilities::CreateFactoryObject(NewObject<UUAFSharedVariablesFactory>(),
			UUAFSharedVariables::StaticClass(), InName);
		UUAFSharedVariables* SharedVariables = Cast<UUAFSharedVariables>(Created);
		if (SharedVariables == nullptr)
		{
			return nullptr;
		}

		// Tracked before anything can fail, so an early return still cleans it up
		CreatedAssets.Add(SharedVariables);

		SharedVariables->SetFlags(RF_Transactional);
		for (const FName VariableName : InFloatVariableNames)
		{
			if (UAFTestsUtilities::AddVariable(SharedVariables, FAnimNextParamType::GetType<float>(), VariableName.ToString(), TEXT("1.0")) == nullptr)
			{
				return nullptr;
			}
		}
		UUAFRigVMAssetLibrary::RecompileVM(SharedVariables);
		return SharedVariables;
	}

	// Stands in for S_SeqBlendSmoothAnimNode from AnimSandbox: a System with its own isMoving that imports SV_BoilerPlate
	UUAFSystem* CreateBoilerPlateSystem(const FString& InName, UUAFSharedVariables*& OutBoilerPlate)
	{
		OutBoilerPlate = CreateSharedVariables(InName + TEXT("_SV_BoilerPlate"), { FName("RefPose"), FName("SkelMeshComp") });
		UUAFSystem* System = OutBoilerPlate ? CreateOpenSystem(InName) : nullptr;
		if (System == nullptr
			|| UAFTestsUtilities::AddSharedVariables(System, OutBoilerPlate) == nullptr
			|| UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), TEXT("isMoving"), TEXT("0.0")) == nullptr)
		{
			return nullptr;
		}
		UUAFRigVMAssetLibrary::RecompileVM(System);
		return System;
	}

	// Create Shared Variables From Selection lives on the Slate outliner (FVariablesOutlinerMode::CreateSharedVariablesAssets)
	// behind a modal save dialog, with no public entry point. This replays its body for the variables the user selected:
	// in one transaction, create the asset, move each variable into it as Internal, then add the new asset as a shared
	// reference to every asset a variable came from. The dialog's chosen path becomes a fresh package here.
	UUAFSharedVariables* CreateSharedVariablesFromSelection(const TArray<UAnimNextVariableEntry*>& InSelectedVariables, const FString& InAssetName)
	{
		// A variable the test could not find fails the test here instead of crashing the editor in the loop below
		for (UAnimNextVariableEntry* Entry : InSelectedVariables)
		{
			if (Cast<IUAFRigVMVariableInterface>(Entry) == nullptr)
			{
				return nullptr;
			}
		}

		FScopedTransaction Transaction(NSLOCTEXT("UAFSharedVariableSelectionTests", "CreateSharedVariablesAsset", "Creating new Shared Variables Asset"));

		UPackage* Package = CreatePackage(nullptr);
		Package->Modify();

		UUAFSharedVariablesFactory* Factory = NewObject<UUAFSharedVariablesFactory>(GetTransientPackage());
		UUAFSharedVariables* NewSharedVariables = Cast<UUAFSharedVariables>(Factory->FactoryCreateNew(UUAFSharedVariables::StaticClass(), Package,
			*InAssetName, RF_Public | RF_Standalone | RF_Transactional, nullptr, nullptr, NAME_None));
		if (NewSharedVariables == nullptr)
		{
			return nullptr;
		}
		SelectionAssets.Add(NewSharedVariables);

		TArray<UUAFRigVMAssetEditorData*> SourceEditorDatas;
		for (UAnimNextVariableEntry* Entry : InSelectedVariables)
		{
			// Variables moved to a SharedVariables asset must be Internal scope
			Cast<IUAFRigVMVariableInterface>(Entry)->SetVariableScope(EUAFVariableScope::Internal);
			SourceEditorDatas.AddUnique(Entry->GetTypedOuter<UUAFRigVMAssetEditorData>());
			UE::UAF::UncookedOnly::FUtils::MoveVariableToAsset(Entry, NewSharedVariables);
		}

		for (UUAFRigVMAssetEditorData* SourceEditorData : SourceEditorDatas)
		{
			SourceEditorData->AddSharedVariables(NewSharedVariables);
		}

		FAssetRegistryModule::AssetCreated(NewSharedVariables);
		NewSharedVariables->MarkPackageDirty();
		return NewSharedVariables;
	}

	// QMetry Test Case:  UE-TC-21852
	TEST_METHOD(SharedVariables_CreateFromMultipleReferences_UndoRedo)
	{
		using namespace UE::UAF::Tests::SharedVariableSelection;

		const FName SharedName("SkelMeshComp");
		const FName KeptSharedName("RefPose");
		const FName LocalName("NewVariable");
		const FName KeptLocalName("NewVariable_0");

		UUAFSharedVariables* BoilerPlate = nullptr;
		UUAFSystem* System = CreateBoilerPlateSystem(TEXT("SYS_CreateFromReferences"), BoilerPlate);
		ASSERT_THAT(IsNotNull(System));

		// Step 3
		ASSERT_THAT(IsNotNull(UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), LocalName.ToString(), TEXT("0.0"))));
		ASSERT_THAT(IsNotNull(UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), KeptLocalName.ToString(), TEXT("0.0"))));
		UUAFRigVMAssetLibrary::RecompileVM(System);

		// Starting state, so the "leaves" checks after Step 4 can only pass if the variables really moved
		ASSERT_THAT(IsTrue(HasVariable(BoilerPlate, SharedName), TEXT("SkelMeshComp starts in SV_BoilerPlate")));
		ASSERT_THAT(IsTrue(HasVariable(BoilerPlate, KeptSharedName), TEXT("RefPose starts in SV_BoilerPlate")));
		ASSERT_THAT(IsTrue(HasVariable(System, LocalName), TEXT("NewVariable starts on the System")));
		ASSERT_THAT(IsTrue(HasVariable(System, KeptLocalName), TEXT("NewVariable_0 starts on the System")));
		ASSERT_THAT(IsTrue(HasVariable(System, TEXT("isMoving")), TEXT("isMoving starts on the System")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, BoilerPlate), TEXT("The System starts with the SV_BoilerPlate reference")));

		// Step 4: SkelMeshComp from SV_BoilerPlate and NewVariable from the System
		UUAFSharedVariables* SVTest = CreateSharedVariablesFromSelection({ FindVariableEntry(BoilerPlate, SharedName), FindVariableEntry(System, LocalName) },
			TEXT("SV_Test"));
		ASSERT_THAT(IsNotNull(SVTest));
		ASSERT_THAT(IsTrue(HasVariable(SVTest, SharedName) && HasVariable(SVTest, LocalName), TEXT("Both selected variables move into SV_Test")));
		ASSERT_THAT(IsFalse(HasVariable(BoilerPlate, SharedName), TEXT("SkelMeshComp leaves SV_BoilerPlate")));
		ASSERT_THAT(IsFalse(HasVariable(System, LocalName), TEXT("NewVariable leaves the System")));
		ASSERT_THAT(IsTrue(HasVariable(BoilerPlate, KeptSharedName), TEXT("The unselected shared variable stays")));
		ASSERT_THAT(IsTrue(HasVariable(System, KeptLocalName) && HasVariable(System, TEXT("isMoving")), TEXT("The unselected local variables stay")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, SVTest), TEXT("The System shows the SV_Test shared reference")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, BoilerPlate), TEXT("The SV_BoilerPlate reference stays")));
		ASSERT_THAT(IsTrue(SVTest->GetPackage()->IsDirty(), TEXT("SV_Test is created as an unsaved asset")));

		// Step 5
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsFalse(IsValid(SVTest), TEXT("Undo removes SV_Test")));
		ASSERT_THAT(IsFalse(HasSharedReference(System, SVTest), TEXT("Undo removes the SV_Test shared reference")));
		ASSERT_THAT(IsTrue(HasVariable(BoilerPlate, SharedName), TEXT("Undo puts SkelMeshComp back in SV_BoilerPlate")));
		ASSERT_THAT(IsTrue(HasVariable(System, LocalName), TEXT("Undo puts NewVariable back on the System")));

		// Step 6
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsTrue(IsValid(SVTest), TEXT("Redo restores SV_Test")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, SVTest), TEXT("Redo restores the SV_Test shared reference")));
		ASSERT_THAT(IsTrue(HasVariable(SVTest, SharedName) && HasVariable(SVTest, LocalName), TEXT("Redo moves both variables back into SV_Test")));
		ASSERT_THAT(IsFalse(HasVariable(BoilerPlate, SharedName) || HasVariable(System, LocalName)));

		UUAFRigVMAssetLibrary::RecompileVM(SVTest);
		UUAFRigVMAssetLibrary::RecompileVM(BoilerPlate);
		UUAFRigVMAssetLibrary::RecompileVM(System);
		ASSERT_THAT(AreNotEqual(EAnimNextRigVMAssetState::CompiledWithErrors, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}

	// Steps 2-3 of UE-TC-21575: a new System with three variables
	UUAFSystem* CreateSystemWithThreeVariables(const FString& InName, const TArray<FName>& InNames)
	{
		using namespace UE::UAF::Tests::SharedVariableSelection;

		UUAFSystem* System = CreateOpenSystem(InName);
		if (System == nullptr)
		{
			return nullptr;
		}
		for (const FName Name : InNames)
		{
			if (UAFTestsUtilities::AddVariable(System, FAnimNextParamType::GetType<float>(), Name.ToString(), TEXT("0.0")) == nullptr)
			{
				return nullptr;
			}
		}
		UUAFRigVMAssetLibrary::RecompileVM(System);
		return System;
	}

	// QMetry Test Case:  UE-TC-21575
	// Step 6 creates shared variables right after the step 5 undo, which crashed the editor before the UE-389713 fix.
	// Step 6 selects all three variables. The Variables tab hides the menu entry for a selection that would leave its asset
	// with no variables (CanCreateSharedVariablesAssets; UE-315099), so the UI cannot reach that step today. This test drives
	// the command body directly for it, so the create / undo / redo behavior the case expects is still checked.
	TEST_METHOD(SharedVariables_CreateFromSelection_UndoRedo)
	{
		using namespace UE::UAF::Tests::SharedVariableSelection;

		const FName FirstName("NewVariable");
		const FName SecondName("NewVariable_0");
		const FName ThirdName("NewVariable_1");
		const TArray<FName> AllNames = { FirstName, SecondName, ThirdName };

		UUAFSystem* System = CreateSystemWithThreeVariables(TEXT("SYS_CreateFromSelection"), AllNames);
		ASSERT_THAT(IsNotNull(System));
		for (const FName Name : AllNames)
		{
			ASSERT_THAT(IsTrue(GetScope(System, Name) == EUAFVariableScope::Internal, TEXT("A new variable defaults to Internal scope")));
		}

		// Step 4: the first two variables
		UUAFSharedVariables* FromTwo = CreateSharedVariablesFromSelection({ FindVariableEntry(System, FirstName), FindVariableEntry(System, SecondName) },
			TEXT("SV_FromSelection"));
		ASSERT_THAT(IsNotNull(FromTwo));
		ASSERT_THAT(IsTrue(HasVariable(FromTwo, FirstName) && HasVariable(FromTwo, SecondName), TEXT("Both selected variables move into the new asset")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, FromTwo), TEXT("The System shows the new shared reference")));
		ASSERT_THAT(IsFalse(HasVariable(System, FirstName) || HasVariable(System, SecondName), TEXT("The moved variables leave the System")));
		ASSERT_THAT(IsTrue(HasVariable(System, ThirdName), TEXT("The unselected variable stays on the System")));
		ASSERT_THAT(IsTrue(GetScope(FromTwo, FirstName) == EUAFVariableScope::Internal, TEXT("Moved variables are Internal")));

		// Step 5
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsFalse(IsValid(FromTwo), TEXT("Undo removes the new shared variables asset")));
		ASSERT_THAT(IsFalse(HasSharedReference(System, FromTwo), TEXT("Undo removes the shared reference")));
		for (const FName Name : AllNames)
		{
			ASSERT_THAT(IsTrue(HasVariable(System, Name), *FString::Printf(TEXT("Undo puts %s back on the System"), *Name.ToString())));
		}

		// Step 6: all three variables, with a new name
		UUAFSharedVariables* FromAll = CreateSharedVariablesFromSelection(
			{ FindVariableEntry(System, FirstName), FindVariableEntry(System, SecondName), FindVariableEntry(System, ThirdName) },
			TEXT("SV_FromSelection_All"));
		ASSERT_THAT(IsNotNull(FromAll));
		for (const FName Name : AllNames)
		{
			ASSERT_THAT(IsTrue(HasVariable(FromAll, Name), *FString::Printf(TEXT("%s moves into the new asset"), *Name.ToString())));
			ASSERT_THAT(IsFalse(HasVariable(System, Name), *FString::Printf(TEXT("%s leaves the System"), *Name.ToString())));
		}
		ASSERT_THAT(IsTrue(HasSharedReference(System, FromAll)));

		// Step 7
		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsFalse(IsValid(FromAll), TEXT("Undo removes the second shared variables asset")));
		ASSERT_THAT(IsFalse(HasSharedReference(System, FromAll)));
		for (const FName Name : AllNames)
		{
			ASSERT_THAT(IsTrue(HasVariable(System, Name), *FString::Printf(TEXT("Undo puts %s back on the System"), *Name.ToString())));
		}

		// Step 8
		ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
		ASSERT_THAT(IsTrue(IsValid(FromAll), TEXT("Redo restores the shared variables asset")));
		ASSERT_THAT(IsTrue(HasSharedReference(System, FromAll), TEXT("Redo restores the shared reference")));
		for (const FName Name : AllNames)
		{
			ASSERT_THAT(IsTrue(HasVariable(FromAll, Name), *FString::Printf(TEXT("Redo moves %s back into the asset"), *Name.ToString())));
			ASSERT_THAT(IsFalse(HasVariable(System, Name)));
		}

		UUAFRigVMAssetLibrary::RecompileVM(FromAll);
		UUAFRigVMAssetLibrary::RecompileVM(System);
		ASSERT_THAT(AreNotEqual(EAnimNextRigVMAssetState::CompiledWithErrors, UUAFRigVMAssetLibrary::GetCompilationState(System)));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
