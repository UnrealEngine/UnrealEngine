// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"

#include "SubsonicEditorUserSettings.generated.h"

// One favorited event, identified by its authoring collection and event name. Persisted as an element
// of the owning settings object's config array; the config serialization writes every member.
USTRUCT()
struct FSubsonicEventFavorite
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftObjectPath Collection;

	UPROPERTY()
	FName EventName;
};

// How the Copy Existing Event picker groups events: by collection inheritance (Composition) or by the
// content directory each collection is saved in (Folder).
UENUM(meta = (PythonType))
enum class ESubsonicEventPickerOrganization : uint8
{
	Composition,
	Folder
};

// How an action row with an event view customization renders: as its inline card (Simple), or as the plain
// row with the Details tab as its editor (Advanced).
UENUM(meta = (PythonType))
enum class ESubsonicActionEventViewMode : uint8
{
	Simple,
	Advanced
};

namespace UE::Subsonic
{
	/**
	 * Per-user, machine-local Subsonic editor preferences. Backed by EditorPerProjectUserSettings, so
	 * it persists to Saved/Config and is never checked into revision control.
	 */
	UCLASS(config = EditorPerProjectUserSettings, MinimalAPI)
	class USubsonicEditorUserSettings : public UObject
	{
		GENERATED_BODY()

	public:
		UPROPERTY(config)
		TArray<FSubsonicEventFavorite> FavoriteEvents;

		// Selected grouping for the Copy Existing Event picker tree; persists across editor sessions.
		UPROPERTY(config)
		ESubsonicEventPickerOrganization EventPickerOrganization = ESubsonicEventPickerOrganization::Composition;

		// Action struct names the user views as Advanced, chosen from the Event Tree context menu. Every other
		// action type is Simple.
		UPROPERTY(config)
		TArray<FName> AdvancedActionEventViewStructs;

		// Records the mode of the action struct and saves the config.
		void SetActionEventViewMode(FName ActionStructName, ESubsonicActionEventViewMode Mode);
	};
} // namespace UE::Subsonic
