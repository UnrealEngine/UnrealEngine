// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::Audio::WidgetToolkit
{
	// What an envelope provider measures across the source's channels.
	enum class EAudioToolkitEnvelopeChannelMode : uint8
	{
		// One level for the whole signal: the loudest channel of each window.
		Combined,

		// One level per channel, in the source's channel order.
		PerChannel
	};
}
