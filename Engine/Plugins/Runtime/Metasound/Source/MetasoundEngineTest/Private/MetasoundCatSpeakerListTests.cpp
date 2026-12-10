// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Internationalization/Text.h"
#include "Misc/ScopeExit.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "TypeFamily/SpeakerShortNames.h"

namespace Metasound::Test::CatSpeakerListTests
{
	static const FName ShippingBeds[] =
	{
		"Cat:Mono1Dot0", "Cat:Stereo2Dot0", "Cat:Stereo2Dot1", "Cat:Surround3Dot0", "Cat:Quad4Dot0",
		"Cat:Surround5Dot0", "Cat:Surround5Dot1", "Cat:Surround5Dot1Dot2", "Cat:Surround5Dot1Dot4",
		"Cat:Surround7Dot0", "Cat:Surround7Dot1", "Cat:Surround7Dot1Dot2", "Cat:Surround7Dot1Dot4",
	};

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	static const Audio::FDiscreteChannelTypeFamily* FindBed(const FName InFormat)
	{
		const Audio::FChannelTypeFamily* Format = Audio::GetChannelRegistry().FindChannel(InFormat);
		return Format ? Format->Cast<Audio::FDiscreteChannelTypeFamily>() : nullptr;
	}

	static const Audio::FDiscreteChannelTypeFamily::FSpeaker* FindSpeaker(const FName InFormat, const FName InSpeaker)
	{
		const Audio::FDiscreteChannelTypeFamily* Bed = FindBed(InFormat);
		const int32 Index = Bed ? Bed->FindSpeakerIndex(InSpeaker) : INDEX_NONE;
		return Index != INDEX_NONE ? &Bed->GetSpeakerOrder()[Index] : nullptr;
	}
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
} // namespace Metasound::Test::CatSpeakerListTests

