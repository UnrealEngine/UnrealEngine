// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Set.h"
#include "Framework/Application/IInputProcessor.h"
#include "InputCoreTypes.h"
#include "Templates/SharedPointer.h"

class FMountInspectorViewModel;

/**
 * Turns keyboard and gamepad input into view model actions while the panel is open.
 * It consumes every gamepad key, and a keyboard key only when the view model acted on it. Other keys, such as Tab, go on to Slate
 * and the focused widget.
 */
class FMountInspectorInputProcessor final : public IInputProcessor
{
public:
	explicit FMountInspectorInputProcessor(const TSharedRef<FMountInspectorViewModel>& InViewModel);

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override;
	virtual const TCHAR* GetDebugName() const override;

private:
	TSharedRef<FMountInspectorViewModel> ViewModel;

	/** Keyboard keys whose press was consumed, so their release can be consumed too. */
	TSet<FKey> ConsumedKeys;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
