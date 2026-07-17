// Copyright Epic Games, Inc. All Rights Reserved.
#include "NavLogCommonUIIntent.h"
#include "Input/CommonUIActionRouterBase.h"
#include "CommonInputModeTypes.h"
#include "CommonActivatableWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Editor.h" // GEditor

namespace NavLogCommonUI
{
	// Resolve the GameInstance to inspect. This is a PIE-only tool, so prefer the PIE world's
	// GameInstance rather than GWorld (which in the editor points at the editor world). Falls
	// back to GWorld's GameInstance if no PIE world is available.
	static UGameInstance* ResolvePIEGameInstance()
	{
		if (GEditor && GEditor->PlayWorld)
		{
			if (UGameInstance* GI = GEditor->PlayWorld->GetGameInstance())
			{
				return GI;
			}
		}

		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::PIE && Context.OwningGameInstance)
				{
					return Context.OwningGameInstance;
				}
			}
		}

		if (GWorld)
		{
			return GWorld->GetGameInstance();
		}
		return nullptr;
	}

	static UCommonUIActionRouterBase* FindRouterForUser(int32 UserIndex)
	{
		UGameInstance* GI = ResolvePIEGameInstance();
		if (!GI) { return nullptr; }
		for (ULocalPlayer* LP : GI->GetLocalPlayers())
		{
			if (!LP) { continue; }
			if (UCommonUIActionRouterBase* Router = LP->GetSubsystem<UCommonUIActionRouterBase>())
			{
				if (Router->GetLocalPlayerIndex() == UserIndex)
				{
					return Router;
				}
			}
		}
		return nullptr;
	}

	static FString InputModeToString(ECommonInputMode Mode)
	{
		switch (Mode)
		{
		case ECommonInputMode::Menu: return TEXT("Menu");
		case ECommonInputMode::Game: return TEXT("Game");
		case ECommonInputMode::All:  return TEXT("All");
		default: return TEXT("Unknown");
		}
	}

	FNavLogCommonUIIntent CaptureCommonUIIntent(int32 UserIndex)
	{
		FNavLogCommonUIIntent Intent;
		UCommonUIActionRouterBase* Router = FindRouterForUser(UserIndex);
		if (!Router) { return Intent; } // bValid stays false

		Intent.bValid = true;
		Intent.ActiveInputMode = InputModeToString(Router->GetActiveInputMode());

		if (const UCommonActivatableWidget* Leaf = Router->GetLeafmostActivatableWidget())
		{
			Intent.LeafmostWidget = Leaf->GetClass()->GetName();
		}

#if !UE_BUILD_SHIPPING
		for (const UCommonUIActionRouterBase::FDebugActionDomainRootInfo& Root
			 : Router->GetActionDomainRootNodesDebugInfo())
		{
			if (Root.bIsActiveActionDomainRoot)
			{
				Intent.ActionDomain = Root.DomainName;
				Intent.ActiveRootWidget = Root.RootWidgetName.IsEmpty()
					? Root.RootClassName : Root.RootWidgetName;
				break;
			}
		}
#endif
		return Intent;
	}
}
