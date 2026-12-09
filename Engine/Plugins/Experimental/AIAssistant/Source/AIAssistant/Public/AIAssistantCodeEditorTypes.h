// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"

namespace UE::AIAssistant
{
	// Code snippet from the chat that the page asks the host to open in the user's code editor. The page writes these
	// fields, so keep them aligned with its OpenInCodeEditorRequest.
	struct FOpenInCodeEditorRequest : public FJsonSerializable
	{
		FString Content;
		// The snippet's highlight language, such as "cpp" or "verse", which picks the file's extension.
		FString Language;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("content", Content);
			JSON_SERIALIZE("language", Language);
		END_JSON_SERIALIZER
	};
}
