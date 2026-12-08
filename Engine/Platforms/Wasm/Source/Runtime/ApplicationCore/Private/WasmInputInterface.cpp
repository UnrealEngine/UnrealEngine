// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmInputInterface.h"
#include "WasmCursor.h"
#include "HAL/OutputDevices.h"
#include "HAL/PlatformTime.h"

DECLARE_LOG_CATEGORY_EXTERN(LogWasm, Log, All);
DEFINE_LOG_CATEGORY(LogWasm);
DEFINE_LOG_CATEGORY_STATIC(LogWasmInput, Log, All);

THIRD_PARTY_INCLUDES_START
#include <emscripten/threading.h>
#include <emscripten/proxying.h>
#include <emscripten/key_codes.h>
#include <emscripten/html5.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
THIRD_PARTY_INCLUDES_END

FCriticalSection FWasmInputInterface::EventSection;
TArray<int> FWasmInputInterface::MouseEventTypes;
TArray<EmscriptenMouseEvent> FWasmInputInterface::MouseEvents;
TArray<int> FWasmInputInterface::KeyboardEventTypes;
TArray<EmscriptenKeyboardEvent> FWasmInputInterface::KeyboardEvents;


// Web page developers have the following choices to hook into UE4's processing of input events. Implement a flexible
// mechanism for users to choose from, since for most developers, recompiling from source to customize behavior would be a difficult
// feat.
// Input event has two modes: 'process' or 'discard'. With 'process', UE4 will act on the received input event. With 'discard', the
// given input event is filtered out and not passed to UE4.
// Suppress action has three modes: 'default', 'no', and 'yes'. With 'no', UE4 input handling will not suppress default browser
// navigation from occurring. With 'yes', UE4 will call event.preventDefault(); to make browser not act on the input event. With
// 'default', UE4 will use its default set of heuristics to suppress the event or not.
#define UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_DEFAULT 0
#define UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_NO 1
#define UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_YES 2
#define UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_DEFAULT 3
#define UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_NO 4
#define UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_YES 5

// Due to security, web browsers require that mouse pointer lock and fullscreen change requests are performed inside
// browser's user-initiated keyboard and mouse input handlers. However, when running in multithreaded mode, all input
// events are asynchronously routed to UE4 application thread to handle. This asynchronicity prevents us from synchronously
// asking UE4 engine whether to request pointer lock or not. Therefore use the following global data field to create
// a shared memory location where UE4 engine posts information whether it thinks mouse should now be locked or not.
// By reading this shared memory location, the browser thread side can synchronously deduce when to initiate pointer lock
// requests.
static volatile bool ue4_desires_pointer_lock = false;


void FWasmInputInterface::InitializeBrowserThread(void* This)
{
	emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, This, 0, KeyCallbackBrowserThread);
	emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, This, 0, KeyCallbackBrowserThread);
	emscripten_set_keypress_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, This, 0, KeyCallbackBrowserThread);

	emscripten_set_mousedown_callback("#canvas", This, 0, MouseCallbackBrowserThread);
	emscripten_set_mouseup_callback("#canvas", This, 0, MouseCallbackBrowserThread);
	emscripten_set_mousemove_callback("#canvas", This, 0, MouseCallbackBrowserThread);

	emscripten_set_wheel_callback("#canvas", This, 0, WheelCallbackBrowserThread);
}



#define AxisMappingCap 4
static FGamepadKeyNames::Type AxisMapping[AxisMappingCap] =
{
	FGamepadKeyNames::LeftAnalogX,
	FGamepadKeyNames::LeftAnalogY,
	FGamepadKeyNames::RightAnalogX,
	FGamepadKeyNames::RightAnalogY
};

// Axis Mapping, reversed or not.
static int Reversed[4] =
{
	1,
	-1,
	1,
	-1
};

