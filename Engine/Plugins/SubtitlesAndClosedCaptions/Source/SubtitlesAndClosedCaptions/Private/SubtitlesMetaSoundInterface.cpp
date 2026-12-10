// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubtitlesMetaSoundInterface.h"

#include "AudioParameter.h"
#include "MetasoundDataReference.h"
#include "MetasoundPrimitives.h"
#include "MetasoundSource.h"
#include "MetasoundWave.h"
#include "Templates/SharedPointer.h"

#define LOCTEXT_NAMESPACE "SubtitlesAndClosedCaptions"

#define AUDIO_PARAMETER_INTERFACE_NAMESPACE "UE.Subtitles"

namespace SubtitlesMetaSoundInterface
{
	namespace Outputs
	{
		const FName SubtitleWave = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Subtitle Wave");
		const FName IsSubtitleAudible = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Is Subtitle Audible");
	}

	const FMetasoundFrontendVersion& GetVersion()
	{
		static const FMetasoundFrontendVersion Version = { AUDIO_PARAMETER_INTERFACE_NAMESPACE, { 1, 0 } };
		return Version;
	}

	Audio::FParameterInterfacePtr CreateInterface()
	{
		using namespace Metasound;

		struct FInterface : public Audio::FParameterInterface
		{
			// Qualified: unqualified GetVersion() would find the inherited FParameterInterface::GetVersion.
			FInterface()
				: FParameterInterface(SubtitlesMetaSoundInterface::GetVersion().Name, SubtitlesMetaSoundInterface::GetVersion().Number.ToInterfaceVersion())
			{
				constexpr bool bIsModifiable = true;
				constexpr bool bIsDefault = false;	// Opt-in: subtitles are only reported if the author asks for it.
				UClassOptions = TArray<FClassOptions>
				{
					{ UMetaSoundSource::StaticClass()->GetClassPathName(), bIsModifiable, bIsDefault }
				};

				Outputs =
				{
					{
						LOCTEXT("SubtitleWave", "Subtitle Wave"),
						LOCTEXT("SubtitleWaveDescription", "The wave whose subtitles should be displayed. Connect the same wave that feeds the Wave Player."),
						GetMetasoundDataTypeName<FWaveAsset>(),
						Outputs::SubtitleWave,
						LOCTEXT("SubtitleWaveWarning", "\"Subtitle Wave\" should be connected, or this MetaSound will never display a subtitle.")
					},
					{
						LOCTEXT("IsSubtitleAudible", "Is Subtitle Audible"),
						LOCTEXT("IsSubtitleAudibleDescription", "Whether that wave is producing audible audio. Connect the Wave Player's \"Is Playing Audio\" output so the subtitle waits for the wave to finish decoding."),
						GetMetasoundDataTypeName<bool>(),
						Outputs::IsSubtitleAudible,
						LOCTEXT("IsSubtitleAudibleWarning", "\"Is Subtitle Audible\" should be connected, or this MetaSound will never display a subtitle.")
					}
				};

#if WITH_EDITOR
				Description = LOCTEXT("UE.Subtitles.Description",
					"Reports which SoundWave this MetaSound is currently playing to the subtitle system, so that wave's "
					"subtitles are displayed while it is audible.\n"
					"Without this interface a MetaSound never sends subtitle data to the game thread, no matter what its "
					"waves contain.");
#endif // WITH_EDITOR
			}
		};

		return MakeShared<FInterface>();
	}

	void RegisterInterface()
	{
		Audio::IAudioParameterInterfaceRegistry::Get().RegisterInterface(CreateInterface());
	}
}

#undef AUDIO_PARAMETER_INTERFACE_NAMESPACE
#undef LOCTEXT_NAMESPACE
