// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"

#define UE_API HARMONIXMETASOUND_API

namespace HarmonixMetasound
{
	namespace MusicAssetInterface
	{
		UE_API const FMetasoundFrontendVersion& GetVersion();
		UE_API Audio::FParameterInterfacePtr CreateInterface();

		UE_API const extern FMetasoundFrontendVersion FrontendVersion;
		UE_API const extern FLazyName PlayIn;
		UE_API const extern FLazyName PauseIn;
		UE_API const extern FLazyName ContinueIn;
		UE_API const extern FLazyName StopIn;
		UE_API const extern FLazyName KillIn;
		UE_API const extern FLazyName SeekIn;
		UE_API const extern FLazyName SeekTargetSecondsIn;
		UE_API const extern FLazyName MidiClockOut;
	}

	// Module startup only; deliberately not exported.
	void RegisterHarmonixMetasoundMusicInterfaces();
}

#undef UE_API
