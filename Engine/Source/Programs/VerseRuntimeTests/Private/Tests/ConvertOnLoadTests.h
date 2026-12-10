// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseRuntimeTests.ConvertOnLoad.serialize_me.gen.h"
#include "VerseRuntimeTests.ConvertOnLoad.some_class.gen.h"

namespace verse
{

class serialize_me : public UObject
{
	SERIALIZE_ME_BODY()

public:
	// No Verse API here since serialize_me has no native members
};

class some_class : public UObject
{
	SOME_CLASS_BODY()

public:
	// Verse API
	TVal<int64> SomeInt;
};
} // namespace verse
