// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/RetargetOps/FilterBoneOp.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Retargeter/RetargetOps/WeaponGoalsOp.h"

#include "IKRigScriptingTestUtils.h"

// These tests cover the op controller functions that let a script set the Weapon Goals op's bones and remove a single
// Pin Bone pair or Filter Bone entry, and that every op controller setter marks the retargeter that owns the op as modified.
// Each one builds its retargeter in memory, so nothing is written to disk.

namespace UE::IKRigEditor::Tests
{
	// Raised errors, registered as expected so the tests also pass where log warnings are errors.
	// The patterns also apply to the text of a failed assertion, so do not quote a raised message in one (see TestRaisedNothing).
	inline void ExpectOpControllerWarnings(FAutomationTestBase& Test)
	{
		static const TCHAR* const Warnings[] = { TEXT("GetBone: "), TEXT("SetBone: "), TEXT("RemoveBonePair: "), TEXT("RemoveBoneToFilter: "),
			TEXT("The op this controller edited is gone") };
		for (const TCHAR* Warning : Warnings)
		{
			Test.AddExpectedMessagePlain(Warning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
	}

	// A retargeter in its own in-memory package, transactional like an asset in the editor, so a test can see whether an edit dirties it.
	// Its characters are the shared test characters, with a Spine and a Leg chain on each IK Rig.
	struct FRetargeterInPackage
	{
		FTestCharacter Source;
		FTestCharacter Target;
		TStrongObjectPtr<UIKRetargeter> Retargeter;
		UIKRetargeterController* Controller = nullptr;

		FRetargeterInPackage()
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/IKRigOpControllerTest_%s"), *FGuid::NewGuid().ToString()));
			Retargeter.Reset(NewObject<UIKRetargeter>(Package, TEXT("RTG_Test"), RF_Public | RF_Transactional));
			Controller = UIKRetargeterController::GetController(Retargeter.Get());
			for (FTestCharacter* Character : { &Source, &Target })
			{
				Character->RigController->AddRetargetChain(TEXT("Spine"), TEXT("Spine"), TEXT("Head"), NAME_None);
				Character->RigController->AddRetargetChain(TEXT("Leg"), TEXT("Thigh"), TEXT("Foot"), NAME_None);
			}
			Controller->SetIKRig(ERetargetSourceOrTarget::Source, Source.IKRig.Get());
			Controller->SetIKRig(ERetargetSourceOrTarget::Target, Target.IKRig.Get());
		}

		UPackage* GetPackage() const { return Retargeter->GetPackage(); }

		// clears the dirty flag and returns the version, so a test can see what the next call changes
		int32 StartWatching() const
		{
			GetPackage()->SetDirtyFlag(false);
			return Retargeter->GetVersion();
		}
	};

	// Calls the op controller's SetSettings with what its GetSettings returns. Every op controller has the pair, each with its own settings type,
	// so they are called by reflection. Returns false if the controller does not have them.
	inline bool SetSettingsToTheirCurrentValue(UIKRetargetOpControllerBase* OpController)
	{
		UFunction* GetSettings = OpController->FindFunction(TEXT("GetSettings"));
		UFunction* SetSettings = OpController->FindFunction(TEXT("SetSettings"));
		FProperty* Returned = GetSettings ? GetSettings->GetReturnProperty() : nullptr;
		FProperty* Argument = nullptr;
		if (SetSettings)
		{
			// the first parameter
			TFieldIterator<FProperty> It(SetSettings);
			if (It && It->HasAnyPropertyFlags(CPF_Parm))
			{
				Argument = *It;
			}
		}
		if (!Returned || !Argument || !Returned->SameType(Argument))
		{
			return false;
		}

		TArray<uint8> GetParams, SetParams;
		GetParams.SetNumZeroed(GetSettings->ParmsSize);
		SetParams.SetNumZeroed(SetSettings->ParmsSize);
		GetSettings->InitializeStruct(GetParams.GetData());
		SetSettings->InitializeStruct(SetParams.GetData());
		OpController->ProcessEvent(GetSettings, GetParams.GetData());
		Argument->CopyCompleteValue(Argument->ContainerPtrToValuePtr<void>(SetParams.GetData()), Returned->ContainerPtrToValuePtr<void>(GetParams.GetData()));
		OpController->ProcessEvent(SetSettings, SetParams.GetData());
		GetSettings->DestroyStruct(GetParams.GetData());
		SetSettings->DestroyStruct(SetParams.GetData());
		return true;
	}

	// the controller of the op added at OpIndex, cast to the op's controller type
	template<typename ControllerType>
	ControllerType* GetOpControllerAs(UIKRetargeterController* Controller, const int32 OpIndex)
	{
		return OpIndex == INDEX_NONE ? nullptr : Cast<ControllerType>(Controller->GetOpController(OpIndex));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetWeaponGoalsBonesTest, "Animation.IKRig.Scripting.OpControllers.WeaponGoalsBonesCanBeSet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetWeaponGoalsBonesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectOpControllerWarnings(*this);

	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const int32 RunIKRigIndex = Controller->AddRetargetOp(FIKRetargetRunIKRigOp::StaticStruct());
	const int32 WeaponIndex = Controller->AddRetargetOp(FIKRetargetWeaponGoalOp::StaticStruct(), Controller->GetOpName(RunIKRigIndex));
	UIKRetargetWeaponGoalsOpController* Weapon = GetOpControllerAs<UIKRetargetWeaponGoalsOpController>(Controller, WeaponIndex);
	if (!TestNotNull(TEXT("Weapon Goals op controller"), Weapon))
	{
		return false;
	}

	// every bone reads back what the settings hold, starting with the defaults
	TestEqual(TEXT("Default right hand bone"), Weapon->GetBone(ERetargetWeaponBone::RightHand), FName(TEXT("hand_r")));
	TestEqual(TEXT("Default hand gun bone"), Weapon->GetBone(ERetargetWeaponBone::HandGun), FName(TEXT("ik_hand_gun")));

	FString Raised;
	for (int32 Index = 0; Index < static_cast<int32>(ERetargetWeaponBone::Count); ++Index)
	{
		const ERetargetWeaponBone WeaponBone = static_cast<ERetargetWeaponBone>(Index);
		const FName NewBone(*FString::Printf(TEXT("custom_bone_%d"), Index));
		Raised = CaptureScriptErrors([&]() { Weapon->SetBone(WeaponBone, NewBone); });
		TestRaisedNothing(*this, *FString::Printf(TEXT("SetBone takes weapon bone %d"), Index), Raised);
		TestEqual(*FString::Printf(TEXT("GetBone reads back weapon bone %d"), Index), Weapon->GetBone(WeaponBone), NewBone);
	}

	// the bones land in the op's own settings, in the field each one names
	const FIKRetargetWeaponGoalsOpSettings Settings = Weapon->GetSettings();
	TestEqual(TEXT("Left weapon bone field"), Settings.LeftWeaponBone.BoneName, FName(TEXT("custom_bone_0")));
	TestEqual(TEXT("Right hand bone field"), Settings.RightHandBone.BoneName, FName(TEXT("custom_bone_5")));
	TestEqual(TEXT("Hand gun bone field"), Settings.IKHandGun.BoneName, FName(TEXT("custom_bone_8")));

	// Count is not a bone
	FName Read = TEXT("Unchanged");
	Raised = CaptureScriptErrors([&]() { Read = Weapon->GetBone(ERetargetWeaponBone::Count); });
	TestTrue(TEXT("GetBone raises for Count"), Raised.Contains(TEXT("GetBone: Not a weapon bone")));
	TestEqual(TEXT("GetBone returns None for Count"), Read, FName(NAME_None));
	Raised = CaptureScriptErrors([&]() { Weapon->SetBone(ERetargetWeaponBone::Count, TEXT("anything")); });
	TestTrue(TEXT("SetBone raises for Count"), Raised.Contains(TEXT("SetBone: Not a weapon bone")));
	TestEqual(TEXT("SetBone for Count changes no bone"), Weapon->GetSettings().IKHandGun.BoneName, FName(TEXT("custom_bone_8")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetPinBoneRemoveTest, "Animation.IKRig.Scripting.OpControllers.PinBonePairCanBeRemoved", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetPinBoneRemoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectOpControllerWarnings(*this);

	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	UIKRetargetPinBoneController* PinBone = GetOpControllerAs<UIKRetargetPinBoneController>(Controller, Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct()));
	if (!TestNotNull(TEXT("Pin Bone op controller"), PinBone))
	{
		return false;
	}

	PinBone->SetBonePair(TEXT("hand_r"), TEXT("ik_hand_r"));
	PinBone->SetBonePair(TEXT("hand_l"), TEXT("ik_hand_l"));
	PinBone->SetBonePair(TEXT("root"), TEXT("ik_foot_root"));

	// removing one pair keeps the others and their order
	FString Raised = CaptureScriptErrors([&]() { PinBone->RemoveBonePair(TEXT("ik_hand_l")); });
	TestRaisedNothing(*this, TEXT("RemoveBonePair takes a bone that a pair copies to"), Raised);
	const TArray<FPinBoneData>& Pairs = PinBone->GetSettings().BonesToPin;
	if (TestEqual(TEXT("Two pairs are left"), Pairs.Num(), 2))
	{
		TestEqual(TEXT("First pair kept"), Pairs[0].BoneToCopyTo.BoneName, FName(TEXT("ik_hand_r")));
		TestEqual(TEXT("Third pair kept, now second"), Pairs[1].BoneToCopyTo.BoneName, FName(TEXT("ik_foot_root")));
	}
	TestFalse(TEXT("The removed pair is gone from GetAllBonePairs"), PinBone->GetAllBonePairs().Contains(TEXT("ik_hand_l")));

	// a bone that only appears as a source is not a pair's key, so nothing is removed
	Raised = CaptureScriptErrors([&]() { PinBone->RemoveBonePair(TEXT("hand_r")); });
	TestTrue(TEXT("RemoveBonePair raises for a bone no pair copies to"), Raised.Contains(TEXT("RemoveBonePair: No bone pair copies to bone")));
	TestEqual(TEXT("Nothing removed for an unknown bone"), PinBone->GetSettings().BonesToPin.Num(), 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetFilterBoneRemoveTest, "Animation.IKRig.Scripting.OpControllers.FilterBoneCanBeRemoved", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetFilterBoneRemoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectOpControllerWarnings(*this);

	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	UIKRetargetFilterBoneController* FilterBone = GetOpControllerAs<UIKRetargetFilterBoneController>(Controller, Controller->AddRetargetOp(FIKRetargetFilterBoneOp::StaticStruct()));
	if (!TestNotNull(TEXT("Filter Bone op controller"), FilterBone))
	{
		return false;
	}

	FilterBone->AddBoneToFilter(TEXT("spine_01"));
	FilterBone->AddBoneToFilter(TEXT("spine_02"));
	FilterBone->AddBoneToFilter(TEXT("head"));

	FString Raised = CaptureScriptErrors([&]() { FilterBone->RemoveBoneToFilter(TEXT("spine_02")); });
	TestRaisedNothing(*this, TEXT("RemoveBoneToFilter takes a filtered bone"), Raised);
	TestEqual(TEXT("The other bones are kept in order"), FilterBone->GetAllBonesToFilter(), TArray<FName>{ TEXT("spine_01"), TEXT("head") });

	Raised = CaptureScriptErrors([&]() { FilterBone->RemoveBoneToFilter(TEXT("spine_02")); });
	TestTrue(TEXT("RemoveBoneToFilter raises for a bone that is not filtered"), Raised.Contains(TEXT("RemoveBoneToFilter: Bone is not being filtered")));
	TestEqual(TEXT("Nothing removed for a bone that is not filtered"), FilterBone->GetAllBonesToFilter().Num(), 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetOpSettersModifyTheRetargeterTest, "Animation.IKRig.Scripting.OpControllers.SettersMarkTheRetargeterModified", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetOpSettersModifyTheRetargeterTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectOpControllerWarnings(*this);

	FRetargeterInPackage Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	// one op of every IK Rig op type the add op menu offers: the top-level ones first, then the ones that need a parent
	TArray<FIKRetargetOpTypeInfo> OpTypes = Controller->GetRetargetOpTypes();
	OpTypes.RemoveAll([](const FIKRetargetOpTypeInfo& Info) { return !Info.OpType.StartsWith(TEXT("/Script/IKRig.")); });
	OpTypes.StableSort([](const FIKRetargetOpTypeInfo& A, const FIKRetargetOpTypeInfo& B) { return A.ParentOpType.IsEmpty() && !B.ParentOpType.IsEmpty(); });
	for (const FIKRetargetOpTypeInfo& OpType : OpTypes)
	{
		const UScriptStruct* OpStruct = FindObject<UScriptStruct>(nullptr, *OpType.OpType);
		const UScriptStruct* ParentStruct = OpType.ParentOpType.IsEmpty() ? nullptr : FindObject<UScriptStruct>(nullptr, *OpType.ParentOpType);
		FName ParentName = NAME_None;
		for (int32 OpIndex = 0; ParentStruct && OpIndex < Controller->GetNumRetargetOps(); ++OpIndex)
		{
			if (Controller->GetOpTypeByName(Controller->GetOpName(OpIndex)) == ParentStruct->GetPathName())
			{
				ParentName = Controller->GetOpName(OpIndex);
				break;
			}
		}
		if (OpStruct)
		{
			CaptureScriptErrors([&]() { Controller->AddRetargetOp(OpStruct, ParentName); });
		}
	}
	TestTrue(TEXT("The stack has an op of most IK Rig op types"), Controller->GetNumRetargetOps() >= 15);

	// every op controller handed out by the retargeter controller knows its retargeter, and SetSettings marks it as modified and changes its version
	int32 NumCalled = 0;
	for (int32 OpIndex = 0; OpIndex < Controller->GetNumRetargetOps(); ++OpIndex)
	{
		UIKRetargetOpControllerBase* OpController = Controller->GetOpController(OpIndex);
		const FString OpName = Controller->GetOpName(OpIndex).ToString();
		if (!TestNotNull(*FString::Printf(TEXT("The %s op has a controller"), *OpName), OpController))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("The %s controller knows its retargeter"), *OpName), OpController->OwningRetargeter.Get() == Fixture.Retargeter.Get());

		const int32 VersionBefore = Fixture.StartWatching();
		if (TestTrue(*FString::Printf(TEXT("The %s controller has GetSettings and SetSettings"), *OpName), SetSettingsToTheirCurrentValue(OpController)))
		{
			++NumCalled;
			TestTrue(*FString::Printf(TEXT("SetSettings on %s marks the retargeter as modified"), *OpName), Fixture.GetPackage()->IsDirty());
			TestNotEqual(*FString::Printf(TEXT("SetSettings on %s changes the retargeter's version"), *OpName), Fixture.Retargeter->GetVersion(), VersionBefore);
		}
	}
	TestEqual(TEXT("SetSettings was called on every op"), NumCalled, Controller->GetNumRetargetOps());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargetOpEditsModifyTheRetargeterTest, "Animation.IKRig.Scripting.OpControllers.EditsMarkTheRetargeterModifiedAndRefusalsDoNot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargetOpEditsModifyTheRetargeterTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectOpControllerWarnings(*this);

	FRetargeterInPackage Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const int32 RunIKRigIndex = Controller->AddRetargetOp(FIKRetargetRunIKRigOp::StaticStruct());
	const int32 WeaponIndex = Controller->AddRetargetOp(FIKRetargetWeaponGoalOp::StaticStruct(), Controller->GetOpName(RunIKRigIndex));
	UIKRetargetWeaponGoalsOpController* Weapon = GetOpControllerAs<UIKRetargetWeaponGoalsOpController>(Controller, WeaponIndex);
	UIKRetargetPinBoneController* PinBone = GetOpControllerAs<UIKRetargetPinBoneController>(Controller, Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct()));
	UIKRetargetFilterBoneController* FilterBone = GetOpControllerAs<UIKRetargetFilterBoneController>(Controller, Controller->AddRetargetOp(FIKRetargetFilterBoneOp::StaticStruct()));
	if (!TestNotNull(TEXT("Weapon Goals op controller"), Weapon) || !TestNotNull(TEXT("Pin Bone op controller"), PinBone) || !TestNotNull(TEXT("Filter Bone op controller"), FilterBone))
	{
		return false;
	}

	// each kind of edit marks the retargeter as modified and changes its version
	const auto ExpectModified = [this, &Fixture](const TCHAR* What, TFunction<void()>&& Edit)
	{
		const int32 VersionBefore = Fixture.StartWatching();
		const FString Raised = CaptureScriptErrors(MoveTemp(Edit));
		TestRaisedNothing(*this, *FString::Printf(TEXT("%s raises nothing"), What), Raised);
		TestTrue(*FString::Printf(TEXT("%s marks the retargeter as modified"), What), Fixture.GetPackage()->IsDirty());
		TestNotEqual(*FString::Printf(TEXT("%s changes the retargeter's version"), What), Fixture.Retargeter->GetVersion(), VersionBefore);
	};
	ExpectModified(TEXT("Setting a weapon bone"), [&]() { Weapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("custom_gun")); });
	ExpectModified(TEXT("Setting a bone pair"), [&]() { PinBone->SetBonePair(TEXT("Head"), TEXT("Spine")); });
	ExpectModified(TEXT("Removing a bone pair"), [&]() { PinBone->RemoveBonePair(TEXT("Spine")); });
	ExpectModified(TEXT("Adding a bone to filter"), [&]() { FilterBone->AddBoneToFilter(TEXT("Spine")); });
	ExpectModified(TEXT("Removing a filtered bone"), [&]() { FilterBone->RemoveBoneToFilter(TEXT("Spine")); });
	ExpectModified(TEXT("Clearing the filtered bones"), [&]() { FilterBone->ClearBonesToFilter(); });

	// a call that changes nothing leaves the retargeter alone
	const auto ExpectUntouched = [this, &Fixture](const TCHAR* What, TFunction<void()>&& Edit)
	{
		const int32 VersionBefore = Fixture.StartWatching();
		CaptureScriptErrors(MoveTemp(Edit));
		TestFalse(*FString::Printf(TEXT("%s does not mark the retargeter as modified"), What), Fixture.GetPackage()->IsDirty());
		TestEqual(*FString::Printf(TEXT("%s leaves the retargeter's version alone"), What), Fixture.Retargeter->GetVersion(), VersionBefore);
	};
	FilterBone->AddBoneToFilter(TEXT("Head"));
	ExpectUntouched(TEXT("Adding a bone that is already filtered"), [&]() { FilterBone->AddBoneToFilter(TEXT("Head")); });
	ExpectUntouched(TEXT("Removing a bone that is not filtered"), [&]() { FilterBone->RemoveBoneToFilter(TEXT("NoSuchBone")); });
	ExpectUntouched(TEXT("Removing a bone pair that does not exist"), [&]() { PinBone->RemoveBonePair(TEXT("NoSuchBone")); });
	ExpectUntouched(TEXT("Setting the Count weapon bone"), [&]() { Weapon->SetBone(ERetargetWeaponBone::Count, TEXT("anything")); });
	ExpectUntouched(TEXT("Reading settings"), [&]() { Weapon->GetBone(ERetargetWeaponBone::HandGun); PinBone->GetAllBonePairs(); FilterBone->GetAllBonesToFilter(); });

	// a list with two pairs for the same target bone (the editor allows it): removing that bone removes one pair, not both
	{
		FIKRetargetPinBoneOp* PinBoneOp = nullptr;
		for (int32 OpIndex = 0; OpIndex < Controller->GetNumRetargetOps() && !PinBoneOp; ++OpIndex)
		{
			FIKRetargetOpBase* Op = Controller->GetRetargetOpByIndex(OpIndex);
			PinBoneOp = Op && Op->GetType() == FIKRetargetPinBoneOp::StaticStruct() ? static_cast<FIKRetargetPinBoneOp*>(Op) : nullptr;
		}
		if (TestNotNull(TEXT("The Pin Bone op"), PinBoneOp))
		{
			for (const TCHAR* Source : { TEXT("Head"), TEXT("Spine") })
			{
				FPinBoneData Pair;
				Pair.BoneToCopyFrom.BoneName = Source;
				Pair.BoneToCopyTo.BoneName = TEXT("Foot");
				PinBoneOp->Settings.BonesToPin.Add(Pair);
			}
			const int32 NumBefore = PinBoneOp->Settings.BonesToPin.Num();
			const FString Raised = CaptureScriptErrors([&]() { PinBone->RemoveBonePair(TEXT("Foot")); });
			TestRaisedNothing(*this, TEXT("Removing a duplicated target raises nothing"), Raised);
			TestEqual(TEXT("Removing a duplicated target removes one pair"), PinBoneOp->Settings.BonesToPin.Num(), NumBefore - 1);
			TestTrue(TEXT("The other pair for that target is kept"), PinBoneOp->Settings.BonesToPin.ContainsByPredicate([](const FPinBoneData& Pair) { return Pair.BoneToCopyTo.BoneName == TEXT("Foot"); }));
		}
	}

	// a copy of an op's settings gets its own controller when asked, and the asset's controller keeps editing the asset
	{
		const int32 WeaponOpIndex = Controller->GetIndexOfOpByName(Controller->GetOpName(WeaponIndex));
		UIKRetargetWeaponGoalsOpController* AssetWeapon = GetOpControllerAs<UIKRetargetWeaponGoalsOpController>(Controller, WeaponOpIndex);
		FIKRetargetOpSettingsBase* AssetSettings = AssetWeapon ? AssetWeapon->OpSettingsToControl : nullptr;
		{
			FInstancedStruct OpCopy = Fixture.Retargeter->GetRetargetOps()[WeaponOpIndex];
			FIKRetargetOpBase* CopiedOp = OpCopy.GetMutablePtr<FIKRetargetOpBase>();
			UIKRetargetOpControllerBase* CopyController = CopiedOp ? CopiedOp->GetSettings()->GetController(GetTransientPackage()) : nullptr;
			TestNotNull(TEXT("A copy of the op's settings gives a controller"), CopyController);
			TestTrue(TEXT("A copy of the op's settings gets its own controller, not the asset's"), CopyController && CopyController != AssetWeapon);
			TestTrue(TEXT("Asking a copy for its controller leaves the asset's controller on the asset's settings"),
				AssetWeapon && AssetWeapon->OpSettingsToControl == AssetSettings);
		}
		// the copy is gone, and the asset's controller still works
		const FString Raised = CaptureScriptErrors([&]() { AssetWeapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("after_copy")); });
		TestRaisedNothing(*this, TEXT("The asset's controller still edits after a copy of its settings is destroyed"), Raised);
		TestEqual(TEXT("The asset's controller wrote the asset's settings"), GetOpControllerAs<UIKRetargetWeaponGoalsOpController>(Controller, WeaponOpIndex)->GetBone(ERetargetWeaponBone::HandGun), FName(TEXT("after_copy")));
		AssetWeapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("custom_gun")); // back to the value the undo check below expects
	}

	// removing an op destroys its settings, so a controller kept for it refuses instead of reading freed memory, and changes nothing
	const int32 FilterBoneIndex = Controller->GetIndexOfOpByName(Controller->GetOpName(Controller->GetNumRetargetOps() - 1));
	Controller->RemoveRetargetOp(FilterBoneIndex);
	{
		const int32 VersionBefore = Fixture.StartWatching();
		TArray<FName> Filtered = { TEXT("Unchanged") };
		const FString Raised = CaptureScriptErrors([&]() { Filtered = FilterBone->GetAllBonesToFilter(); FilterBone->AddBoneToFilter(TEXT("Spine")); });
		TestTrue(TEXT("A controller kept for a removed op raises"), Raised.Contains(TEXT("controller edited is gone")));
		TestTrue(TEXT("A controller kept for a removed op reads nothing"), Filtered.IsEmpty());
		TestFalse(TEXT("A controller kept for a removed op does not mark the retargeter as modified"), Fixture.GetPackage()->IsDirty());
		TestEqual(TEXT("A controller kept for a removed op leaves the retargeter's version alone"), Fixture.Retargeter->GetVersion(), VersionBefore);
	}

	// an edit made inside a caller's transaction is recorded in it, so undo puts the setting back
	if (GEditor && GEditor->Trans)
	{
		{
			FScopedTransaction Transaction(NSLOCTEXT("IKRigOpControllerTests", "SetWeaponBone", "Set Weapon Bone"));
			Weapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("undo_me"));
		}
		TestEqual(TEXT("The edit is applied inside the transaction"), Weapon->GetBone(ERetargetWeaponBone::HandGun), FName(TEXT("undo_me")));
		const int32 VersionBeforeUndo = Fixture.Retargeter->GetVersion();
		GEditor->UndoTransaction();

		// the version is not restored by the undo, it moves forward, so a processor never mistakes the restored settings for ones it has seen
		TestTrue(TEXT("Undo moves the retargeter's version forward"), Fixture.Retargeter->GetVersion() > VersionBeforeUndo);

		// undo restores the op stack into new memory: the controller kept from before refuses rather than reading the old settings
		FName ReadThroughOldController = TEXT("Unchanged");
		FString Raised = CaptureScriptErrors([&]() { ReadThroughOldController = Weapon->GetBone(ERetargetWeaponBone::HandGun); });
		TestTrue(TEXT("A controller kept past an undo raises when read"), Raised.Contains(TEXT("controller edited is gone")) && Raised.Contains(TEXT("GetOpController")));
		TestEqual(TEXT("A controller kept past an undo reads nothing"), ReadThroughOldController, FName(NAME_None));
		Raised = CaptureScriptErrors([&]() { Weapon->SetBone(ERetargetWeaponBone::HandGun, TEXT("through_old_controller")); });
		TestTrue(TEXT("A controller kept past an undo raises when written"), Raised.Contains(TEXT("controller edited is gone")));

		// so get the op's controller again
		UIKRetargetWeaponGoalsOpController* WeaponAfterUndo = GetOpControllerAs<UIKRetargetWeaponGoalsOpController>(Controller, WeaponIndex);
		if (TestNotNull(TEXT("Weapon Goals op controller after undo"), WeaponAfterUndo))
		{
			TestEqual(TEXT("Undo puts the weapon bone back"), WeaponAfterUndo->GetBone(ERetargetWeaponBone::HandGun), FName(TEXT("custom_gun")));
			TestTrue(TEXT("The write through the old controller changed nothing"), WeaponAfterUndo->GetBone(ERetargetWeaponBone::HandGun) != FName(TEXT("through_old_controller")));
		}
	}
	else
	{
		AddInfo(TEXT("No editor transaction buffer, so undo is not checked."));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
