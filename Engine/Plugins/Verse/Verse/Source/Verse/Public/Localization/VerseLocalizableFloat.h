// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "VerseField.h"

#include "Verse.localizable_float.gen.h"

namespace verse
{

	class localizable_float : public localizable_value
	{
		LOCALIZABLE_FLOAT_BODY()

	public:
		
		TVal<double> Value;
	};

}
