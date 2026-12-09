// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "MetaHumanLandmarkTrackingEditTool.h"

#include "Editor.h"
#include "Engine/Texture2D.h"
#include "MHTechContourConfig.h"
#include "MHTechLandmarkTracker.h"
#include "MHTechTrackingObservationUtils.h"
#include "Misc/App.h"
#include "RHI.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMHTechLandmarkEditToolTest, "MetaHuman.TechLandmarkTracking.EditTool", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechLandmarkEditToolTest::RunTest(const FString&)
{
	if (!TestNotNull(TEXT("Editor transactions available"), GEditor))
	{
		return false;
	}
	FMHTechContourConfig Config;
	if (!TestTrue(TEXT("Contour configuration loads"), Config.Load()))
	{
		return false;
	}
	TStrongObjectPtr<UMHTechLandmarkTracker> Fixture(NewObject<UMHTechLandmarkTracker>());
	// Use a capture size that retains editable controls after pixel-space contour simplification.
	const FIntPoint ImageSize(512, 512);
	Fixture->InitializeContourData(ImageSize.X, ImageSize.Y);
	Fixture->GetTrackingContours(Config.GetDefaultContours(FVector2D(ImageSize), EMHTechContourPreset::Tracking));
	FMHTechTrackingObservation Observation;
	Observation.ImageSize = ImageSize;
	Observation.ImagePixels.Init(FColor::Red, ImageSize.X * ImageSize.Y);
	Observation.Camera.Location = FVector(100, 200, 300);
	Observation.Camera.FOV = 45;
	Observation.CaptureTransform.SetTranslation(FVector(1, 2, 3));
	UE::MetaHuman::LandmarkTracking::SaveController(Observation, *Fixture->GetCurveDataController());
	if (!TestTrue(TEXT("Fixture is valid"), Observation.IsValid()))
	{
		return false;
	}
	FMHTechTrackingTargetKey Key, OtherKey;
	Key.AssetPath = FSoftObjectPath(TEXT("/Game/Head.Head"));
	OtherKey.AssetPath = FSoftObjectPath(TEXT("/Game/OtherHead.OtherHead"));
	FMHTechLandmarkTrackingState Initial;
	Initial.PerTarget.Add(OtherKey, Observation);
	TStrongObjectPtr<UMetaHumanLandmarkTrackingEditTool> Tool(NewObject<UMetaHumanLandmarkTrackingEditTool>());
	Tool->Initialize(TEXT("LandmarkTrackingTest"), Initial);
	Tool->SetTarget(Key, Observation.CaptureTransform);
	FMHTechLandmarkTrackingState Persisted = Initial;
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda(
		[&Persisted, &Tool, &Commits](FConstStructView)
		{
			Persisted = Tool->GetState();
			++Commits;
		});
	TestTrue(TEXT("Commit succeeds"), Tool->CommitObservation(Key, &Observation));
	TestEqual(TEXT("Host receives one commit"), Commits, 1);
	TestTrue(TEXT("Independent host persistence mirrors state"), Persisted == Tool->GetState());
	FMHTechLandmarkConstraints Snapshot;
	if (!TestTrue(TEXT("Committed observation produces constraints"), Tool->GetConstraintSnapshot(Snapshot)))
	{
		Tool->Shutdown();
		return false;
	}
	TestTrue(TEXT("Snapshot retains camera, placement and dimensions"),
		Snapshot.Camera.Location == Observation.Camera.Location && Snapshot.Camera.FOV == Observation.Camera.FOV
			&& Snapshot.CaptureTransform.Equals(Observation.CaptureTransform) && Snapshot.ImageSize == Observation.ImageSize && Snapshot.Target == Key);
	const TMap<FString, FMHTechCurvePoints> OriginalCurves = Snapshot.Curves;
	TSharedPtr<FMHTechCurveController> Controller = Tool->GetCurveController();
	bool bEdited = false;
	for (TPair<FString, FMHTechReducedContour>& Pair : Controller->GetContourData()->ReducedContourData)
	{
		if (OriginalCurves.Contains(Pair.Key) && Pair.Value.ControlVertices.Num() > 1)
		{
			Pair.Value.ControlVertices[0].PointPosition += FVector2D(2, 3);
			Controller->GetContourData()->ManuallyModifiedCurves.Add(Pair.Key);
			bEdited = true;
			break;
		}
	}
	TestTrue(TEXT("Fixture supplies editable contour"), bEdited);
	Controller->GenerateCurvesFromControlVertices();
	Tool->GetConstraintSnapshot(Snapshot);
	TestTrue(TEXT("Uncommitted drag cannot leak into solver input"), Snapshot.Curves.OrderIndependentCompareEqual(OriginalCurves));
	Tool->CommitCurveEdits();
	FMHTechLandmarkConstraints Edited;
	Tool->GetConstraintSnapshot(Edited);
	TestFalse(TEXT("Committing a drag changes solver contours"), Edited.Curves.OrderIndependentCompareEqual(OriginalCurves));
	TestTrue(TEXT("Earlier snapshots remain unchanged"), Snapshot.Curves.OrderIndependentCompareEqual(OriginalCurves));
	GEditor->UndoTransaction();
	Tool->GetConstraintSnapshot(Snapshot);
	TestTrue(TEXT("Undo restores exact committed contours"), Snapshot.Curves.OrderIndependentCompareEqual(OriginalCurves));
	TestTrue(TEXT("Undo mirrors restored state to host"), Persisted == Tool->GetState());
	GEditor->RedoTransaction();
	Tool->GetConstraintSnapshot(Snapshot);
	TestTrue(TEXT("Redo restores edited contours"), Snapshot.Curves.OrderIndependentCompareEqual(Edited.Curves));
	const FMHTechLandmarkTrackingState BeforeHiding = Tool->GetState();
	const int32 CommitsBeforeHiding = Commits;
	Controller = Tool->GetCurveController();
	for (TPair<FString, FTrackingContour>& Pair : Controller->GetContourData()->FrameTrackingContourData.TrackingContours)
	{
		Pair.Value.State.bVisible = false;
	}
	Tool->CommitCurveEdits();
	TestEqual(TEXT("Hiding all contours commits once"), Commits, CommitsBeforeHiding + 1);
	const FMHTechTrackingObservation* HiddenObservation = Tool->GetObservation();
	if (!TestNotNull(TEXT("Hiding all contours preserves the observation"), HiddenObservation))
	{
		Tool->Shutdown();
		return false;
	}
	TestTrue(TEXT("An all-hidden observation remains valid"), HiddenObservation->IsValid());
	TestTrue(TEXT("All-hidden observation has no visible contours"), HiddenObservation->Curves.IsEmpty());
	TestTrue(TEXT("Hiding contours preserves the captured image"), HiddenObservation->ImagePixels == Observation.ImagePixels);
	TestTrue(TEXT("Hiding contours preserves editable controls"),
		HiddenObservation->ControlVertices.OrderIndependentCompareEqual(BeforeHiding.PerTarget[Key].ControlVertices));
	TestTrue(TEXT("Host receives the all-hidden observation"), Persisted == Tool->GetState());
	TestFalse(TEXT("Hidden contours produce no solver constraints"), Tool->GetConstraintSnapshot(Snapshot));
	Tool->SetTarget(OtherKey, Observation.CaptureTransform);
	Tool->SetTarget(Key, Observation.CaptureTransform);
	Controller = Tool->GetCurveController();
	if (!TestTrue(TEXT("All-hidden observation restores an editable controller"), Controller.IsValid()))
	{
		Tool->Shutdown();
		return false;
	}
	TestTrue(TEXT("Restored contours remain hidden"), Controller->GetDensePointsForVisibleCurves().IsEmpty());
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo hiding restores the authored observation"), Tool->GetState() == BeforeHiding);
	TestTrue(TEXT("Undo hiding restores solver constraints"), Tool->GetConstraintSnapshot(Snapshot));
	TestTrue(TEXT("Undo hiding restores exact edited contours"), Snapshot.Curves.OrderIndependentCompareEqual(Edited.Curves));
	GEditor->RedoTransaction();
	TestFalse(TEXT("Redo hiding removes solver constraints"), Tool->GetConstraintSnapshot(Snapshot));
	TestTrue(TEXT("Redo hiding mirrors state to host"), Persisted == Tool->GetState());
	GEditor->UndoTransaction();
	// This fixture does not load tracker models; exercise readiness rejection without attempting scene capture.
	const FMHTechLandmarkTrackingState BeforeRejectedCapture = Tool->GetState();
	const int32 CommitsBeforeRejectedCapture = Commits;
	FMHTechLandmarkCaptureRequest Request;
	Request.Target = Key;
	Request.TargetTransform = Observation.CaptureTransform;
	Request.Camera = Observation.Camera;
	Request.ImageSize = Observation.ImageSize;
	TestFalse(TEXT("Fixture is not ready to capture and track"), Tool->CanTrack());
	TestFalse(TEXT("Capture is rejected while tracking is unavailable"), Tool->CaptureAndTrack(Request));
	TestTrue(TEXT("Readiness rejection preserves observations"), Tool->GetState() == BeforeRejectedCapture);
	TestEqual(TEXT("Readiness rejection does not commit"), Commits, CommitsBeforeRejectedCapture);
	Tool->ClearObservation();
	TestFalse(TEXT("Clear removes current snapshot"), Tool->GetConstraintSnapshot(Snapshot));
	TestTrue(TEXT("Clear preserves other targets"), Tool->GetState().PerTarget.Contains(OtherKey));
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo clear restores observation"), Tool->GetConstraintSnapshot(Snapshot));
	Tool->SetTarget(OtherKey, Observation.CaptureTransform);
	TestTrue(TEXT("Switching target restores its observation"), Tool->GetConstraintSnapshot(Snapshot) && Snapshot.Target == OtherKey);
	Tool->DetachTarget();
	TestFalse(TEXT("Detach removes active constraints"), Tool->GetConstraintSnapshot(Snapshot));
	TestFalse(TEXT("Detach releases controller"), Tool->GetCurveController().IsValid());
	TestTrue(TEXT("Detach preserves authored observations"), Tool->GetState() == BeforeRejectedCapture);
	Tool->Shutdown();
	const int32 BeforeShutdownUndo = Commits;
	GEditor->RedoTransaction();
	TestFalse(TEXT("Undo history cannot revive presentation after shutdown"), Tool->GetCurveController().IsValid());
	TestEqual(TEXT("Shutdown removes persistence callbacks"), Commits, BeforeShutdownUndo);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechCaptureImageSerializationTest, "MetaHuman.TechLandmarkTracking.CaptureImageSerialization",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechCaptureImageSerializationTest::RunTest(const FString&)
{
	FMHTechTrackingObservation Original;
	Original.ImageSize = FIntPoint(256, 256);
	Original.ImagePixels.SetNumUninitialized(256 * 256);
	for (int32 Index = 0; Index < Original.ImagePixels.Num(); ++Index)
	{
		Original.ImagePixels[Index] = FColor(Index % 256, Index / 256, (Index / 16) % 256, Index % 128);
	}
	Original.Camera.Location = FVector(10.0, 20.0, 30.0);
	Original.CaptureTransform.SetTranslation(FVector(5.0, 6.0, 7.0));
	Original.ControllerData = { 1, 2, 3, 4 };
	Original.Curves.Add(TEXT("Curve"), { { FVector2D(1.0, 2.0), FVector2D(3.0, 4.0) } });
	Original.ControlVertices = Original.Curves;

	for (const bool bPersistent : { false, true })
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, bPersistent);
		Writer << Original;
		TestFalse(TEXT("Capture serialization succeeds"), Writer.IsError());
		if (bPersistent)
		{
			TestTrue(TEXT("Saved capture is smaller than its raw pixels"), Bytes.Num() < Original.ImagePixels.Num() * int32(sizeof(FColor)));
		}
		FMHTechTrackingObservation Restored;
		FMemoryReader Reader(Bytes, bPersistent);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Reader << Restored;
		TestFalse(TEXT("Capture deserialization succeeds"), Reader.IsError());
		TestTrue(TEXT("All pixels, alpha, camera and editable data round-trip exactly"), Restored == Original);
		TestEqual(TEXT("Capture deserialization consumes the entire record"), Reader.Tell(), int64(Bytes.Num()));
	}

	// Write the pre-compression layout without a custom version, as in previously saved packages.
	TArray<uint8> LegacyBytes;
	FMemoryWriter LegacyWriter(LegacyBytes, true);
	LegacyWriter << Original.Camera.Location << Original.Camera.Rotation << Original.Camera.FOV << Original.Camera.AspectRatio << Original.Camera.ProjectionMode;
	LegacyWriter << Original.Camera.OrthoWidth << Original.Camera.OrthoNearClipPlane << Original.Camera.OrthoFarClipPlane << Original.Camera.PerspectiveNearClipPlane;
	LegacyWriter << Original.Camera.OffCenterProjectionOffset;
	LegacyWriter << Original.CaptureTransform << Original.ImageSize << Original.ImagePixels << Original.Curves << Original.ControlVertices << Original.ControllerData;
	FMHTechTrackingObservation LegacyRestored;
	FMemoryReader LegacyReader(LegacyBytes, true);
	LegacyReader.SetCustomVersions(FCustomVersionContainer());
	LegacyReader << LegacyRestored;
	TestFalse(TEXT("Legacy capture deserialization succeeds"), LegacyReader.IsError());
	TestTrue(TEXT("Uncompressed saved captures remain readable"), LegacyRestored == Original);
	TestEqual(TEXT("Legacy deserialization consumes the entire record"), LegacyReader.Tell(), int64(LegacyBytes.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMHTechTrackingImagePresentationTest, "MetaHuman.TechLandmarkTracking.ImagePresentation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMHTechTrackingImagePresentationTest::RunTest(const FString&)
{
	if (!TestNotNull(TEXT("Editor transactions available"), GEditor))
	{
		return false;
	}
	if (!FApp::CanEverRender() || GUsingNullRHI)
	{
		AddInfo(TEXT("Tracking image presentation requires a rendering-enabled editor."));
		return true;
	}
	FMHTechContourConfig Config;
	if (!TestTrue(TEXT("Contour configuration loads"), Config.Load()))
	{
		return false;
	}
	const FIntPoint ImageSize(512, 512);
	TStrongObjectPtr<UMHTechLandmarkTracker> Fixture(NewObject<UMHTechLandmarkTracker>());
	Fixture->InitializeContourData(ImageSize.X, ImageSize.Y);
	Fixture->GetTrackingContours(Config.GetDefaultContours(FVector2D(ImageSize), EMHTechContourPreset::Tracking));
	// Scene captures read back with zero alpha. Each target gets distinct colors so a stale image is detectable.
	auto MakeObservation = [&](uint8 Seed)
	{
		FMHTechTrackingObservation Observation;
		Observation.ImageSize = ImageSize;
		Observation.ImagePixels.SetNumUninitialized(ImageSize.X * ImageSize.Y);
		for (int32 Index = 0; Index < Observation.ImagePixels.Num(); ++Index)
		{
			Observation.ImagePixels[Index] = FColor(uint8(Index + Seed), uint8(Index / ImageSize.X), Seed, 0);
		}
		Observation.Camera.FOV = 45;
		UE::MetaHuman::LandmarkTracking::SaveController(Observation, *Fixture->GetCurveDataController());
		return Observation;
	};
	const FMHTechTrackingObservation First = MakeObservation(10);
	const FMHTechTrackingObservation Second = MakeObservation(200);
	FMHTechTrackingTargetKey FirstKey, SecondKey;
	FirstKey.AssetPath = FSoftObjectPath(TEXT("/Game/Head.Head"));
	SecondKey.AssetPath = FSoftObjectPath(TEXT("/Game/OtherHead.OtherHead"));
	FMHTechLandmarkTrackingState Initial;
	Initial.PerTarget.Add(FirstKey, First);
	Initial.PerTarget.Add(SecondKey, Second);
	TStrongObjectPtr<UMetaHumanLandmarkTrackingEditTool> Tool(NewObject<UMetaHumanLandmarkTrackingEditTool>());
	Tool->Initialize(TEXT("LandmarkTrackingImageTest"), Initial);

	auto TestDisplayedImage = [this, &Tool](const TCHAR* What, const FMHTechTrackingObservation& Expected)
	{
		UTexture2D* Texture = Tool->GetTexture();
		if (!TestNotNull(*FString::Printf(TEXT("%s: restored observation has a display texture"), What), Texture)
			|| !TestTrue(*FString::Printf(TEXT("%s: display texture has mip data"), What), Texture->GetPlatformData() && !Texture->GetPlatformData()->Mips.IsEmpty()))
		{
			return;
		}
		TestEqual(*FString::Printf(TEXT("%s: display texture matches capture size"), What), FIntPoint(Texture->GetSizeX(), Texture->GetSizeY()), Expected.ImageSize);
		FByteBulkData& Bulk = Texture->GetPlatformData()->Mips[0].BulkData;
		const FColor* Pixels = static_cast<const FColor*>(Bulk.LockReadOnly());
		bool bOpaque = Pixels != nullptr;
		bool bSameColor = Pixels != nullptr && Bulk.GetBulkDataSize() == Expected.ImagePixels.Num() * int64(sizeof(FColor));
		for (int32 Index = 0; Pixels && Index < Expected.ImagePixels.Num() && (bOpaque || bSameColor); ++Index)
		{
			bOpaque &= Pixels[Index].A == 255;
			bSameColor &= Pixels[Index].R == Expected.ImagePixels[Index].R && Pixels[Index].G == Expected.ImagePixels[Index].G
				&& Pixels[Index].B == Expected.ImagePixels[Index].B;
		}
		Bulk.Unlock();
		TestTrue(*FString::Printf(TEXT("%s: zero capture alpha is displayed opaque"), What), bOpaque);
		TestTrue(*FString::Printf(TEXT("%s: displayed colors are the observation's captured colors"), What), bSameColor);
	};

	Tool->SetTarget(FirstKey, FTransform::Identity);
	TestDisplayedImage(TEXT("First target"), First);
	UTexture2D* FirstTexture = Tool->GetTexture();
	Tool->SetTarget(SecondKey, FTransform::Identity);
	TestDisplayedImage(TEXT("Switch to second target"), Second);
	TestTrue(TEXT("Switching targets replaces the display texture"), Tool->GetTexture() != FirstTexture);
	Tool->SetTarget(FirstKey, FTransform::Identity);
	TestDisplayedImage(TEXT("Switch back to first target"), First);
	TestTrue(TEXT("Display conversion leaves stored capture pixels unchanged"), Tool->GetState() == Initial);
	Tool->ClearObservation();
	TestNull(TEXT("Clearing the observation removes its image"), Tool->GetTexture());
	GEditor->UndoTransaction();
	TestDisplayedImage(TEXT("Undo clear"), First);
	Tool->DetachTarget();
	TestNull(TEXT("Detach releases the display texture"), Tool->GetTexture());
	Tool->Shutdown();
	return true;
}

#endif
