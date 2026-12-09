// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Duplicating an asset copies the garbage flag of a stale hierarchy it contains (such as one under a replaced
// Control Rig instance). PostLoad on the duplicate copies it into its cache validation hierarchy, which asserted
// when CopyHierarchy refused a garbage source and left the validation hierarchy empty.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigHierarchyDuplicateGarbage, "Animation.ControlRig.Hierarchy.DuplicateGarbage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FControlRigHierarchyDuplicateGarbage::RunTest(const FString& Parameters)
{
	URigHierarchy* Source = NewObject<URigHierarchy>(GetTransientPackage());
	URigHierarchyController* Controller = Source->GetController();

	const FRigElementKey BoneKey = Controller->AddBone(TEXT("Bone"), FRigElementKey(), FTransform::Identity, true, ERigBoneType::User, false);
	FRigControlSettings Settings;
	Settings.ControlType = ERigControlType::EulerTransform;
	Controller->AddControl(
		TEXT("Control"),
		BoneKey,
		Settings,
		FRigControlValue::Make<FRigControlValue::FEulerTransform_Float>(FEulerTransform::Identity),
		FTransform::Identity,
		FTransform::Identity,
		false);

	Source->MarkAsGarbage();
	const URigHierarchy* Duplicate = DuplicateObject<URigHierarchy>(Source, GetTransientPackage());

	if (TestNotNull(TEXT("Duplicate"), Duplicate))
	{
		TestEqual(TEXT("Duplicated bone count"), Duplicate->Num(ERigElementType::Bone), 1);
		TestEqual(TEXT("Duplicated control count"), Duplicate->Num(ERigElementType::Control), 1);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
