// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugging/WidgetLifetimeLogTypes.h"

const TCHAR* LexToString(EUMGWidgetLifetimeEventType EventType)
{
	switch (EventType)
	{
	case EUMGWidgetLifetimeEventType::Constructed:
		return TEXT("Constructed");
	case EUMGWidgetLifetimeEventType::Destructed:
		return TEXT("Destructed");
	case EUMGWidgetLifetimeEventType::Rebuilt:
		return TEXT("Rebuilt");
	case EUMGWidgetLifetimeEventType::Invalidated:
		return TEXT("Invalidated");
	}
	return TEXT("Unknown");
}
