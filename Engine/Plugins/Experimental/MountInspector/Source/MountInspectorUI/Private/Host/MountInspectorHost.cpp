// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Host/MountInspectorHost.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Host/MountInspectorInputProcessor.h"
#include "MountInspectorModel.h"
#include "Renderers/SlateIM/MountInspectorSlateIMRenderer.h"
#include "ViewModel/MountInspectorViewModel.h"
#include "Widgets/SWidget.h"

namespace UE::MountInspector::Private
{

/** Above the game's own viewport content. */
constexpr int32 PanelZOrder = 10000;

} // namespace UE::MountInspector::Private

FMountInspectorHost::FMountInspectorHost() = default;

FMountInspectorHost::~FMountInspectorHost()
{
	Close();
}

bool FMountInspectorHost::IsOpen() const
{
	return ViewModel.IsValid();
}

void FMountInspectorHost::Toggle()
{
	if (IsOpen())
	{
		Close();
		return;
	}

	Open();
}

void FMountInspectorHost::Open()
{
	if (IsOpen() || !FSlateApplication::IsInitialized() || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}

	UGameViewportClient* GameViewport = GEngine->GameViewport;
	APlayerController* Controller = GEngine->GetFirstLocalPlayerController(GameViewport->GetWorld());
	if (Controller == nullptr)
	{
		return;
	}

	ViewModel = MakeShared<FMountInspectorViewModel>(GetMountInspectorModel());
	ViewModel->OnCloseRequested.BindLambda([this]()
	{
		bCloseRequested = true;
	});

	Renderer = MakeUnique<FMountInspectorSlateIMRenderer>();
	RootWidget = Renderer->CreateRootWidget(ViewModel.ToSharedRef());
	if (!RootWidget.IsValid())
	{
		Renderer.Reset();
		ViewModel.Reset();
		return;
	}

	// Gathers from the providers and scans the disk, so it waits until the panel is known to open.
	ViewModel->Open();

	ViewportClient = GameViewport;
	ViewportClient->AddViewportWidgetContent(RootWidget.ToSharedRef(), UE::MountInspector::Private::PanelZOrder);

	CaptureInput(*Controller, RootWidget.ToSharedRef());

	InputProcessor = MakeShared<FMountInspectorInputProcessor>(ViewModel.ToSharedRef());
	FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);

	PreTickHandle = FSlateApplication::Get().OnPreTick().AddRaw(this, &FMountInspectorHost::Tick);
}

void FMountInspectorHost::Close()
{
	if (!IsOpen())
	{
		return;
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPreTick().Remove(PreTickHandle);
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}

	PreTickHandle.Reset();
	InputProcessor.Reset();

	RestoreInput();

	if (UGameViewportClient* GameViewport = ViewportClient.Get())
	{
		GameViewport->RemoveViewportWidgetContent(RootWidget.ToSharedRef());
	}

	ViewportClient.Reset();

	Renderer->DestroyRootWidget();
	Renderer.Reset();
	RootWidget.Reset();
	ViewModel.Reset();
	bCloseRequested = false;
}

void FMountInspectorHost::CaptureInput(APlayerController& Controller, const TSharedRef<SWidget>& WidgetToFocus)
{
	PlayerController = &Controller;
	bShowedMouseCursor = Controller.bShowMouseCursor;

	Controller.SetInputMode(FInputModeUIOnly().SetWidgetToFocus(WidgetToFocus));
	Controller.bShowMouseCursor = true;

	FSlateApplication::Get().SetAllUserFocus(WidgetToFocus);
}

void FMountInspectorHost::RestoreInput()
{
	APlayerController* Controller = PlayerController.Get();
	PlayerController.Reset();
	if (Controller != nullptr)
	{
		// APlayerController does not expose its current input mode, so it can't be saved and restored exactly.
		// A game that showed the cursor was using UI input, so it gets game and UI. Otherwise it gets game only.
		if (bShowedMouseCursor)
		{
			Controller->SetInputMode(FInputModeGameAndUI());
		}
		else
		{
			Controller->SetInputMode(FInputModeGameOnly());
		}
		Controller->bShowMouseCursor = bShowedMouseCursor;
	}
	else if (UGameViewportClient* GameViewport = ViewportClient.Get())
	{
		// The controller is gone, for example after a map change, but the UI-only mode set this on the viewport.
		GameViewport->SetIgnoreInput(false);
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void FMountInspectorHost::Tick(float DeltaTime)
{
	// The viewport and the controller go away while the panel is open, for example when a PIE session ends or the map changes.
	const bool bPanelGone = !ViewportClient.IsValid() || !PlayerController.IsValid();
	if (bCloseRequested || bPanelGone)
	{
		Close();
		return;
	}

	ViewModel->Tick(FPlatformTime::Seconds());
	if (!Renderer->Tick())
	{
		Close();
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
