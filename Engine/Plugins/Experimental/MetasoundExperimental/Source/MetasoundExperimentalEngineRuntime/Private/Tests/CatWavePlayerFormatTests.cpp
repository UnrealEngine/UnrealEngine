// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundCatWavePlayerFormat.h"

#include "ChannelAgnostic/ChannelAgnosticTranscoding.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundOperatorSettings.h"
#include "Misc/AutomationTest.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::CatWavePlayer::Tests
{
	using EChooser = EMetasoundChannelAgnosticNodeFormatChooser;

	static const FName StereoFormat = "Cat:Stereo2Dot0";
	static const FName SurroundFormat = "Cat:Surround5Dot1";

	/** True once the plugin has loaded the CAT schemas; without them nothing here is meaningful. */
	static bool AreConcreteFormatsRegistered()
	{
		return Audio::GetChannelRegistry().FindConcreteChannel(StereoFormat) != nullptr;
	}

	static int32 NumChannelsOfFormat(const FName InFormat)
	{
		if (const Audio::FChannelTypeFamily* Channel = Audio::GetChannelRegistry().FindConcreteChannel(InFormat))
		{
			return Channel->NumChannels();
		}
		return 0;
	}

	// Custom pins the configured name through verbatim - validation is deliberately elsewhere,
	// so even a nonsense name is returned rather than silently corrected.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatWavePlayerSelectCustom,
		"Audio.Metasound.CatWavePlayer.SelectFormat.Custom",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatWavePlayerSelectCustom::RunTest(const FString&)
	{
		TestEqual(TEXT("Custom returns the configured format"),
			SelectFormatName(EChooser::Custom, SurroundFormat, 2, StereoFormat), SurroundFormat);
		TestEqual(TEXT("Custom does not validate"),
			SelectFormatName(EChooser::Custom, "Cat:NotARealFormat", 2, StereoFormat), FName("Cat:NotARealFormat"));
		return true;
	}

	// Source inherits the environment format, and falls back when there is none. The fallback
	// is the path the automated node sweep takes, since it builds nodes outside a Source.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatWavePlayerSelectSource,
		"Audio.Metasound.CatWavePlayer.SelectFormat.Source",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatWavePlayerSelectSource::RunTest(const FString&)
	{
		TestEqual(TEXT("Source inherits the environment format"),
			SelectFormatName(EChooser::Source, StereoFormat, 0, SurroundFormat), SurroundFormat);
		TestEqual(TEXT("Source with no environment format falls back to the default"),
			SelectFormatName(EChooser::Source, StereoFormat, 0, NAME_None),
			FChannelAgnosticType::GetCatDefaultCatFormat());
		return true;
	}

	// Auto maps the wave's channel count to the layout with exactly that many channels, or to nothing.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatWavePlayerSelectAuto,
		"Audio.Metasound.CatWavePlayer.SelectFormat.Auto",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatWavePlayerSelectAuto::RunTest(const FString&)
	{
		if (!AreConcreteFormatsRegistered())
		{
			AddInfo(TEXT("CAT schemas are not registered; skipping registry-dependent checks."));
			return true;
		}

		TestEqual(TEXT("A 2 channel wave resolves to stereo"), SelectFormatName(EChooser::Auto, NAME_None, 2, NAME_None), StereoFormat);
		TestEqual(TEXT("A 6 channel wave resolves to 5.1"), SelectFormatName(EChooser::Auto, NAME_None, 6, NAME_None), SurroundFormat);

		// Every count from 1 to the decoder maximum maps 1:1 to a layout with exactly that many
		// channels - there is no rounding, and a wave is never described as wider than it is.
		for (int32 Count = 1; Count <= MaxDecoderChannels; ++Count)
		{
			const FName Layout = SelectFormatName(EChooser::Auto, NAME_None, Count, NAME_None);
			TestFalse(FString::Printf(TEXT("A %d channel wave has a layout"), Count), Layout.IsNone());
			TestEqual(FString::Printf(TEXT("A %d channel wave maps to a %d channel layout"), Count, Count),
				NumChannelsOfFormat(Layout), Count);
		}

		// No wave bound yet is a normal editor state, not an error: Auto has nothing to derive from and
		// takes the default. A channel count with no canonical layout returns None instead, which the
		// operator factory turns into a build error rather than a substituted count. 9 is such a count;
		// 12 is not, since that names 7.1.4, though nothing decodes that many yet. A count the decoder
		// cannot handle trips the checkf in ConfigurePlayerFor, so that is not exercisable from here.
		TestEqual(TEXT("No wave bound resolves to the default format"),
			SelectFormatName(EChooser::Auto, NAME_None, 0, NAME_None), FChannelAgnosticType::GetCatDefaultCatFormat());
		TestTrue(TEXT("A channel count with no canonical layout resolves to None"),
			SelectFormatName(EChooser::Auto, NAME_None, 9, NAME_None).IsNone());
		return true;
	}

	// The whole point of validating in the operator factory: TryCreateWriteReference must
	// reject an abstract or unregistered name so the node can fall back with a build error,
	// where CreateNew would assert. If this invariant ever changes, the node needs revisiting.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatWavePlayerFormatValidation,
		"Audio.Metasound.CatWavePlayer.FormatValidation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatWavePlayerFormatValidation::RunTest(const FString&)
	{
		if (!AreConcreteFormatsRegistered())
		{
			AddInfo(TEXT("CAT schemas are not registered; skipping registry-dependent checks."));
			return true;
		}

		// Rejecting an unregistered name logs an error from the data type registry. That is the
		// behaviour under test, so expect the messages rather than failing on them.
		AddExpectedErrorPlain(TEXT("Data type is not registered"), EAutomationExpectedErrorFlags::Contains, 0);

		const FOperatorSettings Settings(48000, 100.0f);

		TestTrue(TEXT("A concrete registered format produces an output buffer"),
			FChannelAgnosticType::TryCreateWriteReference(StereoFormat, Settings).IsSet());

		TestFalse(TEXT("An unregistered format is rejected rather than asserting"),
			FChannelAgnosticType::TryCreateWriteReference("Cat:NotARealFormat", Settings).IsSet());

		// The failure the review called out: a Source publishing an abstract name such as
		// Cat:Stereo instead of the concrete Cat:Stereo2Dot0.
		TestFalse(TEXT("An abstract format is rejected rather than asserting"),
			FChannelAgnosticType::TryCreateWriteReference("Cat:Stereo", Settings).IsSet());

		TestFalse(TEXT("None is rejected rather than asserting"),
			FChannelAgnosticType::TryCreateWriteReference(NAME_None, Settings).IsSet());

		// The fallback the node uses must itself be usable, or the fallback is no fallback.
		TestTrue(TEXT("The default format is usable"),
			FChannelAgnosticType::TryCreateWriteReference(FChannelAgnosticType::GetCatDefaultCatFormat(), Settings).IsSet());
		return true;
	}

	// Why this node transcodes rather than letting FSoundWaveProxyPlayer convert: the player
	// converts by channel COUNT (IConvertDeinterleave), but a CAT format is a named layout.
	// These pairs share a count and mean different speakers, so a count-based path would put
	// audio in the wrong channels. If this ever starts failing, the transcode is no longer
	// optional in a different way - do not "simplify" the node back to count-based conversion.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatWavePlayerLayoutNotDeterminedByCount,
		"Audio.Metasound.CatWavePlayer.LayoutNotDeterminedByChannelCount",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatWavePlayerLayoutNotDeterminedByCount::RunTest(const FString&)
	{
		if (!AreConcreteFormatsRegistered())
		{
			AddInfo(TEXT("CAT schemas are not registered; skipping registry-dependent checks."));
			return true;
		}

		// Stereo2Dot0 is FL/FR; Mono1Dot1 is FC/LFE. Both two channels.
		const int32 StereoChannels = NumChannelsOfFormat(StereoFormat);
		const int32 MonoDot1Channels = NumChannelsOfFormat("Cat:Mono1Dot1");
		if (MonoDot1Channels > 0)
		{
			TestEqual(TEXT("Stereo2Dot0 is two channels"), StereoChannels, 2);
			TestEqual(TEXT("Mono1Dot1 is also two channels"), MonoDot1Channels, 2);
		}
		else
		{
			AddInfo(TEXT("Cat:Mono1Dot1 is not registered in this configuration."));
		}

		// Quad4Dot0Side is FL/FR/SL/SR at +-90; Quad4Dot0Back is FL/FR/BL/BR at +-150.
		const int32 SideChannels = NumChannelsOfFormat("Cat:Quad4Dot0Side");
		const int32 BackChannels = NumChannelsOfFormat("Cat:Quad4Dot0Back");
		if (SideChannels > 0 && BackChannels > 0)
		{
			TestEqual(TEXT("Both quad layouts are four channels"), SideChannels, BackChannels);
		}

		// The node depends on resolving a transcoder between layouts that share a channel count.
		// Without one, count-based conversion would be the only option available.
		if (MonoDot1Channels > 0)
		{
			const Audio::IChannelTypeRegistry& Registry = Audio::GetChannelRegistry();
			const Audio::FChannelTypeFamily* From = Registry.FindConcreteChannel(StereoFormat);
			const Audio::FChannelTypeFamily* To = Registry.FindConcreteChannel("Cat:Mono1Dot1");
			if (From && To)
			{
				Audio::ChannelAgnosticTranscoder::FTranscoder Transcoder = Audio::FTranscoderResolver::Resolve(*From,
					{
						.ToType = *To,
						.TranscodeMethod = Audio::EChannelTranscodeMethod::MixUpOrDown,
						.MixMethod = Audio::EChannelMapMonoUpmixMethod::FullVolume
					});
				TestTrue(TEXT("A transcoder resolves between two same-count layouts"), static_cast<bool>(Transcoder));
			}
		}

		// The source interpretation must stay well defined: a two channel wave is read as
		// Stereo2Dot0, never as Mono1Dot1, and the transcoder handles any difference from there.
		TestEqual(TEXT("A two channel source is interpreted as Stereo2Dot0"),
			SelectFormatName(EChooser::Auto, NAME_None, 2, NAME_None), StereoFormat);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
