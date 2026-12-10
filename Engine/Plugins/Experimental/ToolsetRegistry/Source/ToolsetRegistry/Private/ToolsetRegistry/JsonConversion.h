// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

namespace UE::ToolsetRegistry::Internal
{
	// Convert a JSON string to a JSON object or return a null pointer if the string cannot be
	// parsed or isn't an object.
	TOOLSETREGISTRY_API TSharedPtr<FJsonObject> JsonStringToJsonObject(const FString& JsonString);

	// Return either the provided JSON object or return an empty object.
	TSharedRef<FJsonObject> JsonObjectOrEmpty(TSharedPtr<FJsonObject> JsonObject);

	// Convert a JSON string to a JSON value or return a null pointer if the string cannot be
	// parsed.
	TOOLSETREGISTRY_API TSharedPtr<FJsonValue> JsonStringToJsonValue(const FString& JsonString);

	// Convert a JSON object to a string.
	TOOLSETREGISTRY_API FString JsonToString(const TSharedRef<FJsonObject> JsonObject);

	// Convert a JSON value to a string.
	TOOLSETREGISTRY_API FString JsonToString(const TSharedRef<FJsonValue> JsonValue);

	// Converts keys found in schema to their original case. Keys not found in schema are kept as they are
	TSharedPtr<FJsonValue> RestoreSchemaKeyCase(const TSharedPtr<FJsonValue>& Value, const TSharedPtr<FJsonObject>& Schema);

	// Why an object path cannot be parsed for being too long, or unset when it can. Its package name, and each object
	// name after a '.' or ':', becomes an FName of its own when the path is parsed, so the path as a whole has no limit,
	// while a name of NAME_SIZE characters or more is fatal to parse. A class prefix and its quotes, as in
	// Class'/Path/To/Package.Asset', are no part of a name. PropertyName is the property the path is for, as the error
	// names it.
	TOptional<FString> FindOverlongObjectPathNameError(FStringView Path, FStringView PropertyName);
}