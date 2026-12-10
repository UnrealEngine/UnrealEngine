// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsFeatureOrchestratorSpaceModel.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/**
 * Where the user's pinned spaces are kept: per user and per project, in EditorPerProjectUserSettings.ini, section
 * [FeatureOrchestrator.PinnedSpaces]. Each key is a host's SpacePinsKey, holding its pins in order:
 *
 *     +VerseClass=builtIn:VerseClass.Default
 *     +VerseClass=user:Space.0123456789ABCDEF0123456789ABCDEF
 *
 * The same section's SegmentSlots is how many segments a picker shows, for every host: 5 when it isn't set.
 */
namespace SpacePins
{
	/** The section of EditorPerProjectUserSettings.ini the pins are kept in. */
	inline const TCHAR* const ConfigSection = TEXT("FeatureOrchestrator.PinnedSpaces");

	/** A pin as it is written: "<location>:<space ID>", the location being builtIn, user, projectLocal or projectShared. */
	FString ToString(const FFeatureSpaceRef& Pin);

	/** A pin as it was written. Unset when it isn't one. */
	FFeatureSpaceRef FromString(const FString& Text);

	/**
	 * The pins kept for a key, read from the settings the first time they are asked for, and written back whenever they
	 * change. Every model of the key is given the same signal, so the panes of a host agree. Null for no key.
	 */
	UE::Signals::TWritableSignal<FFeatureSpaceModel::FPins>::FPtr Get(FName Key);

	/** How many segments a picker shows, from the settings. */
	UE::Signals::TSignal<int32>::FPtr GetSegmentSlots();
}

}
