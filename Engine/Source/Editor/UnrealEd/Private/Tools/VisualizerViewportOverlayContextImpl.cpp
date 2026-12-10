// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/VisualizerViewportOverlayContextImpl.h"

#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "SEditorViewport.h"
#include "Widgets/SWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VisualizerViewportOverlayContextImpl)

void UVisualizerViewportOverlayContextImpl::SetModeManager(FEditorModeTools* InModeManager)
{
	ModeManager = InModeManager;
}

void UVisualizerViewportOverlayContextImpl::AddOverlayWidget(const TSharedRef<SWidget>& InWidget, int32 InZOrder, EVisualizerOverlayHostPolicy InPolicy)
{
	const bool bIsAlreadyAdded = OverlayWidgets.ContainsByPredicate(
		[&InWidget](const FOverlayWidgetEntry& Entry) { return Entry.Widget == InWidget; });

	if (bIsAlreadyAdded)
	{
		return;
	}

	FOverlayWidgetEntry& AddedEntry = OverlayWidgets.Add_GetRef(FOverlayWidgetEntry{ InWidget, InZOrder, InPolicy });

	// Resolves to nothing until a viewport has been hovered or focused
	SetEntryHost(AddedEntry, ResolveHostViewport());
}

void UVisualizerViewportOverlayContextImpl::RemoveOverlayWidget(const TSharedRef<SWidget>& InWidget)
{
	const int32 EntryIndex = OverlayWidgets.IndexOfByPredicate(
		[&InWidget](const FOverlayWidgetEntry& Entry) { return Entry.Widget == InWidget; });

	if (EntryIndex == INDEX_NONE)
	{
		return;
	}

	SetEntryHost(OverlayWidgets[EntryIndex], nullptr);
	OverlayWidgets.RemoveAt(EntryIndex);
}

void UVisualizerViewportOverlayContextImpl::RemoveAllOverlayWidgets()
{
	for (FOverlayWidgetEntry& Entry : OverlayWidgets)
	{
		SetEntryHost(Entry, nullptr);
	}

	OverlayWidgets.Empty();
}

void UVisualizerViewportOverlayContextImpl::UpdateHostViewports()
{
	if (OverlayWidgets.IsEmpty())
	{
		return;
	}

	const TSharedPtr<SEditorViewport> ResolvedViewport = ResolveHostViewport();

	for (int32 EntryIndex = OverlayWidgets.Num() - 1; EntryIndex >= 0; --EntryIndex)
	{
		FOverlayWidgetEntry& Entry = OverlayWidgets[EntryIndex];
		if (Entry.Policy == EVisualizerOverlayHostPolicy::Pinned && Entry.bWasHosted)
		{
			// Remove if pinned host destroyed
			if (!Entry.Host.IsValid())
			{
				OverlayWidgets.RemoveAt(EntryIndex);
			}

			continue;
		}

		// A cursor over no viewport leaves the widget where it is. Hides itself when the cursor is elsewhere.
		if (!ResolvedViewport.IsValid() || ResolvedViewport == Entry.Host.Pin())
		{
			continue;
		}

		SetEntryHost(Entry, ResolvedViewport);
	}
}

TSharedPtr<SEditorViewport> UVisualizerViewportOverlayContextImpl::ResolveHostViewport() const
{
	if (!ModeManager)
	{
		return nullptr;
	}

	const FEditorViewportClient* ViewportClient = ModeManager->GetHoveredViewportClient();
	if (!ViewportClient)
	{
		ViewportClient = ModeManager->GetFocusedViewportClient();
	}

	return ViewportClient ? ViewportClient->GetEditorViewportWidget() : nullptr;
}

void UVisualizerViewportOverlayContextImpl::SetEntryHost(FOverlayWidgetEntry& InOutEntry, const TSharedPtr<SEditorViewport>& InViewport)
{
	if (const TSharedPtr<SEditorViewport> PreviousViewport = InOutEntry.Host.Pin())
	{
		PreviousViewport->RemoveOverlayWidget(InOutEntry.Widget);
	}

	InOutEntry.Host = InViewport;

	if (!InViewport.IsValid())
	{
		return;
	}

	InViewport->AddOverlayWidget(InOutEntry.Widget, InOutEntry.ZOrder);
	InOutEntry.bWasHosted = true;
}
