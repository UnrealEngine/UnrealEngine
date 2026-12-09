// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

class APlayerController;
class FMountInspectorInputProcessor;
class FMountInspectorViewModel;
class FMountInspectorSlateIMRenderer;
class SWidget;
class UGameViewportClient;

/** Owns the panel while it is open: the view model, the renderer, input capture and the per-frame tick. */
class FMountInspectorHost
{
public:
	FMountInspectorHost();
	~FMountInspectorHost();

	bool IsOpen() const;

	/** Does nothing if the panel is already open. */
	void Open();

	void Close();

	/** Opens the panel if it is closed and closes it if it is open. */
	void Toggle();

private:
	void Tick(float DeltaTime);

	/** Takes input away from the game and shows the cursor, so the panel gets keys and mouse. */
	void CaptureInput(APlayerController& Controller, const TSharedRef<SWidget>& WidgetToFocus);

	/** Gives input back to the game. Does nothing if nothing is captured. */
	void RestoreInput();

	TSharedPtr<FMountInspectorViewModel> ViewModel;
	TUniquePtr<FMountInspectorSlateIMRenderer> Renderer;
	TSharedPtr<FMountInspectorInputProcessor> InputProcessor;
	TSharedPtr<SWidget> RootWidget;
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	TWeakObjectPtr<APlayerController> PlayerController;
	FDelegateHandle PreTickHandle;

	bool bCloseRequested = false;
	bool bShowedMouseCursor = false;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
