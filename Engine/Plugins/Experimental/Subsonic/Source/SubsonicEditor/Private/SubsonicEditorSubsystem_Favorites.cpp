// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEditorSubsystem.h"

#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicEventCollectionObjects.h"

namespace UE::Subsonic::EditorSubsystemFavoritesPrivate
{
	using namespace EventCollectionEditorSubsystemPrivate;

	// The collection the event's favorite is kept under, or an empty path, raising, when the event can't be starred.
	FSoftObjectPath FindFavoriteCollection(const TCHAR* FunctionName, const USubsonicEventCollection* Collection, FName EventName)
	{
		if (!ValidateCollection(FunctionName, Collection, EAssetAccess::Read))
		{
			return FSoftObjectPath();
		}

		if (!Collection->GetDefinition().FindEffectiveEvent(EventName))
		{
			RaiseMissingEventError(FunctionName, *Collection, EventName);
			return FSoftObjectPath();
		}
		return Editor::EventCollectionEdits::GetFavoriteCollection(*Collection, EventName);
	}
} // namespace UE::Subsonic::EditorSubsystemFavoritesPrivate

namespace UE::Subsonic
{
	TArray<FName> USubsonicEditorSubsystem::GetFavoriteEvents(USubsonicEventCollection* Collection) const
	{
		using namespace EditorSubsystemFavoritesPrivate;

		TArray<FName> EventNames;
		if (!ValidateCollection(TEXT("GetFavoriteEvents"), Collection, EAssetAccess::Read))
		{
			return EventNames;
		}

		Collection->GetDefinition().ForEachEffectiveEvent([this, Collection, &EventNames](FName EventName, const Core::FSubsonicEvent&, bool, const Core::FEventCollectionAncestorMetadata&)
		{
			const FSoftObjectPath FavoriteCollection = Editor::EventCollectionEdits::GetFavoriteCollection(*Collection, EventName);
			if (IsEventFavorited(FavoriteCollection, EventName))
			{
				EventNames.Add(EventName);
			}
		});

		EventNames.Sort(FNameLexicalLess());
		return EventNames;
	}

	void USubsonicEditorSubsystem::AddFavoriteEvent(USubsonicEventCollection* Collection, FName EventName)
	{
		using namespace EditorSubsystemFavoritesPrivate;

		const FSoftObjectPath FavoriteCollection = FindFavoriteCollection(TEXT("AddFavoriteEvent"), Collection, EventName);
		if (FavoriteCollection.IsNull())
		{
			return;
		}

		if (IsEventFavorited(FavoriteCollection, EventName))
		{
			RaiseError(TEXT("AddFavoriteEvent"), FString::Printf(TEXT("event '%s' of '%s' is already a favorite (see GetFavoriteEvents)"),
				*EventName.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		// The favorite is absent, so the toggle adds it.
		ToggleEventFavorite(FavoriteCollection, EventName);
	}

	void USubsonicEditorSubsystem::RemoveFavoriteEvent(USubsonicEventCollection* Collection, FName EventName)
	{
		using namespace EditorSubsystemFavoritesPrivate;

		const FSoftObjectPath FavoriteCollection = FindFavoriteCollection(TEXT("RemoveFavoriteEvent"), Collection, EventName);
		if (FavoriteCollection.IsNull())
		{
			return;
		}

		if (!IsEventFavorited(FavoriteCollection, EventName))
		{
			RaiseError(TEXT("RemoveFavoriteEvent"), FString::Printf(TEXT("event '%s' of '%s' isn't a favorite (see GetFavoriteEvents)"),
				*EventName.ToString(), *ToDisplayPath(Collection)));
			return;
		}

		RemoveFavorite(FavoriteCollection, EventName);
	}
} // namespace UE::Subsonic
