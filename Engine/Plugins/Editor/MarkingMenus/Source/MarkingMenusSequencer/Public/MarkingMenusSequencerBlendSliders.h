// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

struct FToolMenuSection;

namespace UE::MarkingMenus::SequencerMenus
{
	/**
	 * Adds the entry (BlendSlidersEntryName) that opens BlendSlidersMenuName, greyed when the context can't run the blend slider commands.
	 * The caller registers the entry as a submenu target of its menu. Adds nothing when the TweeningUtils commands are not registered.
	 */
	MARKINGMENUSSEQUENCER_API void AddBlendSlidersSubMenuEntry(FToolMenuSection& InSection);
}
