// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Templates/NonNullPointer.h"
#include "VerseString.h"

#include "Verse.message.gen.h"
#include "Verse.locale.gen.h"

namespace verse
{
	class localizable_value;

	class message : public UObject
	{
		MESSAGE_BODY()

	public:
		VERSE_API message();

		// Verse API
		TVal<verse::string> Key;
		TVal<verse::string> DefaultText;
		TVal<TMap<verse::string, TNonNullPtr<verse::localizable_value>>> Substitutions;

		virtual bool IsSupportedForNetworking() const override { return true; }
	};

	struct locale
	{
		LOCALE_BODY()
	};
}
