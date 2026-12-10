// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/UMGRuntimeBridge.h"

#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Features/IModularFeatures.h"
#include "Templates/UniquePtr.h"

namespace UE::UMG::Private
{
	/** UMG-side implementation of the Engine-defined IUMGRuntimeBridge modular feature. */
	class FUMGRuntimeBridge : public IUMGRuntimeBridge
	{
	public:
		virtual UObject* CreateUserWidget(UGameInstance* OwningGameInstance, UClass* UserWidgetClass) override
		{
			if (OwningGameInstance && UserWidgetClass)
			{
				return UUserWidget::CreateWidgetInstance(*OwningGameInstance, UserWidgetClass, NAME_None);
			}
			return nullptr;
		}

		virtual TSharedPtr<SWidget> TakeWidget(UObject* UserWidgetObject) override
		{
			if (UUserWidget* UserWidget = Cast<UUserWidget>(UserWidgetObject))
			{
				return UserWidget->TakeWidget();
			}
			return nullptr;
		}

		virtual bool TryGetOwningLocalPlayerFromUserWidget(const UObject* ContextObject, ULocalPlayer*& OutLocalPlayer) const override
		{
			if (const UUserWidget* UserWidget = Cast<UUserWidget>(ContextObject))
			{
				OutLocalPlayer = UserWidget->GetOwningLocalPlayer();
				return true;
			}
			return false;
		}
	};

	static TUniquePtr<FUMGRuntimeBridge> GUMGRuntimeBridge;
}

void RegisterUMGRuntimeBridge()
{
	using namespace UE::UMG::Private;
	if (!GUMGRuntimeBridge)
	{
		GUMGRuntimeBridge = MakeUnique<FUMGRuntimeBridge>();
		IModularFeatures::Get().RegisterModularFeature(IUMGRuntimeBridge::FeatureName, GUMGRuntimeBridge.Get());
	}
}

void UnregisterUMGRuntimeBridge()
{
	using namespace UE::UMG::Private;
	if (GUMGRuntimeBridge)
	{
		IModularFeatures::Get().UnregisterModularFeature(IUMGRuntimeBridge::FeatureName, GUMGRuntimeBridge.Get());
		GUMGRuntimeBridge.Reset();
	}
}
