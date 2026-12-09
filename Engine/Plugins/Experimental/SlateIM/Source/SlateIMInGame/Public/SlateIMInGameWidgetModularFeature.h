// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Features/IModularFeature.h"
#include "HAL/IConsoleManager.h"
#include "SlateIMInGameDockTab.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPtr.h"

#include <type_traits>

#define UE_API SLATEIMINGAME_API

class ASlateIMInGameWidgetBase;

namespace SlateIMInGameWidget
{
	extern UE_API const FLazyName ModularFeatureName;
}

class FSlateIMInGameWidgetModularFeature : public IModularFeature
{
public:
	UE_API FSlateIMInGameWidgetModularFeature(const FString& InPath, const TSubclassOf<ASlateIMInGameWidgetBase>& InWidgetClass);
	UE_API ~FSlateIMInGameWidgetModularFeature();

	template<typename TWidget>
	static TUniquePtr<FSlateIMInGameWidgetModularFeature> MakeDockable(const FString& InPath, const FSlateIMInGameDockTabArgs& InDockTabArgs)
	{
		static_assert(std::is_base_of_v<ASlateIMInGameNomadTab, TWidget>, "Dockable in-game widgets must derive from ASlateIMInGameNomadTab");

		TUniquePtr<FSlateIMInGameWidgetModularFeature> Feature = MakeUnique<FSlateIMInGameWidgetModularFeature>(InPath, TWidget::StaticClass());
		Feature->InitDockTab(TWidget::StaticClass(), InDockTabArgs);
		return Feature;
	}

	static TSoftClassPtr<ASlateIMInGameWidgetBase> FindWidgetClass(const FName Type, const FString& InPath);

protected:
	void ToggleWidget(UWorld* World);

	FString Path;
	TSoftClassPtr<ASlateIMInGameWidgetBase> WidgetClass;
	FAutoConsoleCommandWithWorld WidgetCommand;

private:
	UE_API void InitDockTab(const TSubclassOf<ASlateIMInGameNomadTab>& InWidgetClass, const FSlateIMInGameDockTabArgs& InDockTabArgs);

	TUniquePtr<FSlateIMInGameDockTab> DockTab;
};

#undef UE_API