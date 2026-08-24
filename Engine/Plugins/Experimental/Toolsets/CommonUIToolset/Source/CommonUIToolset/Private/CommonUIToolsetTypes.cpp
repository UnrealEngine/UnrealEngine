// Copyright Epic Games, Inc. All Rights Reserved.
#include "CommonUIToolsetTypes.h"

FString FCommonUIPlayerId::ToString() const
{
	if (!IsValid())
	{
		return TEXT("NoPlayer");
	}

	const FString UserText = FString::Printf(TEXT("User%d"), PlatformUser.GetInternalId());
	return PIEInstance == INDEX_NONE ? UserText : FString::Printf(TEXT("PIE%d:%s"), PIEInstance, *UserText);
}

namespace CommonUIToolsetTypes
{
	// Single source of truth for the event-type <-> string mapping
	static const ECommonUIToolsetEventType AllEventTypes[] =
	{
		ECommonUIToolsetEventType::Activated,
		ECommonUIToolsetEventType::Deactivated,
		ECommonUIToolsetEventType::WidgetRebuilt,
		ECommonUIToolsetEventType::InputModeChanged,
		ECommonUIToolsetEventType::InputConfigChanged,
		ECommonUIToolsetEventType::InputMethodChanged,
		ECommonUIToolsetEventType::DisplayedWidgetChanged,
		ECommonUIToolsetEventType::TransitioningChanged,
		ECommonUIToolsetEventType::FocusRedirected,
	};

	const TCHAR* EventTypeName(ECommonUIToolsetEventType Type)
	{
		switch (Type)
		{
		case ECommonUIToolsetEventType::Activated:              return TEXT("Activated");
		case ECommonUIToolsetEventType::Deactivated:            return TEXT("Deactivated");
		case ECommonUIToolsetEventType::WidgetRebuilt:          return TEXT("WidgetRebuilt");
		case ECommonUIToolsetEventType::InputModeChanged:       return TEXT("InputModeChanged");
		case ECommonUIToolsetEventType::InputConfigChanged:     return TEXT("InputConfigChanged");
		case ECommonUIToolsetEventType::InputMethodChanged:     return TEXT("InputMethodChanged");
		case ECommonUIToolsetEventType::DisplayedWidgetChanged: return TEXT("DisplayedWidgetChanged");
		case ECommonUIToolsetEventType::TransitioningChanged:   return TEXT("TransitioningChanged");
		case ECommonUIToolsetEventType::FocusRedirected:        return TEXT("FocusRedirected");
		default:                                                return TEXT("Unknown");
		}
	}

	bool ParseEventType(const FString& Text, ECommonUIToolsetEventType& OutType)
	{
		for (ECommonUIToolsetEventType Type : AllEventTypes)
		{
			if (Text.Equals(EventTypeName(Type), ESearchCase::IgnoreCase))
			{
				OutType = Type;
				return true;
			}
		}
		return false;
	}

	FString AllEventTypeNames()
	{
		TArray<FString> Names;
		Names.Reserve(UE_ARRAY_COUNT(AllEventTypes));
		for (ECommonUIToolsetEventType Type : AllEventTypes)
		{
			Names.Add(EventTypeName(Type));
		}
		return FString::Join(Names, TEXT(", "));
	}
}
