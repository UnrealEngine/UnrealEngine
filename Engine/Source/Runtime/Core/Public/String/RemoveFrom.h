// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/CompatibleStringViewable.h"
#include "CoreTypes.h"
#include "Containers/StringFwd.h"
#include "Misc/CString.h"

namespace UE::String
{
	template <typename CharType, CCompatibleStringViewable<CharType> PrefixType>
	[[nodiscard]] inline TStringView<CharType> RemoveFromStart(const TStringView<CharType> View, const PrefixType InPrefix, ESearchCase::Type SearchCase = ESearchCase::CaseSensitive)
	{
		const TStringView<CharType> Prefix(InPrefix);
		return View.StartsWith(Prefix, SearchCase) ? View.RightChop(Prefix.Len()) : View;
	}

	template <typename CharType, CCompatibleStringViewable<CharType> PrefixType>
	[[nodiscard]] inline TStringView<CharType> RemoveFromEnd(const TStringView<CharType> View, const PrefixType InPrefix, ESearchCase::Type SearchCase = ESearchCase::CaseSensitive)
	{
		const TStringView<CharType> Prefix(InPrefix);
		return View.EndsWith(Prefix, SearchCase) ? View.LeftChop(Prefix.Len()) : View;
	}
} // UE::String
