// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "RetargetEditor/IKRetargetBatchOperation.h"
#include "RetargetEditor/IKRetargeterController.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"

#include "IKRigScriptingTestUtils.h"

// These tests cover RunBatchRetargetWithResults, which returns what happened to each asset of a batch retarget. The batches that run
// duplicate into a folder mounted only for the test (see FScopedTestMount), so nothing is written to the project.

namespace UE::IKRigEditor::Tests
{
	// Raised errors, the warnings the batch logs for the assets it leaves out, and the one animation compression logs when it compresses a
	// copy of a sequence that was made in memory (it has no import data to load), registered as expected so the tests also pass where log
	// warnings are errors. The patterns also apply to the text of a failed assertion, so do not quote a raised message in one.
	inline void ExpectBatchResultsWarnings(FAutomationTestBase& Test)
	{
		static const TCHAR* const Warnings[] = { TEXT("RunBatchRetargetWithResults: "), TEXT("Batch retarget skipped Anim Blueprint"),
			TEXT("IKRigNoSuchAsset"), TEXT("EnsureDependenciesAreLoaded: [ConditionalPostLoad Dependency]") };
		for (const TCHAR* Warning : Warnings)
		{
			Test.AddExpectedMessagePlain(Warning, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
	}

	// A batch that runs makes the target mesh the retarget source of each copy, which the engine refuses (with an ensure) for a transient
	// mesh, and the test characters are transient. Clears the flag on the target mesh for the scope of the run.
	struct FScopedNonTransientTargetMesh
	{
		TObjectPtr<USkeletalMesh> Mesh;
		explicit FScopedNonTransientTargetMesh(USkeletalMesh* InMesh) : Mesh(InMesh) { if (Mesh) { Mesh->ClearFlags(RF_Transient); } }
		~FScopedNonTransientTargetMesh() { if (Mesh) { Mesh->SetFlags(RF_Transient); } }
	};

	// a one-frame sequence like MakeSequence, but in a package of its own under the test mount, known to the asset registry, so an overwrite
	// in the source folder can find it and replace it
	inline UAnimSequence* MakeSequenceInMount(USkeleton* Skeleton, const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/IKRigScriptingTests/%s"), Name));
		UAnimSequence* Sequence = NewObject<UAnimSequence>(Package, Name, RF_Public | RF_Standalone);
		Sequence->SetSkeleton(Skeleton);

		const TArray<FVector3f> Positions = { FVector3f(0.0f, 0.0f, 100.0f), FVector3f(0.0f, 0.0f, 101.0f) };
		const TArray<FQuat4f> Rotations = { FQuat4f::Identity, FQuat4f::Identity };
		const TArray<FVector3f> Scales = { FVector3f::OneVector, FVector3f::OneVector };
		IAnimationDataController& DataController = Sequence->GetController();
		DataController.OpenBracket(NSLOCTEXT("IKRigScriptingTests", "MakeSequenceInMount", "Create sequence"), false);
		DataController.InitializeModel();
		DataController.SetFrameRate(FFrameRate(30, 1), false);
		DataController.SetNumberOfFrames(1, false);
		DataController.AddBoneCurve(TEXT("Pelvis"), false);
		DataController.SetBoneTrackKeys(TEXT("Pelvis"), Positions, Rotations, Scales, false);
		DataController.NotifyPopulated();
		DataController.CloseBracket(false);
		FAssetRegistryModule::AssetCreated(Sequence);
		return Sequence;
	}

	// a montage with one segment playing Sequence
	inline UAnimMontage* MakeMontage(USkeleton* Skeleton, UAnimSequence* Sequence)
	{
		UAnimMontage* Montage = NewObject<UAnimMontage>(GetTransientPackage(), NAME_None, RF_Transient);
		Montage->SetSkeleton(Skeleton);
		FSlotAnimationTrack& Slot = Montage->SlotAnimTracks.AddDefaulted_GetRef();
		Slot.SlotName = FAnimSlotGroup::DefaultSlotName;
		FAnimSegment Segment;
		Segment.SetAnimReference(Sequence);
		Segment.AnimStartTime = 0.0f;
		Segment.AnimEndTime = Sequence->GetPlayLength();
		Segment.AnimPlayRate = 1.0f;
		Segment.LoopingCount = 1;
		Slot.AnimTrack.AnimSegments.Add(Segment);
		return Montage;
	}

	// a batch input set up to retarget from the fixture's source character to its target, into the test mount
	inline FIKRetargetBatchOperationInputs MakeBatchInputs(const FTestRetargeter& Fixture, const TArray<FAssetData>& Assets)
	{
		FIKRetargetBatchOperationInputs Inputs;
		Inputs.AssetsToRetarget = Assets;
		Inputs.SourceMesh = Fixture.Source.Mesh.Get();
		Inputs.TargetMesh = Fixture.Target.Mesh.Get();
		Inputs.IKRetargetAsset = Fixture.Retargeter.Get();
		Inputs.TargetPath = TEXT("/IKRigScriptingTests");
		Inputs.bIncludeReferencedAssets = false;
		return Inputs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigBatchResultsPerAssetTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsSayWhatHappenedToEachAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FIKRigBatchResultsPerAssetTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsSayWhatHappenedToEachAsset", TEXT("[Retargeting]"))

bool FIKRigBatchResultsPerAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectBatchResultsWarnings(*this);
	FScopedTestMount Mount;

	// a retargeter that can run: a pin bone op is always ready, with or without chains
	FTestRetargeter Fixture;
	if (!TestNotNull(TEXT("Retargeter controller"), Fixture.Controller))
	{
		return false;
	}
	Fixture.Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());
	FScopedNonTransientTargetMesh NonTransientTarget(Fixture.Target.Mesh.Get());

	// two sequences that retarget, an asset that is not an animation, and an Animation Blueprint with no compiled class
	TStrongObjectPtr<UAnimSequence> First(MakeSequence(Fixture.Source.Skeleton.Get()));
	TStrongObjectPtr<UAnimSequence> Second(MakeSequence(Fixture.Source.Skeleton.Get()));
	TStrongObjectPtr<UAnimBlueprint> NoClass(NewObject<UAnimBlueprint>(GetTransientPackage(), NAME_None, RF_Transient));
	const FIKRetargetBatchOperationInputs Inputs = MakeBatchInputs(Fixture,
		{ FAssetData(First.Get()), FAssetData(Fixture.Source.Skeleton.Get()), FAssetData(NoClass.Get()), FAssetData(Second.Get()) });

	TArray<FIKRetargetBatchAssetResult> Results;
	const FString Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(Inputs); });
	TestRaisedNothing(*this, TEXT("A batch where some assets are left out raises nothing"), Raised);
	if (!TestEqual(TEXT("One result per requested asset"), Results.Num(), 4))
	{
		return false;
	}