TEST_CLASS(MetasoundCatSpeakerListTests, "Audio.Metasound.Cat.SpeakerList")
{
	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
	}

	// The list's WAV bit for each bed speaker is the mixer channel of the same name, so masks and mixer slots agree.
	TEST_METHOD(EveryBedSpeakerIsListedWithItsMixerBit)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		TArray<FString> Problems;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		for (const FName Name : ShippingBeds)
		{
			const Audio::FDiscreteChannelTypeFamily* Bed = FindBed(Name);
			if (!Bed)
			{
				Problems.Add(FString::Printf(TEXT("%s is not registered"), *Name.ToString()));
				continue;
			}
			for (const Audio::FDiscreteChannelTypeFamily::FSpeaker& Speaker : Bed->GetSpeakerOrder())
			{
				const FCatSpeakerSchema* Listed = Metasound::FindCatSpeaker(Speaker.ID);
				const TOptional<ESpeakerShortNames> MixerChannel = NameToShortSpeakerName(Speaker.ID);
				if (!Listed || !MixerChannel.IsSet() || !Speaker.WavChannelBit.IsSet()
					|| *Speaker.WavChannelBit != static_cast<uint8>(*MixerChannel))
				{
					Problems.Add(FString::Printf(TEXT("%s speaker %s"), *Name.ToString(), *Speaker.ID.ToString()));
				}
			}
			if (!Bed->GetChannelMask().IsSet())
			{
				Problems.Add(FString::Printf(TEXT("%s has no channel mask"), *Name.ToString()));
			}
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	TEST_METHOD(OmittedDirectionComesFromTheList)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FDiscreteChannelTypeFamily::FSpeaker* TopFrontLeft = FindSpeaker("Cat:Surround7Dot1Dot4", "TFL");
		ASSERT_THAT(IsNotNull(TopFrontLeft));
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(TopFrontLeft->AzimuthDegrees, -45.f) && FMath::IsNearlyEqual(TopFrontLeft->ElevationDegrees, 30.f),
			TEXT("7.1.4 TFL takes the list's -45, +30")));

		const Audio::FDiscreteChannelTypeFamily::FSpeaker* SideLeft = FindSpeaker("Cat:Surround5Dot1", "SL");
		ASSERT_THAT(IsNotNull(SideLeft));
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(SideLeft->AzimuthDegrees, -110.f), TEXT("5.1 SL takes the list's -110")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	TEST_METHOD(GivenDirectionOverridesTheList)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FDiscreteChannelTypeFamily::FSpeaker* TopFrontLeft = FindSpeaker("Cat:Surround5Dot1Dot4", "TFL");
		ASSERT_THAT(IsNotNull(TopFrontLeft));
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(TopFrontLeft->AzimuthDegrees, -30.f), TEXT("5.1.4 TFL keeps its own -30")));

		const Audio::FDiscreteChannelTypeFamily::FSpeaker* SideLeft = FindSpeaker("Cat:Surround7Dot1", "SL");
		ASSERT_THAT(IsNotNull(SideLeft));
		ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(SideLeft->AzimuthDegrees, -90.f), TEXT("7.1 SL keeps its own -90")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	// The WAV common masks put 4-6 channels on the back pair; the count lookup and the beds use the side pair.
	TEST_METHOD(QuadAndFiveXUseTheSidePair)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::IChannelTypeRegistry& Registry = Audio::GetChannelRegistry();
		const TPair<int32, TPair<uint32, FName>> Cases[] =
		{
			{ 4, { 0x603u, "Cat:Quad4Dot0" } },
			{ 5, { 0x607u, "Cat:Surround5Dot0" } },
			{ 6, { 0x60Fu, "Cat:Surround5Dot1" } },
		};
		TArray<FString> Problems;
		for (const TPair<int32, TPair<uint32, FName>>& Case : Cases)
		{
			const uint32 SideMask = Case.Value.Key;
			const FName Bed = Case.Value.Value;
			if (Audio::FChannelAgnosticUtils::FindChannelMaskFromAudioMixerNumChannels(Case.Key) != TOptional<uint32>(SideMask))
			{
				Problems.Add(FString::Printf(TEXT("%d channels are not 0x%X"), Case.Key, SideMask));
			}
			const TSharedPtr<const Audio::FDiscreteChannelTypeFamily> Found = Registry.FindDiscreteChannelFromBitMask(SideMask);
			if (!Found.IsValid() || Found->GetName() != Bed)
			{
				Problems.Add(FString::Printf(TEXT("0x%X -> %s, not %s"), SideMask, Found.IsValid() ? *Found->GetName().ToString() : TEXT("nothing"), *Bed.ToString()));
			}
			const Audio::FDiscreteChannelTypeFamily* BedFormat = FindBed(Bed);
			if (!BedFormat || BedFormat->GetChannelMask() != TOptional<uint32>(SideMask))
			{
				Problems.Add(FString::Printf(TEXT("%s does not export 0x%X"), *Bed.ToString(), SideMask));
			}
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	// Formats don't carry spatialization or role, so every bed takes both from the list.
	TEST_METHOD(SpatializationAndRoleComeFromTheList)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		TArray<FString> Problems;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		for (const FName Name : ShippingBeds)
		{
			const Audio::FDiscreteChannelTypeFamily* Bed = FindBed(Name);
			if (!Bed)
			{
				Problems.Add(FString::Printf(TEXT("%s is not registered"), *Name.ToString()));
				continue;
			}
			for (const Audio::FDiscreteChannelTypeFamily::FSpeaker& Speaker : Bed->GetSpeakerOrder())
			{
				const FCatSpeakerSchema* Listed = Metasound::FindCatSpeaker(Speaker.ID);
				const bool bListedIsLfe = Listed && Listed->Role == ECatSpeakerRole::LFE;
				const bool bIsLfe = Speaker.Role == Audio::FDiscreteChannelTypeFamily::FSpeaker::ERole::LFE;
				if (!Listed || Listed->bIsSpatialized != Speaker.bIsSpatialized || bListedIsLfe != bIsLfe)
				{
					Problems.Add(FString::Printf(TEXT("%s speaker %s"), *Name.ToString(), *Speaker.ID.ToString()));
				}
			}
		}

		const Audio::FDiscreteChannelTypeFamily::FSpeaker* Lfe = FindSpeaker("Cat:Surround5Dot1", "LFE");
		if (!Lfe || Lfe->bIsSpatialized || Lfe->Role != Audio::FDiscreteChannelTypeFamily::FSpeaker::ERole::LFE)
		{
			Problems.Add(TEXT("5.1 LFE is not an unspatialized LFE"));
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	// Authored order is the channel order, so a format listed out of WAV order has no mask, and says so.
	TEST_METHOD(OutOfWavOrderFormatWarnsAndHasNoMask)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		FCatDiscreteDataSchema Schema;
		Schema.Name = TEXT("TestRightThenLeft");
		Schema.BaseType = TEXT("Discrete");
		Schema.FamilyType = TEXT("Discrete");
		Schema.FriendlyName = FText::FromString(TEXT("Test Right Then Left"));
		Schema.Speakers.AddDefaulted_GetRef().ID = TEXT("FR");
		Schema.Speakers.AddDefaulted_GetRef().ID = TEXT("FL");
		const TArray<FCatDiscreteDataSchema> Discrete = { Schema };

		TestRunner->AddExpectedMessagePlain(TEXT("lists its speakers out of WAV channel order"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TArray<FName> RegisteredSpeakers;
		const TArray<FName> Registered = Metasound::RegisterCatSchemas({ Discrete, {}, {}, {} }, RegisteredSpeakers);
		ON_SCOPE_EXIT
		{
			Metasound::UnloadChannelAgnosticDataSchemas(Registered);
		};

		const Audio::FDiscreteChannelTypeFamily* Format = FindBed("Cat:TestRightThenLeft");
		ASSERT_THAT(IsNotNull(Format));
		ASSERT_THAT(IsTrue(Format->GetSpeakerIds() == TArray<FName>{ "FR", "FL" }, TEXT("It keeps its authored order")));
		ASSERT_THAT(IsFalse(Format->GetChannelMask().IsSet(), TEXT("It has no channel mask")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

#if WITH_EDITORONLY_DATA
	// The asset keys each friendly name for localization. A name rebuilt from a string would lose its key.
	TEST_METHOD(FriendlyNameKeepsItsLocalizationKey)
	{
		using namespace Metasound::Test::CatSpeakerListTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FDiscreteChannelTypeFamily* Bed = FindBed("Cat:Surround5Dot1");
		ASSERT_THAT(IsNotNull(Bed));
		const FText FriendlyName = Bed->GetFriendlyName();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(AreEqual(FString(TEXT("5.1")), FriendlyName.ToString()));
		ASSERT_THAT(AreEqual(TOptional<FString>(TEXT("CatChannelSchema")), FTextInspector::GetNamespace(FriendlyName)));
		ASSERT_THAT(AreEqual(TOptional<FString>(TEXT("Surround5Dot1")), FTextInspector::GetKey(FriendlyName)));
	}
#endif // WITH_EDITORONLY_DATA
};

#endif // WITH_DEV_AUTOMATION_TESTS
