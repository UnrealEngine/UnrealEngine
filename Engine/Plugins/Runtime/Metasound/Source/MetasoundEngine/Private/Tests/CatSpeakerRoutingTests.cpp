// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "DSP/AudioBufferLifetime.h"
#include "Misc/AutomationTest.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

// Runs on the shipped schema set, so it catches bed data that disagrees with the routing rules.
namespace Metasound::CatSpeakerRouting::Tests
{
	using namespace Audio;
	using namespace Audio::ChannelAgnosticTranscoder;

	static constexpr int32 NumFrames = 64;

	static const FDiscreteChannelTypeFamily* FindDiscrete(const FName InName)
	{
		const FChannelTypeFamily* Family = GetChannelRegistry().FindChannel(InName);
		return Family ? Family->Cast<FDiscreteChannelTypeFamily>() : nullptr;
	}

	struct FRows
	{
		FAudioBufferTable& Table;
		TArray<FAudioBufferHandle> Handles;
		TArray<FAudioBufferHandle*> Ptrs;
		TArray<const FAudioBufferHandle*> ConstPtrs;

		FRows(const FRows&) = delete;
		FRows& operator=(const FRows&) = delete;

		FRows(FAudioBufferTable& InTable, const int32 InNumChannels)
			: Table(InTable)
		{
			Handles.SetNum(InNumChannels);
			for (FAudioBufferHandle& Handle : Handles)
			{
				Handle = Table.CreateHandle(0);
			}
			// Taken after every handle exists, so the pointers stay valid.
			for (FAudioBufferHandle& Handle : Handles)
			{
				Ptrs.Add(&Handle);
				ConstPtrs.Add(&Handle);
			}
		}

		void Fill(const int32 InChannel, const float InValue)
		{
			for (float& Sample : Table.GetOrCreateView(Handles[InChannel]))
			{
				Sample = InValue;
			}
		}

		float First(const int32 InChannel) const
		{
			const TArrayView<const float> View = Table.GetView(Handles[InChannel]);
			return View.IsEmpty() ? 0.f : View[0];
		}
	};

