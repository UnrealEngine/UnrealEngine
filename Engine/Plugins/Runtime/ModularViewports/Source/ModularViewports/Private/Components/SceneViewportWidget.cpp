// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/SceneViewportWidget.h"
#include "Camera/CameraComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/AuxiliaryGameInstance.h"
#include "Camera/CameraViewportClient.h"
#include "GameFramework/PlayerViewportClient.h"
#include "ViewportFunctions.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SViewport.h"
#include "Slate/SGameLayerManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"

#define LOCTEXT_NAMESPACE "UMG"

USceneViewport::USceneViewport(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, bRenderDirectlyToWindow(false)
	, bEnableGammaCorrection(true)
	, bReverseGammaCorrection(false)
	, bEnableBlending(false)
	, bPreMultipliedAlpha(true)
	, bIgnoreTextureAlpha(true)
{
	bIsVariable = true;
	bCanHaveMultipleChildren = false;
}

UGameInstance* USceneViewport::GetInnerGameInstance() const
{
	return GameInstanceAssembly.IsValid() ? GameInstanceAssembly->GetGameInstance() : nullptr;
}

void USceneViewport::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	if (GEngine && SceneViewport.IsValid())
	{
		GEngine->UnregisterViewport(SceneViewport.ToSharedRef());
	}
	ViewportWidget.Reset();
}

void USceneViewport::BeginDestroy()
{
	Unbind();
	GameInstanceAssembly.Reset();
	Client.Reset();
	Super::BeginDestroy();
}

TSharedRef<SWidget> USceneViewport::RebuildWidget()
{
	using namespace UE::Engine;

	if (IsDesignTime())
	{
		return SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
					.Text(LOCTEXT("Viewport", "Viewport"))
			];
	}

	if (!Client.IsValid() && !AutoLoadWorldAsset.IsNull())
	{
		if (!GameInstanceAssembly.IsValid())
		{
			GameInstanceAssembly = FAuxiliaryGameInstance::MakeUnique(AutoLoadWorldAsset);
		}
		if (UGameInstance* GameInstance = GameInstanceAssembly->GetGameInstance())
		{
			Client = GameInstance->GetGameViewportClient();
			Bind();
		}
	}

	ViewportWidget = SNew(SViewport)
		.ShowEffectWhenDisabled(false) // Editor-specific behavior
		.RenderDirectlyToWindow(bRenderDirectlyToWindow)
		.EnableGammaCorrection(bEnableGammaCorrection)
		.ReverseGammaCorrection(bReverseGammaCorrection)
		.EnableBlending(bEnableBlending)
		.PreMultipliedAlpha(bPreMultipliedAlpha)
		.IgnoreTextureAlpha(bIgnoreTextureAlpha);

	Bind();

	return ViewportWidget.ToSharedRef();
}

void USceneViewport::OnSlotAdded(UPanelSlot* InSlot)
{
	TSharedPtr<SOverlay> Overlay = GameInstanceAssembly.IsValid() ? GameInstanceAssembly->GetOverlayWidget() : nullptr;
	if (Overlay.IsValid())
	{
		const int32 ZOrder = TNumericLimits<int32>::Max();
		if (Overlay->HasSlotWithZOrder(ZOrder))
		{
			Overlay->RemoveSlot(ZOrder);
		}
		if (InSlot->Content)
		{
			Overlay->AddSlot(ZOrder)
				[
					InSlot->Content->TakeWidget()
				];
		}
	}
	else if (ViewportWidget.IsValid())
	{
		ViewportWidget->SetContent(InSlot->Content ? InSlot->Content->TakeWidget() : SNullWidget::NullWidget);
	}
}

void USceneViewport::OnSlotRemoved(UPanelSlot* InSlot)
{
	TSharedPtr<SOverlay> Overlay = GameInstanceAssembly.IsValid() ? GameInstanceAssembly->GetOverlayWidget() : nullptr;
	if (Overlay.IsValid())
	{
		const int32 ZOrder = TNumericLimits<int32>::Max();
		if (Overlay->HasSlotWithZOrder(ZOrder))
		{
			Overlay->RemoveSlot(ZOrder);
		}
	}
	else if (ViewportWidget.IsValid())
	{
		ViewportWidget->SetContent(SNullWidget::NullWidget);
	}
}

#if WITH_EDITOR

const FText USceneViewport::GetPaletteCategory()
{
	return LOCTEXT("Primitive", "Primitive");
}

#endif

void USceneViewport::ShowGame(const TSoftObjectPtr<UWorld>& Asset)
{
	using namespace UE::Engine;

	TUniquePtr<FAuxiliaryGameInstance> NewAssembly = FAuxiliaryGameInstance::MakeUnique(Asset);
	UGameInstance* GameInstance = NewAssembly->GetGameInstance();
	if (!GameInstance)
	{
		return;
	}

	GameInstanceAssembly = MoveTemp(NewAssembly);
	Client = GameInstance->GetGameViewportClient();
	Bind();
}

void USceneViewport::ShowCamera(const UCameraComponent& Camera)
{
	Client = MakeShared<UE::FCameraViewportClient>(Camera);
	Bind();
}

void USceneViewport::ShowPlayer(ULocalPlayer& Player)
{
	Client = MakeShared<UE::FPlayerViewportClient>(Player);
	Bind();
}

void USceneViewport::Unbind()
{
	if (GEngine && SceneViewport.IsValid())
	{
		GEngine->UnregisterViewport(SceneViewport.ToSharedRef());
	}
	if (Client.IsUObject())
	{
		// By the BindGame contract, a UObject-backed client is always a UGameViewportClient.
		static_cast<UGameViewportClient*>(Client.Get())->Viewport = nullptr;
	}
	SceneViewport.Reset();
}

void USceneViewport::Bind()
{
	Unbind();

	if (!ViewportWidget.IsValid() || !Client.IsValid())
	{
		return;
	}

	if (GetChildrenCount() > 0)
	{
		OnSlotRemoved(GetContentSlot());
	}

	SceneViewport = UE::Engine::Bind(Client, ViewportWidget.ToSharedRef());

	if (Client.IsUObject())
	{
		// By the BindGame contract, a UObject-backed client is always a UGameViewportClient.
		GameInstanceAssembly->Bind(*SceneViewport);
	}
	else
	{
		ViewportWidget->SetContent(SNullWidget::NullWidget);
	}

	if (GetChildrenCount() > 0)
	{
		OnSlotAdded(GetContentSlot());
	}
}

/////////////////////////////////////////////////////

#undef LOCTEXT_NAMESPACE
