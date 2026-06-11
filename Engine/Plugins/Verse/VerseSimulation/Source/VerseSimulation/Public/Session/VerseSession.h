// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Simulation.session.gen.h"
#include "Simulation.session_environment.gen.h"

namespace verse {
class session : public UObject
{
	SESSION_BODY();
	
public:
	VERSESIMULATION_API static void SetEnvironment(Esession_environment InEnvironment);
	Esession_environment GetEnvironment() const;
	
private:
	Esession_environment Environment = Esession_environment::Live;
	bool bHasReceivedEnvironment = false;
};
}
