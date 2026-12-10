// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Algo/Find.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundPolymorphic.h"
#include "TypeFamily/ChannelTypeFamily.h"

namespace Metasound::Test::CatFormatSetTests
{
	// The C++ family roots, which the schema set doesn't own.
	static const FName RootNames[] = { "Cat", "Cat:Discrete", "Cat:Soundfield", "Cat:Composite" };

	static const FName ShippingSchemaNames[] =
	{
		"Cat:Mono1Dot0", "Cat:Stereo2Dot0", "Cat:Stereo2Dot1", "Cat:Surround3Dot0", "Cat:Quad4Dot0",
		"Cat:Surround5Dot0", "Cat:Surround5Dot1", "Cat:Surround5Dot1Dot2", "Cat:Surround5Dot1Dot4",
		"Cat:Surround7Dot0", "Cat:Surround7Dot1", "Cat:Surround7Dot1Dot2", "Cat:Surround7Dot1Dot4",
		"Cat:Ambisonics", "Cat:AmbisonicsOrder1", "Cat:AmbisonicsOrder2", "Cat:AmbisonicsOrder3", "Cat:AmbisonicsOrder4",
		"Cat:AmbisonicsOrder5", "Cat:AmbisonicsOrder6", "Cat:AmbisonicsOrder7",
		"Cat:CompositePlaceholder",
	};

	static TArray<FName> GetSpeakerIds(const FName InFormat)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FChannelTypeFamily* Format = Audio::GetChannelRegistry().FindChannel(InFormat);
		const Audio::FDiscreteChannelTypeFamily* Discrete = Format ? Format->Cast<Audio::FDiscreteChannelTypeFamily>() : nullptr;
		return Discrete ? Discrete->GetSpeakerIds() : TArray<FName>();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	// Channel drop keeps the speakers two formats share by ID, so a narrower bed has to be a subset of a wider one.
	static FString FindMissingSpeakers(const FName InNarrow, const FName InWide)
	{
		const TArray<FName> Narrow = GetSpeakerIds(InNarrow);
		const TArray<FName> Wide = GetSpeakerIds(InWide);
		if (Narrow.IsEmpty() || Wide.IsEmpty())
		{
			return FString::Printf(TEXT("%s or %s has no speakers"), *InNarrow.ToString(), *InWide.ToString());
		}

		TArray<FString> Missing;
		for (const FName Id : Narrow)
		{
			if (!Wide.Contains(Id))
			{
				Missing.Add(Id.ToString());
			}
		}
		return Missing.IsEmpty() ? FString() : FString::Printf(TEXT("%s lacks %s from %s"), *InWide.ToString(),
			*FString::Join(Missing, TEXT(", ")), *InNarrow.ToString());
	}
} // namespace Metasound::Test::CatFormatSetTests

