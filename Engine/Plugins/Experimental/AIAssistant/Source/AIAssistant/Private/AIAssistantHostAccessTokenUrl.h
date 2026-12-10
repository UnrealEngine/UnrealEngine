// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"

namespace UE::AIAssistant
{
	// Whether a released build may load the assistant from MainUrl: an https URL on the assistant
	// service's host with no port, or on a host under edc-dev.net, where the service's stage, review
	// and local development servers run, with any port but 443 and none with leading zeros. A released
	// build reads main_url from a file the user can change, and the page it loads gets the editor's
	// web API, the agent process bridge and the host's access token, so a released build ignores any
	// other main_url.
	bool IsTrustedMainUrl(const FString& MainUrl);

	// Whether a request to Url may carry the host's access token: an https request to the
	// assistant service's editor API on the service's own host, which is compiled in, or on the
	// host of MainUrl. A released build has replaced a main_url that IsTrustedMainUrl rejects.
	bool IsHostAccessTokenUrl(const FString& Url, const FString& MainUrl);
}
