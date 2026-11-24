// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Channels/MovieSceneChannelTraits.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "MovieScene/MovieSceneLiveLinkSection.h"
#include "MovieScene/MovieSceneLiveLinkSectionTemplate.h"
#include "MovieScene/MovieSceneLiveLinkSubSection.h"
#include "MovieScene/MovieSceneLiveLinkTrack.h"
#include "Roles/LiveLinkBasicRole.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

namespace LiveLinkChannelTimeTest
{
struct FTestTemplate : FMovieSceneLiveLinkSectionTemplate
{
	using FMovieSceneLiveLinkSectionTemplate::FMovieSceneLiveLinkSectionTemplate;
	using FMovieSceneLiveLinkSectionTemplate::GetLiveLinkFrameArray;
};

// Console priority is above SetByTemp, and is not a tagged stack. Preserve its
// existing entry explicitly; only remove it if this scope introduced it.
struct FScopedInterpolationSetting
{
	explicit FScopedInterpolationSetting(int32 Value)
		: Variable(IConsoleManager::Get().FindConsoleVariable(TEXT("Sequencer.AlwaysSendInterpolatedLiveLink")))
		, PreviousValue(Variable->GetInt())
		, bHadConsoleValue((Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole)
	{
		Variable->Set(Value, ECVF_SetByConsole);
	}

	~FScopedInterpolationSetting()
	{
		if (bHadConsoleValue)
		{
			Variable->Set(PreviousValue, ECVF_SetByConsole);
		}
		else
		{
			Variable->Unset(ECVF_SetByConsole);
		}
	}

	FScopedInterpolationSetting(const FScopedInterpolationSetting&) = delete;
	FScopedInterpolationSetting& operator=(const FScopedInterpolationSetting&) = delete;

	IConsoleVariable* Variable;
	int32 PreviousValue;
	bool bHadConsoleValue;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkChannelTimeTest,
	"VirtualProduction.LiveLink.Sequencer.ChannelTimeAlignment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkChannelTimeTest::RunTest(const FString& Parameters)
{
	using namespace LiveLinkChannelTimeTest;
	const TOptional<FQualifiedFrameTime> PreviousFrameTime = FApp::GetCurrentFrameTime();
	IConsoleVariable* AlwaysInterpolate = IConsoleManager::Get().FindConsoleVariable(TEXT("Sequencer.AlwaysSendInterpolatedLiveLink"));
	const int32 PreviousInterpolation = AlwaysInterpolate->GetInt();
	const uint32 PreviousPriority = AlwaysInterpolate->GetFlags() & ECVF_SetByMask;
	ON_SCOPE_EXIT
	{
		TestEqual(TEXT("Restore the user's interpolation setting"), AlwaysInterpolate->GetInt(), PreviousInterpolation);
		TestEqual(TEXT("Restore the user's interpolation priority"), AlwaysInterpolate->GetFlags() & ECVF_SetByMask, PreviousPriority);
	};
	FScopedInterpolationSetting InterpolationOverride(0);
	ON_SCOPE_EXIT
	{
		if (PreviousFrameTime.IsSet())
		{
			FApp::SetCurrentFrameTime(PreviousFrameTime.GetValue());
		}
		else
		{
			FApp::InvalidateCurrentFrameTime();
		}
	};
	TestEqual(TEXT("Raw playback is enabled"), AlwaysInterpolate->GetInt(), 0);
	FApp::SetCurrentFrameTime(FQualifiedFrameTime(FFrameTime(100), FFrameRate(30, 1)));

	// The same section-wide decision is used for scalar properties and FVector2D
	// components. Use a basic role here to avoid a dependency on the lens plugin.
	for (int32 Scenario = 0; Scenario < 3; ++Scenario)
	{
		const bool bReduceKeys = Scenario != 0;
		const bool bAligned = Scenario == 2;
		FLiveLinkSubjectPreset Preset;
		Preset.Role = ULiveLinkBasicRole::StaticClass();
		Preset.Key.SubjectName = FName(TEXT("ChannelTimeRegression"));
		TSharedPtr<FLiveLinkStaticDataStruct> StaticData = MakeShared<FLiveLinkStaticDataStruct>(FLiveLinkBaseStaticData::StaticStruct());
		StaticData->GetBaseData()->PropertyNames = { TEXT("X"), TEXT("Y") };
		UMovieSceneLiveLinkSection* Section = NewObject<UMovieSceneLiveLinkSection>();
		Section->Initialize(Preset, StaticData);
		UMovieSceneLiveLinkTrack* Track = NewObject<UMovieSceneLiveLinkTrack>();

		FLiveLinkPropertyData* Property = nullptr;
		for (UMovieSceneLiveLinkSubSection* SubSection : Section->SubSections)
		{
			Property = SubSection->SubSectionData.Properties.FindByPredicate(
				[](const FLiveLinkPropertyData& Data) { return Data.PropertyName == GET_MEMBER_NAME_CHECKED(FLiveLinkBaseFrameData, PropertyValues); });
			if (Property)
			{
				break;
			}
		}
		if (!TestNotNull(TEXT("Basic role property channels"), Property))
		{
			return false;
		}
		if (!TestEqual(TEXT("Two component channels"), Property->FloatChannel.Num(), 2))
		{
			return false;
		}

		const TArray<FFrameNumber> Times = { 0, 1, 2, 3, 4 };
		const float X[] = { 0, 1, 1, 1, 1 };
		const float Y[] = { 0, 1, 2, 3, 3 };
		for (int32 Component = 0; Component < 2; ++Component)
		{
			TArray<FMovieSceneFloatValue> Values;
			for (int32 Index = 0; Index < Times.Num(); ++Index)
			{
				FMovieSceneFloatValue Value(Component == 0 ? X[Index] : bAligned ? 2 * X[Index] : Y[Index]);
				Value.InterpMode = RCIM_Linear;
				Values.Add(Value);
			}
			Property->FloatChannel[Component].Set(Times, Values);
			if (bReduceKeys)
			{
				UE::MovieScene::Optimize(&Property->FloatChannel[Component], FKeyDataOptimizationParams());
			}
		}
		if (bReduceKeys)
		{
			if (!TestEqual(TEXT("X reduces to two keys"), Property->FloatChannel[0].GetNumKeys(), 2)
				|| !TestEqual(TEXT("Y reduces to two keys"), Property->FloatChannel[1].GetNumKeys(), 2))
			{
				return false;
			}
			TestEqual(TEXT("X retains the corner at frame 1"), Property->FloatChannel[0].GetTimes()[1], FFrameNumber(1));
			TestEqual(TEXT("Y retains its own corner"), Property->FloatChannel[1].GetTimes()[1], FFrameNumber(bAligned ? 1 : 3));
		}

		auto CheckPlayback = [&](const FTestTemplate& Template)
		{
			TestEqual(TEXT("Only mismatched timestamps require interpolation"), Template.bMustDoInterpolation, bReduceKeys && !bAligned);
			TArray<FLiveLinkFrameDataStruct> Frames;
			Template.GetLiveLinkFrameArray(FFrameTime(2), FFrameTime(0), FFrameTime(bReduceKeys ? 4 : 2), Frames, FFrameRate(30, 1));
			if (!TestEqual(TEXT("Playback preserves retained samples"), Frames.Num(), bAligned ? 1 : 2))
			{
				return;
			}
			const TArray<float>& Actual = Frames.Last().GetBaseData()->PropertyValues;
			if (TestEqual(TEXT("Both components play back"), Actual.Num(), 2))
			{
				TestEqual(TEXT("X at the sampled time"), Actual[0], 1.0f);
				TestEqual(TEXT("Y is evaluated at the same time as X"), Actual[1], bReduceKeys && !bAligned ? 3.0f : 2.0f);
			}
			TArray<FLiveLinkFrameDataStruct> SingleFrame;
			Template.GetLiveLinkFrameArray(FFrameTime(2), FFrameTime(2), FFrameTime(2), SingleFrame, FFrameRate(30, 1));
			if (TestEqual(TEXT("Point evaluation emits one frame"), SingleFrame.Num(), 1))
			{
				TestEqual(TEXT("Point evaluation samples Y at frame 2"), SingleFrame[0].GetBaseData()->PropertyValues[1], 2.0f);
			}
		};

		FTestTemplate Template(*Section, *Track);
		CheckPlayback(Template);
		FTestTemplate Copy(Template);
		CheckPlayback(Copy);

		TArray<uint8> Bytes;
		FMemoryWriter MemoryWriter(Bytes, true);
		FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, false);
		Template.Serialize(Writer);
		FMemoryReader MemoryReader(Bytes, true);
		FObjectAndNameAsStringProxyArchive Reader(MemoryReader, false);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		FTestTemplate Loaded;
		Loaded.Serialize(Reader);
		TestFalse(TEXT("Evaluation template round-trips"), Writer.IsError() || Reader.IsError());
		CheckPlayback(Loaded);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkSweptChannelTest,
	"VirtualProduction.LiveLink.Sequencer.SweptChannelSamples",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkSweptChannelTest::RunTest(const FString& Parameters)
{
	using namespace LiveLinkChannelTimeTest;
	const TOptional<FQualifiedFrameTime> PreviousFrameTime = FApp::GetCurrentFrameTime();
	IConsoleVariable* AlwaysInterpolate = IConsoleManager::Get().FindConsoleVariable(TEXT("Sequencer.AlwaysSendInterpolatedLiveLink"));
	const int32 PreviousInterpolation = AlwaysInterpolate->GetInt();
	const uint32 PreviousPriority = AlwaysInterpolate->GetFlags() & ECVF_SetByMask;
	ON_SCOPE_EXIT
	{
		TestEqual(TEXT("Restore interpolation after swept tests"), AlwaysInterpolate->GetInt(), PreviousInterpolation);
		TestEqual(TEXT("Restore interpolation priority after swept tests"), AlwaysInterpolate->GetFlags() & ECVF_SetByMask, PreviousPriority);
	};
	FScopedInterpolationSetting InterpolationOverride(0);
	ON_SCOPE_EXIT
	{
		if (PreviousFrameTime.IsSet())
		{
			FApp::SetCurrentFrameTime(PreviousFrameTime.GetValue());
		}
		else
		{
			FApp::InvalidateCurrentFrameTime();
		}
	};

	// Both equal-count and unequal-count channels must preserve the pulse at frame 1.
	for (bool bEqualCounts : { true, false })
	{
		FLiveLinkSubjectPreset Preset;
		Preset.Role = ULiveLinkBasicRole::StaticClass();
		Preset.Key.SubjectName = FName(TEXT("SweptChannelRegression"));
		TSharedPtr<FLiveLinkStaticDataStruct> StaticData = MakeShared<FLiveLinkStaticDataStruct>(FLiveLinkBaseStaticData::StaticStruct());
		StaticData->GetBaseData()->PropertyNames = { TEXT("X"), TEXT("Y") };
		UMovieSceneLiveLinkSection* Section = NewObject<UMovieSceneLiveLinkSection>();
		Section->Initialize(Preset, StaticData);
		UMovieSceneLiveLinkTrack* Track = NewObject<UMovieSceneLiveLinkTrack>();
		FLiveLinkPropertyData* Property = nullptr;
		for (UMovieSceneLiveLinkSubSection* SubSection : Section->SubSections)
		{
			Property = SubSection->SubSectionData.Properties.FindByPredicate(
				[](const FLiveLinkPropertyData& Data) { return Data.PropertyName == GET_MEMBER_NAME_CHECKED(FLiveLinkBaseFrameData, PropertyValues); });
			if (Property)
			{
				break;
			}
		}
		if (!TestNotNull(TEXT("Basic property channels"), Property)
			|| !TestEqual(TEXT("Two channels"), Property->FloatChannel.Num(), 2))
		{
			return false;
		}
		Property->FloatChannel[0].Set({ 0, 1, 2 }, { FMovieSceneFloatValue(0), FMovieSceneFloatValue(1), FMovieSceneFloatValue(0) });
		const TArray<FFrameNumber> YTimes = bEqualCounts ? TArray<FFrameNumber>{ 0, 1, 3 } : TArray<FFrameNumber>{ 0, 3 };
		TArray<FMovieSceneFloatValue> YValues;
		for (FFrameNumber Time : YTimes)
		{
			FMovieSceneFloatValue Value(static_cast<float>(Time.Value));
			Value.InterpMode = RCIM_Linear;
			YValues.Add(Value);
		}
		Property->FloatChannel[1].Set(YTimes, YValues);

		auto CheckPlayback = [&](const FTestTemplate& Template)
		{
			FApp::SetCurrentFrameTime(FQualifiedFrameTime(FFrameTime(100), FFrameRate(30, 1)));
			for (bool bReverse : { false, true })
			{
				TArray<FLiveLinkFrameDataStruct> Frames;
				Template.GetLiveLinkFrameArray(FFrameTime(3), FFrameTime(bReverse ? 3 : 0), FFrameTime(bReverse ? 0 : 3), Frames, FFrameRate(30, 1));
				if (TestEqual(TEXT("Sweep emits the sorted union of retained key times"), Frames.Num(), 3))
				{
					for (int32 Index = 0; Index < Frames.Num(); ++Index)
					{
						const FLiveLinkBaseFrameData* Frame = Frames[Index].GetBaseData();
						TestEqual(TEXT("All channels share the sample timestamp"), Frame->MetaData.SceneTime.Time, FFrameTime(98 + Index));
						TestEqual(TEXT("The transient pulse is preserved"), Frame->PropertyValues[0], Index == 0 ? 1.0f : 0.0f);
						TestEqual(TEXT("Y is evaluated at each union time"), Frame->PropertyValues[1], static_cast<float>(Index + 1));
						if (Index > 0)
						{
							TestEqual(TEXT("World timestamps retain sample spacing"),
								Frame->WorldTime.GetOffsettedTime() - Frames[Index - 1].GetBaseData()->WorldTime.GetOffsettedTime(), 1.0 / 30.0, 1.e-6);
						}
					}
				}
			}

			TArray<FLiveLinkFrameDataStruct> BoundaryFrames;
			Template.GetLiveLinkFrameArray(FFrameTime(2), FFrameTime(1), FFrameTime(2), BoundaryFrames, FFrameRate(30, 1));
			if (TestEqual(TEXT("Sweep excludes lower and includes upper boundary"), BoundaryFrames.Num(), 1))
			{
				TestEqual(TEXT("Upper boundary sample"), BoundaryFrames[0].GetBaseData()->PropertyValues[1], 2.0f);
			}
			auto CheckSingleSample = [&](FFrameTime Lower, FFrameTime Upper)
			{
				TArray<FLiveLinkFrameDataStruct> Frames;
				Template.GetLiveLinkFrameArray(FFrameTime(3), Lower, Upper, Frames, FFrameRate(30, 1));
				if (TestEqual(TEXT("Single-sample fallback remains available"), Frames.Num(), 1))
				{
					TestEqual(TEXT("Fallback samples current time"), Frames[0].GetBaseData()->PropertyValues[1], 3.0f);
				}
			};
			CheckSingleSample(FFrameTime(3), FFrameTime(3));
			CheckSingleSample(FFrameTime(5), FFrameTime(6));
			{
				FScopedInterpolationSetting ForceInterpolation(1);
				CheckSingleSample(FFrameTime(0), FFrameTime(3));
			}
			FApp::InvalidateCurrentFrameTime();
			CheckSingleSample(FFrameTime(0), FFrameTime(3));
		};

		FTestTemplate Template(*Section, *Track);
		CheckPlayback(Template);
		FTestTemplate Copy(Template);
		CheckPlayback(Copy);
		TArray<uint8> Bytes;
		FMemoryWriter MemoryWriter(Bytes, true);
		FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, false);
		Template.Serialize(Writer);
		FMemoryReader MemoryReader(Bytes, true);
		FObjectAndNameAsStringProxyArchive Reader(MemoryReader, false);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		FTestTemplate Loaded;
		Loaded.Serialize(Reader);
		TestFalse(TEXT("Swept template round-trips"), Writer.IsError() || Reader.IsError());
		CheckPlayback(Loaded);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
