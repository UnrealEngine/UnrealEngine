// Copyright Epic Games, Inc. All Rights Reserved.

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
