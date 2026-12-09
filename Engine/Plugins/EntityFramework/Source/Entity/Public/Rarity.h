// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