// all are digital except Left and Right Trigger Analog.
static FGamepadKeyNames::Type ButtonMapping[WASM_INPUT_INTERFACE_BUTTON_MAPPING_CAP] =
{
	FGamepadKeyNames::FaceButtonBottom,
	FGamepadKeyNames::FaceButtonRight,
	FGamepadKeyNames::FaceButtonLeft,
	FGamepadKeyNames::FaceButtonTop,
	FGamepadKeyNames::LeftShoulder,
	FGamepadKeyNames::RightShoulder,
	FGamepadKeyNames::LeftTriggerThreshold,
	FGamepadKeyNames::RightTriggerThreshold,
	FGamepadKeyNames::SpecialLeft,
	FGamepadKeyNames::SpecialRight,
	FGamepadKeyNames::LeftStickDown,
	FGamepadKeyNames::RightStickDown,
	FGamepadKeyNames::DPadUp,
	FGamepadKeyNames::DPadDown,
	FGamepadKeyNames::DPadLeft,
	FGamepadKeyNames::DPadRight
};


TSharedRef< FWasmInputInterface > FWasmInputInterface::Create(  const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor )
{
	return MakeShareable( new FWasmInputInterface( InMessageHandler, InCursor ) );
}

EM_BOOL mouse_move_callback(int evType, const EmscriptenMouseEvent* evt, void* userData) {
	/* rescale (in case canvas is being scaled)*/
	double client_w, client_h, xscale, yscale;
	int canvas_w, canvas_h;
	emscripten_get_canvas_element_size("#canvas", &canvas_w, &canvas_h);
	emscripten_get_element_css_size("#canvas", &client_w, &client_h);
	xscale = canvas_w/client_w;
	yscale = canvas_h/client_h;
	int calc_x = (int)(evt->canvasX*xscale + .5);
	int calc_y = (int)(evt->canvasY*yscale + .5);
	UE_LOGF(LogWasmInput, Verbose, "MouseMoveCB Pos(%d or %d, %d or %d) XRel:%d YRel:%d", evt->canvasX, calc_x, evt->canvasY, calc_y, evt->movementX, evt->movementY);
	(*((const TSharedPtr< ICursor >*)userData))->SetPosition(calc_x, calc_y);
	return 0;
}

FWasmInputInterface::FWasmInputInterface( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler, const TSharedPtr< ICursor >& InCursor )
	: MessageHandler( InMessageHandler )
	, Cursor( InCursor )
{
//	emscripten_set_mousemove_callback("canvas", (void*)&Cursor, 1, mouse_move_callback);
	
//	ue4ThreadId = pthread_self();

	em_proxying_queue* SystemQueue = emscripten_proxy_get_system_queue();
	pthread_t MainThreadId = emscripten_main_runtime_thread_id();

	if (!emscripten_proxy_async(SystemQueue, MainThreadId, InitializeBrowserThread, this))
	{
		UE_LOGF(LogWasmInput, Fatal, "emscripten_proxy_async failed");
	}
}

void FWasmInputInterface::SetMessageHandler( const TSharedRef< FGenericApplicationMessageHandler >& InMessageHandler )
{
	MessageHandler = InMessageHandler;
}

void FWasmInputInterface::Tick( float DeltaTime)
{
	TArray<int> LocalMouseEventTypes;
	TArray<EmscriptenMouseEvent> LocalMouseEvents;
	TArray<int> LocalKeyboardEventTypes;
	TArray<EmscriptenKeyboardEvent> LocalKeyboardEvents;
	
	{
		FScopeLock Lock(&EventSection);
		
		LocalMouseEventTypes = MoveTemp(MouseEventTypes);
		MouseEventTypes.Reset();
		
		LocalMouseEvents = MoveTemp(MouseEvents);
		MouseEvents.Reset();
		
		LocalKeyboardEventTypes = MoveTemp(KeyboardEventTypes);
		KeyboardEventTypes.Reset();
		
		LocalKeyboardEvents = MoveTemp(KeyboardEvents);
		KeyboardEvents.Reset();
	}
	
	for (int Index = 0; Index < LocalMouseEvents.Num(); Index++)
	{
		OnMouseEvent(LocalMouseEventTypes[Index], &LocalMouseEvents[Index]);
	}
	
	for (int Index = 0; Index < LocalKeyboardEvents.Num(); Index++)
	{
		OnKeyEvent(LocalKeyboardEventTypes[Index], &LocalKeyboardEvents[Index]);
	}
	
	
	// Update information to the web browser main thread about whether UE4 engine would like the browser pointer lock
	// to be active ...
	ue4_desires_pointer_lock = (((FWasmCursor*)Cursor.Get())->LockStatus && !((FWasmCursor*)Cursor.Get())->CursorStatus);

	// ... and if not, check if it was, and we should be exiting pointer lock mode.
	if (!ue4_desires_pointer_lock)
	{
		EmscriptenPointerlockChangeEvent pointerlockStatus = {};
		emscripten_get_pointerlock_status(&pointerlockStatus);
		if (pointerlockStatus.isActive)
		{
			emscripten_exit_pointerlock();
		}
	}
}