TEST_CLASS(MetasoundCatFormatSetTests, "Audio.Metasound.Cat.FormatSet")
{
	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
	}

	TEST_METHOD(ShippingSetIsRegistered)
	{
		using namespace Metasound::Test::CatFormatSetTests;

		TArray<FName> Registered;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		for (const TSharedRef<const Audio::FChannelTypeFamily>& Format : Audio::GetChannelRegistry().GetAllChannelFormats())
		{
			if (!Algo::Find(RootNames, Format->GetName()))
			{
				Registered.Add(Format->GetName());
			}
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		TArray<FString> Problems;
		for (const FName Name : ShippingSchemaNames)
		{
			if (!Registered.Contains(Name))
			{
				Problems.Add(FString::Printf(TEXT("missing %s"), *Name.ToString()));
			}
		}
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));

		// A project can register formats of its own, so extras are reported rather than failed.
		for (const FName Name : Registered)
		{
			if (!Algo::Find(ShippingSchemaNames, Name))
			{
				AddInfo(FString::Printf(TEXT("Registered beyond the shipping set: %s"), *Name.ToString()));
			}
		}
	}

	// The default names are what node code types; a typo there would name a format the schema set never registers.
	TEST_METHOD(EveryDefaultFormatNameIsRegistered)
	{
		using namespace Metasound::Test::CatFormatSetTests;
		using namespace Metasound;

		const FName Abstracts[] =
		{
			FDiscreteChannelAgnosticType::GetRegisteredTypeName(),
			FSoundfieldChannelAgnosticType::GetRegisteredTypeName(),
			FCompositeChannelAgnosticType::GetRegisteredTypeName(),
		};
		const FName Concretes[] =
		{
			FDiscreteChannelAgnosticType::GetDefaultCatFormatName(),
			FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName(),
			FSoundfieldChannelAgnosticType::GetDefaultCatFormatName(),
			FCompositeChannelAgnosticType::GetDefaultCatFormatName(),
		};

		TArray<FString> Problems;
		const Metasound::Frontend::IDataTypeRegistry& Registry = Metasound::Frontend::IDataTypeRegistry::Get();
		auto Check = [&Problems, &Registry](const FName InName, const bool bInExpectAbstract)
		{
			Metasound::Frontend::FDataTypeRegistryInfo Info;
			if (!Algo::Find(ShippingSchemaNames, InName) && !Algo::Find(RootNames, InName))
			{
				Problems.Add(FString::Printf(TEXT("%s is not a shipped name"), *InName.ToString()));
			}
			else if (!Registry.IsRegistered(InName) || !Registry.GetDataTypeInfo(InName, Info))
			{
				Problems.Add(FString::Printf(TEXT("%s is not registered"), *InName.ToString()));
			}
			else if (Info.bIsAbstract != bInExpectAbstract)
			{
				Problems.Add(FString::Printf(TEXT("%s is %s"), *InName.ToString(), Info.bIsAbstract ? TEXT("abstract") : TEXT("concrete")));
			}
		};
		for (const FName Name : Abstracts)
		{
			Check(Name, true);
		}
		for (const FName Name : Concretes)
		{
			Check(Name, false);
		}
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	TEST_METHOD(EveryBedSitsDirectlyUnderDiscrete)
	{
		using namespace Metasound::Test::CatFormatSetTests;

		TArray<FString> Problems;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::IChannelTypeRegistry& Registry = Audio::GetChannelRegistry();
		for (const FName Name : ShippingSchemaNames)
		{
			const Audio::FChannelTypeFamily* Format = Registry.FindChannel(Name);
			if (!Format || !Format->Cast<Audio::FDiscreteChannelTypeFamily>())
			{
				continue;
			}
			const Audio::FTypeFamily* Parent = Format->GetParent();
			if (Format->IsAbstract() || !Parent || Parent->GetName() != FName("Cat:Discrete"))
			{
				Problems.Add(FString::Printf(TEXT("%s is %s under %s"), *Name.ToString(), Format->IsAbstract() ? TEXT("abstract") : TEXT("concrete"),
					Parent ? *Parent->GetName().ToString() : TEXT("nothing")));
			}
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	TEST_METHOD(CompositeResolvesToThePlaceholder)
	{
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		const Metasound::Frontend::IDataTypeRegistryEntry* Entry = Metasound::Frontend::IDataTypeRegistry::Get().FindDefaultConcreteDataType("Cat:Composite");
		PRAGMA_ENABLE_INTERNAL_WARNINGS
		ASSERT_THAT(IsNotNull(Entry));
		ASSERT_THAT(AreEqual(FName("Cat:CompositePlaceholder"), Entry->GetDataTypeInfo().DataTypeName));
	}

	// A higher order casts down by dropping its upper ACN channels, never up.
	TEST_METHOD(AmbisonicOrdersCastDownTheChain)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Metasound::IsCastable("Cat:AmbisonicsOrder3", "Cat:AmbisonicsOrder1")));
		ASSERT_THAT(IsTrue(Metasound::IsCastable("Cat:AmbisonicsOrder7", "Cat:AmbisonicsOrder6")));
		ASSERT_THAT(IsTrue(Metasound::IsCastable("Cat:AmbisonicsOrder7", "Cat:Ambisonics")));
		ASSERT_THAT(IsFalse(Metasound::IsCastable("Cat:AmbisonicsOrder1", "Cat:AmbisonicsOrder3")));
		ASSERT_THAT(IsFalse(Metasound::IsCastable("Cat:AmbisonicsOrder1", "Cat:Discrete")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	TEST_METHOD(NarrowerBedsAreSubsetsOfWiderOnes)
	{
		using namespace Metasound::Test::CatFormatSetTests;

		const TPair<FName, FName> Pairs[] =
		{
			{ "Cat:Mono1Dot0", "Cat:Surround3Dot0" },
			{ "Cat:Stereo2Dot0", "Cat:Stereo2Dot1" },
			{ "Cat:Stereo2Dot0", "Cat:Surround3Dot0" },
			{ "Cat:Stereo2Dot0", "Cat:Quad4Dot0" },
			{ "Cat:Quad4Dot0", "Cat:Surround5Dot0" },
			{ "Cat:Surround5Dot0", "Cat:Surround5Dot1" },
			{ "Cat:Surround5Dot1", "Cat:Surround5Dot1Dot2" },
			{ "Cat:Surround5Dot1Dot2", "Cat:Surround5Dot1Dot4" },
			{ "Cat:Surround7Dot0", "Cat:Surround7Dot1" },
			{ "Cat:Surround7Dot1", "Cat:Surround7Dot1Dot2" },
			{ "Cat:Surround7Dot1Dot2", "Cat:Surround7Dot1Dot4" },
		};

		TArray<FString> Problems;
		for (const TPair<FName, FName>& Pair : Pairs)
		{
			const FString Missing = FindMissingSpeakers(Pair.Key, Pair.Value);
			if (!Missing.IsEmpty())
			{
				Problems.Add(Missing);
			}
		}
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	// ChannelEnum order is the WAV mask's, which puts the back pair before the side pair.
	TEST_METHOD(SevenOneFourIsInWaveOrder)
	{
		using namespace Metasound::Test::CatFormatSetTests;

		const TArray<FName> Expected = { "FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR", "TFL", "TFR", "TBL", "TBR" };
		ASSERT_THAT(IsTrue(GetSpeakerIds("Cat:Surround7Dot1Dot4") == Expected));
	}

	// The common WAV masks put quad and 5.x on the back pair; the beds put them on the sides.
	TEST_METHOD(ChannelCountsResolveToTheBeds)
	{
		const TPair<int32, FName> Cases[] =
		{
			{ 1, "Cat:Mono1Dot0" }, { 2, "Cat:Stereo2Dot0" }, { 3, "Cat:Stereo2Dot1" }, { 4, "Cat:Quad4Dot0" },
			{ 5, "Cat:Surround5Dot0" }, { 6, "Cat:Surround5Dot1" }, { 7, "Cat:Surround7Dot0" }, { 8, "Cat:Surround7Dot1" },
			{ 12, "Cat:Surround7Dot1Dot4" },
		};

		TArray<FString> Problems;
		for (const TPair<int32, FName>& Case : Cases)
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const TSharedPtr<const Audio::FDiscreteChannelTypeFamily> Format = Audio::FChannelAgnosticUtils::FindDiscreteFormatFromNumChannels(Case.Key);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			const FName Found = Format ? Format->GetName() : FName();
			if (Found != Case.Value)
			{
				Problems.Add(FString::Printf(TEXT("%d channels -> %s, not %s"), Case.Key, *Found.ToString(), *Case.Value.ToString()));
			}
		}
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
