// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseField.h"

#include "Verse.localizable_int.gen.h"

namespace verse
{

	class localizable_int : public localizable_value
	{
		LOCALIZABLE_INT_BODY()

	public:
		
		TVal<int64> Value;
	};

}
