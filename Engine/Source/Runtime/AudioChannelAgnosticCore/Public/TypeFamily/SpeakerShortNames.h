// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixerChannel.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "SpeakerShortNames.generated.h"

/**
 * A Comprehensive Short form Speaker enumeration. One speaker per WAV channel-mask position, in mask order, then the
 * sentinels. FOREACH_ENUM_ESPEAKERSHORTNAMES lists the sentinels too, and DefaultChannel aliases FL, so a switch built
 * from it has a duplicate case.
 */
UENUM()
enum class ESpeakerShortNames : uint32
{
	FL = EAudioMixerChannel::FrontLeft,				// Front Left
	FR = EAudioMixerChannel::FrontRight,			// Front Right
	FC = EAudioMixerChannel::FrontCenter,			// Front Center
	LFE = EAudioMixerChannel::LowFrequency,			// Low-Frequency Effects (Subwoofer)
	BL = EAudioMixerChannel::BackLeft,				// Back Left
	BR = EAudioMixerChannel::BackRight,				// Back Right
	FLC = EAudioMixerChannel::FrontLeftOfCenter,	// Front Left Center
	FRC = EAudioMixerChannel::FrontRightOfCenter,	// Front Right Center
	BC = EAudioMixerChannel::BackCenter,			// Back Center
	SL = EAudioMixerChannel::SideLeft,				// Side Left
	SR = EAudioMixerChannel::SideRight,				// Side Right
	TC = EAudioMixerChannel::TopCenter,				// Top Center
	TFL = EAudioMixerChannel::TopFrontLeft,			// Top Front Left
	TFC = EAudioMixerChannel::TopFrontCenter,		// Top Front Center
	TFR = EAudioMixerChannel::TopFrontRight,		// Top Front Right
	TBL = EAudioMixerChannel::TopBackLeft,			// Top Back Left
	TBC = EAudioMixerChannel::TopBackCenter,		// Top Back Center
	TBR = EAudioMixerChannel::TopBackRight,			// Top Back Right

	NumChannels = EAudioMixerChannel::ChannelTypeCount UMETA(Hidden),
	DefaultChannel = EAudioMixerChannel::DefaultChannel UMETA(Hidden),
	Unknown = EAudioMixerChannel::Unknown UMETA(Hidden)
};

AUDIOCHANNELAGNOSTICCORE_API const TCHAR* LexToString(const ESpeakerShortNames InSpeaker);
AUDIOCHANNELAGNOSTICCORE_API FName LexToName(const ESpeakerShortNames InSpeaker);
AUDIOCHANNELAGNOSTICCORE_API TOptional<ESpeakerShortNames> NameToShortSpeakerName(const FName InName);
AUDIOCHANNELAGNOSTICCORE_API uint32 ShortNamesToChannelMask(const TArray<ESpeakerShortNames>& InChannels);
