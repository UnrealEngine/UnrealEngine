// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IInputDevice.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"

// Provides FWindowsApplication, IWindowsMessageHandler, and the Windows types (HWND, RECT, POINT) used here.
#include "Windows/WindowsApplication.h"

class FWindowsApplication;
class FWindowsWindow;
class FGenericWindow;

/**
 * Keyboard / mouse / touch input device for Windows.
 *
 * Implements IInputDevice (so the engine creates and manages it like any other input device plugin) and
 * IWindowsMessageHandler (so it receives the raw WM_* messages from FWindowsApplication, the same seam the
 * RawInput plugin uses). Owns all interpretation and emission of native Windows input — keyboard VK
 * translation, mouse buttons/move/wheel, raw input (WM_INPUT) including the high-precision-mouse worker
 * thread and RDP cursor-wrap simulation, and touch/pen (WM_TOUCH / WM_POINTER*).
 *
 * FWindowsApplication does NOT hold a pointer to this device. It interacts with it only through the
 * standard seams: AddMessageHandler/RemoveMessageHandler for input, SendPlatformInputEvents (the
 * Platform-channel device poll, where the raw-input worker upkeep runs), plus two delegates —
 * OnSetHighPrecisionMouseMode (the high-precision raw-mouse path, since SetHighPrecisionMouseMode is a
 * GenericApplication virtual Slate calls directly on the app) and OnPostPumpMessages (the missed-shift-
 * key-up poll, which must keep firing inside Slate modal loops where the device poll is suppressed).
 *
 * Modifier key state is owned by FWindowsApplication (consumed by GetModifierKeys throughout Slate
 * and the editor). This device pushes modifier transitions back via FWindowsApplication::SetModifierKeyState
 * just before emitting each key event, mirroring the Sony platform's IME modifier handling.
 */
class FWindowsMessageInputDevice : public IInputDevice, public IWindowsMessageHandler
{
public:
	/** Creates the device, or returns null if there is no FWindowsApplication to attach to (e.g. headless). */
	static TSharedPtr<FWindowsMessageInputDevice> Create(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);

	virtual ~FWindowsMessageInputDevice() override;

	//~ Begin IInputDevice interface
	virtual void Tick(float DeltaTime) override {}
	virtual void SendControllerEvents() override {}
	virtual void SendPlatformInputEvents() override;
	virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override;
	virtual bool Exec(UWorld* InWorld, const TCHAR* Cmd, FOutputDevice& Ar) override { return false; }
	virtual void SetChannelValue(int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) override {}
	virtual void SetChannelValues(int32 ControllerId, const FForceFeedbackValues& Values) override {}
	virtual EInputDeviceThreadAffinity GetThreadAffinity() const override;
	//~ End IInputDevice interface

	//~ Begin IWindowsMessageHandler interface
	virtual bool ProcessMessage(HWND hwnd, uint32 msg, WPARAM wParam, LPARAM lParam, int32& OutResult) override;
	//~ End IWindowsMessageHandler interface

private:
	explicit FWindowsMessageInputDevice(FWindowsApplication& InWindowsApplication, const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler);

	/** Bound to FWindowsApplication::OnSetHighPrecisionMouseMode. */
	void HandleSetHighPrecisionMouseMode(bool bEnable, const TSharedPtr<FGenericWindow>& InWindow);

	/**
	 * Bound to FWindowsApplication::OnPostPumpMessages: polls for a missed shift key-up. Runs every message
	 * pump, including inside Slate modal loops — unlike SendPlatformInputEvents (raw-input maintenance),
	 * whose driving device poll does not run while a modal window is open.
	 */
	void HandlePostPumpMessages();

	/** Per-message emission, parameterized directly from the WndProc message. */
	void ProcessKeyChar(WPARAM wParam, LPARAM lParam);
	void ProcessKeyDown(WPARAM wParam, LPARAM lParam);
	void ProcessKeyUp(WPARAM wParam, LPARAM lParam);
	void ProcessMouseButtonMessage(uint32 msg, HWND hwnd, WPARAM wParam, LPARAM lParam, const TSharedPtr<FWindowsWindow>& Window);
	void ProcessMouseMove();
	void ProcessMouseWheel(WPARAM wParam, LPARAM lParam);
	void ProcessTouch(HWND hwnd, WPARAM wParam, LPARAM lParam, const TSharedPtr<FWindowsWindow>& Window);
	/** Returns true if the pointer message was consumed (touch/pen); false to let DefWindowProc translate it. */
	bool ProcessPointer(uint32 msg, WPARAM wParam, const TSharedPtr<FWindowsWindow>& Window);
	/** WM_INPUT: parse the raw mouse/keyboard packet and emit directly (no deferral). */
	void ProcessRawInput(HWND hwnd, WPARAM wParam, LPARAM lParam);