	// Every source channel silent except InValues' non-zero entries.
	static bool Transcode(FAutomationTestBase& InTest, const FChannelTypeFamily& InFrom, const FChannelTypeFamily& InTo, TConstArrayView<float> InValues,
		FAudioBufferTable& InTable, FRows& OutDst)
	{
		const FGetTranscoderParams Params{ .ToType = InTo, .TranscodeMethod = EChannelTranscodeMethod::MixUpOrDown };
		const FTranscoder Transcoder = FTranscoderResolver::Resolve(InFrom, Params);
		if (!InTest.TestTrue(FString::Printf(TEXT("%s resolves to %s"), *InFrom.GetName().ToString(), *InTo.GetName().ToString()), static_cast<bool>(Transcoder)))
		{
			return false;
		}

		FRows Src(InTable, InFrom.NumChannels());
		for (int32 Ch = 0; Ch < Src.Handles.Num(); ++Ch)
		{
			Src.Fill(Ch, InValues.IsValidIndex(Ch) ? InValues[Ch] : 0.f);
		}
		Transcoder({ Src.ConstPtrs, OutDst.Ptrs, InTable, NumFrames });
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatShippedBedsFollowTheSpeakerModel,
		"Audio.Metasound.Cat.SpeakerRouting.ShippedBedsFollowTheSpeakerModel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatShippedBedsFollowTheSpeakerModel::RunTest(const FString&)
	{
		const FDiscreteChannelTypeFamily* Mono = FindDiscrete("Cat:Mono1Dot0");
		const FDiscreteChannelTypeFamily* Surround51 = FindDiscrete("Cat:Surround5Dot1");
		const FDiscreteChannelTypeFamily* Surround714 = FindDiscrete("Cat:Surround7Dot1Dot4");
		if (!TestNotNull(TEXT("Mono1Dot0 is registered"), Mono) || !TestNotNull(TEXT("Surround5Dot1 is registered"), Surround51)
			|| !TestNotNull(TEXT("Surround7Dot1Dot4 is registered"), Surround714))
		{
			return false;
		}

		// A positioned source still pans into mono.
		TestTrue(TEXT("Mono's FC takes the panner"), Mono->GetSpeakerOrder()[0].IsPanTarget());

		// WAV order: FL, FR, FC, LFE first in every bed with a centre and an LFE.
		for (const FDiscreteChannelTypeFamily* Bed : { Surround51, Surround714 })
		{
			const TArray<FDiscreteChannelTypeFamily::FSpeaker>& Speakers = Bed->GetSpeakerOrder();
			const FString Name = Bed->GetName().ToString();
			TestTrue(FString::Printf(TEXT("%s FC is at 0 degrees with a direction"), *Name), Speakers[2].bIsSpatialized && Speakers[2].AzimuthDegrees == 0.f);
			TestTrue(FString::Printf(TEXT("%s FC is reserved"), *Name), Speakers[2].bIsReserved);
			TestTrue(FString::Printf(TEXT("%s slot 3 has the LFE role"), *Name), Speakers[3].IsLFE());
			for (int32 Index = 0; Index < Speakers.Num(); ++Index)
			{
				if (Index != 3)
				{
					TestFalse(FString::Printf(TEXT("%s slot %d isn't LFE"), *Name, Index), Speakers[Index].IsLFE());
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatShippedBedsRouteCentreAndLfe,
		"Audio.Metasound.Cat.SpeakerRouting.ShippedBedsRouteCentreAndLfe",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatShippedBedsRouteCentreAndLfe::RunTest(const FString&)
	{
		const FDiscreteChannelTypeFamily* Mono = FindDiscrete("Cat:Mono1Dot0");
		const FDiscreteChannelTypeFamily* Stereo = FindDiscrete("Cat:Stereo2Dot0");
		const FDiscreteChannelTypeFamily* Surround51 = FindDiscrete("Cat:Surround5Dot1");
		const FDiscreteChannelTypeFamily* Surround714 = FindDiscrete("Cat:Surround7Dot1Dot4");
		if (!Mono || !Stereo || !Surround51 || !Surround714)
		{
			AddError(TEXT("A shipped bed isn't registered"));
			return false;
		}

		FAudioBufferTable Table(64, NumFrames, TEXT("CatSpeakerRouting"));
		const float FCOnly[] = { 0.f, 0.f, 1.f, 0.f };
		const float LFEOnly[] = { 0.f, 0.f, 0.f, 1.f };

		{
			FRows Dst(Table, 2);
			if (Transcode(*this, *Surround51, *Stereo, FCOnly, Table, Dst))
			{
				TestTrue(TEXT("5.1 FC becomes a phantom centre in stereo"), Dst.First(0) > 0.f && Dst.First(0) == Dst.First(1));
			}
		}
		{
			FRows Dst(Table, 2);
			if (Transcode(*this, *Surround51, *Stereo, LFEOnly, Table, Dst))
			{
				TestTrue(TEXT("5.1 LFE stays out of the stereo mains"), Dst.First(0) == 0.f && Dst.First(1) == 0.f);
			}
		}
		for (const float* Only : { FCOnly, LFEOnly })
		{
			const int32 Slot = Only == FCOnly ? 2 : 3;
			FRows Dst(Table, Surround714->NumChannels());
			if (Transcode(*this, *Surround51, *Surround714, MakeArrayView(Only, 4), Table, Dst))
			{
				for (int32 Ch = 0; Ch < Surround714->NumChannels(); ++Ch)
				{
					TestEqual(FString::Printf(TEXT("5.1 slot %d into 7.1.4 channel %d"), Slot, Ch), Dst.First(Ch), Ch == Slot ? 1.f : 0.f);
				}
			}
		}
		{
			const float MonoOne[] = { 1.f };
			FRows Dst(Table, Surround51->NumChannels());
			if (Transcode(*this, *Mono, *Surround51, MonoOne, Table, Dst))
			{
				for (int32 Ch = 0; Ch < Surround51->NumChannels(); ++Ch)
				{
					TestEqual(FString::Printf(TEXT("Mono into 5.1 channel %d"), Ch), Dst.First(Ch), Ch == 2 ? 1.f : 0.f);
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatAmbisonicsSkipsReservedCentre,
		"Audio.Metasound.Cat.SpeakerRouting.AmbisonicsSkipsReservedCentre",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatAmbisonicsSkipsReservedCentre::RunTest(const FString&)
	{
		const FChannelTypeFamily* Ambi1 = GetChannelRegistry().FindChannel("Cat:AmbisonicsOrder1");
		const FDiscreteChannelTypeFamily* Surround51 = FindDiscrete("Cat:Surround5Dot1");
		if (!TestNotNull(TEXT("AmbisonicsOrder1 is registered"), Ambi1) || !TestNotNull(TEXT("Surround5Dot1 is registered"), Surround51))
		{
			return false;
		}

		FAudioBufferTable Table(32, NumFrames, TEXT("CatSpeakerRouting"));
		// AmbiX W, Y, Z, X for a source straight ahead.
		const float Front[] = { 1.f, 0.f, 0.f, 1.f };
		FRows Dst(Table, Surround51->NumChannels());
		if (Transcode(*this, *Ambi1, *Surround51, Front, Table, Dst))
		{
			TestEqual(TEXT("Nothing decodes into the reserved FC"), Dst.First(2), 0.f);
			TestEqual(TEXT("Nothing decodes into LFE"), Dst.First(3), 0.f);
			TestTrue(TEXT("The fronts carry the source"), Dst.First(0) > 0.f && Dst.First(1) > 0.f);
		}
		return true;
	}
}

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
