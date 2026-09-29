// Copyright Epic Games, Inc. All Rights Reserved.

#include "E2E/MTFServerReadiness.h"

#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

namespace UE::MTF::E2E
{
	namespace Private
	{
		TFunction<bool(const UWorld&)> ServerAcceptingClientsGate;
	}

	TFunction<bool(const UWorld&)> SetServerAcceptingClientsGate(TFunction<bool(const UWorld&)> Gate)
	{
		check(IsInGameThread());
		Swap(Gate, Private::ServerAcceptingClientsGate);
		return Gate;
	}

	bool IsServerAcceptingClients(const UWorld& World)
	{
		check(IsInGameThread());
		return !Private::ServerAcceptingClientsGate || Private::ServerAcceptingClientsGate(World);
	}
}