	// the results come in the order the inputs gave the assets
	TestTrue(TEXT("Result 1 is the first sequence"), Results[0].SourceAsset == FAssetData(First.Get()));
	TestTrue(TEXT("Result 2 is the skeleton"), Results[1].SourceAsset == FAssetData(Fixture.Source.Skeleton.Get()));
	TestTrue(TEXT("Result 3 is the Animation Blueprint"), Results[2].SourceAsset == FAssetData(NoClass.Get()));
	TestTrue(TEXT("Result 4 is the second sequence"), Results[3].SourceAsset == FAssetData(Second.Get()));
	for (const FIKRetargetBatchAssetResult& Result : Results)
	{
		TestTrue(*FString::Printf(TEXT("%s was requested"), *Result.SourceAsset.AssetName.ToString()), Result.bWasRequested);
	}

	// the sequences were retargeted onto the target skeleton, into the target path, with no reason
	for (const int32 Index : { 0, 3 })
	{
		const FIKRetargetBatchAssetResult& Result = Results[Index];
		const FString Name = Result.SourceAsset.AssetName.ToString();
		TestEqual(*FString::Printf(TEXT("%s is retargeted"), *Name), Result.Status, EIKRetargetBatchAssetStatus::Retargeted);
		TestTrue(*FString::Printf(TEXT("%s has no reason"), *Name), Result.Reason.IsEmpty());
		const UAnimSequence* Copy = Cast<UAnimSequence>(Result.RetargetedAsset.GetAsset());
		if (TestNotNull(*FString::Printf(TEXT("%s's copy is an animation sequence"), *Name), Copy))
		{
			TestTrue(*FString::Printf(TEXT("%s's copy uses the target skeleton"), *Name), Copy->GetSkeleton() == Fixture.Target.Skeleton.Get());
			TestTrue(*FString::Printf(TEXT("%s's copy is in the target path"), *Name), Result.RetargetedAsset.PackagePath.ToString().StartsWith(TEXT("/IKRigScriptingTests")));
		}
	}

