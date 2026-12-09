// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "SubsonicEventCollection.h"
#include "UObject/NameTypes.h"

#include "SubsonicEventCollectionClipboard.generated.h"


namespace UE::Subsonic::Editor
{
	// What an Event Tree copy places on the OS clipboard. A copy captures either events or
	// actions, never both; the marker leading the clipboard text names which, so a payload can
	// only be pasted where its kind fits.
	USTRUCT()
	struct FSubsonicEventCollectionClipboardData
	{
		GENERATED_BODY()

		UPROPERTY()
		TArray<Core::FSubsonicEventActionDefinition> Actions;

		// Names the copied events were authored under, parallel to Events. Paste re-keys every
		// event through a uniqueness pass, so these are starting points rather than final names.
		UPROPERTY()
		TArray<FName> EventNames;

		UPROPERTY()
		TArray<Core::FSubsonicEvent> Events;
	};

	// What kind of Subsonic payload the clipboard holds, if any.
	enum class ESubsonicClipboardContent : uint8
	{
		None,
		Actions,
		Events
	};

	// The kind of Subsonic payload currently on the clipboard. Reads the leading marker only and
	// never parses, and answers both kinds from a single clipboard read, so the Paste command's
	// CanExecute predicate stays cheap while an open context menu polls it every frame.
	ESubsonicClipboardContent PeekClipboardContent();

	// Writes Data to the OS clipboard under the action / event marker.
	void CopyActionsToClipboard(const FSubsonicEventCollectionClipboardData& Data);
	void CopyEventsToClipboard(const FSubsonicEventCollectionClipboardData& Data);

	// Reads a payload of the matching kind from the OS clipboard into OutData.
	bool PasteActionsFromClipboard(FSubsonicEventCollectionClipboardData& OutData);
	bool PasteEventsFromClipboard(FSubsonicEventCollectionClipboardData& OutData);
} // namespace UE::Subsonic::Editor
