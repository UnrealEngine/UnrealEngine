// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Tuple.h"

namespace UE::MTF
{
	// String key/value pairs a test attaches to its own result. Insertion order is kept; setting a key again replaces its value.
	struct FMTFResultProperties
	{
		// A key's blanks, '=' and quotes become '_', so the text stays one key=value pair per entry. An empty key is ignored.
		MODULARTESTFRAMEWORK_API void Set(const FString& Key, const FString& Value);

		MODULARTESTFRAMEWORK_API void Reset();

		// Null when the key (as Set would store it) isn't present
		MODULARTESTFRAMEWORK_API const FString* Find(const FString& Key) const;

		bool IsEmpty() const
		{
			return Entries.IsEmpty();
		}

		const TArray<TPair<FString, FString>>& GetEntries() const
		{
			return Entries;
		}

		// "key=value key2=value2"; a value that is empty or holds a blank, quote or backslash is quoted, with backslash, quote, newline and carriage return escaped (\\ \" \n \r)
		MODULARTESTFRAMEWORK_API FString ToText() const;

	private:
		TArray<TPair<FString, FString>> Entries;
	};
}
