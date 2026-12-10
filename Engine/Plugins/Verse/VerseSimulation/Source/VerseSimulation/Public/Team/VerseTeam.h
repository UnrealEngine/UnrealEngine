// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "Simulation.team.gen.h"

#include "VerseTeam.generated.h"

UCLASS(MinimalAPI, Abstract)
class UVerseTeam : public UObject
{
	GENERATED_BODY()

public:


};

namespace verse {

class team : public UVerseTeam
{
	TEAM_BODY();
};

}
