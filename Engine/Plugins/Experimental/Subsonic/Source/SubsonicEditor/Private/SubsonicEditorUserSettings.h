// Copyright Epic Games, Inc. All Rights Reserved.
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
UENUM()
enum class ESubsonicEventPickerOrganization : uint8
{
	Composition,
	Folder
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
	};
} // namespace UE::Subsonic
