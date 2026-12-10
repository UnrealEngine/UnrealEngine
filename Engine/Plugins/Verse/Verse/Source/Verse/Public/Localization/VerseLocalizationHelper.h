// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/NonNullPointer.h"

namespace verse
{
	class message;
}
class FText;
class UObject;

namespace verse
{
	namespace LocalizationHelper
	{
		VERSE_API TNonNullPtr<verse::message> MakeMessageFromText(const FText& Text, UObject* Owner);
		VERSE_API FText MakeTextFromMessage(TNonNullPtr<verse::message> VerseMessage, const UObject* WorldContext);
	}
}
