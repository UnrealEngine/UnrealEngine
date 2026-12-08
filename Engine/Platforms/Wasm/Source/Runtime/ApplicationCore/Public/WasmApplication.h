// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericApplication.h"
#include "WasmWindow.h"

THIRD_PARTY_INCLUDES_START
#include <emscripten/html5.h>
THIRD_PARTY_INCLUDES_END

/**
 * Wasm-specific application implementation.
 */
class FWasmApplication : public GenericApplication
{
public:

	static FWasmApplication* CreateWasmApplication();

	virtual ~FWasmApplication() {}

	void SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler );

	virtual void PollGameDeviceState( const float TimeDelta ) override;

	virtual FPlatformRect GetWorkArea( const FPlatformRect& CurrentWindow ) const override;

	TSharedRef< FGenericWindow > MakeWindow();

	EM_BOOL OnFocusEvent(int eventType, const EmscriptenFocusEvent *focusEvent);
	EM_BOOL OnPointerLockChangeEvent(int eventType, const EmscriptenPointerlockChangeEvent *focusEvent);

private:

	FWasmApplication();

	TSharedPtr< class FWasmInputInterface > InputInterface;
	TSharedRef< class FGenericWindow > ApplicationWindow;

	int32 WarmUpTicks;

	int32 WindowWidth;
	int32 WindowHeight;
};