// In browsers, KeyDown events do not carry a "character code" for most characters, but KeyPresses do.
// For WSAD input, we'd like to know the character code of the button press already at KeyDown time, so
// use the following method to interpret it from the event structure already at KeyDown event.
static int InterpretCharCode(int eventType, const EmscriptenKeyboardEvent *keyEvent)
{
	if (eventType == EMSCRIPTEN_EVENT_KEYPRESS && keyEvent->which) return keyEvent->which;
	if (keyEvent->charCode) return keyEvent->charCode;
	if (strlen(keyEvent->key) == 1) return (int)tolower(keyEvent->key[0]);
	if (keyEvent->which) return keyEvent->which;
	return keyEvent->keyCode;
}

// Counts the length of the given UTF8 string in number of characters (and not bytes)
static int NumCharsInUTF8String(const unsigned char *str)
{
	if (!str) return 0;
	int numChars = 0;
	while(*str)
	{
		if ((*str++ & 0xC0) != 0x80) ++numChars; // Skip all continuation bytes
	}
	return numChars;
}

// Converts a single UTF8 encoded character to a 32-bit Unicode codepoint.
static unsigned int Utf8CharToUtf32(const unsigned char *utf8Char)
{
	if (((*utf8Char) & 0x80) == 0) return (unsigned int)*utf8Char;
	if (((*utf8Char) & 0xE0) == 0xC0) return (((unsigned int)utf8Char[0] & 31) << 6) | ((unsigned int)utf8Char[1] & 63);
	if (((*utf8Char) & 0xF0) == 0xE0) return (((unsigned int)utf8Char[0] & 15) << 12) | (((unsigned int)utf8Char[1] & 63) << 6) | ((unsigned int)utf8Char[2] & 63);
	if (((*utf8Char) & 0xF8) == 0xF0) return (((unsigned int)utf8Char[0] & 7) << 18) | (((unsigned int)utf8Char[1] & 63) << 12) | (((unsigned int)utf8Char[2] & 63) << 6) | ((unsigned int)utf8Char[3] & 63);
	if (((*utf8Char) & 0xFC) == 0xF8) return (((unsigned int)utf8Char[0] & 3) << 24) | (((unsigned int)utf8Char[1] & 63) << 18) | (((unsigned int)utf8Char[2] & 63) << 12) | (((unsigned int)utf8Char[3] & 63) << 6) | ((unsigned int)utf8Char[4] & 63);
	return (((unsigned int)utf8Char[0] & 1) << 30) | (((unsigned int)utf8Char[1] & 63) << 24) | (((unsigned int)utf8Char[2] & 63) << 18) | (((unsigned int)utf8Char[3] & 63) << 12) | (((unsigned int)utf8Char[4] & 63) << 6) | ((unsigned int)utf8Char[5] & 63);
}

// Converts a UTF8 encoded string to a UTF32 string.
static void Utf8StringToUtf32(unsigned int *dstUtf32, int maxBytesToWrite, const unsigned char *utf8)
{
	unsigned int *end = dstUtf32 + (maxBytesToWrite - 4)/4;
	if (utf8)
	{
		while(*utf8 && dstUtf32 < end)
		{
			*dstUtf32++ = Utf8CharToUtf32(utf8++);
			while(*utf8 && (*utf8 & 0xC0) == 0x80)
				++utf8; // Skip all continuation bytes
		}
	}
	*dstUtf32 = 0;
}

