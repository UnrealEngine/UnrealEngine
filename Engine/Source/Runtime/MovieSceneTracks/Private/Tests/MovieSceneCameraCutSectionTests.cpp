// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieSceneCameraCutSectionTests.h"

#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tests/MovieSceneTestDataBuilders.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

static bool GetHasInitialCameraCutTransform(const UMovieSceneCameraCutSection& CutSection)
{
	static const FBoolProperty* Property = FindFProperty<FBoolProperty>(UMovieSceneCameraCutSection::StaticClass(), TEXT("bHasInitialCameraCutTransform"));
	return Property != nullptr && Property->GetPropertyValue_InContainer(&CutSection);
}

UTestCameraCutObserverSection::UTestCameraCutObserverSection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	BlendType = EMovieSceneBlendType::Absolute;
}

void UTestCameraCutObserverSection::ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
}

void UTestCameraCutObserverSection::InterrogateEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	if (const UMovieSceneCameraCutSection* CutSection = ObservedCutSection.Get())
	{
		ObservedValues.Add(GetHasInitialCameraCutTransform(*CutSection));
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneCameraCutInitialTransformRecomputeTest, "System.Core.Cooker.MTSave.CameraCutInitialTransformRecomputeKeepsValue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieSceneCameraCutInitialTransformRecomputeTest::RunTest(const FString& Parameters)
{
	UMovieSceneTestSequence* Sequence = NewObject<UMovieSceneTestSequence>(GetTransientPackage());
	Sequence->Initialize();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	if (!TestNotNull(TEXT("The test sequence has a movie scene"), MovieScene))
	{
		return true;
	}
	MovieScene->SetPlaybackRange(TRange<FFrameNumber>(0, 1000));

	const FGuid CameraBinding = Sequence->AddObjectBinding(NewObject<UMovieSceneTestSequence>(GetTransientPackage()));
	UMovieScene3DTransformTrack* TransformTrack = MovieScene->AddTrack<UMovieScene3DTransformTrack>(CameraBinding);
	UMovieScene3DTransformSection* TransformSection = Cast<UMovieScene3DTransformSection>(TransformTrack->CreateNewSection());
	TransformSection->SetRange(TRange<FFrameNumber>(0, 100));
	TransformTrack->AddSection(*TransformSection);
	UTestCameraCutObserverSection* ObserverSection = NewObject<UTestCameraCutObserverSection>(TransformTrack, NAME_None, RF_Transactional);
	ObserverSection->SetRange(TRange<FFrameNumber>(0, 100));
	ObserverSection->SetRowIndex(1);
	TransformTrack->AddSection(*ObserverSection);

	UMovieSceneCameraCutTrack* CutTrack = Cast<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
	UMovieSceneCameraCutSection* CutSection = CutTrack != nullptr ? Cast<UMovieSceneCameraCutSection>(CutTrack->CreateNewSection()) : nullptr;
	if (!TestNotNull(TEXT("The camera cut section was created"), CutSection))
	{
		return true;
	}
	CutSection->SetRange(TRange<FFrameNumber>(0, 100));
	CutSection->SetCameraGuid(CameraBinding);
	CutTrack->AddSection(*CutSection);
	ObserverSection->ObservedCutSection = CutSection;

	// A parent sequence's compile can recompute the section while its package is being saved on another thread.
	CutSection->ComputeInitialCameraCutTransform();
	ObserverSection->ObservedValues.Reset();
	CutSection->ComputeInitialCameraCutTransform();

	TestTrue(TEXT("The cut section has an initial camera transform"), GetHasInitialCameraCutTransform(*CutSection));
	if (TestTrue(TEXT("The recompute interrogated the camera transform track"), ObserverSection->ObservedValues.Num() > 0))
	{
		TestFalse(TEXT("A recompute never shows the section without an initial camera transform while it runs"), ObserverSection->ObservedValues.Contains(false));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
