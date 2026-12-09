// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioModulationInsightsQueryTypes.h"
#include "AudioModulationInsightsQueryUtils.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Queries/AudioInsightsQueryUtils.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace AudioModulationInsights::QueryTestsPrivate
{
	const FString MusicBusPath    = TEXT("/Game/Audio/CB_Music.CB_Music");
	const FString MusicBusName    = TEXT("CB_Music");
	const FString DuckingMixPath  = TEXT("/Game/Audio/CBM_Ducking.CBM_Ducking");
	const FString MusicSubmixPath = TEXT("/Game/Audio/SM_Music.SM_Music");
	const FString MusicSubmixName = TEXT("SM_Music");
	const FString VolumeName      = TEXT("Volume");
} // namespace AudioModulationInsights::QueryTestsPrivate


BEGIN_DEFINE_SPEC(FAudioModulationInsightsModulatorQuerySpec, "Audio.ModulationInsights.Queries.Modulators", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FAudioModulationInsightsModulatorQuerySpec)

void FAudioModulationInsightsModulatorQuerySpec::Define()
{
	using namespace AudioModulationInsights::Queries;
	using namespace AudioModulationInsights::QueryTestsPrivate;
	using namespace UE::Audio::Insights::Queries;

	Describe("MatchesModulatorFilter", [this]()
	{
		constexpr int64 ModulatorId = 42;
		constexpr EAudioModulationInsightsModulatorType ControlBus = EAudioModulationInsightsModulatorType::ControlBus;

		It("matches everything with an empty filter", [this]()
		{
			TestTrue(TEXT("empty filter"), MatchesModulatorFilter(FAudioModulationInsightsModulatorFilter(), MusicBusPath, MusicBusName, ModulatorId, ControlBus));
		});

		It("matches modulator types", [this]()
		{
			FAudioModulationInsightsModulatorFilter Filter;

			Filter.ModulatorTypes = { EAudioModulationInsightsModulatorType::Generator, ControlBus };

			TestTrue(TEXT("listed type"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));

			Filter.ModulatorTypes = { EAudioModulationInsightsModulatorType::ControlBusMix };

			TestFalse(TEXT("other type"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));
		});

		It("matches modulator ids", [this]()
		{
			FAudioModulationInsightsModulatorFilter Filter;

			Filter.ModulatorIds = { 7, ModulatorId };

			TestTrue(TEXT("listed id"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));

			Filter.ModulatorIds = { 7 };

			TestFalse(TEXT("other id"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));
		});

		It("applies the shared asset path and name fields as well", [this]()
		{
			FAudioModulationInsightsModulatorFilter Filter;

			Filter.ModulatorIds = { ModulatorId };
			Filter.AssetPaths   = { DuckingMixPath };

			TestFalse(TEXT("id matches, path does not"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));

			Filter.AssetPaths = { MusicBusPath };

			TestTrue(TEXT("id and path match"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));

			Filter.NameContains = TEXT("music");

			TestTrue(TEXT("name contains, any case"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));

			Filter.NameContains = TEXT("Ducking");

			TestFalse(TEXT("name does not contain"), MatchesModulatorFilter(Filter, MusicBusPath, MusicBusName, ModulatorId, ControlBus));
		});
	});

	It("names history series after the parameter enum values", [this]()
	{
		TestEqual(TEXT("value"), GetParameterName(EAudioModulationInsightsModulatorParameter::Value), FName("Value"));
		TestEqual(TEXT("is bypassed"), GetParameterName(EAudioModulationInsightsModulatorParameter::IsBypassed), FName("IsBypassed"));
	});
}

BEGIN_DEFINE_SPEC(FAudioModulationInsightsDestinationQuerySpec, "Audio.ModulationInsights.Queries.Destinations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
END_DEFINE_SPEC(FAudioModulationInsightsDestinationQuerySpec)

void FAudioModulationInsightsDestinationQuerySpec::Define()
{
	using namespace AudioModulationInsights::Queries;
	using namespace AudioModulationInsights::QueryTestsPrivate;
	using namespace UE::Audio::Insights::Queries;

	Describe("MatchesDestinationFilter", [this]()
	{
		constexpr int64 DestinationId = 42;

		It("matches everything with an empty filter", [this]()
		{
			TestTrue(TEXT("empty filter"), MatchesDestinationFilter(FAudioModulationInsightsDestinationFilter(), MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));
		});

		It("matches destination names exactly, ignoring case", [this]()
		{
			FAudioModulationInsightsDestinationFilter Filter;

			Filter.DestinationNames = { TEXT("Pitch"), TEXT("volume") };

			TestTrue(TEXT("listed name"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));

			Filter.DestinationNames = { TEXT("Vol") };

			TestFalse(TEXT("partial name"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));
		});

		It("matches destination ids", [this]()
		{
			FAudioModulationInsightsDestinationFilter Filter;

			Filter.DestinationIds = { 7, DestinationId };

			TestTrue(TEXT("listed id"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));

			Filter.DestinationIds = { 7 };

			TestFalse(TEXT("other id"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));
		});

		It("applies the shared asset path and name fields to the owner", [this]()
		{
			FAudioModulationInsightsDestinationFilter Filter;

			Filter.AssetPaths = { MusicBusPath };

			TestFalse(TEXT("other owner path"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));

			Filter.AssetPaths = { MusicSubmixPath };

			TestTrue(TEXT("owner path"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));

			Filter.NameContains = VolumeName;

			TestFalse(TEXT("destination name is not the owner name"), MatchesDestinationFilter(Filter, MusicSubmixPath, MusicSubmixName, VolumeName, DestinationId));
		});
	});

	It("names history series after the owner and the destination", [this]()
	{
		TestEqual(TEXT("series display name"), MakeDestinationSeriesDisplayName(MusicSubmixName, VolumeName), FString(TEXT("SM_Music (Volume)")));
	});

	It("names history series after the parameter enum values", [this]()
	{
		TestEqual(TEXT("value"), GetParameterName(EAudioModulationInsightsDestinationParameter::Value), FName("Value"));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