// This function is called on the main browser thread, and not on the application main thread!
// Therefore do not access any Unreal Engine 4 data structures in this function.
EM_BOOL FWasmInputInterface::KeyCallbackBrowserThread(int eventType, const EmscriptenKeyboardEvent *e, void *userData)
{
	// Event callback handling is a bit tricky when multithreading is involved. This is because we want to process
	// the actual keyboard event on the UE4 main application thread, but we also want to choose to suppress some keys
	// from getting the default browser behavior. For example, the Space key should not navigate the page one full
	// page down, and Tab key should not cycle between DOM element focus, (at least not when we are in pointer lock mode)

	// Proxy the input event to the UE4 main engine thread, and decide after that in browser thread whether to suppress the event or not.
	// Allow web page developer to hook into this process, so that they have means to fine tune the behavior without having to rebuild
	// the engine.

	int domPhysicalKeyCode = emscripten_compute_dom_pk_code(e->code);

	EmscriptenPointerlockChangeEvent pointerlockStatus = {};
	emscripten_get_pointerlock_status(&pointerlockStatus);

	EmscriptenFullscreenChangeEvent fullscreenStatus = {};
	emscripten_get_fullscreen_status(&fullscreenStatus);

	// User web pages may have other input elements which should function normally and be able to take keyboard input to enter text etc.
	// Therefore we process keyboard input only if it looks like user is not interacting with other DOM elements on the page.
	bool UECanvasHasFocus = EM_ASM_INT({return document.activeElement === document.body || document.activeElement === Module['canvas']});

	// Let JavaScript page developer hook into keyboard input event handling behavior.
	int processingBehavior = UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_DEFAULT;//EM_ASM_INT({ if (Module['UE4_keyEvent']) { return Module['UE4_keyEvent']($0, UTF8ToString($1), $2, $3, $4); }}, eventType, e->key, e->keyCode, domPhysicalKeyCode, e);
//
	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_NO) return EM_FALSE;
	if (UECanvasHasFocus && processingBehavior != UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_DEFAULT)
	{
		FScopeLock Lock(&EventSection);
		KeyboardEventTypes.Add(eventType);
		KeyboardEvents.Add(*e);

		// Recompute physical key code, if JavaScript developer converted the input event to something else to
		// alter the input structure.
		domPhysicalKeyCode = emscripten_compute_dom_pk_code(e->code);
	}
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_NO) return EM_FALSE;

	// This is where we decide which keys should be suppressed from getting the default browser event handling behavior.
	// If we do not suppress a KeyDown event, it gets transformed to a KeyPress event in the browser. In practically all cases, this is
	// desirable. Browsers don't do any default navigation activities on KeyDown or KeyUp events, only on KeyPress events, so suppress
	// browser's default event handling only on KeyPresses. By default, try to be minimal and only suppress the fewest amount of inputs.
	if (eventType == EMSCRIPTEN_EVENT_KEYPRESS)
	{
		if (pointerlockStatus.isActive // If we have pointer lock, take keyboard input exclusively (browser overrides esc key though)
			|| fullscreenStatus.isFullscreen) // If we are in fullscreen mode, also take keyboard input exclusively (browser overrides esc key again)
			return EM_TRUE;

		if (UECanvasHasFocus &&
			(domPhysicalKeyCode == DOM_PK_BACKQUOTE
			|| domPhysicalKeyCode == DOM_PK_SPACE
			|| domPhysicalKeyCode == DOM_PK_ARROW_UP || domPhysicalKeyCode == DOM_PK_NUMPAD_8 // Don't want arrow keys to navigate the page
			|| domPhysicalKeyCode == DOM_PK_ARROW_DOWN || domPhysicalKeyCode == DOM_PK_NUMPAD_2
			|| domPhysicalKeyCode == DOM_PK_ARROW_LEFT || domPhysicalKeyCode == DOM_PK_NUMPAD_4
			|| domPhysicalKeyCode == DOM_PK_ARROW_RIGHT || domPhysicalKeyCode == DOM_PK_NUMPAD_6
			|| e->keyCode == DOM_VK_BACK_SPACE // This would navigate away from page
			|| e->keyCode == DOM_VK_RETURN
			|| e->keyCode == DOM_VK_TAB // This might cycle between active keyboard input elements in the browser
			|| !strcmp(e->key, "'") || !strcmp(e->key, "/"))) // These open up a "Quick find" shortcut on the page
			return EM_TRUE;
	}

	return EM_FALSE;
}

