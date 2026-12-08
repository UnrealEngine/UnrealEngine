// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/ICursor.h"
#include "Templates/SharedPointer.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Containers/BitArray.h"
THIRD_PARTY_INCLUDES_START
	#include <emscripten/html5.h>
THIRD_PARTY_INCLUDES_END

#define WASM_INPUT_INTERFACE_MAX_CONTROLLERS 5
#define WASM_INPUT_INTERFACE_BUTTON_MAPPING_CAP 16

/**
 * Interface class for Wasm input devices
 */
class FWasmInputInterface
{
public:
	/** Initialize the interface */
	static TSharedRef< FWasmInputInterface > Create(  const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor );

public:

	~FWasmInputInterface() {}

	void SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler);

	/** Tick the interface (i.e check for new controllers) */
	void Tick(float DeltaTime);
	/**
	 * Poll for controller state and send events if needed
	 */
	void SendControllerEvents();


private:

	FWasmInputInterface( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor );


private:

	TSharedRef< FGenericApplicationMessageHandler > MessageHandler;
	const TSharedPtr< ICursor > Cursor;

	TBitArray<FDefaultBitArrayAllocator> KeyStates;

	EmscriptenGamepadEvent PrevGamePadState[WASM_INPUT_INTERFACE_MAX_CONTROLLERS];
	double LastPressedTime[WASM_INPUT_INTERFACE_MAX_CONTROLLERS][WASM_INPUT_INTERFACE_BUTTON_MAPPING_CAP];

	
	static void InitializeBrowserThread(void* This);
	
	static EM_BOOL KeyCallbackBrowserThread(int eventType, const EmscriptenKeyboardEvent *e, void *userData);
	void OnKeyEvent(int eventType, const EmscriptenKeyboardEvent *keyEvent);
	
	static EM_BOOL MouseCallbackBrowserThread(int eventType, const EmscriptenMouseEvent *e, void *userData);
	void OnMouseEvent(int eventType, const EmscriptenMouseEvent *mouseEvent);
	
	static EM_BOOL WheelCallbackBrowserThread(int eventType, const EmscriptenWheelEvent *e, void *userData);
	void OnWheelEvent(int eventType, const EmscriptenWheelEvent *wheelEvent);

	// pass events from browser thread to game thread
	static FCriticalSection EventSection;
	
	static TArray<int> MouseEventTypes;
	static TArray<EmscriptenMouseEvent> MouseEvents;
	
	static TArray<int> KeyboardEventTypes;
	static TArray<EmscriptenKeyboardEvent> KeyboardEvents;
	
	
};
