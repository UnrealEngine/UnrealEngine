// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantPageNotificationTypes.h"

class SNotificationItem;

namespace UE::AIAssistant
{
	// Shows the pop-ups the assistant page asks for in the editor's notification area, as plain text with a capped
	// length. Use on the game thread, and create with MakeShared so a button clicked after the owner is gone does nothing.
	class FPageNotifications : public TSharedFromThis<FPageNotifications>
	{
	public:
		// The panel shows no pop-up while IsPanelVisible returns true. ShowPanel brings it forward on confirm.
		// IsUnderCursor defaults to comparing the pop-up's geometry with the cursor.
		FPageNotifications(
			TFunction<bool()> InIsPanelVisible, TFunction<void()> InShowPanel,
			TFunction<bool(const SNotificationItem&)> InIsUnderCursor = nullptr);
		~FPageNotifications();

		// Shows the pop-up unless the user turned pop-ups off or can see the panel. A repeated ID updates the open one.
		void Show(const FShowNotificationRequest& Request, TFunction<void()> OnConfirm);

		// The confirm button: closes every pop-up, brings the panel forward and calls the pop-up's OnConfirm. Takes the
		// ID by value, as the button's delegate stores it.
		void Confirm(FString Id);

		// Closes every pop-up, such as when the page that asked for them is replaced.
		void CloseAll();

		// Closes every pop-up once the user can see the panel, which shows what they were about, unless the cursor is over
		// one. Call it periodically.
		void CloseIfPanelVisible();

		bool IsOpen(const FString& Id) const;

		TSharedPtr<SNotificationItem> FindItem(const FString& Id) const;

	private:
		struct FOpenNotification
		{
			TWeakPtr<SNotificationItem> Item;
			TFunction<void()> OnConfirm;
			// Shown pop-ups cannot change their buttons or auto-close time, so an update with other ones replaces the pop-up.
			FString ConfirmLabel;
			double AutoCloseSeconds = 0.0;
		};

		void Close(FString Id);

		TFunction<bool()> IsPanelVisible;
		TFunction<void()> ShowPanel;
		TFunction<bool(const SNotificationItem&)> IsUnderCursor;
		TMap<FString, FOpenNotification> OpenNotifications;
	};
}
