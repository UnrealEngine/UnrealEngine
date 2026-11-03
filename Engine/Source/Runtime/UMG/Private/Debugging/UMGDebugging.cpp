// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugging/UMGDebugging.h"

#if UE_WITH_UMG_DEBUGGING

namespace UE::UMG
{
FDebugging::FUserWidgetLifetimeEvent FDebugging::OnUserWidgetConstructed;
FDebugging::FUserWidgetLifetimeEvent FDebugging::OnUserWidgetDestructed;
FDebugging::FUserWidgetLifetimeEvent FDebugging::OnUserWidgetRebuilt;

void FDebugging::BroadcastUserWidgetConstructed(UUserWidget* UserWidget)
{
	FUserWidgetLifetimeArgs Args;
	Args.UserWidget = UserWidget;
	OnUserWidgetConstructed.Broadcast(Args);
}

void FDebugging::BroadcastUserWidgetDestructed(UUserWidget* UserWidget)
{
	FUserWidgetLifetimeArgs Args;
	Args.UserWidget = UserWidget;
	OnUserWidgetDestructed.Broadcast(Args);
}

void FDebugging::BroadcastUserWidgetRebuilt(UUserWidget* UserWidget)
{
	FUserWidgetLifetimeArgs Args;
	Args.UserWidget = UserWidget;
	OnUserWidgetRebuilt.Broadcast(Args);
}
}

#endif // UE_WITH_UMG_DEBUGGING
