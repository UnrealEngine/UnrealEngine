// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "TypeFamily/ChannelTypeFamily.h"

namespace Metasound::Test::CatFormatOptionsTests
{
	// Shipping formats in dropdown order: discrete by channel count (name breaks ties), then the ambisonic orders.
	static const FName ExpectedOrder[] =
	{
		"Cat:Mono1Dot0", "Cat:Stereo2Dot0", "Cat:Stereo2Dot1", "Cat:Surround3Dot0", "Cat:Quad4Dot0", "Cat:Surround5Dot0",
		"Cat:Surround5Dot1", "Cat:Surround7Dot0", "Cat:Surround5Dot1Dot2", "Cat:Surround7Dot1", "Cat:Surround5Dot1Dot4",
		"Cat:Surround7Dot1Dot2", "Cat:Surround7Dot1Dot4",
		"Cat:AmbisonicsOrder1", "Cat:AmbisonicsOrder2", "Cat:AmbisonicsOrder3", "Cat:AmbisonicsOrder4",
		"Cat:AmbisonicsOrder5", "Cat:AmbisonicsOrder6", "Cat:AmbisonicsOrder7",
	};

	static TArray<FPropertyTextFName> MakeAllOptions()
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return Audio::FChannelAgnosticUtils::MakeFormatOptions([](const Audio::FChannelTypeFamily&) { return true; });
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	static const FPropertyTextFName* FindOption(const TArray<FPropertyTextFName>& InOptions, const FName InFormat)
	{
		return InOptions.FindByPredicate([InFormat](const FPropertyTextFName& Option) { return Option.ValueString == InFormat; });
	}
} // namespace Metasound::Test::CatFormatOptionsTests

TEST_CLASS(MetasoundCatFormatOptionsTests, "Audio.Metasound.Cat.FormatOptions")
{
	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
	}

	// Other registered formats (test schemas) may sit between them, so this checks the shipping ones keep their relative order.
	TEST_METHOD(ShippingFormatsAreGroupedAndSortedByChannelCount)
	{
		using namespace Metasound::Test::CatFormatOptionsTests;

		const TArray<FPropertyTextFName> Options = MakeAllOptions();
		int32 PreviousIndex = INDEX_NONE;
		FName PreviousFormat;
		for (const FName Format : ExpectedOrder)
		{
			const int32 Index = Options.IndexOfByPredicate([Format](const FPropertyTextFName& Option) { return Option.ValueString == Format; });
			ASSERT_THAT(IsTrue(Index != INDEX_NONE, *FString::Printf(TEXT("%s is offered"), *Format.ToString())));
			ASSERT_THAT(IsTrue(Index > PreviousIndex, *FString::Printf(TEXT("%s comes after %s"), *Format.ToString(), *PreviousFormat.ToString())));
			PreviousIndex = Index;
			PreviousFormat = Format;
		}
	}

	TEST_METHOD(EveryOptionIsOrderedByFamilyThenChannelCount)
	{
		using namespace Metasound::Test::CatFormatOptionsTests;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		auto GetGroup = [](const Audio::FChannelTypeFamily& Format) -> int32
		{
			if (Format.Cast<Audio::FDiscreteChannelTypeFamily>())
			{
				return 0;
			}
			return Format.Cast<Audio::FSoundfieldChannelTypeFamily>() ? 1 : 2;
		};

		const TArray<FPropertyTextFName> Options = MakeAllOptions();
		for (int32 Index = 1; Index < Options.Num(); ++Index)
		{
			const Audio::FChannelTypeFamily* Previous = Audio::GetChannelRegistry().FindChannel(Options[Index - 1].ValueString);
			const Audio::FChannelTypeFamily* Current = Audio::GetChannelRegistry().FindChannel(Options[Index].ValueString);
			if (Previous == nullptr || Current == nullptr)
			{
				ASSERT_FAIL(TEXT("Every option names a registered format"));
			}

			const int32 PreviousGroup = GetGroup(*Previous);
			const int32 CurrentGroup = GetGroup(*Current);
			const bool bIsOrdered = PreviousGroup != CurrentGroup ? PreviousGroup < CurrentGroup
				: Previous->NumChannels() != Current->NumChannels() ? Previous->NumChannels() < Current->NumChannels()
				: Previous->GetName().LexicalLess(Current->GetName());
			ASSERT_THAT(IsTrue(bIsOrdered,
				*FString::Printf(TEXT("%s sorts before %s"), *Previous->GetName().ToString(), *Current->GetName().ToString())));
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

#if WITH_EDITORONLY_DATA
	// The count is appended to the label only, so saved assets keep the type names they were saved with.
	TEST_METHOD(LabelsCarryTheChannelCount)
	{
		using namespace Metasound::Test::CatFormatOptionsTests;

		const TArray<FPropertyTextFName> Options = MakeAllOptions();
		const TPair<FName, FString> Expected[] =
		{
			{ "Cat:Mono1Dot0", TEXT("Mono (1)") },
			{ "Cat:Surround5Dot1", TEXT("5.1 (6)") },
			{ "Cat:Surround7Dot1Dot4", TEXT("7.1.4 (12)") },
			{ "Cat:AmbisonicsOrder1", TEXT("1st Order Ambisonics (4)") },
			{ "Cat:AmbisonicsOrder2", TEXT("2nd Order Ambisonics (9)") },
			{ "Cat:AmbisonicsOrder3", TEXT("3rd Order Ambisonics (16)") },
			{ "Cat:AmbisonicsOrder7", TEXT("7th Order Ambisonics (64)") },
			{ "Cat:Ambisonics", TEXT("Ambisonics") },
		};
		for (const TPair<FName, FString>& Pair : Expected)
		{
			const FPropertyTextFName* Option = FindOption(Options, Pair.Key);
			if (Option == nullptr)
			{
				ASSERT_FAIL(*FString::Printf(TEXT("%s is offered"), *Pair.Key.ToString()));
			}
			ASSERT_THAT(AreEqual(Pair.Value, Option->DisplayName.ToString()));
		}
	}
#endif // WITH_EDITORONLY_DATA

	// Its schema hides it from users, but it stays registered so graphs that use it still load.
	TEST_METHOD(CompositeIsHiddenFromDropdowns)
	{
		using namespace Metasound::Test::CatFormatOptionsTests;

		ASSERT_THAT(IsNull(FindOption(MakeAllOptions(), "Cat:CompositePlaceholder"), TEXT("The dropdown leaves composite out")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FChannelTypeFamily* Composite = Audio::GetChannelRegistry().FindChannel("Cat:CompositePlaceholder");
		ASSERT_THAT(IsNotNull(Composite, TEXT("Composite is still registered")));
		ASSERT_THAT(IsTrue(Composite->IsHiddenInEditor(), TEXT("Its schema marks it hidden")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
