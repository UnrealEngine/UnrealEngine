// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTaskHandler.h"

#include "VerseString.h"

#include "ModularTestVerse.verse_task_handler_base.gen.ipp"
#include "ModularTestVerse.verse_task_handler.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTaskHandler)

namespace verse
{
	VERSE_TASK_HANDLER_IMPL();

	void verse_task_handler::AssertTrue(verse::string const& What, bool Condition)
	{
		if (!Condition)
		{
			Failures.Add(VerseStringToFString(What));
		}
	}
}