void FWasmInputInterface::OnKeyEvent(int eventType, const EmscriptenKeyboardEvent *keyEvent)
{
	// To test out keyEvent fields in action in your browser, visit
	// https://s3.amazonaws.com/mozilla-games/test_keyboard_codes/test_keyboard_codes.html
	// which is a live compiled build of https://github.com/kripken/emscripten/tree/incoming/tests/test_keyboard_codes.c

	int keyCode = keyEvent->keyCode;
	int CharCode = InterpretCharCode(eventType, keyEvent);
	// @todo wasm: There is no ToUtf16 function yet
//	static_assert(sizeof(TCHAR) == 2, "The line below assumes TCHAR=UTF32");
	TCHAR Character = (TCHAR)Utf8CharToUtf32((unsigned char*)keyEvent->key);
	int domPhysicalKeyCode = emscripten_compute_dom_pk_code(keyEvent->code);

	// Slight hack: The keyEvent->keyCode field from browsers is not quite keyboard layout agnostic,
	// but we want the key above Tab key to always open the developer console, independent of
	// which keyboard layout one is using. The physical key "code" field is layout agnostic, but
	// unfortunately the physical key code values do not correspond with native VK or scan codes.
	// Therefore if we detect the physical key above Tab being pressed, make sure it is explicitly
	// treated as the en-us virtual key (VK) code of DOM_VK_BACK_QUOTE to map to opening the
	// developer console.
	if (domPhysicalKeyCode == DOM_PK_BACKQUOTE)
	{
		keyCode = DOM_VK_BACK_QUOTE;
		CharCode = Character = '`';
	}

	// HACK: trap (') key presses (i.e. do not process this key)
	// Wasm builds crash on assertion failure for some reason.
	if (!strcmp(keyEvent->key, "'")) return;

	// HACK: trap F5 key presses (i.e. do not process this key)
	// browser will reload page -- which can lead to unknown conditions and crashes...
//	if (domPhysicalKeyCode == DOM_PK_F5) return;

	switch(eventType)
	{
	case EMSCRIPTEN_EVENT_KEYDOWN:
		// First send OnKeyDown, and then OnKeyChar(). This is important, as in-game console ignores first character otherwise.
		UE_LOGF(LogWasmInput, Verbose, "KeyDown: keyCode: %d, CharCode: %d, physicalKey: %d, keyEvent->repeat: %ls", keyCode, CharCode, domPhysicalKeyCode, keyEvent->repeat ? TEXT("TRUE") : TEXT("FALSE"));
		MessageHandler->OnKeyDown(keyCode, CharCode, keyEvent->repeat);

		// Eagerly handle some non-printable text input characters in KeyDown, rather than waiting for KeyPress, which manages printable characters.
		if (keyCode == DOM_VK_BACK_SPACE || keyCode == DOM_VK_RETURN || keyCode == DOM_VK_TAB)
		{
			UE_LOGF(LogWasmInput, Verbose, "KeyChar on KeyDown: keyCode: %d, keyEvent->repeat: %ls", keyCode, keyEvent->repeat ? TEXT("TRUE") : TEXT("FALSE"));
			// @todo wasm: Maybe handle each char specially - OnKeyChat should not be taking a KeyCode i think
			MessageHandler->OnKeyChar((TCHAR)keyCode, keyEvent->repeat);
		}
		break;

	case EMSCRIPTEN_EVENT_KEYUP:
		UE_LOGF(LogWasmInput, Verbose, "KeyUp KeyCode: %d, CharCode: %d, physicalKey: %d", keyCode, CharCode, domPhysicalKeyCode);
		MessageHandler->OnKeyUp(keyCode, CharCode, keyEvent->repeat);
		break;

	case EMSCRIPTEN_EVENT_KEYPRESS:
		// keyEvent->key is a UTF8 string containing the textual representation of the key that was pressed.
		// It can be a single printable character, like "c" or "C", but also for non-printable characters,
		// a human readable description of the key, e.g. "Enter", "Backspace" or "Tab". We want to filter out these
		// non-printable characters (pressing Tab should not enter the text "Tab" on console).

		// Heuristic: Assume all printables are represented by a string that has exactly one character, other are control characters.
		if (NumCharsInUTF8String((unsigned char*)keyEvent->key) == 1)
		{
			// @todo wasm: %lc is not handled by our validator
//			UE_LOGF(LogWasmApplication, Verbose, "KeyPress: Character: %lc, keyEvent->repeat: %ls", Character, keyEvent->repeat ? TEXT("TRUE") : TEXT("FALSE"));
			UE_LOGF(LogWasmInput, Verbose, "KeyPress: Character: %c, keyEvent->repeat: %ls", Character, keyEvent->repeat ? TEXT("TRUE") : TEXT("FALSE"));
			MessageHandler->OnKeyChar(Character, keyEvent->repeat);
		}
		else
		{
			// Log out to Verbose channel the key that we are discarding, to help debugging if some important key presses
			// are getting lost based on the above heuristic.
			unsigned int keyUtf32[64];
			Utf8StringToUtf32(keyUtf32, sizeof(keyUtf32), (unsigned char*)keyEvent->key);
			// @todo wasm: There is no ToUtf16 function yet - the print will be wrong
//			static_assert(sizeof(TCHAR) == 4, "The line below assumes TCHAR=UTF32");
			UE_LOGF(LogWasmInput, Verbose, "Ignored KeyChar on KeyPress, since it is a non-printable: key: %ls, keyEvent->repeat: %ls", (TCHAR*)keyUtf32, keyEvent->repeat ? TEXT("TRUE") : TEXT("FALSE"));
		}
		break;
	}
}


