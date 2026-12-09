// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"

namespace UE::AIAssistant
{
	// A pop-up the page asks the host to show, such as for a conversation that needs the user. The page writes these
	// fields, so keep them aligned with its ShowNotificationRequest.
	struct FShowNotificationRequest : public FJsonSerializable
	{
		// A request with the ID of a pop-up that is still open updates that pop-up's text and action in place. A changed
		// confirm label or auto-close time replaces the pop-up instead.
		FString Id;
		FString Message;
		// The label of the button that runs the page's action. Empty shows only the dismiss button.
		FString ConfirmLabel;
		// Seconds until the pop-up closes on its own. Zero keeps it open until the user clicks a button.
		double AutoCloseSeconds = 0.0;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("id", Id);
			JSON_SERIALIZE("message", Message);
			JSON_SERIALIZE("confirmLabel", ConfirmLabel);
			JSON_SERIALIZE("autoCloseSeconds", AutoCloseSeconds);
		END_JSON_SERIALIZER
	};
}