	/** Re-reads the cached modifier state if a raw input packet swallowed by a disabled window was a keyboard packet. */
	void RefreshModifierKeysForSwallowedRawInput(LPARAM lParam);

	/** Result of parsing a raw mouse input packet (see ProcessRawMouseInput). */
	struct FRawMouseInputResult
	{
		bool bIsAbsoluteInput = false;
		bool bSimulateRelativeMovement = false;
		int32 DeltaX = 0;
		int32 DeltaY = 0;
	};

	/** Parses a single RAWMOUSE packet into deltas, handling RDP absolute-to-relative cursor-wrap simulation. */
	void ProcessRawMouseInput(const RAWMOUSE& Mouse, FRawMouseInputResult& OutResult);

	/** Emits mouse button down/up/double-click events for raw input (worker thread flush path). */
	void ProcessMouseButton(double CurrentTime, const TSharedPtr<FGenericWindow>& Window, USHORT ButtonFlags, USHORT DownFlag, USHORT UpFlag, EMouseButtons::Type MouseButton, FVector2D CursorPos);

	/** Flush raw mouse input gathered on the raw-input worker thread (called from the Platform-channel
	    device poll, SendPlatformInputEvents, and as a final flush from UnregisterHighPrecisionMouseMode). */
	void ProcessWorkerInputs();

	/** Polls for a missed shift key-up (VK_SHIFT does not generate an up message if the other shift is held). */
	void CheckForShiftUpEvents(int32 KeyCode);

	/** Gets the engine touch index for a given Windows touch/pointer ID, or INDEX_NONE. */
	int32 GetTouchIndexForID(int32 TouchID);

	/** Returns the first unused touch index, growing the array if needed. */
	int32 GetFirstFreeTouchIndex();

	/** Registers raw input devices (or the worker thread) for high-precision mouse mode. */
	void RegisterHighPrecisionMouseMode();

	/** Unregisters raw input devices (or the worker thread) for high-precision mouse mode. */
	void UnregisterHighPrecisionMouseMode();

	/** The owning Windows platform application. Valid for this device's whole lifetime (created via CreateInputDevice). */
	FWindowsApplication& WindowsApplication;

	/** The message handler events are dispatched to (same instance owned by the platform application). */
	TSharedRef<FGenericApplicationMessageHandler> MessageHandler;

	/** High-precision (raw input) mouse mode registration state. (bUsingHighPrecisionMouseInput is owned by the app.) */
	bool bCachedUseWorkerThreadForRawInput = false;
	bool bRawInputKeyboardActive = false;
	HWND HighPrecisionMouseInputWindowHandle = nullptr;

	/**
	 * Which keys are currently reported down, indexed by virtual key. Raw input (RIDEV_NOLEGACY) reports
	 * auto-repeats as fresh key-makes, so this is what turns them into a single key-down; it also dedupes
	 * presses that span the raw/legacy transition. Cleared on WM_ACTIVATE (missed key-ups while inactive).
	 */
	bool bRawKeyDown[255] = {};

	/** RDP raw-input simulation state (absolute-to-relative cursor wrapping). */
	bool bSimulatingHighPrecisionMouseInputForRDP = false;
	FIntPoint LastCursorPoint = FIntPoint::ZeroValue;
	FIntPoint LastCursorPointPreWrap = FIntPoint::ZeroValue;
	int32 NumPreWrapMsgsToRespect = 0;
	RECT ClipCursorRect{};

	/** Per-touch tracking, indexed by engine touch index. */
	struct FTouchInfo
	{
		bool bHasMoved = false;
		FVector2D PreviousLocation = FVector2D::ZeroVector;
		TOptional<int32> TouchID;
	};
	TArray<FTouchInfo> TouchInfoArray;

	/** Last time each mouse button was pressed, for raw-input double-click detection. */
	double RepeatTime[EMouseButtons::Invalid] = {};
};