// This function runs on the main browser thread, do not synchronously call into any UE4 data structures, it would not be thread safe.
EM_BOOL FWasmInputInterface::MouseCallbackBrowserThread(int eventType, const EmscriptenMouseEvent *e, void *userData)
{
	// Let JavaScript page developer hook into mouse input event handling behavior.
	int processingBehavior = UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_DEFAULT;//EM_ASM_INT({ if (Module['UE4_mouseEvent']) { return Module['UE4_mouseEvent']($0, $1, $2, $3, $4, $5); }}, eventType, e->canvasX, e->canvasY, e->button, e->buttons, e);

	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_NO) return EM_FALSE;
	if (processingBehavior != UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_DEFAULT)
	{
		FScopeLock Lock(&EventSection);
		MouseEventTypes.Add(eventType);
		MouseEvents.Add(*e);
	}
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_NO) return EM_FALSE;

	// Deduce whether we should be initiating a pointer lock request.
	if (ue4_desires_pointer_lock && eventType == EMSCRIPTEN_EVENT_MOUSEDOWN)
	{
		EmscriptenPointerlockChangeEvent pointerlockStatus = {};
		emscripten_get_pointerlock_status(&pointerlockStatus);
		if (!pointerlockStatus.isActive)
		{
			EMSCRIPTEN_RESULT res = emscripten_request_pointerlock("#canvas", false);
			if (res == EMSCRIPTEN_RESULT_SUCCESS)
			{
				// Force keyboard focus on the canvas, so that any other DOM elements having active input control will no longer be accepting
				// input once we are in fullscreen.
				EM_ASM({Module['canvas'].focus()});
			}
		}
	}

	// Any mouse clicks on the client area of the canvas should suppress default browser behavior.
	double w, h;
	emscripten_get_element_css_size("#canvas", &w, &h);

//	printf("MOUSE EVNET : %d / %f -- %d / %f!\n", e->canvasX, w, e->canvasY, h);

	return (e->canvasX >= 0 && e->canvasY >= 0 && e->canvasX < w && e->canvasY < h);
}

// https://developer.mozilla.org/en-US/docs/Web/API/MouseEvent/button
static EMouseButtons::Type DomMouseButtonToUE4MouseButton(int button)
{
	switch(button)
	{
		case 0: return EMouseButtons::Left;
		case 1: return EMouseButtons::Middle;
		case 2: return EMouseButtons::Right;
		case 3: return EMouseButtons::Thumb01; // Note: Most web browsers don't really send buttons 3/4, but usually hardcode them for navigation.
		case 4: return EMouseButtons::Thumb02;
		default: return EMouseButtons::Invalid;
	}
}

