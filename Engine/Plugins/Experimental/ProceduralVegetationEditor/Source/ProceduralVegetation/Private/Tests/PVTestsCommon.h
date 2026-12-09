// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

#include "Facades/PVBoneFacade.h"

#include "Misc/AutomationTest.h"

#include "Tests/PCGTestsCommon.h"
#include "Tests/PVMockTree.h"

PROCEDURALVEGETATION_API DECLARE_LOG_CATEGORY_EXTERN(LogPVTest, Log, All);

#define PV_IMPLEMENT_SIMPLE_AUTOMATION_TEST_PRIVATE(TClass, PrettyName, TFlags) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(TClass, PrettyName, TFlags) \
	bool TClass::RunTest(const FString& Parameters)

#define PV_SIMPLE_AUTOMATION_TEST(CategoryName, TestName) \
	PV_IMPLEMENT_SIMPLE_AUTOMATION_TEST_PRIVATE(UE_JOIN(UE_JOIN(FPVAutomationTest_,CategoryName),TestName), "PVE." UE_STRINGIZE(CategoryName) "." UE_STRINGIZE(TestName), PCGTestsCommon::TestFlags)

namespace PVTestsCommon
{
	/** The reduction strengths bone tests run at. */
	inline const TArray<float> ReductionStrengths = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};

	/**
	 * Checks what FReferenceSkeleton::Add requires of a bone set: indices dense from zero, parents before their
	 * children, one root at index 0, and no shared names.
	 * @param InTest The test to report failures through.
	 * @param InBones The bone set to check.
	 * @param InWhat Prefix naming the case under test.
	 */
	inline void CheckHierarchyIsDenseAndParentFirst(
		FAutomationTestBase& InTest,
		const TConstArrayView<PV::Facades::FBoneNode> InBones,
		const FString& InWhat = FString()
	)
	{
		TSet<FName> BoneNames;
		BoneNames.Reserve(InBones.Num());

		int32 NumRoots = 0;
		for (int32 BoneIndex = 0; BoneIndex < InBones.Num(); ++BoneIndex)
		{
			const PV::Facades::FBoneNode& Bone = InBones[BoneIndex];
			const FString What = FString::Printf(TEXT("%s bone %d"), *InWhat, BoneIndex);

			InTest.TestEqual(What + TEXT(" is indexed by its array position"), Bone.BoneIndex, BoneIndex);
			InTest.TestTrue(What + TEXT(" is preceded by its parent"), Bone.ParentBoneIndex < BoneIndex);

			bool bNameAlreadySeen = false;
			BoneNames.Add(Bone.BoneName, &bNameAlreadySeen);
			InTest.TestFalse(What + TEXT(" carries a name no other bone carries"), bNameAlreadySeen);

			if (Bone.ParentBoneIndex == INDEX_NONE)
			{
				++NumRoots;
				InTest.TestEqual(What + TEXT(" is the only bone allowed to be parentless"), BoneIndex, 0);
				continue;
			}

			InTest.TestTrue(What + TEXT(" parent addresses a bone of the set"), InBones.IsValidIndex(Bone.ParentBoneIndex));
		}

		InTest.TestEqual(InWhat + TEXT(" leaves exactly one root"), NumRoots, 1);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
