// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindMeshBoneDataCompiler.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include <limits>
#include "HAL/IConsoleManager.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace UE::DynamicWind::StructuralTests
{
namespace
{
	FDynamicWindMeshBoneData MakeSection()
	{
		FDynamicWindMeshBoneData Bone;
		Bone.bUsedAuthoredRadius = 1;
		Bone.CrossSectionRadius = 0.02f;
		Bone.LengthInMeters = 1.0f;
		Bone.LongestPathArcLength = 2.0f;
		Bone.SubtreeMass = 2.0f;
		Bone.SubtreeCenterOfMassOffset = FVector3f(0.0f, 0.0f, 100.0f);
		return Bone;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindMultipleTrunkModalPathsTest,
	"DynamicWind.Structural.MultipleTrunkModalPaths", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDynamicWindMultipleTrunkModalPathsTest::RunTest(const FString& Parameters)
{
	TArray<FDynamicWindMeshBoneData> Bones;
	Bones.SetNum(6);
	for (int32 BoneIndex = 1; BoneIndex < Bones.Num(); ++BoneIndex)
	{
		Bones[BoneIndex] = MakeSection();
		Bones[BoneIndex].LongestPathArcLength = 0.1f;
	}
	Bones[1].LongestPathArcLength = 8.0f;
	Bones[3].LongestPathArcLength = 3.0f;
	Bones[5].LongestPathArcLength = 2.0f;
	Bones[5].SubtreeCenterOfMassOffset.Z = 200.0f;

	FDynamicWindBakeSkeletonSnapshot Snapshot;
	Snapshot.TrunkFlags = {1, 1, 1, 1, 1, 0};
	Snapshot.ParentIndices = {INDEX_NONE, 0, 1, 0, 3, 2};
	Snapshot.BindPosePositions = {
		FVector3f(0.0f, 0.0f, 0.0f),
		FVector3f(0.0f, 0.0f, 100.0f),
		FVector3f(0.0f, 0.0f, 200.0f),
		FVector3f(0.0f, 0.0f, 100.0f),
		FVector3f(0.0f, 0.0f, 200.0f),
		FVector3f(0.0f, 0.0f, 300.0f)};
	DynamicWindBuildBakedModalInputs(Bones, Snapshot);

	TestEqual(TEXT("Long stem bones share their component modal length"), Bones[1].ModalFrequencyHz, Bones[2].ModalFrequencyHz);
	TestEqual(TEXT("Short stem bones share their component modal length"), Bones[3].ModalFrequencyHz, Bones[4].ModalFrequencyHz);
	TestTrue(TEXT("Short stem uses its three-meter modal path"), FMath::IsNearlyEqual(
		Bones[3].ModalFrequencyHz / Bones[1].ModalFrequencyHz, FMath::Sqrt(8.0f / 3.0f), 1.0e-4f));
	TestTrue(TEXT("Non-trunk branch uses its own two-meter modal path"), FMath::IsNearlyEqual(
		Bones[5].ModalFrequencyHz / Bones[1].ModalFrequencyHz, FMath::Sqrt(8.0f / 2.0f), 1.0e-4f));
	TestEqual(TEXT("Modal grouping does not overwrite long stem authored path"), Bones[1].LongestPathArcLength, 8.0f);
	TestEqual(TEXT("Modal grouping does not overwrite short stem helper path"), Bones[4].LongestPathArcLength, 0.1f);
	TestEqual(TEXT("Long stem modal length is exported input"), Bones[1].ModalLengthM, 8.0f);
	TestEqual(TEXT("Short stem modal length is exported input"), Bones[3].ModalLengthM, 3.0f);
	TestEqual(TEXT("Branch modal length is exported input"), Bones[5].ModalLengthM, 2.0f);
	TestEqual(TEXT("Parent-pivot inertia includes the incoming one-meter segment"), Bones[1].StructuralJointInertiaKgM2, 8.0f);

	TArray<FDynamicWindMeshBoneData> InvalidBones = Bones;
	InvalidBones[1].SubtreeMass = std::numeric_limits<float>::infinity();
	DynamicWindBuildBakedModalInputs(InvalidBones, Snapshot);
	TestEqual(TEXT("Invalid parent-pivot inertia is sanitized"), InvalidBones[1].StructuralJointInertiaKgM2, 0.0f);

	Bones[1].ModalLengthM = 8.0f;
	TArray<uint8> SerializedData;
	{
		FMemoryWriter Writer(SerializedData);
		Writer << Bones[1];
	}
	FDynamicWindMeshBoneData RoundTripped;
	{
		FMemoryReader Reader(SerializedData);
		Reader << RoundTripped;
	}
	TestEqual(TEXT("Modal length survives mesh-bone serialization"), RoundTripped.ModalLengthM, 8.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicWindFrequencyComplianceNormalizationTest,
	"DynamicWind.Structural.FrequencyComplianceNormalization", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDynamicWindFrequencyComplianceNormalizationTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Compensation = IConsoleManager::Get().FindConsoleVariable(TEXT("DynamicWind.LengthAmplitudeCompensation"));
	IConsoleVariable* BranchReference = IConsoleManager::Get().FindConsoleVariable(TEXT("DynamicWind.Branch.LengthReference"));
	IConsoleVariable* BranchFrequencyMin = IConsoleManager::Get().FindConsoleVariable(TEXT("DynamicWind.Branch.LengthFrequencyMin"));
	IConsoleVariable* BranchFrequencyMax = IConsoleManager::Get().FindConsoleVariable(TEXT("DynamicWind.Branch.LengthFrequencyMax"));
	if (!TestNotNull(TEXT("Length amplitude compensation exists"), Compensation)
		|| !TestNotNull(TEXT("Branch length reference exists"), BranchReference)
		|| !TestNotNull(TEXT("Branch frequency minimum exists"), BranchFrequencyMin)
		|| !TestNotNull(TEXT("Branch frequency maximum exists"), BranchFrequencyMax))
	{
		return false;
	}

	const float SavedCompensation = Compensation->GetFloat();
	const float SavedBranchReference = BranchReference->GetFloat();
	const float SavedBranchFrequencyMin = BranchFrequencyMin->GetFloat();
	const float SavedBranchFrequencyMax = BranchFrequencyMax->GetFloat();
	const EConsoleVariableFlags CompensationPriority = static_cast<EConsoleVariableFlags>(Compensation->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags ReferencePriority = static_cast<EConsoleVariableFlags>(BranchReference->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags FrequencyMinPriority = static_cast<EConsoleVariableFlags>(BranchFrequencyMin->GetFlags() & ECVF_SetByMask);
	const EConsoleVariableFlags FrequencyMaxPriority = static_cast<EConsoleVariableFlags>(BranchFrequencyMax->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT
	{
		Compensation->Set(SavedCompensation, CompensationPriority);
		BranchReference->Set(SavedBranchReference, ReferencePriority);
		BranchFrequencyMin->Set(SavedBranchFrequencyMin, FrequencyMinPriority);
		BranchFrequencyMax->Set(SavedBranchFrequencyMax, FrequencyMaxPriority);
	};

	BranchReference->Set(1.0f, ReferencePriority);
	BranchFrequencyMin->Set(0.01f, FrequencyMinPriority);
	BranchFrequencyMax->Set(100.0f, FrequencyMaxPriority);

	FDynamicWindBonePhysicsParameters Base;
	Base.Frequency = 2.0f;
	Base.LengthFrequencyVariation = 1.0f;
	Base.AmplitudeCompensationScale = 0.7f;
	FDynamicWindBonePhysicsParameters Tip = Base;
	FDynamicWindBonePhysicsParameters Short = Base;
	Short.Frequency = 4.0f;

	Compensation->Set(0.0f, CompensationPriority);
	const FDynamicWindResolvedBonePhysics Uncompensated = DynamicWindResolveBonePhysics(
		Short, Base, Tip, 0.5f, false);
	TestTrue(TEXT("Length ramp changes frequency"), Uncompensated.FrequencyHz > Short.Frequency);
	TestEqual(TEXT("No automatic compensation leaves authored scale"), Uncompensated.CurvatureGain, 0.7f);

	Compensation->Set(1.0f, CompensationPriority);
	const FDynamicWindResolvedBonePhysics Compensated = DynamicWindResolveBonePhysics(
		Short, Base, Tip, 0.5f, false);
	const float FrequencyMultiplier = Compensated.FrequencyHz / Short.Frequency;
	TestTrue(TEXT("Full compensation restores multiplier-squared compliance"), FMath::IsNearlyEqual(
		Compensated.CurvatureGain, 0.7f * FrequencyMultiplier * FrequencyMultiplier));
	return true;
}
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
