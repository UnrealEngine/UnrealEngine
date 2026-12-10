// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraBakerOutputTexture2D.h"
#include "NiagaraBakerSettings.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

/**
 * The baker captures NumFrames frames over [StartSeconds, StartSeconds + DurationSeconds] and lays them out as a flipbook atlas that
 * SubUV materials read by rows and columns. A wrong grid, frame index or atlas size silently breaks every material that samples the
 * flipbook. Expected values below are worked out by hand from that contract.
 */
BEGIN_DEFINE_SPEC(FNiagaraBakerFrameLayoutSpec, "Niagara.Editor.Baker.FrameLayout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraBakerSettings> Settings;
	TStrongObjectPtr<UNiagaraBakerOutputTexture2D> Output;

	void SetNumFrames(int32 NumFrames)
	{
		Settings->NumFrames = NumFrames;
	}

	void TestFramesPerDimension(const TCHAR* What, const FIntPoint& Expected)
	{
		const FIntPoint Actual = Settings->GetFramesPerDimension();
		TestEqual(FString::Printf(TEXT("%s: columns"), What), Actual.X, Expected.X);
		TestEqual(FString::Printf(TEXT("%s: rows"), What), Actual.Y, Expected.Y);
	}

	void TestFrameIndices(const TCHAR* What, float RelativeTime, int32 ExpectedA, int32 ExpectedB, float ExpectedInterp)
	{
		const FNiagaraBakerOutputFrameIndices Indices = Settings->GetOutputFrameIndices(Output.Get(), RelativeTime);
		TestEqual(FString::Printf(TEXT("%s: frame A"), What), Indices.FrameIndexA, ExpectedA);
		TestEqual(FString::Printf(TEXT("%s: frame B"), What), Indices.FrameIndexB, ExpectedB);
		TestEqual(FString::Printf(TEXT("%s: interpolation"), What), Indices.Interp, ExpectedInterp, 1.0e-4f);
	}

	void TestPoint(const TCHAR* What, const FIntPoint& Actual, const FIntPoint& Expected)
	{
		TestEqual(FString::Printf(TEXT("%s: X"), What), Actual.X, Expected.X);
		TestEqual(FString::Printf(TEXT("%s: Y"), What), Actual.Y, Expected.Y);
	}

	/** Reports an edit of a baker settings property the way the details panel does; the settings forward it to their outputs. */
	void EditSettingsProperty(FName PropertyName)
	{
		FProperty* Property = FindFProperty<FProperty>(UNiagaraBakerSettings::StaticClass(), PropertyName);
		if (TestNotNull(*FString::Printf(TEXT("UNiagaraBakerSettings has property %s"), *PropertyName.ToString()), Property))
		{
			FPropertyChangedEvent Event(Property);
			Settings->PostEditChangeProperty(Event);
		}
	}

	void EditOutputProperty(FName PropertyName)
	{
		FProperty* Property = FindFProperty<FProperty>(UNiagaraBakerOutputTexture2D::StaticClass(), PropertyName);
		if (TestNotNull(*FString::Printf(TEXT("UNiagaraBakerOutputTexture2D has property %s"), *PropertyName.ToString()), Property))
		{
			FPropertyChangedEvent Event(Property);
			Output->PostEditChangeProperty(Event);
		}
	}
END_DEFINE_SPEC(FNiagaraBakerFrameLayoutSpec)

void FNiagaraBakerFrameLayoutSpec::Define()
{
	BeforeEach([this]()
	{
		Settings.Reset(NewObject<UNiagaraBakerSettings>(GetTransientPackage(), NAME_None, RF_Transient));
		// The output relayouts its atlas from the settings that own it.
		Output.Reset(NewObject<UNiagaraBakerOutputTexture2D>(Settings.Get(), NAME_None, RF_Transient));
		Settings->Outputs.Add(Output.Get());
		Settings->StartSeconds = 0.0f;
		Settings->DurationSeconds = 2.0f;
		Settings->bOverrideFramesPerDimension = false;
		Settings->bPreviewLooping = false;
	});

	AfterEach([this]()
	{
		Output.Reset();
		Settings.Reset();
	});

	It("Frames lay out as the smallest square-ish grid of columns and rows", [this]()
	{
		SetNumFrames(10);
		TestFramesPerDimension(TEXT("10 frames lay out as 4 columns by 3 rows"), FIntPoint(4, 3));
		SetNumFrames(64);
		TestFramesPerDimension(TEXT("64 frames lay out as 8 by 8"), FIntPoint(8, 8));
		SetNumFrames(1);
		TestFramesPerDimension(TEXT("1 frame lays out as 1 by 1"), FIntPoint(1, 1));
		SetNumFrames(17);
		TestFramesPerDimension(TEXT("17 frames lay out as 5 columns by 4 rows"), FIntPoint(5, 4));
	});

	It("An overridden column count sets the columns and the rows follow", [this]()
	{
		Settings->bOverrideFramesPerDimension = true;
		Settings->FramesPerDimension = FIntPoint(5, 1);
		SetNumFrames(12);
		TestFramesPerDimension(TEXT("12 frames with 5 columns need 3 rows"), FIntPoint(5, 3));
		Settings->FramesPerDimension = FIntPoint(0, 0);
		TestFramesPerDimension(TEXT("An override of 0 columns is clamped to 1 column"), FIntPoint(1, 12));
	});

	It("Frame indices of a non-looping preview stop at the last frame", [this]()
	{
		SetNumFrames(8);
		TestFrameIndices(TEXT("Time 0 shows frame 0 blending to 1"), 0.0f, 0, 1, 0.0f);
		TestFrameIndices(TEXT("A quarter frame in blends a quarter"), 0.0625f, 0, 1, 0.25f);
		TestFrameIndices(TEXT("Half the duration shows frame 4"), 1.0f, 4, 5, 0.0f);
		const FNiagaraBakerOutputFrameIndices End = Settings->GetOutputFrameIndices(Output.Get(), 2.0f);
		TestEqual(TEXT("The end of a non-looping range shows the last frame"), End.FrameIndexA, 7);
		TestEqual(TEXT("The end of a non-looping range blends to the last frame"), End.FrameIndexB, 7);
		const FNiagaraBakerOutputFrameIndices Past = Settings->GetOutputFrameIndices(Output.Get(), 5.0f);
		TestEqual(TEXT("Past the end of a non-looping range shows the last frame"), Past.FrameIndexA, 7);
		TestEqual(TEXT("Past the end of a non-looping range blends to the last frame"), Past.FrameIndexB, 7);
		TestFrameIndices(TEXT("A negative time shows frame 0"), -1.0f, 0, 1, 0.0f);
	});

	It("Frame indices of a looping preview wrap to the first frame", [this]()
	{
		SetNumFrames(8);
		Settings->bPreviewLooping = true;
		TestFrameIndices(TEXT("The last frame of a looping preview blends to frame 0"), 1.875f, 7, 0, 0.5f);
		TestFrameIndices(TEXT("A looping preview past the end wraps around"), 2.25f, 1, 2, 0.0f);
	});

	It("Timing setters keep start, duration, frame count and frame rate consistent", [this]()
	{
		Settings->SetStartSeconds(-1.0f);
		TestEqual(TEXT("A negative start is clamped to 0"), Settings->StartSeconds, 0.0f);

		Settings->SetStartSeconds(1.0f);
		Settings->SetEndSeconds(3.0f);
		TestEqual(TEXT("Setting the end keeps the start"), Settings->StartSeconds, 1.0f);
		TestEqual(TEXT("Setting the end sets the duration to end minus start"), Settings->DurationSeconds, 2.0f);
		Settings->SetEndSeconds(0.5f);
		TestTrue(TEXT("An end before the start keeps a positive duration"), Settings->DurationSeconds > 0.0f && Settings->DurationSeconds <= UE_KINDA_SMALL_NUMBER);

		Settings->DurationSeconds = 2.0f;
		SetNumFrames(8);
		TestEqual(TEXT("8 frames over 2 seconds is 4 frames per second"), Settings->GetFrameRate(), 4.0f);
		Settings->SetNumFrames(16);
		TestEqual(TEXT("Setting the frame count sets it"), Settings->NumFrames, 16);
		TestEqual(TEXT("Setting the frame count keeps the frame rate by lengthening the duration"), Settings->DurationSeconds, 4.0f);
		TestEqual(TEXT("Setting the frame count keeps 4 frames per second"), Settings->GetFrameRate(), 4.0f);
		Settings->SetNumFrames(0);
		TestEqual(TEXT("A frame count below 1 is clamped to 1"), Settings->NumFrames, 1);

		Settings->DurationSeconds = 4.0f;
		Settings->SetFrameRate(10.0f);
		TestEqual(TEXT("10 frames per second over 4 seconds is 40 frames"), Settings->NumFrames, 40);
		Settings->SetFrameRate(2.6f);
		TestEqual(TEXT("A frame rate is rounded to a whole frame count (2.6 x 4 s = 10.4 gives 10)"), Settings->NumFrames, 10);
		Settings->SetFrameRate(0.0f);
		TestEqual(TEXT("A zero frame rate still gives 1 frame"), Settings->NumFrames, 1);
	});

	It("The atlas is the frame size times the frame grid", [this]()
	{
		SetNumFrames(10);
		Output->FrameSize = FIntPoint(128, 64);
		Output->ApplyAtlasLayout(*Settings);
		TestPoint(TEXT("128x64 frames in a 4x3 grid give a 512x192 atlas"), Output->AtlasTextureSize, FIntPoint(512, 192));

		Output->FrameSize = FIntPoint(0, -5);
		Output->ApplyAtlasLayout(*Settings);
		TestPoint(TEXT("A frame size below 1 is clamped to 1"), Output->FrameSize, FIntPoint(1, 1));
		TestPoint(TEXT("A 1x1 frame size in a 4x3 grid gives a 4x3 atlas"), Output->AtlasTextureSize, FIntPoint(4, 3));
	});

	It("Editing the frame count, grid or frame size relayouts the atlas", [this]()
	{
		SetNumFrames(10);
		Output->FrameSize = FIntPoint(128, 64);
		Output->ApplyAtlasLayout(*Settings);

		SetNumFrames(64);
		EditSettingsProperty(GET_MEMBER_NAME_CHECKED(UNiagaraBakerSettings, NumFrames));
		TestPoint(TEXT("Editing the frame count to 64 gives an 8x8 grid of 128x64 frames"), Output->AtlasTextureSize, FIntPoint(1024, 512));

		Settings->bOverrideFramesPerDimension = true;
		Settings->FramesPerDimension = FIntPoint(16, 1);
		EditSettingsProperty(GET_MEMBER_NAME_CHECKED(UNiagaraBakerSettings, FramesPerDimension));
		TestPoint(TEXT("Editing the grid to 16 columns gives 16x4 frames of 128x64"), Output->AtlasTextureSize, FIntPoint(2048, 256));

		Output->FrameSize = FIntPoint(32, 32);
		EditOutputProperty(GET_MEMBER_NAME_CHECKED(UNiagaraBakerOutputTexture2D, FrameSize));
		TestPoint(TEXT("Editing the frame size to 32x32 in a 16x4 grid gives a 512x128 atlas"), Output->AtlasTextureSize, FIntPoint(512, 128));
	});

	It("Editing the atlas size derives the frame size and snaps the atlas to it", [this]()
	{
		SetNumFrames(10);
		Output->AtlasTextureSize = FIntPoint(1000, 1000);
		EditOutputProperty(GET_MEMBER_NAME_CHECKED(UNiagaraBakerOutputTexture2D, AtlasTextureSize));
		TestPoint(TEXT("A 1000x1000 atlas over a 4x3 grid gives 250x333 frames"), Output->FrameSize, FIntPoint(250, 333));
		TestPoint(TEXT("The atlas snaps to a whole number of frames, 1000x999"), Output->AtlasTextureSize, FIntPoint(1000, 999));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
