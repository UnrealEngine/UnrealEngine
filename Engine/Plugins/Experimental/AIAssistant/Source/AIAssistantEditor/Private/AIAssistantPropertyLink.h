// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

class FProperty;
class UClass;
struct FSoftObjectPath;

namespace UE::AIAssistant
{
	// Split a link's property query, as in /Game/B.B?property=Health, off its asset path. Return the property name,
	// percent-decoded, or empty when the link names none. OutAssetPath receives the link without that query, or the whole
	// link when it names no property.
	FString SplitPropertyLink(const FString& Link, FString& OutAssetPath);

	// The property of Class that Name names, by its name or by the name the details panel shows, without regard to case.
	// Null when Class has no such property.
	FProperty* FindPropertyForLink(const UClass* Class, const FString& Name);

	// Open the Blueprint at ObjectPath on its Class Defaults with the named property highlighted. Return false, opening
	// nothing, when the path does not name a Blueprint asset, so the caller can show the asset as a plain link.
	bool ShowBlueprintProperty(const FSoftObjectPath& ObjectPath, const FString& PropertyName);
}
