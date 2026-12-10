// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityAnimBPAdapter.h"
#include "AnimParityComponent.h"
#include "AnimParityPoseDiff.h"
#include "AnimParityTestAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "SkinnedAssetCompiler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AnimParity::Tests
{

// A game world with one actor: a skeletal mesh running the test anim instance, and a parity component comparing it
// against the same class on the shadow.
class FComparisonFixture
{
public:
	FComparisonFixture()
	{
		World = UWorld::CreateWorld(EWorldType::Game, false, FName("AnimParityTestWorld"));
		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
		WorldContext.SetCurrentWorld(World);
		World->InitializeActorsForPlay(FURL());
		World->BeginPlay();

		// Components tick once the world has begun play, and a world with no game mode is told directly.
		World->GetWorldSettings()->NotifyBeginPlay();

		USkeletalMesh* const MeshAsset = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
#if WITH_EDITOR
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ MeshAsset });
#endif
		Actor = World->SpawnActor<AActor>();

		Mesh = NewObject<USkeletalMeshComponent>(Actor, FName("Mesh"));
		Mesh->SetSkeletalMeshAsset(MeshAsset);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->SetAnimInstanceClass(UAnimParityTestAnimInstance::StaticClass());
		Actor->SetRootComponent(Mesh);
		Mesh->RegisterComponent();

		UAnimParityAnimBPAdapter* const CandidateAdapter = NewObject<UAnimParityAnimBPAdapter>(Actor);
		CandidateAdapter->AnimClass = UAnimParityTestAnimInstance::StaticClass();

		Parity = NewObject<UAnimParityComponent>(Actor, FName("AnimParity"));
		Parity->Candidate = CandidateAdapter;
		Parity->RegisterComponent();
	}

	~FComparisonFixture()
	{
		World->EndPlay(EEndPlayReason::Quit);
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	}

	UE_NONCOPYABLE(FComparisonFixture);

	void TickFrames(int32 InFrameCount)
	{
		const float DeltaSeconds = 1.0f / 30.0f;
		for (int32 Frame = 0; Frame < InFrameCount; ++Frame)
		{
			// Anim instances update once per engine frame, so each simulated frame needs a new frame counter.
			++GFrameCounter;
			World->Tick(LEVELTICK_All, DeltaSeconds);
		}
	}

	FPoseDivergence MeasureCurrentFrame() const
	{
		FPoseDivergence Divergence;
		ComparePoses(Mesh->GetComponentSpaceTransforms(), Parity->GetShadowMesh()->GetComponentSpaceTransforms(), {}, Divergence);
		return Divergence;
	}

	UWorld* World = nullptr;
	AActor* Actor = nullptr;
	USkeletalMeshComponent* Mesh = nullptr;
	UAnimParityComponent* Parity = nullptr;
};

constexpr int32 FramesToRun = 30;

} // namespace UE::AnimParity::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParitySameClassTest, "System.Animation.AnimParity.Component.SameClassReadsZero",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParitySameClassTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	FComparisonFixture Fixture;
	if (!TestTrue(TEXT("Comparison started"), Fixture.Parity->IsComparing()))
	{
		return false;
	}

	USkeletalMeshComponent* const Shadow = Fixture.Parity->GetShadowMesh();
	TestFalse(TEXT("Shadow hidden"), Shadow->IsVisible());
	TestFalse(TEXT("Shadow casts no shadow"), Shadow->CastShadow);
	TestEqual(TEXT("Shadow has no collision"), Shadow->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
	TestTrue(TEXT("Shadow notifies suppressed"), static_cast<bool>(Shadow->bSuppressNotifyEventDispatch));
	TestEqual(TEXT("Shadow uses the owner's mesh asset"), Shadow->GetSkeletalMeshAsset(), Fixture.Mesh->GetSkeletalMeshAsset());

	Fixture.TickFrames(FramesToRun);

	// Zero divergence only means something if the Baseline left its reference pose.
	const TArray<FTransform>& BaselinePose = Fixture.Mesh->GetComponentSpaceTransforms();
	const TArray<FTransform>& ReferencePose = Fixture.Mesh->GetSkeletalMeshAsset()->GetRefSkeleton().GetRefBonePose();
	const double MinimumSwingRadians = 0.01;
	const bool bRootMoved = BaselinePose.Num() > 0 && ReferencePose.Num() > 0
		&& BaselinePose[0].GetRotation().AngularDistance(ReferencePose[0].GetRotation()) > MinimumSwingRadians;
	TestTrue(TEXT("Baseline pose moved"), bRootMoved);

	const FPoseDivergence Divergence = Fixture.MeasureCurrentFrame();
	TestTrue(TEXT("Bones compared"), Divergence.Bones.Num() > 0);
	TestFalse(TEXT("Bone count mismatch"), Divergence.bBoneCountMismatch);
	TestEqual(TEXT("Max marker error"), Divergence.MaxMarkerErrorCm, 0.0f);
	TestEqual(TEXT("Max rotation error"), Divergence.MaxRotationErrorDegrees, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimParityInjectedOffsetTest, "System.Animation.AnimParity.Component.InjectedOffsetMeasured",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAnimParityInjectedOffsetTest::RunTest(const FString& Parameters)
{
	using namespace UE::AnimParity;
	using namespace UE::AnimParity::Tests;

	FComparisonFixture Fixture;
	if (!TestTrue(TEXT("Comparison started"), Fixture.Parity->IsComparing()))
	{
		return false;
	}

	UAnimParityTestAnimInstance* const CandidateInstance = Cast<UAnimParityTestAnimInstance>(Fixture.Parity->GetShadowMesh()->GetAnimInstance());
	if (!TestNotNull(TEXT("Candidate anim instance"), CandidateInstance))
	{
		return false;
	}

	const double InjectedAngleDegrees = 15.0;
	const FVector InjectedTranslation(3.0, 0.0, 0.0);
	const int32 InjectedBone = 0;
	CandidateInstance->InjectedRotation = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(InjectedAngleDegrees));
	CandidateInstance->InjectedTranslation = InjectedTranslation;
	CandidateInstance->InjectedBoneIndex = InjectedBone;

	Fixture.TickFrames(FramesToRun);

	// The root bone's component-space transform is its local transform, so the offset shows up unchanged.
	const FPoseDivergence Divergence = Fixture.MeasureCurrentFrame();
	if (!TestTrue(TEXT("Bones compared"), Divergence.Bones.IsValidIndex(InjectedBone)))
	{
		return false;
	}

	const float OffsetTolerance = 1.e-3f;
	TestEqual(TEXT("Rotation error"), Divergence.Bones[InjectedBone].RotationErrorDegrees, static_cast<float>(InjectedAngleDegrees), OffsetTolerance);
	TestEqual(TEXT("Translation error"), Divergence.Bones[InjectedBone].TranslationErrorCm, static_cast<float>(InjectedTranslation.Size()), OffsetTolerance);
	TestTrue(TEXT("Marker error at least the translation"), Divergence.Bones[InjectedBone].MarkerErrorCm >= static_cast<float>(InjectedTranslation.Size()) - OffsetTolerance);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
