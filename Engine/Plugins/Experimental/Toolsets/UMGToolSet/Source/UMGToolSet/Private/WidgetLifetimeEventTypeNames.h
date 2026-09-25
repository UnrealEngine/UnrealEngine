// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debugging/WidgetLifetimeLogTypes.h"

namespace UE::UMGToolSet
{
	/** Case-insensitive inverse of LexToString(EUMGWidgetLifetimeEventType); false for an unknown name. */
	bool TryParseWidgetLifetimeEventType(const TCHAR* Text, EUMGWidgetLifetimeEventType& OutEventType);

	/** Every accepted event type name, quoted and joined, for error messages. */
	FString JoinLifetimeEventTypeNames(const TCHAR* Separator);
}
