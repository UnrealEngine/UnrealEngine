// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"

namespace UE::AIAssistant
{
	// Settings section the page asks the host to show. The category and section carry registered
	// names, such as "General" and "AIAssistantContextUser", which stay the same across editor
	// versions while the names the settings window shows can change; those are accepted too. The
	// page writes these fields, so keep them aligned with its OpenSettingsRequest.
	struct FOpenSettingsRequest : public FJsonSerializable
	{
		// "Editor" for Editor Preferences, "Project" for Project Settings.
		FString Container;
		FString Category;
		FString Section;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("container", Container);
			JSON_SERIALIZE("category", Category);
			JSON_SERIALIZE("section", Section);
		END_JSON_SERIALIZER
	};
}
