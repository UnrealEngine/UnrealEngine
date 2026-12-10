// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixer.h"
#include "CoreTypes.h"
#include "MetasoundChannelAgnosticAutoTypes.h"
#include "UObject/NameTypes.h"

namespace Metasound::CatWavePlayer
{
	// Currently this is the most channels that the decoder can do.
	static constexpr int32 MaxDecoderChannels = AUDIO_MIXER_MAX_OUTPUT_CHANNELS;

	/**
	 * The crux of the format-choosing logic: which format the configuration asks for.
	 *
	 * Deliberately does no validation - the caller validates, so an unusable name falls back with
	 * a build error instead of asserting. A Source choice with no environment format resolves to
	 * the default. The environment only carries a format when the source's output is Channel Agnostic,
	 * so that's the normal case in any other source.
	 *
	 * Non-static, and declared here rather than kept local to the node, so the format decisions
	 * can be unit tested without an asset. See Private/Tests/CatWavePlayerFormatTests.cpp.
	 */
	FName SelectFormatName(
		const EMetasoundChannelAgnosticNodeFormatChooser InChooser,
		const FName InCustomFormat,
		const int32 InWaveNumChannels,
		const FName InSourceFormatName);
}
