// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IAudioParameterInterfaceRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "UObject/NameTypes.h"

#define UE_API SUBTITLESANDCLOSEDCAPTIONS_API

/*
*	The "UE.Subtitles" MetaSound Interface.
*
*	Declaring it permits a MetaSound Source to report wave playback for subtitling: USubtitlesAudioSubsystem
*	only attaches output analyzers to sources that declare it, so a source without it produces no
*	render-thread-to-game-thread traffic at all.
*
*	Route the wave feeding a Wave Player to "Subtitle Wave", and that Wave Player's "Is Playing Audio" output
*	to "Is Subtitle Audible". Or create the MetaSound from the subtitled dialogue template, which does both.
*
*	Both are values rather than triggers deliberately: watchers are attached once the sound is already
*	rendering, and a value analyzer reports its current value on first execute where a trigger would have
*	been missed.
*/
namespace SubtitlesMetaSoundInterface
{
	namespace Outputs
	{
		// The wave to subtitle. Read in C++ only; FMetaSoundOutput carries it but Blueprint access covers
		// only core types.
		UE_API const extern FName SubtitleWave;

		// Whether that wave is currently producing audible, decoded audio.
		UE_API const extern FName IsSubtitleAudible;
	}

	UE_API const FMetasoundFrontendVersion& GetVersion();

	UE_API Audio::FParameterInterfacePtr CreateInterface();

	// Called on module startup. MetaSound picks the interface up via RegisterExternalInterfaces.
	UE_API void RegisterInterface();
}

#undef UE_API
