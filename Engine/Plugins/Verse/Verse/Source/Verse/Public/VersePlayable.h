// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/Interface.h"
#include "VerseEvent.h"
#include "Listenable.h"
#include "VersePlayable.generated.h"

namespace verse
{

UINTERFACE(Verse = (name = "playable", module = "Verse"), meta = (Valkyrie_DevelopmentStatus = "Experimental", UEFN_DevelopmentStatus = "Experimental"))
class Uplayable : public UInterface
{
	GENERATED_BODY()
};

class Iplayable : public IInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Play() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Pause() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Resume() = 0;

	UFUNCTION(Verse = (verse_callable, no_rollback))
	virtual void Stop() = 0;
};

} // namespace verse

