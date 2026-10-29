// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "UObject/NameTypes.h"

namespace UE::CharacterEditTools
{
	/**
	 * Name of the "Character Creation" Message Log listing, registered by the CharacterEditToolsEditor module.
	 * Shared by every Character Creation tool and host (e.g. MetaHuman Fort Character) for user-facing messages.
	 */
	inline const FLazyName CharacterCreationMessageLogName(TEXT("CharacterCreationTools"));
}
