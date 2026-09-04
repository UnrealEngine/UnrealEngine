// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/NonNullPointer.h"
#include "VerseString.h"

#include "Verse.diagnostic.gen.h"

#define UE_API VERSE_API

namespace verse
{
	class diagnostic : public UObject
	{
		DIAGNOSTIC_BODY()
	public:
		TVal<string> String;

		static UE_API TNonNullPtr<diagnostic> New(string&& String);
	};
}

#undef UE_API