	// the other two were skipped, with the reason, and have no copy
	TestEqual(TEXT("The skeleton is skipped"), Results[1].Status, EIKRetargetBatchAssetStatus::Skipped);
	TestTrue(TEXT("The skeleton is skipped because it is not an animation"), Results[1].Reason.Contains(TEXT("not an animation asset")));
	TestFalse(TEXT("The skeleton has no copy"), Results[1].RetargetedAsset.IsValid());
	TestEqual(TEXT("The Animation Blueprint is skipped"), Results[2].Status, EIKRetargetBatchAssetStatus::Skipped);
	TestTrue(TEXT("The Animation Blueprint is skipped because it has no compiled class"), Results[2].Reason.Contains(TEXT("no compiled class")));
	TestFalse(TEXT("The Animation Blueprint has no copy"), Results[2].RetargetedAsset.IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigBatchResultsNotLoadedTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsNameAnAssetThatCouldNotBeLoaded", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FIKRigBatchResultsNotLoadedTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsNameAnAssetThatCouldNotBeLoaded", TEXT("[Retargeting]"))

bool FIKRigBatchResultsNotLoadedTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectBatchResultsWarnings(*this);
	FScopedTestMount Mount;

	FTestRetargeter Fixture;
	if (!TestNotNull(TEXT("Retargeter controller"), Fixture.Controller))
	{
		return false;
	}
	Fixture.Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());
	FScopedNonTransientTargetMesh NonTransientTarget(Fixture.Target.Mesh.Get());

	// an asset that does not exist, then a sequence that retargets, then the missing asset again (an asset given twice gets one result)
	const FAssetData Missing(FName(TEXT("/IKRigScriptingTests/IKRigNoSuchAsset")), FName(TEXT("/IKRigScriptingTests")), FName(TEXT("IKRigNoSuchAsset")), UAnimSequence::StaticClass()->GetClassPathName());
	TStrongObjectPtr<UAnimSequence> Sequence(MakeSequence(Fixture.Source.Skeleton.Get()));
	const FIKRetargetBatchOperationInputs Inputs = MakeBatchInputs(Fixture, { Missing, FAssetData(Sequence.Get()), Missing });

	TArray<FIKRetargetBatchAssetResult> Results;
	const FString Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(Inputs); });
	TestRaisedNothing(*this, TEXT("A batch with an asset that could not be loaded raises nothing"), Raised);
	if (!TestEqual(TEXT("One result per requested asset, the missing one given twice included"), Results.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("The first result is the missing asset, in input order"), Results[0].SourceAsset == Missing);
	TestEqual(TEXT("The missing asset is skipped"), Results[0].Status, EIKRetargetBatchAssetStatus::Skipped);
	TestTrue(TEXT("The missing asset is skipped because it could not be loaded"), Results[0].Reason.Contains(TEXT("could not be loaded")));
	TestEqual(TEXT("The sequence is retargeted"), Results[1].Status, EIKRetargetBatchAssetStatus::Retargeted);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigBatchResultsReferencedTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsIncludeReferencedAssets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FIKRigBatchResultsReferencedTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsIncludeReferencedAssets", TEXT("[Retargeting]"))

bool FIKRigBatchResultsReferencedTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectBatchResultsWarnings(*this);
	FScopedTestMount Mount;

	FTestRetargeter Fixture;
	if (!TestNotNull(TEXT("Retargeter controller"), Fixture.Controller))
	{
		return false;
	}
	Fixture.Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());
	FScopedNonTransientTargetMesh NonTransientTarget(Fixture.Target.Mesh.Get());

	// only the montage is requested; the batch takes in the sequence its segment plays
	TStrongObjectPtr<UAnimSequence> Segment(MakeSequence(Fixture.Source.Skeleton.Get()));
	TStrongObjectPtr<UAnimMontage> Montage(MakeMontage(Fixture.Source.Skeleton.Get(), Segment.Get()));
	TArray<FIKRetargetBatchAssetResult> Results;
	const FString Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(MakeBatchInputs(Fixture, { FAssetData(Montage.Get()) })); });
	TestRaisedNothing(*this, TEXT("A batch of a montage raises nothing"), Raised);
	if (!TestEqual(TEXT("A result for the montage and one for its segment's sequence"), Results.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("The montage comes first"), Results[0].SourceAsset == FAssetData(Montage.Get()));
	TestTrue(TEXT("The montage was requested"), Results[0].bWasRequested);
	TestEqual(TEXT("The montage is retargeted"), Results[0].Status, EIKRetargetBatchAssetStatus::Retargeted);
	TestTrue(TEXT("The segment's sequence comes after it"), Results[1].SourceAsset == FAssetData(Segment.Get()));
	TestFalse(TEXT("The segment's sequence was not requested"), Results[1].bWasRequested);
	TestEqual(TEXT("The segment's sequence is retargeted too"), Results[1].Status, EIKRetargetBatchAssetStatus::Retargeted);
	TestTrue(TEXT("The segment's sequence has its own copy"), Results[1].RetargetedAsset.IsValid() && Results[1].RetargetedAsset != Results[0].RetargetedAsset);

	// an asset given twice gets one result
	Results.Reset();
	TStrongObjectPtr<UAnimSequence> Twice(MakeSequence(Fixture.Source.Skeleton.Get()));
	CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(MakeBatchInputs(Fixture, { FAssetData(Twice.Get()), FAssetData(Twice.Get()) })); });
	TestEqual(TEXT("An asset given twice gets one result"), Results.Num(), 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigBatchResultsOverwriteTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsKeepASourceAnOverwriteReplaced", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FIKRigBatchResultsOverwriteTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsKeepASourceAnOverwriteReplaced", TEXT("[Retargeting]"))

bool FIKRigBatchResultsOverwriteTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectBatchResultsWarnings(*this);
	// the delete and rename of the overwrite look the packages up on disk, which warns under FScopedTestMount (it is registered without a
	// trailing slash); the packages only ever exist in memory here
	AddExpectedMessagePlain(TEXT("DoesPackageExist called on PackageName that will always return false"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	FScopedTestMount Mount;

	FTestRetargeter Fixture;
	if (!TestNotNull(TEXT("Retargeter controller"), Fixture.Controller))
	{
		return false;
	}
	Fixture.Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());
	FScopedNonTransientTargetMesh NonTransientTarget(Fixture.Target.Mesh.Get());

	// copy into the source's own folder with the same name and overwrite: the batch deletes the source and gives the copy its name
	UAnimSequence* Source = MakeSequenceInMount(Fixture.Source.Skeleton.Get(), TEXT("IKRigOverwriteWalk"));
	const FAssetData SourceData(Source);
	FIKRetargetBatchOperationInputs Inputs = MakeBatchInputs(Fixture, { SourceData });
	Inputs.bUseSourcePath = true;
	Inputs.bOverwriteExistingFiles = true;

	TArray<FIKRetargetBatchAssetResult> Results;
	const FString Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(Inputs); });
	TestRaisedNothing(*this, TEXT("An overwrite in the source folder raises nothing"), Raised);
	if (!TestEqual(TEXT("The source the overwrite replaced still has its result"), Results.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("The result names the source as it was"), Results[0].SourceAsset.PackageName == SourceData.PackageName);
	TestEqual(TEXT("The source is retargeted"), Results[0].Status, EIKRetargetBatchAssetStatus::Retargeted);
	TestEqual(TEXT("The copy took the source's name"), Results[0].RetargetedAsset.AssetName, SourceData.AssetName);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIKRigBatchResultsRefusalTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsRefuseLikeRunBatchRetarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
REGISTER_SIMPLE_AUTOMATION_TEST_TAGS(FIKRigBatchResultsRefusalTest, "Animation.IKRig.Scripting.BatchRetarget.ResultsRefuseLikeRunBatchRetarget", TEXT("[Retargeting]"))

bool FIKRigBatchResultsRefusalTest::RunTest(const FString& Parameters)
{
	using namespace UE::IKRigEditor::Tests;
	ExpectRefusalWarnings(*this);
	ExpectBatchResultsWarnings(*this);
	FScopedTestMount Mount;

	FTestRetargeter Fixture;
	if (!TestNotNull(TEXT("Retargeter controller"), Fixture.Controller))
	{
		return false;
	}
	Fixture.Controller->AddRetargetOp(FIKRetargetPinBoneOp::StaticStruct());

	// a sequence with no frames refuses the whole batch, up front
	TStrongObjectPtr<UAnimSequence> NoFrames(NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient));
	NoFrames->SetSkeleton(Fixture.Source.Skeleton.Get());
	TStrongObjectPtr<UAnimSequence> Good(MakeSequence(Fixture.Source.Skeleton.Get()));
	TArray<FIKRetargetBatchAssetResult> Results;
	FString Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(MakeBatchInputs(Fixture, { FAssetData(Good.Get()), FAssetData(NoFrames.Get()) })); });
	TestTrue(TEXT("An empty animation raises a script error named for RunBatchRetargetWithResults"), Raised.Contains(TEXT("RunBatchRetargetWithResults")) && Raised.Contains(TEXT("would come out empty")));
	TestEqual(TEXT("An empty animation returns no results"), Results.Num(), 0);

	// a retargeter none of whose ops can run refuses too
	FTestRetargeter NoOps;
	Results.Reset();
	Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(MakeBatchInputs(NoOps, { FAssetData(Good.Get()) })); });
	TestTrue(TEXT("A retargeter that cannot run raises a script error named for RunBatchRetargetWithResults"), Raised.Contains(TEXT("RunBatchRetargetWithResults")) && Raised.Contains(TEXT("cannot retarget anything")));
	TestEqual(TEXT("A retargeter that cannot run returns no results"), Results.Num(), 0);

	// a batch of only assets that are left out creates nothing, which raises as RunBatchRetarget does
	Results.Reset();
	Raised = CaptureScriptErrors([&]() { Results = UIKRetargetBatchOperation::RunBatchRetargetWithResults(MakeBatchInputs(Fixture, { FAssetData(Fixture.Source.Skeleton.Get()) })); });
	TestTrue(TEXT("A batch that creates nothing raises a script error named for RunBatchRetargetWithResults"), Raised.Contains(TEXT("RunBatchRetargetWithResults")) && Raised.Contains(TEXT("No animations were retargeted")));
	TestEqual(TEXT("A batch that creates nothing returns no results"), Results.Num(), 0);

	// and RunBatchRetarget still names itself
	Raised = CaptureScriptErrors([&]() { UIKRetargetBatchOperation::RunBatchRetarget(MakeBatchInputs(Fixture, { FAssetData(NoFrames.Get()) })); });
	TestTrue(TEXT("RunBatchRetarget's script errors are still named for RunBatchRetarget"), Raised.Contains(TEXT("RunBatchRetarget:")));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
