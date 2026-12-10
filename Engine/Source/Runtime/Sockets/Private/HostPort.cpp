// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HostPort.h"
#include "String/Numeric.h"
#include "String/ParseTokens.h"

namespace UE::Net
{
	FString FHostPort::ToString() const
	{
		int32 Colon = INDEX_NONE;
		return Host.FindChar(TEXT(':'), Colon) ? FString::Printf(TEXT("[%s]:%d"), *Host, Port) : FString::Printf(TEXT("%s:%d"), *Host, Port);
	}

	// A port is up to ten digits that fit an int32; any other text after the colon leaves the default. The address owns the range: a platform's
	// address may pack more than a port into the value (FInternetAddr::IsPortValid, SetPort).
	static int32 ParsePortOrDefault(const FStringView PortText, const int32 DefaultPort)
	{
		if (PortText.IsEmpty() || PortText.Len() > 10 || !UE::String::IsNumericOnlyDigits(PortText))
		{
			return DefaultPort;
		}
		int64 Port = 0;
		for (const TCHAR Char : PortText)
		{
			Port = Port * 10 + (Char - TEXT('0'));
		}
		return Port <= MAX_int32 ? static_cast<int32>(Port) : DefaultPort;
	}

	TOptional<FHostPort> ParseHostPort(const FStringView Text, const int32 DefaultPort)
	{
		const FStringView Entry = Text.TrimStartAndEnd();
		if (Entry.IsEmpty())
		{
			return {};
		}

		FStringView Host;
		int32 Port = DefaultPort;
		int32 ClosingBracketIdx = INDEX_NONE;
		if (Entry[0] == '[')
		{
			if (!Entry.FindChar(']', ClosingBracketIdx))
			{
				// An opening bracket without its close is no entry.
				return {};
			}
			if (ClosingBracketIdx == 1)
			{
				// Empty brackets name no host.
				return {};
			}
			Host = Entry.Mid(1, ClosingBracketIdx - 1);
			const FStringView AfterBracket = Entry.Mid(ClosingBracketIdx + 1);
			if (!AfterBracket.IsEmpty() && AfterBracket[0] != ':')
			{
				return {};
			}
			Port = ParsePortOrDefault(AfterBracket.IsEmpty() ? FStringView() : AfterBracket.Mid(1), DefaultPort);
		}
		else
		{
			int32 FirstColonIdx = INDEX_NONE;
			int32 LastColonIdx = INDEX_NONE;
			Entry.FindChar(':', FirstColonIdx);
			Entry.FindLastChar(':', LastColonIdx);
			if (FirstColonIdx != INDEX_NONE && FirstColonIdx == LastColonIdx)
			{
				Host = Entry.Left(FirstColonIdx);
				Port = ParsePortOrDefault(Entry.Mid(FirstColonIdx + 1), DefaultPort);
			}
			else
			{
				// No colon, or several (an unbracketed IPv6 literal): no port in the entry.
				Host = Entry;
			}
		}
		return FHostPort{ FString(Host), Port };
	}

	TArray<FHostPort> ParseHostList(const FStringView Text, const int32 DefaultPort)
	{
		TArray<FHostPort> Entries;
		UE::String::ParseTokens(Text, TEXT(','), [&Entries, DefaultPort](const FStringView Part)
		{
			TOptional<FHostPort> Entry = Entries.Num() < MaxHostListEntries ? ParseHostPort(Part, DefaultPort) : TOptional<FHostPort>();
			if (Entry.IsSet())
			{
				Entries.Add(MoveTemp(Entry.GetValue()));
			}
		}, UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim);
		return Entries;
	}
}
