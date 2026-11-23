// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::UAF::Mover
{
	// Registers and unregisters the simulation host for UChaosMoverSimulation
	void RegisterChaosHostFactory();
	void UnregisterChaosHostFactory();
}
