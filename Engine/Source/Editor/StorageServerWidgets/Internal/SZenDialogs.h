// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API STORAGESERVERWIDGETS_API

class SWidget;

namespace UE::Zen { class FServiceInstanceManager; }

class SZenStoreStausDialog : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SZenStoreStausDialog) {}
		// Sharing the manager propagates host invalidation to this dialog; null creates a private manager.
		SLATE_ARGUMENT(TSharedPtr<UE::Zen::FServiceInstanceManager>, ServiceInstanceManager)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

private:
	// Child delegates are weak; retain the manager for the panels' lifetime.
	TSharedPtr<UE::Zen::FServiceInstanceManager> ServiceInstanceManager;
};

#undef UE_API