void FWasmInputInterface::OnMouseEvent(int eventType, const EmscriptenMouseEvent *mouseEvent)
{
	switch(eventType)
	{
	case EMSCRIPTEN_EVENT_MOUSEDOWN:
		MessageHandler->OnMouseDown(nullptr, DomMouseButtonToUE4MouseButton(mouseEvent->button));
		UE_LOGF(LogWasmInput, Display, "MouseButtonDown ID:%d", DomMouseButtonToUE4MouseButton(mouseEvent->button));
		break;

	case EMSCRIPTEN_EVENT_MOUSEUP:
		MessageHandler->OnMouseUp(DomMouseButtonToUE4MouseButton(mouseEvent->button));
		UE_LOGF(LogWasmInput, Display, "MouseButtonUp ID:%d", DomMouseButtonToUE4MouseButton(mouseEvent->button));
		break;

	case EMSCRIPTEN_EVENT_MOUSEMOVE:
		{
//			bool bMouseMove = true;
//			EmscriptenFullscreenChangeEvent fullscreenStatus = {};
//			emscripten_get_fullscreen_status(&fullscreenStatus);
//			if ( !fullscreenStatus.isFullscreen )
//			{
//				bool UE4CanvasHasFocus = EM_ASM_INT({return document.activeElement === document.body || document.activeElement === Module['canvas']});
//				if ( ! UE4CanvasHasFocus )
//				{
//					if (ue4_desires_pointer_lock)
//					{
//						// Only send relative mouse motion events to the application when pointer lock is active, since the camera moving
//						// around when one hovers the mouse cursor around the scene is distracting UX.
//						EmscriptenPointerlockChangeEvent pointerlockStatus = {};
////#ifndef __EMSCRIPTEN_PTHREADS__
////						/// XXX TODO Restore this, emscripten_get_pointerlock_status() currently has a moderately high performance impact, so disabled for local testing
//						emscripten_get_pointerlock_status(&pointerlockStatus);
////#endif
//						if (!pointerlockStatus.isActive)
//						{
//							bMouseMove = false;
//						}
//					}
//				}
//			}
//
//			if (bMouseMove)
//			{
				MessageHandler->OnRawMouseMove(mouseEvent->movementX, mouseEvent->movementY);
				MessageHandler->OnMouseMove();
				UE_LOGF(LogWasmInput, Verbose, "MouseMotion Pos(%d, %d) XRel:%d YRel:%d", mouseEvent->canvasX, mouseEvent->canvasY, mouseEvent->movementX, mouseEvent->movementY)
//			}
		}
		break;
	}
}



// This function runs on the main browser thread, do not synchronously call into any UE4 data structures, it would not be thread safe.
EM_BOOL FWasmInputInterface::WheelCallbackBrowserThread(int eventType, const EmscriptenWheelEvent *e, void *userData)
{
	// Let JavaScript page developer hook into mouse wheel input event handling behavior.
	int processingBehavior = EM_ASM_INT({ if (Module['UE4_wheelEvent']) { return Module['UE4_wheelEvent']($0, $1, $2, $3, $4, $5, $6, $7); }}, eventType, e->mouse.canvasX, e->mouse.canvasY, e->mouse.button, e->mouse.buttons, e->deltaX, e->deltaY, e);
	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_NO) return EM_FALSE;
	if (processingBehavior != UE4_INPUT_EVENT_DISCARD_SUPPRESS_ACTION_DEFAULT)
	{
//		// Asynchronously post the input event to UE4 main engine thread to handle.
//#ifdef __EMSCRIPTEN_PTHREADS__
//		EmscriptenWheelEvent *wheelEvent = (EmscriptenWheelEvent*)malloc(sizeof(*e));
//		memcpy(wheelEvent, e, sizeof(*e));
//		emscripten_dispatch_to_thread_async(ue4ThreadId, EM_FUNC_SIG_IIII, wheel_callback_ue4_thread, wheelEvent, eventType, wheelEvent, userData);
//#else
//		wheel_callback_ue4_thread(eventType, e, userData);
//#endif
	}
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_YES) return EM_TRUE;
	if (processingBehavior == UE4_INPUT_EVENT_PROCESS_SUPPRESS_ACTION_NO) return EM_FALSE;

	EmscriptenPointerlockChangeEvent pointerlockStatus = {};
	emscripten_get_pointerlock_status(&pointerlockStatus);

	double w, h;
	emscripten_get_element_css_size("#canvas", &w, &h);

	// If one scrolls the mouse wheel on top of the canvas, or if pointer lock is active, wheel
	// should not scroll the page.
	return pointerlockStatus.isActive || (!pointerlockStatus.isActive && e->mouse.canvasX >= 0 && e->mouse.canvasY >= 0 && e->mouse.canvasX < w && e->mouse.canvasY < h);
}


