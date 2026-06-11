// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Colors/VerseColor.h"

#include "SceneGraph.rarity.gen.h"

class FObjectInitializer;

namespace verse
{
	class rarity : public UObject
	{
		RARITY_DEF();

	public:
		TVal<verse::color> Color;
	};
}
