// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckOverlayRegistry.h"
#include "Engine/GameViewportClient.h"
#include "PlayCheckModule.h"
#include "Widgets/SWidget.h"

void FPlayCheckOverlayRegistry::RegisterOverlay(const UGameViewportClient& ViewportClient, const TSharedRef<SWidget>& Widget)
{
	check(IsInGameThread());
	PruneDeadEntries();
	FOverlayEntry* const ExistingEntry = Entries.FindByPredicate([&Widget](const FOverlayEntry& Entry)
	{
		return Entry.Widget.HasSameObject(&Widget.Get());
	});
	if (ExistingEntry != nullptr)
	{
		ExistingEntry->ViewportClient = &ViewportClient;
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckOverlayRegistry: overlay %ls moved to viewport client %ls (%d registered)",
			*Widget->GetTypeAsString(), *ViewportClient.GetName(), Entries.Num());
		return;
	}
	Entries.Add(FOverlayEntry{ &ViewportClient, Widget });
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckOverlayRegistry: overlay %ls registered for viewport client %ls (%d registered)",
		*Widget->GetTypeAsString(), *ViewportClient.GetName(), Entries.Num());
}

void FPlayCheckOverlayRegistry::UnregisterOverlay(const TSharedRef<SWidget>& Widget)
{
	check(IsInGameThread());
	const int32 RemovedCount = Entries.RemoveAll([&Widget](const FOverlayEntry& Entry)
	{
		return Entry.Widget.HasSameObject(&Widget.Get());
	});
	PruneDeadEntries();
	if (RemovedCount == 0)
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckOverlayRegistry: overlay %ls was not registered -- nothing to unregister",
			*Widget->GetTypeAsString());
		return;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckOverlayRegistry: overlay %ls unregistered (%d registered)",
		*Widget->GetTypeAsString(), Entries.Num());
}

void FPlayCheckOverlayRegistry::PruneDeadEntries()
{
	Entries.RemoveAll([](const FOverlayEntry& Entry)
	{
		return !Entry.ViewportClient.IsValid() || !Entry.Widget.IsValid();
	});
}

FPlayCheckOverlayRegistry::FScopedHideOverlays::FScopedHideOverlays(const UGameViewportClient& ViewportClient)
{
	check(IsInGameThread());
	FPlayCheckOverlayRegistry& Registry = FPlayCheckModule::GetOverlayRegistry();
	Registry.PruneDeadEntries();
	for (const FOverlayEntry& Entry : Registry.Entries)
	{
		if (Entry.ViewportClient.Get() != &ViewportClient)
		{
			continue;
		}
		const TSharedPtr<SWidget> Widget = Entry.Widget.Pin();
		check(Widget.IsValid());
		HiddenOverlays.Add(FHiddenOverlay{ Widget.ToSharedRef(), Widget->GetVisibility() });
		Widget->SetVisibility(EVisibility::Hidden);
	}
	if (!HiddenOverlays.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Verbose, "FScopedHideOverlays: %d PlayCheck overlay(s) hidden in viewport client %ls for a show-UI frame",
			HiddenOverlays.Num(), *ViewportClient.GetName());
	}
}

FPlayCheckOverlayRegistry::FScopedHideOverlays::~FScopedHideOverlays()
{
	for (const FHiddenOverlay& HiddenOverlay : HiddenOverlays)
	{
		HiddenOverlay.Widget->SetVisibility(HiddenOverlay.RecordedVisibility);
	}
	if (!HiddenOverlays.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Verbose, "FScopedHideOverlays: %d PlayCheck overlay(s) restored after the show-UI frame",
			HiddenOverlays.Num());
	}
}
