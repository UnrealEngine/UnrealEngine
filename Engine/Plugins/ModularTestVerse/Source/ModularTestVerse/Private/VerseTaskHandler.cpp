// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTaskHandler.h"

#include "VerseString.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTaskHandler)

namespace verse
{
	void verse_task_handler::AssertTrue(verse::string const& What, bool Condition)
	{
		if (!Condition)
		{
			Failures.Add(VerseStringToFString(What));
		}
	}
}