void FWasmInputInterface::OnWheelEvent(int eventType, const EmscriptenWheelEvent *wheelEvent)
{
	switch(eventType)
	{
	case EMSCRIPTEN_EVENT_WHEEL:
		const float SpinFactor = 1 / 120.0f;
		MessageHandler->OnMouseWheel((float)wheelEvent->deltaY * SpinFactor);
		UE_LOGF(LogWasmInput, Verbose, "MouseWheel deltaY=%f, scaled to SpinFactor=%f", wheelEvent->deltaY, wheelEvent->deltaY * SpinFactor);
		break;
	}
}







void FWasmInputInterface::SendControllerEvents()
{
#if ENABLE_WEBGPU_DEVTOOLS
	return;
#endif

	// game pads can only be polled.
	static int PrevNumGamepads = 0;

	// XXX TODO warning, emscripten_get_num_gamepads() currently has a moderately high performance impact
	static bool GamepadSupported = emscripten_sample_gamepad_data();

	const double CurrentTime = FPlatformTime::Seconds();

	if (GamepadSupported) // NOTE: this will prevent hot plugin controllers...  is this wanted?
	{
		int NumGamepads = emscripten_get_num_gamepads();
		if (NumGamepads != PrevNumGamepads)
		{
			if (NumGamepads == EMSCRIPTEN_RESULT_NOT_SUPPORTED)
			{
				GamepadSupported = false;
				return;
			}
			if ( NumGamepads > WASM_INPUT_INTERFACE_MAX_CONTROLLERS )
			{
				NumGamepads = WASM_INPUT_INTERFACE_MAX_CONTROLLERS;
			}
		}

		for(int CurrentGamePad = 0; CurrentGamePad < NumGamepads; ++CurrentGamePad)
		{
			// @todo wasm - better way to handle device/user id?
			FInputDeviceId DeviceId = FInputDeviceId::CreateFromInternalId(CurrentGamePad);
			FPlatformUserId UserId = IPlatformInputDeviceMapper::Get().GetUserForInputDevice(DeviceId);

			EmscriptenGamepadEvent GamePadEvent;
			if ( emscripten_get_gamepad_status(CurrentGamePad, &GamePadEvent) == EMSCRIPTEN_RESULT_SUCCESS )
			{
				check(CurrentGamePad == GamePadEvent.index);
				for(int CurrentAxis = 0; CurrentAxis < AxisMappingCap; ++CurrentAxis)
				{
					if (GamePadEvent.axis[CurrentAxis] != PrevGamePadState[CurrentGamePad].axis[CurrentAxis])
					{
						MessageHandler->OnControllerAnalog(AxisMapping[CurrentAxis], UserId, DeviceId, (float)Reversed[CurrentAxis]*(float)GamePadEvent.axis[CurrentAxis]);
					}
				}
				// edge trigger.
				for(int CurrentButton = 0; CurrentButton < WASM_INPUT_INTERFACE_BUTTON_MAPPING_CAP; ++CurrentButton)
				{
					// trigger for digital buttons.
					if ( GamePadEvent.digitalButton[CurrentButton] != PrevGamePadState[CurrentGamePad].digitalButton[CurrentButton] )
					{
						if ( GamePadEvent.digitalButton[CurrentButton] )
						{
							MessageHandler->OnControllerButtonPressed(ButtonMapping[CurrentButton], UserId, DeviceId, false);
							LastPressedTime[CurrentGamePad][CurrentButton] = CurrentTime;
						}
						else
						{
							MessageHandler->OnControllerButtonReleased(ButtonMapping[CurrentButton], UserId, DeviceId, false);
						}
					}
				}
				// repeat trigger.
				const float RepeatDelta = 0.2f;
				for(int CurrentButton = 0; CurrentButton < WASM_INPUT_INTERFACE_BUTTON_MAPPING_CAP; ++CurrentButton)
				{
					if ( GamePadEvent.digitalButton[CurrentButton] )
					{
						if (CurrentTime - LastPressedTime[CurrentGamePad][CurrentButton] > RepeatDelta)
						{
							MessageHandler->OnControllerButtonPressed(ButtonMapping[CurrentButton], UserId, DeviceId, true);
							LastPressedTime[CurrentGamePad][CurrentButton] = CurrentTime;
						}
					}
				}
				PrevGamePadState[CurrentGamePad] = GamePadEvent;
			}
		}
	}
}
