// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Experimental/ZenServerInterface.h"
#include "ZenServiceInstanceManager.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

#define UE_API STORAGESERVERWIDGETS_API

class SZenServiceStatus : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SZenServiceStatus)
		: _ZenServiceInstance(nullptr)
	{ }

	SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::FZenServiceInstance>, ZenServiceInstance);

	// Distinguishes confirmed stopped from unresolved/transitional state.
	SLATE_ATTRIBUTE(UE::Zen::FServiceInstanceManager::EObservedState, ObservedServerState);

	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

private:
	struct FState
	{
		UE::Zen::FZenLocalServiceRunContext RunContext;
		FString Version;
		UE::Zen::FGCStatus GCStatus;
		UE::Zen::FZenCacheStats ZenCacheStats;
		UE::Zen::FZenProjectStats ZenProjectStats;
		uint16 LocalPort = 0;
		bool bHaveStats = false;
		bool bGotRunContext = false;
		UE::Zen::FServiceInstanceManager::EObservedState ServerState = UE::Zen::FServiceInstanceManager::EObservedState::Unknown;
	};
	// Timer, paint and input access are game-thread-confined.
	FState State;

	UE_API const FState& GetCurrentState() const;
	UE_API TSharedRef<SWidget> GetGridPanel();
	UE_API FReply ExploreDataPath_OnClicked();
	UE_API FReply ExploreExecutablePath_OnClicked();

	UE_API EActiveTimerReturnType UpdateState(double InCurrentTime, float InDeltaTime);

	TAttribute<TSharedPtr<UE::Zen::FZenServiceInstance>> ZenServiceInstance;
	TAttribute<UE::Zen::FServiceInstanceManager::EObservedState> ObservedServerState;
};

#undef UE_API
