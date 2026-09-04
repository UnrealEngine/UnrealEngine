// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseString.h"
#include "VerseField.h"

#include "Verse.localizable_string.gen.h"

namespace verse
{

	class localizable_string : public localizable_value
	{
		LOCALIZABLE_STRING_BODY()

	public:
		
		TVal<verse::string> Value;
	};

}
