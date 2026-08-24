// Copyright Epic Games, Inc. All Rights Reserved.

#include "RandomModuleVni.h"

namespace verse::Random
{
double GetRandomFloat(double Low, double High);
int64 GetRandomInt(int64 Low, int64 High);
}

namespace verse
{
double Verse_Verse_org_Random_module_impl::GetRandomFloat(double Low, double High)
{
	return verse::Random::GetRandomFloat(Low, High);
}

int64 Verse_Verse_org_Random_module_impl::GetRandomInt(int64 Low, int64 High)
{
	return verse::Random::GetRandomInt(Low, High);
}
}


