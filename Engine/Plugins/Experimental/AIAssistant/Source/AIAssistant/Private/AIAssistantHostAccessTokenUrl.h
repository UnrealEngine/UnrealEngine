// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"

namespace UE::AIAssistant
{
	// Whether a request to Url may carry the host's access token: an https request to the
	// assistant service's editor API on the service's own host. That host is compiled in, so a
	// configuration file cannot have the token sent elsewhere.
	//
	// With bAllowMainUrlHost, the host of MainUrl is accepted as well, for a build that loads the
	// assistant from a test environment. Pass false in a build that is released: its
	// configuration is not trusted with the token.
	bool IsHostAccessTokenUrl(const FString& Url, const FString& MainUrl, bool bAllowMainUrlHost);
}
