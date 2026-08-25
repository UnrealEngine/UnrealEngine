// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Localization/VerseLocalizableValue.h"
#include "Localization/VerseMessage.h"
#include "VerseField.h"

#include "Verse.localizable_message.gen.h"

namespace verse
{

	class localizable_message : public localizable_value
	{
		LOCALIZABLE_MESSAGE_BODY()

	public:
		
		TVal<TNonNullPtr<message>> Value{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

}
