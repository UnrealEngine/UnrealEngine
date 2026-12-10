// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "LiveLinkLensRole.h"
#include "LiveLinkLensTypes.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneChannelTraits.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Misc/AutomationTest.h"
#include "MovieScene/IMovieSceneLiveLinkPropertyHandler.h"
#include "MovieScene/MovieSceneLiveLinkStructProperties.h"
#include "MovieScene/MovieSceneLiveLinkSubSectionProperties.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiveLinkLensRecordingTest,
	"VirtualProduction.LiveLinkLens.Sequencer.Vector2DRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiveLinkLensRecordingTest::RunTest(const FString& Parameters)
{
	const UScriptStruct& FrameStruct = *FLiveLinkLensFrameData::StaticStruct();
	const FName VectorProperties[] =
	{
		GET_MEMBER_NAME_CHECKED(FLiveLinkLensFrameData, DistortionOffset),
		GET_MEMBER_NAME_CHECKED(FLiveLinkLensFrameData, PrincipalPoint),
		GET_MEMBER_NAME_CHECKED(FLiveLinkLensFrameData, FxFy)
	};

	for (bool bReduceKeys : { false, true })
	{
		UMovieSceneLiveLinkSubSectionProperties* SubSection = NewObject<UMovieSceneLiveLinkSubSectionProperties>();
		SubSection->Initialize(ULiveLinkLensRole::StaticClass(),
			MakeShared<FLiveLinkStaticDataStruct>(FLiveLinkLensStaticData::StaticStruct()));

		for (FName PropertyName : VectorProperties)
		{
			const FLiveLinkPropertyData* PropertyData = SubSection->SubSectionData.Properties.FindByPredicate(
				[PropertyName](const FLiveLinkPropertyData& Data) { return Data.PropertyName == PropertyName; });
			if (!TestNotNull(*PropertyName.ToString(), PropertyData))
			{
				return false;
			}
			TestEqual(TEXT("Each FVector2D has two channels"), PropertyData->FloatChannel.Num(), 2);
		}

		TArray<bool> ChannelMask;
		ChannelMask.Init(true, SubSection->GetChannelCount());
		FMovieSceneChannelProxyData ChannelProxyData;
		TestEqual(TEXT("All recorded channels have a Sequencer proxy"),
			SubSection->CreateChannelProxy(0, ChannelMask, ChannelProxyData), SubSection->GetChannelCount());

		FLiveLinkFrameDataStruct FirstFrame(FLiveLinkLensFrameData::StaticStruct());
		FLiveLinkLensFrameData& First = *FirstFrame.Cast<FLiveLinkLensFrameData>();
		First.DistortionOffset = FVector2D::ZeroVector;
		First.PrincipalPoint = FVector2D(0.375, 0.625);
		First.FxFy = FVector2D(1.25, 1.5);
		First.FieldOfView = 40.0f;

		FLiveLinkFrameDataStruct LastFrame(FLiveLinkLensFrameData::StaticStruct());
		FLiveLinkLensFrameData& Last = *LastFrame.Cast<FLiveLinkLensFrameData>();
		Last.DistortionOffset = FVector2D(0.125, -0.25);
		Last.PrincipalPoint = FVector2D(0.625, 0.375);
		Last.FxFy = FVector2D(1.5, 2.0);
		Last.FieldOfView = 60.0f;

		SubSection->RecordFrame(FFrameNumber(0), FirstFrame);
		SubSection->RecordFrame(FFrameNumber(10), LastFrame);
		FKeyDataOptimizationParams OptimizationParams;
		SubSection->FinalizeSection(bReduceKeys, OptimizationParams);

		// Exercise the persistent channel format and reconstruct playback handlers, as a loaded take does.
		TArray<uint8> Bytes;
		FMemoryWriter MemoryWriter(Bytes, true);
		FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, false);
		FLiveLinkSubSectionData::StaticStruct()->SerializeItem(Writer, &SubSection->SubSectionData, nullptr);
		FLiveLinkSubSectionData LoadedData;
		FMemoryReader MemoryReader(Bytes, true);
		FObjectAndNameAsStringProxyArchive Reader(MemoryReader, false);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		FLiveLinkSubSectionData::StaticStruct()->SerializeItem(Reader, &LoadedData, nullptr);
		if (!TestFalse(TEXT("Recorded channels serialize successfully"), Writer.IsError() || Reader.IsError()))
		{
			return false;
		}

		TArray<TSharedPtr<IMovieSceneLiveLinkPropertyHandler>> PlaybackHandlers;
		for (FLiveLinkPropertyData& PropertyData : LoadedData.Properties)
		{
			TSharedPtr<IMovieSceneLiveLinkPropertyHandler> Handler = LiveLinkPropertiesUtils::CreatePropertyHandler(FrameStruct, &PropertyData);
			if (!TestTrue(TEXT("Recorded property has a playback handler"), Handler.IsValid()))
			{
				return false;
			}
			Handler->InitializeFromExistingChannels(FrameStruct);
			PlaybackHandlers.Add(Handler);
		}

		auto CheckFrame = [this](const FLiveLinkLensFrameData& Actual, const FLiveLinkLensFrameData& Expected)
		{
			TestTrue(TEXT("DistortionOffset round-trips"), Actual.DistortionOffset.Equals(Expected.DistortionOffset, 1.e-6));
			TestTrue(TEXT("PrincipalPoint round-trips"), Actual.PrincipalPoint.Equals(Expected.PrincipalPoint, 1.e-6));
			TestTrue(TEXT("FxFy round-trips"), Actual.FxFy.Equals(Expected.FxFy, 1.e-6));
			TestEqual(TEXT("Existing scalar recording is unchanged"), Actual.FieldOfView, Expected.FieldOfView);
		};

		for (int32 KeyIndex = 0; KeyIndex < 2; ++KeyIndex)
		{
			FLiveLinkLensFrameData Playback;
			for (const TSharedPtr<IMovieSceneLiveLinkPropertyHandler>& Handler : PlaybackHandlers)
			{
				// Reduced channels can have different key counts. Like Sequencer, evaluate
				// them by time rather than indexing all channels with the same key index.
				if (bReduceKeys)
				{
					Handler->FillFrameInterpolated(FFrameTime(KeyIndex * 10), FLiveLinkWorldTime(), {}, FrameStruct, &Playback);
				}
				else
				{
					Handler->FillFrame(KeyIndex, FLiveLinkWorldTime(), {}, FrameStruct, &Playback);
				}
			}
			CheckFrame(Playback, KeyIndex == 0 ? First : Last);
		}

		FLiveLinkLensFrameData Interpolated;
		for (const TSharedPtr<IMovieSceneLiveLinkPropertyHandler>& Handler : PlaybackHandlers)
		{
			Handler->FillFrameInterpolated(FFrameTime(5), FLiveLinkWorldTime(), {}, FrameStruct, &Interpolated);
		}
		FLiveLinkLensFrameData Midpoint;
		Midpoint.DistortionOffset = (First.DistortionOffset + Last.DistortionOffset) * 0.5;
		Midpoint.PrincipalPoint = (First.PrincipalPoint + Last.PrincipalPoint) * 0.5;
		Midpoint.FxFy = (First.FxFy + Last.FxFy) * 0.5;
		Midpoint.FieldOfView = 50.0f;
		CheckFrame(Interpolated, Midpoint);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
