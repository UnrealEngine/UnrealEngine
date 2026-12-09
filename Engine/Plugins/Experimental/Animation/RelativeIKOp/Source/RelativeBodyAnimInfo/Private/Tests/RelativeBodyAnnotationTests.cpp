// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AttributeCurve.h"
#include "Misc/AutomationTest.h"
#include "Math/RandomStream.h"
#include "RelativeBodyAnnotation.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"

#if WITH_EDITOR
#include "Animation/VariableFrameStrippingSettings.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "UObject/Package.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RelativeBody::Tests
{
	static constexpr int32 NumPairPoints = 6;
	static constexpr int32 NumSamples = 40;

	/** An annotation and the attribute curve it replaces, from the same random samples, with one value held over four samples */
	static void MakeAnnotationAndCurve(FRelativeBodyAnnotation& OutAnnotation, FAttributeCurve& OutCurve)
	{
		FRandomStream Random(1234);
		OutAnnotation.Graph.UID = 42;
		OutAnnotation.Graph.Nodes.SetNum(4);
		OutAnnotation.Graph.Edges.SetNum(NumPairPoints / 2);
		OutAnnotation.Graph.EdgeNodes.SetNum(NumPairPoints);
		for (int32 EdgeNodeIndex = 0; EdgeNodeIndex < NumPairPoints; ++EdgeNodeIndex)
		{
			OutAnnotation.Graph.EdgeNodes[EdgeNodeIndex].NodeIndex = static_cast<int8>(EdgeNodeIndex % 4);
		}

		OutCurve.SetScriptStruct(FRelativeBodyFrameData::StaticStruct());
		float Time = 0.f;
		FRelativeBodyFrameData Frame;
		for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
		{
			if (SampleIndex < 11 || SampleIndex > 13)
			{
				Frame.LocalPairPts.Reset();
				for (int32 PointIndex = 0; PointIndex < NumPairPoints; ++PointIndex)
				{
					Frame.LocalPairPts.Add(FVector3f(static_cast<float>(Random.FRandRange(-50.f, 50.f)), static_cast<float>(Random.FRandRange(-50.f, 50.f)), static_cast<float>(Random.FRandRange(-50.f, 50.f))));
				}
			}
			OutAnnotation.SampleTimes.Add(Time);
			OutAnnotation.SamplePairPoints.Append(Frame.LocalPairPts);
			OutCurve.AddTypedKey(Time, Frame);
			Time += 1.f / 30.f;
		}
	}

	/** Whether the frame at Time of the two annotations is the same to the bit */
	static bool SameFrame(const FRelativeBodyAnnotation& A, const FRelativeBodyAnnotation& B, float Time)
	{
		FRelativeBodyFrameData FrameA;
		FRelativeBodyFrameData FrameB;
		return A.SampleFrame(Time, FrameA) && B.SampleFrame(Time, FrameB) && FrameA.LocalPairPts.Num() == FrameB.LocalPairPts.Num()
			&& FMemory::Memcmp(FrameA.LocalPairPts.GetData(), FrameB.LocalPairPts.GetData(), FrameA.LocalPairPts.Num() * sizeof(FVector3f)) == 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRelativeBodyAnnotationSampleTest, "System.Animation.RelativeBody.Annotation.SampleMatchesAttribute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRelativeBodyAnnotationSampleTest::RunTest(const FString& Parameters)
{
	using namespace UE::RelativeBody::Tests;

	FRelativeBodyAnnotation Annotation;
	FAttributeCurve Curve;
	MakeAnnotationAndCurve(Annotation, Curve);
	TestTrue(TEXT("The annotation is valid"), Annotation.IsValid());

	TArray<float> Times = { -1.f, 0.f, Annotation.SampleTimes[20], Annotation.SampleTimes[21], Annotation.SampleTimes.Last(), Annotation.SampleTimes.Last() + 1.f };
	FRandomStream Random(99);
	for (int32 Index = 0; Index < 500; ++Index)
	{
		Times.Add(static_cast<float>(Random.FRandRange(0.f, Annotation.SampleTimes.Last())));
	}

	int32 NumMismatches = 0;
	for (const float Time : Times)
	{
		const FRelativeBodyFrameData Expected = Curve.Evaluate<FRelativeBodyFrameData>(Time);
		FRelativeBodyFrameData Actual;
		if (!Annotation.SampleFrame(Time, Actual) || Actual.LocalPairPts.Num() != Expected.LocalPairPts.Num()
			|| FMemory::Memcmp(Actual.LocalPairPts.GetData(), Expected.LocalPairPts.GetData(), Expected.LocalPairPts.Num() * sizeof(FVector3f)) != 0)
		{
			++NumMismatches;
		}
	}
	TestEqual(TEXT("Sampling matches the attribute curve bit for bit"), NumMismatches, 0);

#if WITH_EDITOR
	// Dropping the samples the held pose repeats keeps the same samples the cooked attribute curve keeps, and the same results
	FRelativeBodyAnnotation Reduced = Annotation;
	Reduced.RemoveRedundantSamples();
	FAttributeCurve ReducedCurve = Curve;
	ReducedCurve.RemoveRedundantKeys();
	TestEqual(TEXT("The held pose loses two samples"), Reduced.SampleTimes.Num(), NumSamples - 2);
	TestEqual(TEXT("The reduced annotation keeps the keys the reduced curve keeps"), Reduced.SampleTimes.Num(), ReducedCurve.GetNumKeys());
	int32 NumTimeMismatches = 0;
	for (int32 KeyIndex = 0; KeyIndex < ReducedCurve.GetNumKeys() && KeyIndex < Reduced.SampleTimes.Num(); ++KeyIndex)
	{
		NumTimeMismatches += Reduced.SampleTimes[KeyIndex] == ReducedCurve.GetConstRefOfKeys()[KeyIndex].Time ? 0 : 1;
	}
	TestEqual(TEXT("The kept times are the kept keys' times"), NumTimeMismatches, 0);
	NumMismatches = 0;
	for (const float Time : Times)
	{
		const FRelativeBodyFrameData Expected = ReducedCurve.Evaluate<FRelativeBodyFrameData>(Time);
		FRelativeBodyFrameData Actual;
		if (!Reduced.SampleFrame(Time, Actual) || Actual.LocalPairPts.Num() != Expected.LocalPairPts.Num()
			|| FMemory::Memcmp(Actual.LocalPairPts.GetData(), Expected.LocalPairPts.GetData(), Expected.LocalPairPts.Num() * sizeof(FVector3f)) != 0)
		{
			++NumMismatches;
		}
	}
	TestEqual(TEXT("Sampling the reduced annotation matches the reduced curve bit for bit"), NumMismatches, 0);
#endif

	FRelativeBodyAnnotation Broken = Annotation;
	Broken.SamplePairPoints.Pop();
	FRelativeBodyFrameData Unused;
	TestFalse(TEXT("A truncated annotation does not sample"), Broken.SampleFrame(0.f, Unused));
	Broken = Annotation;
	Broken.Graph.EdgeNodes[0].NodeIndex = 100;
	TestFalse(TEXT("An edge node pointing past the nodes is not valid"), Broken.IsValid());
	Broken = Annotation;
	Broken.SampleTimes.Reset();
	Broken.SamplePairPoints.Reset();
	TestFalse(TEXT("An annotation without samples is not valid"), Broken.IsValid());
	Broken = Annotation;
	Swap(Broken.SampleTimes[3], Broken.SampleTimes[4]);
	TestFalse(TEXT("Sample times out of order are not valid"), Broken.IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRelativeBodyAnnotationRefTest, "System.Animation.RelativeBody.Annotation.Ref",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FRelativeBodyAnnotationRefTest::RunTest(const FString& Parameters)
{
	// The two keys the bake writes name the annotation and evaluate to the sequence time
	FRelativeBodyAnnotationRef Start;
	Start.Annotation = FTopLevelAssetPath(TEXT("/Game/Emotes/Emote_Test_RelIK.Emote_Test_RelIK"));
	FRelativeBodyAnnotationRef End = Start;
	End.Time = 2.5f;
	FAttributeCurve RefCurve;
	RefCurve.SetScriptStruct(FRelativeBodyAnnotationRef::StaticStruct());
	RefCurve.AddTypedKey(Start.Time, Start);
	RefCurve.AddTypedKey(End.Time, End);
	float MaxTimeError = 0.f;
	for (float Time = 0.f; Time <= End.Time; Time += 1.f / 30.f)
	{
		const FRelativeBodyAnnotationRef Ref = RefCurve.Evaluate<FRelativeBodyAnnotationRef>(Time);
		TestTrue(TEXT("The annotation is carried"), Ref.Annotation == Start.Annotation);
		MaxTimeError = FMath::Max(MaxTimeError, FMath::Abs(Ref.Time - Time));
	}
	TestTrue(FString::Printf(TEXT("The time is the sequence time to float precision (max error %g)"), MaxTimeError), MaxTimeError <= 1e-6f);

	// The path round-trips through a UObject archive's soft object path serialization
	TArray<uint8> Bytes;
	FObjectWriter Writer(Bytes);
	End.Serialize(Writer);
	FObjectReader Reader(Bytes);
	FRelativeBodyAnnotationRef Loaded;
	Loaded.Serialize(Reader);
	TestTrue(TEXT("Serialization keeps the path and time"), Loaded.Annotation == End.Annotation && Loaded.Time == End.Time);

	// The hash the data model folds into the raw data GUID depends on the path's text, not on which FName index it got
	TestTrue(TEXT("Equal refs hash equal"), GetTypeHash(Loaded) == GetTypeHash(End));
	TestTrue(TEXT("The time takes part in the hash"), GetTypeHash(Start) != GetTypeHash(End));
	FRelativeBodyAnnotationRef OtherCase = End;
	OtherCase.Annotation = FTopLevelAssetPath(TEXT("/game/emotes/emote_test_relik.EMOTE_TEST_RELIK"));
	TestTrue(TEXT("A path that differs in case only is the same ref with the same hash"), OtherCase.Annotation == End.Annotation && GetTypeHash(OtherCase) == GetTypeHash(End));
	TestTrue(TEXT("The struct exposes its hash to the data model"), FRelativeBodyAnnotationRef::StaticStruct()->GetCppStructOps()->HasGetTypeHash());
	return true;
}

#if WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRelativeBodyAnnotationCookStrippingTest, "System.Animation.RelativeBody.Annotation.CookStripping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRelativeBodyAnnotationCookStrippingTest::RunTest(const FString& Parameters)
{
	using namespace UE::RelativeBody::Tests;

	FRelativeBodyAnnotation Annotation;
	FAttributeCurve Curve;
	MakeAnnotationAndCurve(Annotation, Curve);

	// Rate 3 over 40 samples keeps 14, the way the attribute curve stripping counts; the ends stay put and the rest sample the full annotation
	constexpr int32 NumKept = 14;
	const FRelativeBodyAnnotation Reduced = Annotation.Resample(NumKept);
	TestTrue(TEXT("The resampled annotation is valid"), Reduced.IsValid());
	TestEqual(TEXT("The resampled annotation has the requested samples"), Reduced.SampleTimes.Num(), NumKept);
	TestEqual(TEXT("The first time is kept"), Reduced.SampleTimes[0], Annotation.SampleTimes[0]);
	TestEqual(TEXT("The last time is kept"), Reduced.SampleTimes.Last(), Annotation.SampleTimes.Last());
	int32 NumMismatches = 0;
	for (const float Time : Reduced.SampleTimes)
	{
		NumMismatches += SameFrame(Annotation, Reduced, Time) ? 0 : 1;
	}
	TestEqual(TEXT("Every kept sample is the full annotation's frame at that time"), NumMismatches, 0);

	// A cook for the running platform with stripping on writes the reduced samples and leaves the asset as it was
	URelativeBodyAnnotationData* Data = NewObject<URelativeBodyAnnotationData>(GetTransientPackage());
	Data->Annotation = Annotation;
	UVariableFrameStrippingSettings* Settings = NewObject<UVariableFrameStrippingSettings>(GetTransientPackage());
	Settings->DefaultAttributeFrameStripping.UseVariableFrameStripping = FPerPlatformBool(true);
	Settings->DefaultAttributeFrameStripping.FrameStrippingRate = FPerPlatformInt(3);
	Data->FrameStrippingSettings = Settings;

	const auto CookedSampleCount = [Data](bool bAllowFrameStripping) -> int32
	{
		Data->bAllowFrameStripping = bAllowFrameStripping;
		FArchiveSavePackageDataBuffer SavePackageData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Writer.SetSavePackageData(&SavePackageData);
		Data->Serialize(Writer);

		URelativeBodyAnnotationData* Cooked = NewObject<URelativeBodyAnnotationData>(GetTransientPackage());
		FObjectReader Reader(Bytes);
		Cooked->Serialize(Reader);
		return Cooked->Annotation.IsValid() ? Cooked->Annotation.SampleTimes.Num() : INDEX_NONE;
	};
	TestEqual(TEXT("The cook writes the reduced samples"), CookedSampleCount(true), NumKept);
	TestEqual(TEXT("The asset keeps its samples after the cook"), Data->Annotation.SampleTimes.Num(), NumSamples);
	TestEqual(TEXT("A sequence that does not allow frame stripping cooks every sample"), CookedSampleCount(false), NumSamples);

	Data->bAllowFrameStripping = true;
	Settings->DefaultAttributeFrameStripping.UseVariableFrameStripping = FPerPlatformBool(false);
	TestEqual(TEXT("Settings that do not strip the attribute cook every sample"), CookedSampleCount(true), NumSamples);
	return true;
}

#endif // WITH_EDITOR

#endif // WITH_DEV_AUTOMATION_TESTS
