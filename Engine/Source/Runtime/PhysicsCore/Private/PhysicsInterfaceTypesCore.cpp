// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsInterfaceTypesCore.h"
#include "Chaos/Interface/PhysicsInterfaceWrapperShared.h"

FChaosQueryFlags U2CQueryFlags(FQueryFlags Flags)
{
	uint16 Result = 0;
	if (Flags & EQueryFlags::PreFilter)
	{
		Result |= FChaosQueryFlag::ePREFILTER;
	}

	if (Flags & EQueryFlags::PostFilter)
	{
		Result |= FChaosQueryFlag::ePOSTFILTER;
	}

	if (Flags & EQueryFlags::AnyHit)
	{
		Result |= FChaosQueryFlag::eANY_HIT;
	}

	if (Flags & EQueryFlags::SkipNarrowPhase)
	{
		Result |= FChaosQueryFlag::eSKIPNARROWPHASE;
	}
	
	return (FChaosQueryFlags)Result;
}
