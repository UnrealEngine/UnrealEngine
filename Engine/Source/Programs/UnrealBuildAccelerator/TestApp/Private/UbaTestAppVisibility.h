// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Three actions must execute in the same OS process. Starting a later action in a fresh
// process fails the stage check, so this tests the scheduler's reuse path rather than restarts.
template<typename Char>
int RunVisibilityReuse(const Char* initial, bool (*requestNext)(unsigned int, Char*, unsigned int), int (*runVerb)(const Char*))
{
	if (!requestNext)
		return 90;
	Char arguments[1024];
	unsigned int count = 0;
	do
	{
		if (count == 1024)
			return 91;
		arguments[count] = initial[count];
	} while (initial[count++]);
	for (unsigned int stage = 0; stage != 3; ++stage)
	{
		// "-visibilityReuse=N;verb;verb"
		if (arguments[17] != Char('0' + stage) || arguments[18] != ';')
			return 92;
		Char* verb = arguments + 19;
		while (*verb)
		{
			Char* end = verb;
			while (*end && *end != ';')
				++end;
			bool last = !*end;
			*end = 0;
			if (int result = runVerb(verb))
				return result;
			if (last)
				break;
			verb = end + 1;
		}
		if (!requestNext(0, arguments, 1024))
			return stage == 2 ? 0 : 93;
	}
	return 94;
}
