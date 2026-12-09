// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFResultProperties.h"

#include "Misc/Char.h"

namespace UE::MTF
{
	static FString SanitizePropertyKey(const FString& Key)
	{
		FString Sanitized = Key;
		for (TCHAR& Character : Sanitized)
		{
			if (FChar::IsWhitespace(Character) || Character == TEXT('=') || Character == TEXT('"'))
			{
				Character = TEXT('_');
			}
		}
		return Sanitized;
	}

	void FMTFResultProperties::Set(const FString& Key, const FString& Value)
	{
		const FString StoredKey = SanitizePropertyKey(Key);
		if (StoredKey.IsEmpty())
		{
			return;
		}

		for (TPair<FString, FString>& Entry : Entries)
		{
			if (Entry.Key == StoredKey)
			{
				Entry.Value = Value;
				return;
			}
		}

		Entries.Emplace(StoredKey, Value);
	}

	void FMTFResultProperties::Reset()
	{
		Entries.Reset();
	}

	const FString* FMTFResultProperties::Find(const FString& Key) const
	{
		const FString StoredKey = SanitizePropertyKey(Key);
		for (const TPair<FString, FString>& Entry : Entries)
		{
			if (Entry.Key == StoredKey)
			{
				return &Entry.Value;
			}
		}

		return nullptr;
	}

	FString FMTFResultProperties::ToText() const
	{
		FString Text;
		for (const TPair<FString, FString>& Entry : Entries)
		{
			bool bNeedsQuotes = Entry.Value.IsEmpty();
			for (const TCHAR Character : Entry.Value)
			{
				if (FChar::IsWhitespace(Character) || Character == TEXT('"') || Character == TEXT('\\'))
				{
					bNeedsQuotes = true;
					break;
				}
			}

			if (!Text.IsEmpty())
			{
				Text += TEXT(' ');
			}

			if (bNeedsQuotes)
			{
				// Backslash first, so the backslashes the other escapes add are not doubled; a line break must not split the log line.
				const FString Escaped = Entry.Value.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")).Replace(TEXT("\n"), TEXT("\\n")).Replace(TEXT("\r"), TEXT("\\r"));
				Text += FString::Printf(TEXT("%ls=\"%ls\""), *Entry.Key, *Escaped);
			}
			else
			{
				Text += FString::Printf(TEXT("%ls=%ls"), *Entry.Key, *Entry.Value);
			}
		}

		return Text;
	}
}
