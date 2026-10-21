// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"

class FSceneViewport;
class SEditorViewport;
struct FSceneCaptureEditorViewport;

namespace UE::SceneCaptureToolset::Recording
{
	/** An editor viewport chosen for recording. */
	struct FResolvedEditorViewport
	{
		TSharedPtr<SEditorViewport> Widget;
		/** What the widget presents: for a level viewport playing PIE in place, the game's viewport. */
		TSharedPtr<FSceneViewport> SceneViewport;
		FString DisplayName;
	};

	/**
	 * Starts following which editor viewport the user last interacted with, by watching Slate focus changes; the
	 * engine records this only for level viewports. Costs one delegate and a weak pointer. StartupModule; game thread.
	 */
	void StartTrackingEditorViewportInteraction();
	void StopTrackingEditorViewportInteraction();

	/** One entry per editor viewport with a live widget and scene viewport, assigning ids as needed. Game thread. */
	TArray<FSceneCaptureEditorViewport> ListEditorViewports();

	/**
	 * ViewportId's viewport when it is set, otherwise the one the user last interacted with if still shown, otherwise the active
	 * level viewport. False with OutError, a complete sentence, when ViewportId is unknown or closed or no viewport
	 * exists. Game thread.
	 */
	bool ResolveEditorViewport(const FString& ViewportId, FResolvedEditorViewport& OutViewport, FString& OutError);

#if WITH_DEV_AUTOMATION_TESTS
	/** The live widget with ViewportId from ListEditorViewports, or null. */
	TSharedPtr<SEditorViewport> FindEditorViewportForTesting(const FString& ViewportId);
#endif
}

#endif // WITH_EDITOR
