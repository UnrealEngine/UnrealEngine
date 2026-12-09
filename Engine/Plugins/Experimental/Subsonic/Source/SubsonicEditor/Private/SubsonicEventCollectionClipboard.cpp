// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SubsonicEventCollectionClipboard.h"

#include "Containers/ArrayView.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Internationalization/Internationalization.h"
#include "Misc/OutputDevice.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/PropertyPortFlags.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SubsonicEventCollectionClipboard"

namespace UE::Subsonic::Editor
{
	namespace EventCollectionClipboardPrivate
	{
		// Leading marker on the clipboard text. Identifies the payload as Subsonic's and names its
		// kind, so foreign clipboard text is rejected without a parse attempt and an event payload
		// can never be pasted where an action is expected. Deliberately free of whitespace: the
		// exported struct text opens on '(' immediately after the marker, and UScriptStruct::ImportText
		// requires its buffer to start exactly there, with no leading-whitespace skip.
		const FString ActionsMarker = TEXT("SubsonicEventCollectionActions");
		const FString EventsMarker = TEXT("SubsonicEventCollectionEvents");

		// Counts the diagnostics ImportText emits. Any count means the text was not fully
		// understood, and a partially parsed payload cannot be committed: ImportText writes each
		// property as it reads it, so the destination is left half-populated on failure.
		class FImportErrorCounter : public FOutputDevice
		{
		public:
			int32 NumErrors = 0;

			virtual void Serialize(const TCHAR* /*Message*/, ELogVerbosity::Type /*Verbosity*/, const FName& /*Category*/) override
			{
				++NumErrors;
			}
		};

		// An action that carries a concrete struct must carry an action type. Text pasted from anywhere
		// else can parse far enough to populate the array while leaving an entry holding an unrelated
		// struct. An UNSET struct is accepted: a row whose action type has not been chosen yet is
		// legitimate authored state that the tree renders with an alert icon and validation reports, so
		// rejecting it here would make such a row copyable but not pasteable -- and Cut would destroy the
		// source before the paste was refused.
		bool AreActionsWellFormed(TConstArrayView<Core::FSubsonicEventActionDefinition> Actions)
		{
			for (const Core::FSubsonicEventActionDefinition& ActionDefinition : Actions)
			{
				const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
				if (ActionStruct && !ActionStruct->IsChildOf(Core::FSubsonicEventActionBase::StaticStruct()))
				{
					return false;
				}
			}

			return true;
		}

		void CopyToClipboard(const FString& Marker, const FSubsonicEventCollectionClipboardData& Data)
		{
			FString Text = Marker;

			// Defaults is the value address rather than null, which forces a full rather than delta export:
			// FProperty::ExportText_Direct emits a property when the value and the delta share an address
			// or the two differ, so a null delta compares each array against an empty one and can omit it.
			// FInstancedStruct::ExportTextItem passes its own value for the same reason. Array elements are
			// unaffected either way -- FArrayProperty::ExportTextInnerItem discards the caller's delta and
			// substitutes a default-constructed struct, which is exactly what import reconstructs, so a
			// disabled action and a Private event both survive the round trip.
			FSubsonicEventCollectionClipboardData::StaticStruct()->ExportText(Text, &Data, &Data, nullptr, PPF_Copy, nullptr);

			FPlatformApplicationMisc::ClipboardCopy(*Text);
		}

		void NotifyInvalidClipboard()
		{
			FNotificationInfo NotificationInfo(LOCTEXT("InvalidClipboard", "Clipboard does not hold valid Subsonic event collection content."));
			NotificationInfo.ExpireDuration = 4.0f;
			FSlateNotificationManager::Get().AddNotification(NotificationInfo);
		}

		bool PasteFromClipboard(const FString& Marker, FSubsonicEventCollectionClipboardData& OutData)
		{
			OutData = { };

			FString Text;
			FPlatformApplicationMisc::ClipboardPaste(Text);

			// Stripping the marker also puts the buffer on the opening parenthesis ImportText requires.
			if (!Text.RemoveFromStart(Marker, ESearchCase::CaseSensitive))
			{
				return false;
			}

			const UScriptStruct* PayloadStruct = FSubsonicEventCollectionClipboardData::StaticStruct();
			FImportErrorCounter ErrorCounter;
			const TCHAR* Parsed = PayloadStruct->ImportText(*Text, &OutData, nullptr, PPF_None, &ErrorCounter, PayloadStruct->GetName());
			if (!Parsed || ErrorCounter.NumErrors > 0)
			{
				OutData = { };
				NotifyInvalidClipboard();
				return false;
			}

			return true;
		}
	} // namespace EventCollectionClipboardPrivate

	ESubsonicClipboardContent PeekClipboardContent()
	{
		using namespace EventCollectionClipboardPrivate;

		FString Text;
		FPlatformApplicationMisc::ClipboardPaste(Text);

		if (Text.StartsWith(ActionsMarker, ESearchCase::CaseSensitive))
		{
			return ESubsonicClipboardContent::Actions;
		}

		if (Text.StartsWith(EventsMarker, ESearchCase::CaseSensitive))
		{
			return ESubsonicClipboardContent::Events;
		}

		return ESubsonicClipboardContent::None;
	}

	void CopyActionsToClipboard(const FSubsonicEventCollectionClipboardData& Data)
	{
		EventCollectionClipboardPrivate::CopyToClipboard(EventCollectionClipboardPrivate::ActionsMarker, Data);
	}

	void CopyEventsToClipboard(const FSubsonicEventCollectionClipboardData& Data)
	{
		EventCollectionClipboardPrivate::CopyToClipboard(EventCollectionClipboardPrivate::EventsMarker, Data);
	}

	bool PasteActionsFromClipboard(FSubsonicEventCollectionClipboardData& OutData)
	{
		using namespace EventCollectionClipboardPrivate;

		if (!PasteFromClipboard(ActionsMarker, OutData))
		{
			return false;
		}

		if (OutData.Actions.IsEmpty() || !AreActionsWellFormed(OutData.Actions))
		{
			OutData = { };
			NotifyInvalidClipboard();
			return false;
		}

		return true;
	}

	bool PasteEventsFromClipboard(FSubsonicEventCollectionClipboardData& OutData)
	{
		using namespace EventCollectionClipboardPrivate;

		if (!PasteFromClipboard(EventsMarker, OutData))
		{
			return false;
		}

		// EventNames is read positionally against Events, so a length mismatch leaves events with no
		// name to key them under.
		bool bIsWellFormed = !OutData.Events.IsEmpty() && OutData.EventNames.Num() == OutData.Events.Num();
		if (bIsWellFormed)
		{
			for (const Core::FSubsonicEvent& Event : OutData.Events)
			{
				if (!AreActionsWellFormed(Event.GetActionCollection()))
				{
					bIsWellFormed = false;
					break;
				}
			}
		}

		if (!bIsWellFormed)
		{
			OutData = { };
			NotifyInvalidClipboard();
			return false;
		}

		return true;
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // SubsonicEventCollectionClipboard
