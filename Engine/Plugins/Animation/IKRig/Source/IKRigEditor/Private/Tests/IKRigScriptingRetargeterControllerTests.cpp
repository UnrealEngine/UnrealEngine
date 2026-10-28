// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/IsSorted.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/PropertyBag.h"

#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/RetargetOps/CurveRemapOp.h"
#include "Retargeter/RetargetOps/FKChainsOp.h"
#include "Retargeter/RetargetOps/IKChainsOp.h"
#include "Retargeter/RetargetOps/ScaleGoalsOp.h"
#include "Retargeter/RetargetOps/PelvisMotionOp.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "Retargeter/RetargetOps/RetargetCurvesOp.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "RigEditor/IKRigController.h"

#include "IKRigScriptingTestUtils.h"

// These tests cover the IK Retargeter controller functions that let a script read and edit what the editor already could: the op types and the
// op hierarchy, chain maps, the contents of retarget poses, override sets and their property overrides, values and bindings, and variables.
// Each one builds its assets in memory, so nothing is written to disk.

namespace UE::IKRigEditor::Tests
{
	// Raised errors and the warnings logged next to them, registered as expected so the tests also pass where log warnings are errors.
	// The patterns also apply to the text of a failed assertion, so do not quote a raised message in one (see TestRaisedNothing).
	inline void ExpectRetargeterControllerWarnings(FAutomationTestBase& Test)
	{
		static const TCHAR* const Warnings[] =
		{
			TEXT("GetOpTypeByName: "), TEXT("GetChildOpsByName: "), TEXT("GetChainMap: "), TEXT("GetRetargetPoseBoneRotationOffsets: "),
			TEXT("GetRetargetPoseRootOffset: "), TEXT("SetOverrideSetActiveByDefault: "), TEXT("GetOverrideSetActiveByDefault: "),
			TEXT("GetOverridablePropertyPaths: "), TEXT("GetOpsWithOverrides: "), TEXT("GetPropertyOverridePaths: "), TEXT("AddPropertyOverrideToOp: "),
			TEXT("RemovePropertyOverrideFromOp: "), TEXT("RemoveAllPropertyOverridesFromSet: "), TEXT("HasPropertyOverride: "),
			TEXT("GetPropertyOverrideValue: "), TEXT("SetPropertyOverrideValue: "), TEXT("BindPropertyOverrideToCurve: "),
			TEXT("BindPropertyOverrideToVariable: "), TEXT("ClearPropertyOverrideBinding: "), TEXT("GetCurveBoundToPropertyOverride: "),
			TEXT("GetVariableBoundToPropertyOverride: "), TEXT("DeleteVariable: "), TEXT("RenameVariable: "), TEXT("GetVariableValueType: "),
			TEXT("GetVariableValueTypeObject: "), TEXT("SetVariableValueType: "), TEXT("GetVariableDefaultValue: "), TEXT("SetVariableDefaultValue: "),
		};
		for (const TCHAR* Warning : Warnings)
		{
			Test.AddExpectedMessagePlain(Warning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
	}

	// A retargeter between two test characters that both have a Spine chain and a Leg chain, with the default op stack
	// (Pelvis Motion, FK Chains, Run IK Rig, Root Motion, Curve Remap).
	struct FRetargeterWithChains : FTestRetargeter
	{
		FRetargeterWithChains()
		{
			for (FTestCharacter* Character : { &Source, &Target })
			{
				if (Character->RigController)
				{
					Character->RigController->AddRetargetChain(TEXT("Spine"), TEXT("Spine"), TEXT("Head"), NAME_None);
					Character->RigController->AddRetargetChain(TEXT("Leg"), TEXT("Thigh"), TEXT("Foot"), NAME_None);
				}
			}

			if (Controller)
			{
				Controller->AddDefaultOps();
			}
		}

		// the name of the first op of the given type in the stack, or None
		FName FindOpOfType(const UScriptStruct* OpType) const
		{
			for (int32 OpIndex = 0; OpIndex < Controller->GetNumRetargetOps(); ++OpIndex)
			{
				const FName OpName = Controller->GetOpName(OpIndex);
				if (Controller->GetOpTypeByName(OpName) == OpType->GetPathName())
				{
					return OpName;
				}
			}
			return NAME_None;
		}
	};

	inline const FIKRetargetOpTypeInfo* FindOpTypeInfo(const TArray<FIKRetargetOpTypeInfo>& OpTypes, const UScriptStruct* OpType)
	{
		return OpTypes.FindByPredicate([OpType](const FIKRetargetOpTypeInfo& Info) { return Info.OpType == OpType->GetPathName(); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerOpTypesTest, "Animation.IKRig.Scripting.Retargeter.OpTypesAreListed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerOpTypesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	// the list says what the editor's add op menu says about each type
	const TArray<FIKRetargetOpTypeInfo> OpTypes = Controller->GetRetargetOpTypes();
	TestTrue(TEXT("The list is sorted by type"), Algo::IsSortedBy(OpTypes, [](const FIKRetargetOpTypeInfo& Info) { return Info.OpType; }));
	TestNull(TEXT("The op base struct is not listed"), FindOpTypeInfo(OpTypes, FIKRetargetOpBase::StaticStruct()));
	TestNull(TEXT("The abstract curves op is not listed"), FindOpTypeInfo(OpTypes, FIKRetargetCurvesOpBase::StaticStruct()));
	TestNull(TEXT("The deprecated IK chains op is not listed"), FindOpTypeInfo(OpTypes, FIKRetargetIKChainsOp::StaticStruct()));

	const FIKRetargetOpTypeInfo* PinBone = FindOpTypeInfo(OpTypes, FIKRetargetPinBoneOp::StaticStruct());
	const FIKRetargetOpTypeInfo* RunIKRig = FindOpTypeInfo(OpTypes, FIKRetargetRunIKRigOp::StaticStruct());
	const FIKRetargetOpTypeInfo* ScaleGoals = FindOpTypeInfo(OpTypes, FIKRetargetScaleGoalsOp::StaticStruct());
	const FIKRetargetOpTypeInfo* CurveRemap = FindOpTypeInfo(OpTypes, FIKRetargetCurveRemapOp::StaticStruct());
	if (!TestNotNull(TEXT("Pin Bone is listed"), PinBone) || !TestNotNull(TEXT("Run IK Rig is listed"), RunIKRig)
		|| !TestNotNull(TEXT("Scale Goals is listed"), ScaleGoals) || !TestNotNull(TEXT("Curve Remap is listed"), CurveRemap))
	{
		return false;
	}
	TestTrue(TEXT("Pin Bone goes at the top level"), PinBone->ParentOpType.IsEmpty());
	TestFalse(TEXT("Pin Bone is not a singleton"), PinBone->bIsSingleton);
	TestFalse(TEXT("Pin Bone has a default name"), PinBone->DefaultName.IsNone());
	TestEqual(TEXT("Scale Goals must be parented to Run IK Rig"), ScaleGoals->ParentOpType, RunIKRig->OpType);
	TestTrue(TEXT("Run IK Rig can have child ops"), RunIKRig->bCanHaveChildOps);
	TestFalse(TEXT("Pin Bone cannot have child ops"), PinBone->bCanHaveChildOps);
	TestTrue(TEXT("Curve Remap is a singleton"), CurveRemap->bIsSingleton);

	// every listed IK Rig op type can be added with the type string it is listed with: the top-level ones first, then the ones that need a parent
	TArray<const FIKRetargetOpTypeInfo*> IKRigOpTypes;
	for (const FIKRetargetOpTypeInfo& OpType : OpTypes)
	{
		// ops from other plugins may need assets this test does not have
		if (OpType.OpType.StartsWith(TEXT("/Script/IKRig.")))
		{
			IKRigOpTypes.Add(&OpType);
		}
	}
	for (const bool bWithParent : { false, true })
	{
		for (const FIKRetargetOpTypeInfo* OpType : IKRigOpTypes)
		{
			if (OpType->ParentOpType.IsEmpty() == bWithParent)
			{
				continue;
			}
			FString Raised = CaptureScriptErrors([&]() { Controller->AddRetargetOp(OpType->OpType); });
			TestRaisedNothing(*this, *FString::Printf(TEXT("AddRetargetOp takes the listed type %s"), *OpType->OpType), Raised);
			TestTrue(*FString::Printf(TEXT("The stack has an op of the listed type %s"), *OpType->OpType), Fixture.Retargeter->GetRetargetOps().ContainsByPredicate(
				[OpType](const FInstancedStruct& Op) { return Op.GetScriptStruct()->GetPathName() == OpType->OpType; }));
		}
	}

	// each op in the stack reads back its type, and its children read back as the ops parented to it
	FName RunIKRigOpName = NAME_None;
	FName PinBoneOpName = NAME_None;
	for (int32 OpIndex = 0; OpIndex < Controller->GetNumRetargetOps(); ++OpIndex)
	{
		const FName OpName = Controller->GetOpName(OpIndex);
		const FString OpType = Fixture.Retargeter->GetRetargetOps()[OpIndex].GetScriptStruct()->GetPathName();
		TestEqual(*FString::Printf(TEXT("%s reads back its type"), *OpName.ToString()), Controller->GetOpTypeByName(OpName), OpType);
		RunIKRigOpName = OpType == RunIKRig->OpType ? OpName : RunIKRigOpName;
		PinBoneOpName = OpType == PinBone->OpType ? OpName : PinBoneOpName;
	}

	TArray<FName> ChildOps;
	FString Raised = CaptureScriptErrors([&]() { ChildOps = Controller->GetChildOpsByName(RunIKRigOpName); });
	TestRaisedNothing(*this, TEXT("Listing the children of an op raises nothing"), Raised);
	TestTrue(TEXT("Run IK Rig has children"), ChildOps.Num() > 0);
	for (const FName& ChildOp : ChildOps)
	{
		TestEqual(*FString::Printf(TEXT("%s is parented to Run IK Rig"), *ChildOp.ToString()), Controller->GetParentOpByName(ChildOp), RunIKRigOpName);
	}
	TestTrue(TEXT("Pin Bone has no children"), Controller->GetChildOpsByName(PinBoneOpName).IsEmpty());

	// an op that does not exist raises a script error and returns nothing
	FString Type = TEXT("not empty");
	Raised = CaptureScriptErrors([&]() { Type = Controller->GetOpTypeByName(TEXT("NoSuchOp")); });
	TestTrue(TEXT("GetOpTypeByName returns nothing for an unknown op"), Type.IsEmpty());
	TestTrue(TEXT("GetOpTypeByName raises for an unknown op"), Raised.Contains(TEXT("GetOpTypeByName")) && Raised.Contains(TEXT("does not exist")));

	ChildOps = { TEXT("not empty") };
	Raised = CaptureScriptErrors([&]() { ChildOps = Controller->GetChildOpsByName(TEXT("NoSuchOp")); });
	TestTrue(TEXT("GetChildOpsByName returns nothing for an unknown op"), ChildOps.IsEmpty());
	TestTrue(TEXT("GetChildOpsByName raises for an unknown op"), Raised.Contains(TEXT("GetChildOpsByName")) && Raised.Contains(TEXT("does not exist")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerChainMapTest, "Animation.IKRig.Scripting.Retargeter.ChainMapsAreListed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerChainMapTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FRetargeterWithChains Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const FName FKChainsOp = Fixture.FindOpOfType(FIKRetargetFKChainsOp::StaticStruct());
	const FName PelvisOp = Fixture.FindOpOfType(FIKRetargetPelvisMotionOp::StaticStruct());
	if (!TestFalse(TEXT("The stack has an FK Chains op"), FKChainsOp.IsNone()) || !TestFalse(TEXT("The stack has a Pelvis Motion op"), PelvisOp.IsNone()))
	{
		return false;
	}

	const TArray<FName> OpsWithChainMaps = Controller->GetOpsWithChainMaps();
	TestTrue(TEXT("FK Chains has a chain map"), OpsWithChainMaps.Contains(FKChainsOp));
	TestFalse(TEXT("Pelvis Motion has no chain map"), OpsWithChainMaps.Contains(PelvisOp));

	// map the spine only: the leg is listed as unmapped
	Controller->AutoMapChains(EAutoMapChainType::Clear, true, FKChainsOp);
	Controller->SetSourceChain(TEXT("Spine"), TEXT("Spine"), FKChainsOp);

	TMap<FName, FName> ChainMap;
	FString Raised = CaptureScriptErrors([&]() { ChainMap = Controller->GetChainMap(FKChainsOp); });
	TestRaisedNothing(*this, TEXT("Reading the chain map of an op that has one raises nothing"), Raised);
	TestEqual(TEXT("The chain map has both target chains"), ChainMap.Num(), 2);
	TestEqual(TEXT("The spine is mapped to the source spine"), ChainMap.FindRef(TEXT("Spine")), FName(TEXT("Spine")));
	TestTrue(TEXT("The leg is listed"), ChainMap.Contains(TEXT("Leg")));
	TestTrue(TEXT("The leg is not mapped"), ChainMap.FindRef(TEXT("Leg")).IsNone());
	for (const TPair<FName, FName>& Pair : ChainMap)
	{
		TestEqual(*FString::Printf(TEXT("The map agrees with GetSourceChain for %s"), *Pair.Key.ToString()), Controller->GetSourceChain(Pair.Key, FKChainsOp), Pair.Value);
	}
	TArray<FName> TargetChains;
	ChainMap.GenerateKeyArray(TargetChains);
	TestTrue(TEXT("The chains are listed from root to tip"), TargetChains == TArray<FName>({ TEXT("Spine"), TEXT("Leg") }));

	// with no op named, the first op that has a chain map is read
	TestEqual(TEXT("No op name reads the first op with a chain map"), Controller->GetChainMap().Num(), Controller->GetChainMap(OpsWithChainMaps[0]).Num());

	// an op that does not exist, or has no chain map, raises a script error and returns nothing
	for (const FName BadOp : { FName(TEXT("NoSuchOp")), PelvisOp })
	{
		ChainMap = { { TEXT("Not"), TEXT("Empty") } };
		Raised = CaptureScriptErrors([&]() { ChainMap = Controller->GetChainMap(BadOp); });
		TestTrue(*FString::Printf(TEXT("GetChainMap returns nothing for %s"), *BadOp.ToString()), ChainMap.IsEmpty());
		TestTrue(*FString::Printf(TEXT("GetChainMap raises for %s"), *BadOp.ToString()), Raised.Contains(TEXT("GetChainMap")));
	}

	FTestRetargeter EmptyStack;
	Raised = CaptureScriptErrors([&]() { ChainMap = EmptyStack.Controller->GetChainMap(); });
	TestTrue(TEXT("GetChainMap returns nothing when no op has a chain map"), ChainMap.IsEmpty());
	TestTrue(TEXT("GetChainMap raises when no op has a chain map"), Raised.Contains(TEXT("GetChainMap")) && Raised.Contains(TEXT("No op")));
	TestTrue(TEXT("An empty stack has no ops with chain maps"), EmptyStack.Controller->GetOpsWithChainMaps().IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerPoseContentsTest, "Animation.IKRig.Scripting.Retargeter.RetargetPoseContentsAreReadable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerPoseContentsTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FTestRetargeter Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	// author a pose, then make a different pose current, so that the reads below cannot be reading the current pose
	const FQuat SpineOffset(FVector::XAxisVector, UE_DOUBLE_HALF_PI);
	const FVector RootOffset(0.0, 0.0, 12.5);
	const FName Pose = Controller->CreateRetargetPose(TEXT("Authored"), ERetargetSourceOrTarget::Target);
	Controller->SetCurrentRetargetPose(Pose, ERetargetSourceOrTarget::Target);
	Controller->SetRotationOffsetForRetargetPoseBone(TEXT("Spine"), SpineOffset, ERetargetSourceOrTarget::Target);
	Controller->SetRootOffsetInRetargetPose(RootOffset, ERetargetSourceOrTarget::Target);
	Controller->SetCurrentRetargetPose(UIKRetargeter::GetDefaultPoseName(), ERetargetSourceOrTarget::Target);

	TMap<FName, FQuat> Offsets;
	FString Raised = CaptureScriptErrors([&]() { Offsets = Controller->GetRetargetPoseBoneRotationOffsets(Pose, ERetargetSourceOrTarget::Target); });
	TestRaisedNothing(*this, TEXT("Reading a pose that exists raises nothing"), Raised);
	TestTrue(TEXT("The spine has an offset in the authored pose"), Offsets.Contains(TEXT("Spine")));
	TestTrue(TEXT("The spine offset reads back"), Offsets.FindRef(TEXT("Spine")).Equals(SpineOffset, UE_KINDA_SMALL_NUMBER));
	TestTrue(TEXT("The root offset reads back"), Controller->GetRetargetPoseRootOffset(Pose, ERetargetSourceOrTarget::Target).Equals(RootOffset));

	const TMap<FName, FQuat> DefaultOffsets = Controller->GetRetargetPoseBoneRotationOffsets(UIKRetargeter::GetDefaultPoseName(), ERetargetSourceOrTarget::Target);
	const FQuat* DefaultSpineOffset = DefaultOffsets.Find(TEXT("Spine"));
	TestTrue(TEXT("The default pose has no spine rotation"), !DefaultSpineOffset || DefaultSpineOffset->Equals(FQuat::Identity));
	TestTrue(TEXT("The default pose has no root offset"), Controller->GetRetargetPoseRootOffset(UIKRetargeter::GetDefaultPoseName(), ERetargetSourceOrTarget::Target).IsZero());
	TestFalse(TEXT("The source side does not have the target pose"), Controller->GetRetargetPoses(ERetargetSourceOrTarget::Source).Contains(Pose));

	// a pose that does not exist, on that side, raises a script error and returns nothing
	Offsets = { { TEXT("Not"), FQuat::Identity } };
	Raised = CaptureScriptErrors([&]() { Offsets = Controller->GetRetargetPoseBoneRotationOffsets(Pose, ERetargetSourceOrTarget::Source); });
	TestTrue(TEXT("GetRetargetPoseBoneRotationOffsets returns nothing for an unknown pose"), Offsets.IsEmpty());
	TestTrue(TEXT("GetRetargetPoseBoneRotationOffsets raises for an unknown pose"), Raised.Contains(TEXT("GetRetargetPoseBoneRotationOffsets")) && Raised.Contains(TEXT("does not exist")));

	FVector Offset = FVector::OneVector;
	Raised = CaptureScriptErrors([&]() { Offset = Controller->GetRetargetPoseRootOffset(TEXT("NoSuchPose"), ERetargetSourceOrTarget::Target); });
	TestTrue(TEXT("GetRetargetPoseRootOffset returns zero for an unknown pose"), Offset.IsZero());
	TestTrue(TEXT("GetRetargetPoseRootOffset raises for an unknown pose"), Raised.Contains(TEXT("GetRetargetPoseRootOffset")) && Raised.Contains(TEXT("does not exist")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerOverrideSetsTest, "Animation.IKRig.Scripting.Retargeter.OverrideSetsAreListed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerOverrideSetsTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FRetargeterWithChains Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	TestTrue(TEXT("A new retargeter has no override sets"), Controller->GetOverrideSetNames().IsEmpty());
	const FName Base = Controller->AddNewRetargetOverrideSet(TEXT("Base"));
	const FName Child = Controller->AddNewRetargetOverrideSet(TEXT("Child"));
	Controller->SetParentOverrideSet(Child, Base);

	const TArray<FName> SetNames = Controller->GetOverrideSetNames();
	TestEqual(TEXT("Both sets are listed"), SetNames.Num(), 2);
	TestTrue(TEXT("The base set is listed"), SetNames.Contains(Base));
	TestTrue(TEXT("The child set is listed"), SetNames.Contains(Child));

	// active by default
	TestFalse(TEXT("A new set is not active by default"), Controller->GetOverrideSetActiveByDefault(Child));
	FString Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("Setting active by default succeeds"), Controller->SetOverrideSetActiveByDefault(Child, true)); });
	TestRaisedNothing(*this, TEXT("Setting active by default on a set that exists raises nothing"), Raised);
	TestTrue(TEXT("The child set is now active by default"), Controller->GetOverrideSetActiveByDefault(Child));
	TestFalse(TEXT("The base set is not"), Controller->GetOverrideSetActiveByDefault(Base));

	// a set that does not exist raises a script error and changes nothing
	bool bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->SetOverrideSetActiveByDefault(TEXT("NoSuchSet"), true); });
	TestFalse(TEXT("SetOverrideSetActiveByDefault returns false for an unknown set"), bResult);
	TestTrue(TEXT("SetOverrideSetActiveByDefault raises for an unknown set"), Raised.Contains(TEXT("SetOverrideSetActiveByDefault")) && Raised.Contains(TEXT("does not exist")));
	TestEqual(TEXT("No set was added"), Controller->GetOverrideSetNames().Num(), 2);

	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->GetOverrideSetActiveByDefault(TEXT("NoSuchSet")); });
	TestFalse(TEXT("GetOverrideSetActiveByDefault returns false for an unknown set"), bResult);
	TestTrue(TEXT("GetOverrideSetActiveByDefault raises for an unknown set"), Raised.Contains(TEXT("GetOverrideSetActiveByDefault")) && Raised.Contains(TEXT("does not exist")));

	TArray<FName> OpNames = { TEXT("not empty") };
	Raised = CaptureScriptErrors([&]() { OpNames = Controller->GetOpsWithOverrides(TEXT("NoSuchSet")); });
	TestTrue(TEXT("GetOpsWithOverrides returns nothing for an unknown set"), OpNames.IsEmpty());
	TestTrue(TEXT("GetOpsWithOverrides raises for an unknown set"), Raised.Contains(TEXT("GetOpsWithOverrides")));

	TArray<FString> Paths = { TEXT("not empty") };
	Raised = CaptureScriptErrors([&]() { Paths = Controller->GetPropertyOverridePaths(TEXT("NoSuchSet"), TEXT("AnyOp")); });
	TestTrue(TEXT("GetPropertyOverridePaths returns nothing for an unknown set"), Paths.IsEmpty());
	TestTrue(TEXT("GetPropertyOverridePaths raises for an unknown set"), Raised.Contains(TEXT("GetPropertyOverridePaths")));

	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->HasPropertyOverride(TEXT("NoSuchSet"), TEXT("AnyOp"), TEXT("bEnabled")); });
	TestFalse(TEXT("HasPropertyOverride returns false for an unknown set"), bResult);
	TestTrue(TEXT("HasPropertyOverride raises for an unknown set"), Raised.Contains(TEXT("HasPropertyOverride")));

	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->RemoveAllPropertyOverridesFromSet(TEXT("NoSuchSet")); });
	TestFalse(TEXT("RemoveAllPropertyOverridesFromSet returns false for an unknown set"), bResult);
	TestTrue(TEXT("RemoveAllPropertyOverridesFromSet raises for an unknown set"), Raised.Contains(TEXT("RemoveAllPropertyOverridesFromSet")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerPropertyOverridesTest, "Animation.IKRig.Scripting.Retargeter.PropertyOverridesCanBeEdited", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerPropertyOverridesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FRetargeterWithChains Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const FName PelvisOp = Fixture.FindOpOfType(FIKRetargetPelvisMotionOp::StaticStruct());
	const FName Set = Controller->AddNewRetargetOverrideSet(TEXT("Overrides"));
	const FIKRetargetPelvisMotionOpSettings* PelvisSettings = Controller->GetRetargetOpByName(PelvisOp)
		? static_cast<const FIKRetargetPelvisMotionOpSettings*>(Controller->GetRetargetOpByName(PelvisOp)->GetSettings()) : nullptr;
	if (!TestNotNull(TEXT("The stack has a Pelvis Motion op"), PelvisSettings))
	{
		return false;
	}

	// the paths that can be overridden are the ones the editor offers
	const TArray<FString> Overridable = Controller->GetOverridablePropertyPaths(PelvisOp);
	TestTrue(TEXT("Translation Alpha can be overridden"), Overridable.Contains(TEXT("TranslationAlpha")));
	TestTrue(TEXT("Enabled can be overridden"), Overridable.Contains(TEXT("bEnabled")));
	TestFalse(TEXT("Debug settings cannot be overridden"), Overridable.Contains(TEXT("DebugDrawSize")));

	// add an override: it takes the op's value, and the lists show it
	FString Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The override was added"), Controller->AddPropertyOverrideToOp(Set, PelvisOp, TEXT("TranslationAlpha"))); });
	TestRaisedNothing(*this, TEXT("Adding an overridable property raises nothing"), Raised);
	TestTrue(TEXT("The set has the override"), Controller->HasPropertyOverride(Set, PelvisOp, TEXT("TranslationAlpha")));
	TestTrue(TEXT("The set lists the op"), Controller->GetOpsWithOverrides(Set) == TArray<FName>({ PelvisOp }));
	TestTrue(TEXT("The set lists the path"), Controller->GetPropertyOverridePaths(Set, PelvisOp) == TArray<FString>({ TEXT("TranslationAlpha") }));
	TestEqual(TEXT("The override starts at the op's value"), FCString::Atod(*Controller->GetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationAlpha"))), PelvisSettings->TranslationAlpha);

	// set the value from text: the override changes and the op's own setting does not
	const double OpValue = PelvisSettings->TranslationAlpha;
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The value was set"), Controller->SetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationAlpha"), TEXT("0.25"))); });
	TestRaisedNothing(*this, TEXT("Setting a valid value raises nothing"), Raised);
	TestEqual(TEXT("The override reads back the new value"), FCString::Atod(*Controller->GetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationAlpha"))), 0.25);
	TestEqual(TEXT("The op's own setting is unchanged"), PelvisSettings->TranslationAlpha, OpValue);

	TestTrue(TEXT("A vector override was added"), Controller->AddPropertyOverrideToOp(Set, PelvisOp, TEXT("TranslationOffsetGlobal")));
	TestTrue(TEXT("A vector value was set"), Controller->SetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationOffsetGlobal"), TEXT("(X=1.0,Y=2.0,Z=3.0)")));
	FVector ReadBack = FVector::ZeroVector;
	ReadBack.InitFromString(Controller->GetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationOffsetGlobal")));
	TestTrue(TEXT("The vector value reads back"), ReadBack.Equals(FVector(1.0, 2.0, 3.0)));

	// text that is not a value of the property's type is refused and changes nothing
	// "-", "." and "f" are what the engine's number import alone would read as 0, and "1-2" as 1
	for (const TCHAR* BadValue : { TEXT("abc"), TEXT("0.5 and more"), TEXT(""), TEXT("(X=1.0,Y="), TEXT("-"), TEXT("."), TEXT("f"), TEXT("1-2") })
	{
		bool bResult = true;
		Raised = CaptureScriptErrors([&]() { bResult = Controller->SetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationAlpha"), BadValue); });
		TestFalse(*FString::Printf(TEXT("SetPropertyOverrideValue refuses the text <%s>"), BadValue), bResult);
		TestTrue(*FString::Printf(TEXT("SetPropertyOverrideValue raises for the text <%s>"), BadValue), Raised.Contains(TEXT("SetPropertyOverrideValue")) && Raised.Contains(TEXT("is not a value of")));
		TestEqual(*FString::Printf(TEXT("The value is unchanged after the text <%s>"), BadValue), FCString::Atod(*Controller->GetPropertyOverrideValue(Set, PelvisOp, TEXT("TranslationAlpha"))), 0.25);
	}

	// a property that cannot be overridden, an op or a set that does not exist, are refused and add nothing
	struct FBadAdd { FName Set; FName Op; const TCHAR* Path; const TCHAR* Expected; };
	for (const FBadAdd& BadAdd : {
		FBadAdd{ Set, PelvisOp, TEXT("NoSuchProperty"), TEXT("that can be overridden") },
		FBadAdd{ Set, PelvisOp, TEXT("DebugDrawSize"), TEXT("that can be overridden") },
		FBadAdd{ Set, TEXT("NoSuchOp"), TEXT("bEnabled"), TEXT("Op does not exist") },
		FBadAdd{ TEXT("NoSuchSet"), PelvisOp, TEXT("bEnabled"), TEXT("Override set does not exist") } })
	{
		bool bResult = true;
		Raised = CaptureScriptErrors([&]() { bResult = Controller->AddPropertyOverrideToOp(BadAdd.Set, BadAdd.Op, BadAdd.Path); });
		const FString What = FString::Printf(TEXT("%s on %s in %s"), BadAdd.Path, *BadAdd.Op.ToString(), *BadAdd.Set.ToString());
		TestFalse(*FString::Printf(TEXT("AddPropertyOverrideToOp refuses %s"), *What), bResult);
		TestTrue(*FString::Printf(TEXT("AddPropertyOverrideToOp raises for %s"), *What), Raised.Contains(TEXT("AddPropertyOverrideToOp")) && Raised.Contains(BadAdd.Expected));
	}
	TestEqual(TEXT("The refused adds left the set as it was"), Controller->GetPropertyOverridePaths(Set, PelvisOp).Num(), 2);
	TestEqual(TEXT("The refused adds added no op entry"), Controller->GetOpsWithOverrides(Set).Num(), 1);

	// reading or setting an override that does not exist raises
	FString Value = TEXT("not empty");
	Raised = CaptureScriptErrors([&]() { Value = Controller->GetPropertyOverrideValue(Set, PelvisOp, TEXT("RotationAlpha")); });
	TestTrue(TEXT("GetPropertyOverrideValue returns nothing for a missing override"), Value.IsEmpty());
	TestTrue(TEXT("GetPropertyOverrideValue raises for a missing override"), Raised.Contains(TEXT("GetPropertyOverrideValue")) && Raised.Contains(TEXT("has no override")));
	Raised = CaptureScriptErrors([&]() { Controller->SetPropertyOverrideValue(TEXT("NoSuchSet"), PelvisOp, TEXT("TranslationAlpha"), TEXT("0.5")); });
	TestTrue(TEXT("SetPropertyOverrideValue raises for an unknown set"), Raised.Contains(TEXT("SetPropertyOverrideValue")) && Raised.Contains(TEXT("does not exist")));

	// remove: the op entry goes with its last override, and removing it again raises
	TestTrue(TEXT("The vector override was removed"), Controller->RemovePropertyOverrideFromOp(Set, PelvisOp, TEXT("TranslationOffsetGlobal")));
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The alpha override was removed"), Controller->RemovePropertyOverrideFromOp(Set, PelvisOp, TEXT("TranslationAlpha"))); });
	TestRaisedNothing(*this, TEXT("Removing an override that exists raises nothing"), Raised);
	TestTrue(TEXT("The set has no ops with overrides left"), Controller->GetOpsWithOverrides(Set).IsEmpty());

	bool bRemoved = true;
	Raised = CaptureScriptErrors([&]() { bRemoved = Controller->RemovePropertyOverrideFromOp(Set, PelvisOp, TEXT("TranslationAlpha")); });
	TestFalse(TEXT("RemovePropertyOverrideFromOp returns false for a missing override"), bRemoved);
	TestTrue(TEXT("RemovePropertyOverrideFromOp raises for a missing override"), Raised.Contains(TEXT("RemovePropertyOverrideFromOp")) && Raised.Contains(TEXT("has no override")));

	TArray<FString> Paths = { TEXT("not empty") };
	Raised = CaptureScriptErrors([&]() { Paths = Controller->GetOverridablePropertyPaths(TEXT("NoSuchOp")); });
	TestTrue(TEXT("GetOverridablePropertyPaths returns nothing for an unknown op"), Paths.IsEmpty());
	TestTrue(TEXT("GetOverridablePropertyPaths raises for an unknown op"), Raised.Contains(TEXT("GetOverridablePropertyPaths")) && Raised.Contains(TEXT("does not exist")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerBindingsTest, "Animation.IKRig.Scripting.Retargeter.OverridesCanBeBound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerBindingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FRetargeterWithChains Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	const FName PelvisOp = Fixture.FindOpOfType(FIKRetargetPelvisMotionOp::StaticStruct());
	const FName Set = Controller->AddNewRetargetOverrideSet(TEXT("Bindings"));
	const FString Alpha = TEXT("TranslationAlpha");
	const FString Enabled = TEXT("bEnabled");
	TestTrue(TEXT("The alpha override was added"), Controller->AddPropertyOverrideToOp(Set, PelvisOp, Alpha));
	TestTrue(TEXT("The enabled override was added"), Controller->AddPropertyOverrideToOp(Set, PelvisOp, Enabled));
	TestTrue(TEXT("A new override has no curve"), Controller->GetCurveBoundToPropertyOverride(Set, PelvisOp, Alpha).IsNone());

	// curve binding
	FString Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The curve was bound"), Controller->BindPropertyOverrideToCurve(TEXT("PelvisFollow"), Set, PelvisOp, Alpha)); });
	TestRaisedNothing(*this, TEXT("Binding a curve to a number raises nothing"), Raised);
	TestEqual(TEXT("The curve reads back"), Controller->GetCurveBoundToPropertyOverride(Set, PelvisOp, Alpha), FName(TEXT("PelvisFollow")));

	bool bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->BindPropertyOverrideToCurve(TEXT("PelvisFollow"), Set, PelvisOp, Enabled); });
	TestFalse(TEXT("BindPropertyOverrideToCurve refuses a bool"), bResult);
	TestTrue(TEXT("BindPropertyOverrideToCurve raises for a bool"), Raised.Contains(TEXT("BindPropertyOverrideToCurve")) && Raised.Contains(TEXT("not a number")));
	TestTrue(TEXT("The bool has no curve"), Controller->GetCurveBoundToPropertyOverride(Set, PelvisOp, Enabled).IsNone());

	// variable binding replaces the curve binding
	const FName Variable = Controller->AddNewVariable(TEXT("Follow"));
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The variable was bound"), Controller->BindPropertyOverrideToVariable(Variable, Set, PelvisOp, Alpha)); });
	TestRaisedNothing(*this, TEXT("Binding a float variable to a double raises nothing"), Raised);
	TestEqual(TEXT("The variable reads back"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha), Variable);
	TestTrue(TEXT("The variable replaced the curve"), Controller->GetCurveBoundToPropertyOverride(Set, PelvisOp, Alpha).IsNone());

	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->BindPropertyOverrideToVariable(Variable, Set, PelvisOp, Enabled); });
	TestFalse(TEXT("BindPropertyOverrideToVariable refuses a float variable on a bool"), bResult);
	TestTrue(TEXT("BindPropertyOverrideToVariable raises for a type mismatch"), Raised.Contains(TEXT("BindPropertyOverrideToVariable")) && Raised.Contains(TEXT("cannot be bound")));

	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->BindPropertyOverrideToVariable(TEXT("NoSuchVariable"), Set, PelvisOp, Alpha); });
	TestFalse(TEXT("BindPropertyOverrideToVariable refuses an unknown variable"), bResult);
	TestTrue(TEXT("BindPropertyOverrideToVariable raises for an unknown variable"), Raised.Contains(TEXT("BindPropertyOverrideToVariable")) && Raised.Contains(TEXT("does not exist")));
	TestEqual(TEXT("The refused binds left the binding alone"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha), Variable);

	// clear
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The binding was cleared"), Controller->ClearPropertyOverrideBinding(Set, PelvisOp, Alpha)); });
	TestRaisedNothing(*this, TEXT("Clearing a binding raises nothing"), Raised);
	TestTrue(TEXT("The variable is no longer bound"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha).IsNone());
	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->ClearPropertyOverrideBinding(Set, PelvisOp, Alpha); });
	TestFalse(TEXT("Clearing an override with no binding returns false"), bResult);
	TestRaisedNothing(*this, TEXT("Clearing an override with no binding raises nothing"), Raised);

	// an override that does not exist raises for every binding function
	const FString Missing = TEXT("RotationAlpha");
	Raised = CaptureScriptErrors([&]() { Controller->BindPropertyOverrideToCurve(TEXT("PelvisFollow"), Set, PelvisOp, Missing); });
	TestTrue(TEXT("BindPropertyOverrideToCurve raises for a missing override"), Raised.Contains(TEXT("BindPropertyOverrideToCurve")) && Raised.Contains(TEXT("has no override")));
	Raised = CaptureScriptErrors([&]() { Controller->BindPropertyOverrideToVariable(Variable, Set, PelvisOp, Missing); });
	TestTrue(TEXT("BindPropertyOverrideToVariable raises for a missing override"), Raised.Contains(TEXT("BindPropertyOverrideToVariable")) && Raised.Contains(TEXT("has no override")));
	Raised = CaptureScriptErrors([&]() { Controller->ClearPropertyOverrideBinding(Set, PelvisOp, Missing); });
	TestTrue(TEXT("ClearPropertyOverrideBinding raises for a missing override"), Raised.Contains(TEXT("ClearPropertyOverrideBinding")) && Raised.Contains(TEXT("has no override")));
	FName Bound = TEXT("NotNone");
	Raised = CaptureScriptErrors([&]() { Bound = Controller->GetCurveBoundToPropertyOverride(Set, PelvisOp, Missing); });
	TestTrue(TEXT("GetCurveBoundToPropertyOverride returns None for a missing override"), Bound.IsNone());
	TestTrue(TEXT("GetCurveBoundToPropertyOverride raises for a missing override"), Raised.Contains(TEXT("GetCurveBoundToPropertyOverride")) && Raised.Contains(TEXT("has no override")));
	Bound = TEXT("NotNone");
	Raised = CaptureScriptErrors([&]() { Bound = Controller->GetVariableBoundToPropertyOverride(TEXT("NoSuchSet"), PelvisOp, Alpha); });
	TestTrue(TEXT("GetVariableBoundToPropertyOverride returns None for an unknown set"), Bound.IsNone());
	TestTrue(TEXT("GetVariableBoundToPropertyOverride raises for an unknown set"), Raised.Contains(TEXT("GetVariableBoundToPropertyOverride")) && Raised.Contains(TEXT("does not exist")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRetargeterControllerVariablesTest, "Animation.IKRig.Scripting.Retargeter.VariablesCanBeEdited", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FIKRetargeterControllerVariablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectRetargeterControllerWarnings(*this);

	FRetargeterWithChains Fixture;
	UIKRetargeterController* Controller = Fixture.Controller;
	if (!TestNotNull(TEXT("Retargeter controller"), Controller))
	{
		return false;
	}

	// create and list
	TestTrue(TEXT("A new retargeter has no variables"), Controller->GetVariableNames().IsEmpty());
	const FName Speed = Controller->AddNewVariable(TEXT("Speed"));
	const FName Speed1 = Controller->AddNewVariable(TEXT("Speed"));
	TestEqual(TEXT("The first variable has the name asked for"), Speed, FName(TEXT("Speed")));
	TestTrue(TEXT("The second variable got a unique name"), Speed1 != Speed);
	TestTrue(TEXT("Both variables are listed"), Controller->GetVariableNames() == TArray<FName>({ Speed, Speed1 }));
	TestTrue(TEXT("A new variable is a float"), Controller->GetVariableValueType(Speed) == EPropertyBagPropertyType::Float);
	TestNull(TEXT("A float has no type object"), Controller->GetVariableValueTypeObject(Speed));

	// default value
	FString Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The default value was set"), Controller->SetVariableDefaultValue(Speed, TEXT("0.5"))); });
	TestRaisedNothing(*this, TEXT("Setting a valid default value raises nothing"), Raised);
	TestEqual(TEXT("The default value reads back"), FCString::Atof(*Controller->GetVariableDefaultValue(Speed)), 0.5f);
	bool bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->SetVariableDefaultValue(Speed, TEXT("fast")); });
	TestFalse(TEXT("SetVariableDefaultValue refuses text that is not a float"), bResult);
	TestTrue(TEXT("SetVariableDefaultValue raises for text that is not a float"), Raised.Contains(TEXT("SetVariableDefaultValue")) && Raised.Contains(TEXT("is not a value of")));
	TestEqual(TEXT("The refused value left the default alone"), FCString::Atof(*Controller->GetVariableDefaultValue(Speed)), 0.5f);
	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->SetVariableDefaultValue(Speed, TEXT(".")); });
	TestFalse(TEXT("SetVariableDefaultValue refuses a lone dot"), bResult);
	TestEqual(TEXT("The lone dot left the default alone"), FCString::Atof(*Controller->GetVariableDefaultValue(Speed)), 0.5f);
	TestTrue(TEXT("A negative default can be set"), Controller->SetVariableDefaultValue(Speed, TEXT("-0.5")));
	TestEqual(TEXT("The negative default reads back"), FCString::Atof(*Controller->GetVariableDefaultValue(Speed)), -0.5f);
	TestTrue(TEXT("The default can be set back"), Controller->SetVariableDefaultValue(Speed, TEXT("0.5")));

	// type: a bool takes a bool value; enum, struct and class types need their type object and the others take none
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The type was changed to bool"), Controller->SetVariableValueType(Speed, EPropertyBagPropertyType::Bool)); });
	TestRaisedNothing(*this, TEXT("Changing to a simple type raises nothing"), Raised);
	TestTrue(TEXT("The type reads back as bool"), Controller->GetVariableValueType(Speed) == EPropertyBagPropertyType::Bool);
	TestTrue(TEXT("A bool default can be set"), Controller->SetVariableDefaultValue(Speed, TEXT("True")));
	TestEqual(TEXT("The bool default reads back"), Controller->GetVariableDefaultValue(Speed), FString(TEXT("True")));

	// a string takes empty text (blank text is only refused for types that cannot be empty), and what reads back can be set again
	TestTrue(TEXT("The type was changed to string"), Controller->SetVariableValueType(Speed, EPropertyBagPropertyType::String));
	TestTrue(TEXT("A string default can be set"), Controller->SetVariableDefaultValue(Speed, TEXT("Hello")));
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("A string default can be cleared"), Controller->SetVariableDefaultValue(Speed, TEXT(""))); });
	TestRaisedNothing(*this, TEXT("Clearing a string default raises nothing"), Raised);
	TestFalse(TEXT("The cleared string no longer reads back the old text"), Controller->GetVariableDefaultValue(Speed).Contains(TEXT("Hello")));
	const FString ClearedValue = Controller->GetVariableDefaultValue(Speed);
	TestTrue(TEXT("The cleared string's value can be set again as read"), Controller->SetVariableDefaultValue(Speed, ClearedValue));

	UScriptStruct* VectorStruct = TBaseStructure<FVector>::Get();
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The type was changed to a vector"), Controller->SetVariableValueType(Speed, EPropertyBagPropertyType::Struct, VectorStruct)); });
	TestRaisedNothing(*this, TEXT("Changing to a struct type with its struct raises nothing"), Raised);
	TestTrue(TEXT("The type reads back as a struct"), Controller->GetVariableValueType(Speed) == EPropertyBagPropertyType::Struct);
	TestTrue(TEXT("The type object reads back as the vector struct"), Controller->GetVariableValueTypeObject(Speed) == VectorStruct);

	struct FBadType { EPropertyBagPropertyType Type; UObject* TypeObject; const TCHAR* What; };
	for (const FBadType& BadType : {
		FBadType{ EPropertyBagPropertyType::Struct, nullptr, TEXT("a struct type with no struct") },
		FBadType{ EPropertyBagPropertyType::Enum, VectorStruct, TEXT("an enum type with a struct") },
		FBadType{ EPropertyBagPropertyType::Float, VectorStruct, TEXT("a float type with a struct") },
		FBadType{ EPropertyBagPropertyType::None, nullptr, TEXT("no type") } })
	{
		bResult = true;
		Raised = CaptureScriptErrors([&]() { bResult = Controller->SetVariableValueType(Speed, BadType.Type, BadType.TypeObject); });
		TestFalse(*FString::Printf(TEXT("SetVariableValueType refuses %s"), BadType.What), bResult);
		TestTrue(*FString::Printf(TEXT("SetVariableValueType raises for %s"), BadType.What), Raised.Contains(TEXT("SetVariableValueType")));
		TestTrue(*FString::Printf(TEXT("The type is unchanged after %s"), BadType.What), Controller->GetVariableValueType(Speed) == EPropertyBagPropertyType::Struct);
	}

	// a type change drops a binding the new type cannot serve
	const FName PelvisOp = Fixture.FindOpOfType(FIKRetargetPelvisMotionOp::StaticStruct());
	const FName Set = Controller->AddNewRetargetOverrideSet(TEXT("Variables"));
	const FString Alpha = TEXT("TranslationAlpha");
	TestTrue(TEXT("The alpha override was added"), Controller->AddPropertyOverrideToOp(Set, PelvisOp, Alpha));
	TestTrue(TEXT("The float variable was bound"), Controller->BindPropertyOverrideToVariable(Speed1, Set, PelvisOp, Alpha));
	TestTrue(TEXT("The bound variable was changed to bool"), Controller->SetVariableValueType(Speed1, EPropertyBagPropertyType::Bool));
	TestTrue(TEXT("The bool variable is no longer bound to the double"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha).IsNone());

	// rename: bindings follow, and a refused rename changes nothing
	const FName Blend = Controller->AddNewVariable(TEXT("Blend"));
	TestTrue(TEXT("The blend variable was bound"), Controller->BindPropertyOverrideToVariable(Blend, Set, PelvisOp, Alpha));
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The variable was renamed"), Controller->RenameVariable(Blend, TEXT("Mix"))); });
	TestRaisedNothing(*this, TEXT("A valid rename raises nothing"), Raised);
	TestTrue(TEXT("The new name is listed"), Controller->GetVariableNames().Contains(FName(TEXT("Mix"))));
	TestFalse(TEXT("The old name is not listed"), Controller->GetVariableNames().Contains(Blend));
	TestEqual(TEXT("The binding follows the rename"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha), FName(TEXT("Mix")));

	// a name with invalid characters is cleaned up the way the Variables tab always did, and the binding follows the cleaned name
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("A name with a space was accepted"), Controller->RenameVariable(TEXT("Mix"), TEXT("My Var"))); });
	TestRaisedNothing(*this, TEXT("A name with a space raises nothing"), Raised);
	TestTrue(TEXT("The cleaned name is listed"), Controller->GetVariableNames().Contains(FName(TEXT("My_Var"))));
	TestEqual(TEXT("The binding follows the cleaned name"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha), FName(TEXT("My_Var")));
	TestTrue(TEXT("The variable was renamed back"), Controller->RenameVariable(TEXT("My_Var"), TEXT("Mix")));

	struct FBadRename { FName From; FName To; const TCHAR* Expected; };
	for (const FBadRename& BadRename : {
		FBadRename{ TEXT("Mix"), Speed, TEXT("already a variable") },
		FBadRename{ TEXT("Mix"), TEXT("mix"), TEXT("only changes the case") },
		FBadRename{ TEXT("Mix"), TEXT("Speed 1"), TEXT("already a variable") }, // cleans up to Speed_1, the second Speed
		FBadRename{ TEXT("Mix"), NAME_None, TEXT("not a valid variable name") },
		FBadRename{ TEXT("NoSuchVariable"), TEXT("Other"), TEXT("does not exist") } })
	{
		bResult = true;
		Raised = CaptureScriptErrors([&]() { bResult = Controller->RenameVariable(BadRename.From, BadRename.To); });
		const FString What = FString::Printf(TEXT("%s to %s"), *BadRename.From.ToString(), *BadRename.To.ToString());
		TestFalse(*FString::Printf(TEXT("RenameVariable refuses %s"), *What), bResult);
		TestTrue(*FString::Printf(TEXT("RenameVariable raises for %s"), *What), Raised.Contains(TEXT("RenameVariable")) && Raised.Contains(BadRename.Expected));
		TestEqual(*FString::Printf(TEXT("The binding is unchanged after %s"), *What), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha), FName(TEXT("Mix")));
	}
	TestEqual(TEXT("The refused renames left the variables as they were"), Controller->GetVariableNames().Num(), 3);

	// delete: the binding goes with the variable, and deleting it again raises
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("The variable was deleted"), Controller->DeleteVariable(TEXT("Mix"))); });
	TestRaisedNothing(*this, TEXT("Deleting a variable that exists raises nothing"), Raised);
	TestTrue(TEXT("The binding went with the variable"), Controller->GetVariableBoundToPropertyOverride(Set, PelvisOp, Alpha).IsNone());
	bResult = true;
	Raised = CaptureScriptErrors([&]() { bResult = Controller->DeleteVariable(TEXT("Mix")); });
	TestFalse(TEXT("DeleteVariable returns false for an unknown variable"), bResult);
	TestTrue(TEXT("DeleteVariable raises for an unknown variable"), Raised.Contains(TEXT("DeleteVariable")) && Raised.Contains(TEXT("does not exist")));

	// the other variable functions raise for a variable that does not exist
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("GetVariableValueType returns None for an unknown variable"), Controller->GetVariableValueType(TEXT("Mix")) == EPropertyBagPropertyType::None); });
	TestTrue(TEXT("GetVariableValueType raises for an unknown variable"), Raised.Contains(TEXT("GetVariableValueType")));
	Raised = CaptureScriptErrors([&]() { TestNull(TEXT("GetVariableValueTypeObject returns null for an unknown variable"), Controller->GetVariableValueTypeObject(TEXT("Mix"))); });
	TestTrue(TEXT("GetVariableValueTypeObject raises for an unknown variable"), Raised.Contains(TEXT("GetVariableValueTypeObject")));
	Raised = CaptureScriptErrors([&]() { TestTrue(TEXT("GetVariableDefaultValue returns nothing for an unknown variable"), Controller->GetVariableDefaultValue(TEXT("Mix")).IsEmpty()); });
	TestTrue(TEXT("GetVariableDefaultValue raises for an unknown variable"), Raised.Contains(TEXT("GetVariableDefaultValue")));
	Raised = CaptureScriptErrors([&]() { TestFalse(TEXT("SetVariableDefaultValue returns false for an unknown variable"), Controller->SetVariableDefaultValue(TEXT("Mix"), TEXT("1.0"))); });
	TestTrue(TEXT("SetVariableDefaultValue raises for an unknown variable"), Raised.Contains(TEXT("SetVariableDefaultValue")) && Raised.Contains(TEXT("does not exist")));
	Raised = CaptureScriptErrors([&]() { TestFalse(TEXT("SetVariableValueType returns false for an unknown variable"), Controller->SetVariableValueType(TEXT("Mix"), EPropertyBagPropertyType::Bool)); });
	TestTrue(TEXT("SetVariableValueType raises for an unknown variable"), Raised.Contains(TEXT("SetVariableValueType")) && Raised.Contains(TEXT("does not exist")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
