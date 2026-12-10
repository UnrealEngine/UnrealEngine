// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"

#include "VerseInput.Input.gen.h"

#define UE_API VERSEINPUT_API

namespace verse
{
	class player;
	class player_input;	

	namespace Input
	{
		/**
		 * Adds the given input asset to the asset replication list. Calling this is required to use
		 * input_action's in verse.
		 */
		UE_API TNonNullPtr<verse::input_action> MakeInputAsset(
			TNonNullPtr<verse::input_action> Asset,
			verse::string const& Path);

		UE_API TOptional<TNonNullPtr<verse::player_input>> GetPlayerInput(TNonNullPtr<verse::player> Player);
	}
}

#undef UE_API