// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
