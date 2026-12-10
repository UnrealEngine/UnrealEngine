// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Apple/ScopeAutoreleasePool.h"
#include "CoreMinimal.h"
#include "GenericPlatform/CoalescingReentrantDispatcher.h"
#include "GenericPlatform/GenericApplication.h"
#include "Mac/MacWindow.h"
#include "Mac/MacTextInputMethodSystem.h"
#include "Misc/CoreDelegates.h"
#include "GenericPlatform/IInputInterface.h"
#include <atomic>

#define UE_API APPLICATIONCORE_API

class FAppleMouseController;
class IModularFeature;

struct FDeferredMacEvent
{
	FDeferredMacEvent()
	:	Event(nullptr)
	,	Window(nullptr)
	,	Type(0)
	,	LocationInWindow(FVector2D::ZeroVector)
	,	ModifierFlags(0)
	,	Timestamp(0.0)
	,	WindowNumber(0)
	,	Context(nullptr)
	,	Delta(FVector2D::ZeroVector)
	,	ScrollingDelta(FVector2D::ZeroVector)
	,	ButtonNumber(0)
	,	ClickCount(0)
	,	Phase(NSEventPhaseNone)
	,	MomentumPhase(NSEventPhaseNone)
	,	IsDirectionInvertedFromDevice(false)
	,	Character(0)
	,	CharCode(0)
	,	IsRepeat(false)
	,	IsPrintable(false)
	,	KeyCode(0)
	,	NotificationName(nullptr)
	,	DraggingPasteboard(nullptr)
	{
	}

	FDeferredMacEvent(const FDeferredMacEvent& Other)
	:	Event(Other.Event ? [Other.Event retain] : nullptr)
	,	Window(Other.Window)
	,	Type(Other.Type)
	,	LocationInWindow(Other.LocationInWindow)
	,	ModifierFlags(Other.ModifierFlags)
	,	Timestamp(Other.Timestamp)
	,	WindowNumber(Other.WindowNumber)
	,	Context(Other.Context ? [Other.Context retain] : nullptr)
	,	Delta(Other.Delta)
	,	ScrollingDelta(Other.ScrollingDelta)
	,	ButtonNumber(Other.ButtonNumber)
	,	ClickCount(Other.ClickCount)
	,	Phase(Other.Phase)
	,	MomentumPhase(Other.MomentumPhase)
	,	IsDirectionInvertedFromDevice(Other.IsDirectionInvertedFromDevice)
	,	Character(Other.Character)
	,	CharCode(Other.CharCode)
	,	IsRepeat(Other.IsRepeat)
	,	IsPrintable(Other.IsPrintable)
	,	KeyCode(Other.KeyCode)
	,	NotificationName(Other.NotificationName ? [Other.NotificationName retain] : nullptr)
	,	DraggingPasteboard(Other.DraggingPasteboard ? [Other.DraggingPasteboard retain] : nullptr)
	{
	}

	~FDeferredMacEvent()
	{
		SCOPED_AUTORELEASE_POOL;
		if (Event)
		{
			[Event release];
		}
		if (Context)
		{
			[Context release];
		}
		if (NotificationName)
		{
			[NotificationName release];
		}
		if (DraggingPasteboard)
		{
			[DraggingPasteboard release];
		}
	}

	// Using NSEvent on the game thread is unsafe, so we copy of all its properties and use them when processing the event.
	// However, in some cases we need the original NSEvent (highlighting menus, resending unhandled key events), so we store it as well.
	NSEvent* Event;

	FCocoaWindow* Window;

	int32 Type;
	FVector2D LocationInWindow;
	uint32 ModifierFlags;
	NSTimeInterval Timestamp;
	int32 WindowNumber;
	NSGraphicsContext* Context;
	FVector2D Delta;
	FVector2D ScrollingDelta;
	int32 ButtonNumber;
	int32 ClickCount;
	NSEventPhase Phase;
	NSEventPhase MomentumPhase;
	bool IsDirectionInvertedFromDevice;
	TCHAR Character;
	TCHAR CharCode;
	bool IsRepeat;
	bool IsPrintable;
	uint32 KeyCode;

	NSString* NotificationName;
	NSPasteboard* DraggingPasteboard;
};

struct FMacScreen
{
	NSScreen* Screen;
	NSRect Frame;
	NSRect VisibleFrame;
	NSRect FramePixels;
	NSRect VisibleFramePixels;
	NSEdgeInsets SafeAreaInsets;

	FMacScreen(NSScreen* InScreen) : Screen([InScreen retain]), Frame(InScreen.frame), VisibleFrame(InScreen.visibleFrame),
									 FramePixels(InScreen.frame), VisibleFramePixels(InScreen.visibleFrame),
									 SafeAreaInsets(InScreen.safeAreaInsets) {}
	~FMacScreen() { [Screen release]; }
};
typedef TSharedRef<FMacScreen, ESPMode::ThreadSafe> FMacScreenRef;

/**
 * Mac-specific application implementation.
 */
class FMacApplication 
	: public GenericApplication
	, public IInputInterface
{
public:

	static UE_API FMacApplication* CreateMacApplication();

public:	

	UE_API ~FMacApplication();

public:

	UE_API virtual void SetMessageHandler(const TSharedRef<class FGenericApplicationMessageHandler>& InMessageHandler) override;
#if WITH_ACCESSIBILITY
	UE_API virtual void SetAccessibleMessageHandler(const TSharedRef<FGenericAccessibleMessageHandler>& InAccessibleMessageHandler) override;
	
	/** Called when Voiceover is enabled. FMacAccessibilityManager should be the only class to call this */
	UE_API void OnVoiceoverEnabled();
	
	/** Called when Voiceover is disabled. FMacAccessibilityManager should be the only class to call this */
	UE_API void OnVoiceoverDisabled();
#endif


	UE_API virtual void PollGameDeviceState(const float TimeDelta) override;

	UE_API virtual void PumpMessages(const float TimeDelta) override;

	UE_API virtual void ProcessDeferredEvents(const float TimeDelta) override;

	UE_API void DismissAllMenusOnGameThread();

	UE_API virtual TSharedRef<FGenericWindow> MakeWindow() override;

	UE_API virtual void InitializeWindow(const TSharedRef<FGenericWindow>& Window, const TSharedRef<FGenericWindowDefinition>& InDefinition, const TSharedPtr<FGenericWindow>& InParent, const bool bShowImmediately) override;

	UE_API virtual FModifierKeysState GetModifierKeys() const override;

	UE_API virtual bool IsCursorDirectlyOverSlateWindow() const override;

	UE_API virtual TSharedPtr<FGenericWindow> GetWindowUnderCursor() override;

	UE_API virtual void SetHighPrecisionMouseMode(const bool Enable, const TSharedPtr<FGenericWindow>& InWindow) override;

	virtual bool IsUsingHighPrecisionMouseMode() const override { return bUsingHighPrecisionMouseInput; }

	virtual bool IsUsingTrackpad() const override { return bUsingTrackpad; }

	UE_API virtual bool IsGamepadAttached() const override;

	UE_API virtual FPlatformRect GetWorkArea(const FPlatformRect& CurrentWindow) const override;

	virtual EWindowTitleAlignment::Type GetWindowTitleAlignment() const override { return EWindowTitleAlignment::Center; }

	virtual EWindowTransparency GetWindowTransparencySupport() const override { return EWindowTransparency::PerWindow; }

	virtual ITextInputMethodSystem *GetTextInputMethodSystem() override { return TextInputMethodSystem.Get(); }

#if WITH_EDITOR
	UE_API virtual void SendAnalytics(IAnalyticsProvider* Provider) override;

	UE_API void StartScopedModalEvent(const FCoreDelegates::FModalWindowContext& Context);

	UE_API void EndScopedModalEvent(const FCoreDelegates::FModalWindowContext& Context);
#endif

public:
	UE_API void ResendLastEvent();

	UE_API void CloseWindow(TSharedRef<FMacWindow> Window);

	UE_API void DeferEvent(NSObject* Object);

	bool IsProcessingDeferredEvents() const { return bIsProcessingDeferredEvents; }

	UE_API TSharedPtr<FMacWindow> FindWindowByNSWindow(FCocoaWindow* WindowHandle);
	
	UE_API void OnWindowWillResize(TSharedRef<FMacWindow> Window);

	/** Queues a window for text layout invalidation when safe */
	UE_API void InvalidateTextLayout(FCocoaWindow* Window);

	void ResetModifierKeys() { ModifierKeysFlags = 0; }

	/** Restore mouse input state after macOS state transitions (sleep, minimize, app switch)
	 *  that may silently reset CGAssociate or invalidate GCMouse handlers. */
	UE_API void ReassociateMouseInput();

	bool IsWorkspaceSessionActive() const { return bIsWorkspaceSessionActive; }

	void SystemModalMode(bool const bInSystemModalMode) { bSystemModalMode = bInSystemModalMode; }

	const TArray<TSharedRef<FMacWindow>>& GetAllWindows() const { return Windows; }

	FCriticalSection& GetWindowsArrayMutex() { return WindowsMutex; }

	UE_API void OnCursorLock();

	void IgnoreMouseMoveDelta() { FPlatformAtomics::InterlockedExchange(&bIgnoreMouseMoveDelta, 1); }

	void SetIsRightClickEmulationEnabled(bool bEnabled) { bIsRightClickEmulationEnabled = bEnabled; }

	UE_API void OnWindowDidResize(TSharedRef<FMacWindow> Window, bool bRestoreMouseCursorLocking = false);

	UE_API void OnWindowChangedScreen(TSharedRef<FMacWindow> Window);

	UE_API void OnWindowOrderedFront(TSharedRef<FMacWindow> Window);

	UE_API void OnWindowActivationChanged(const TSharedRef<FMacWindow>& Window, const EWindowActivation ActivationType);

	static UE_API void OnDisplayReconfiguration(CGDirectDisplayID Display, CGDisplayChangeSummaryFlags Flags, void* UserInfo);
	
	inline bool IsDisplayReconfiguring() const { return bDisplayReconfiguring; }

	/** Resolution most recently requested through the system resolution setting, or zero before the first request. */
	FIntPoint GetRequestedSystemResolution() const { return FIntPoint((int32)SystemResolutionX, (int32)SystemResolutionY); }

public:
    virtual IInputInterface* GetInputInterface() override { return this; }
    
	// IInputInterface overrides

	UE_API virtual void SetForceFeedbackChannelValue (int32 ControllerId, FForceFeedbackChannelType ChannelType, float Value) override;
	UE_API virtual void SetForceFeedbackChannelValues(int32 ControllerId, const FForceFeedbackValues &Values) override;
	UE_API virtual void SetHapticFeedbackValues(int32 ControllerId, int32 Hand, const FHapticFeedbackValues& Values) override;
	UE_API virtual void SetLightColor(int32 ControllerId, FColor Color) override;
	UE_API virtual void ResetLightColor(int32 ControllerId) override;
	UE_API virtual void SetDeviceProperty(int32 ControllerId, const FInputDeviceProperty* Property) override;
	APPLICATIONCORE_API virtual TArray<TSharedPtr<class IInputDevice>> GetAllInputDevices() const override;
public:

	static UE_API void UpdateScreensArray();

	/** Visits every screen. Main thread only, where the screens are also updated. */
	static UE_API void ForEachScreen(TFunctionRef<void(const FMacScreen&)> Callback);

	static UE_API FMacScreenRef FindScreenBySlatePosition(double X, double Y);

	static UE_API FMacScreenRef FindScreenByCocoaPosition(double X, double Y);

	static UE_API FVector2D ConvertSlatePositionToCocoa(double X, double Y);

	static UE_API FVector2D ConvertCocoaPositionToSlate(double X, double Y);

	static UE_API CGPoint ConvertSlatePositionToCGPoint(double X, double Y);

	static UE_API FVector2D CalculateScreenOrigin(NSScreen* Screen);

	static UE_API float GetPrimaryScreenBackingScaleFactor();

	typedef void (*MenuBarShutdownFuncPtr)();
	static UE_API MenuBarShutdownFuncPtr MenuBarShutdownFunc;
	
	static UE_API unichar TranslateKeyCodeToUniCode(uint32 KeyCode, uint32 Modifier);

private:

	static UE_API NSEvent* HandleNSEvent(NSEvent* Event);
#if WITH_EDITOR
	static UE_API int32 MTContactCallback(void* Device, void* Data, int32 NumFingers, double TimeStamp, int32 Frame);
#endif

	UE_API FMacApplication();

	UE_API void ProcessEvent(const FDeferredMacEvent& Event);
	UE_API void ResendEvent(NSEvent* Event);

	UE_API void ProcessMouseMovedEvent(const FDeferredMacEvent& Event, TSharedPtr<FMacWindow> EventWindow);
	UE_API void ProcessMouseDownEvent(const FDeferredMacEvent& Event, TSharedPtr<FMacWindow> EventWindow);
	UE_API void ProcessMouseUpEvent(const FDeferredMacEvent& Event, TSharedPtr<FMacWindow> EventWindow);
	UE_API void ProcessScrollWheelEvent(const FDeferredMacEvent& Event, TSharedPtr<FMacWindow> EventWindow);
	UE_API void ProcessGestureEvent(const FDeferredMacEvent& Event);
	UE_API void ProcessKeyDownEvent(const FDeferredMacEvent& Event, TSharedPtr<FMacWindow> EventWindow);
	UE_API void ProcessKeyUpEvent(const FDeferredMacEvent& Event);

	UE_API void OnWindowDidMove(TSharedRef<FMacWindow> Window);
	UE_API bool OnWindowDestroyed(TSharedRef<FMacWindow> DestroyedWindow);
	UE_API void OnWindowActivated(TSharedRef<FMacWindow> Window);

	/** Publishes the current position if Window is still registered with the application. */
	void HandleWindowDidMove(TSharedRef<FMacWindow> Window);


	UE_API void OnApplicationDidBecomeActive();
	UE_API void OnApplicationWillResignActive();
	UE_API void OnWindowsReordered();
	UE_API void OnActiveSpaceDidChange();
	
	UE_API void CacheKeyboardInputSource();

	UE_API void ConditionallyUpdateModifierKeys(const FDeferredMacEvent& Event);
	UE_API void HandleModifierChange(NSUInteger NewModifierFlags, NSUInteger FlagsShift, NSUInteger UEShift, EMacModifierKeys TranslatedCode);

	UE_API FCocoaWindow* FindEventWindow(NSEvent* CocoaEvent) const;
	UE_API FCocoaWindow* FindSlateWindowUnderCursor() const;
	UE_API EWindowZone::Type GetCurrentWindowZone(const TSharedRef<FMacWindow>& Window) const;
	UE_API bool IsEdgeZone(EWindowZone::Type Zone) const;
	UE_API bool IsPrintableKey(uint32 Character) const;
	UE_API TCHAR ConvertChar(TCHAR Character) const;
	UE_API TCHAR TranslateCharCode(TCHAR CharCode, uint32 KeyCode) const;

	UE_API void CloseQueuedWindows();

	/** Invalidates all queued windows requiring text layout changes */
	UE_API void InvalidateTextLayouts();

#if WITH_EDITOR
	UE_API void RecordUsage(EGestureEvent Gesture);
#else
	void RecordUsage(EGestureEvent Gesture) { }
#endif

#if WITH_ACCESSIBILITY
	UE_API void OnAccessibleEventRaised(const FAccessibleEventArgs& Args);
	#endif

private:

	bool bUsingHighPrecisionMouseInput;

	bool bUsingTrackpad;

	EMouseButtons::Type LastPressedMouseButton;

	FCriticalSection EventsMutex;
	TArray<FDeferredMacEvent> DeferredEvents;

	FCriticalSection WindowsMutex;
	TArray<TSharedRef<FMacWindow>> Windows;

	bool bIsProcessingDeferredEvents;

	struct FSavedWindowOrderInfo
	{
		int32 WindowNumber;
		int32 Level;
		FSavedWindowOrderInfo(int32 InWindowNumber, int32 InLevel) : WindowNumber(InWindowNumber), Level(InLevel) {}
	};
	TArray<FSavedWindowOrderInfo> SavedWindowsOrder;
	
	TSharedRef<class FMacControllerInterface> HIDInput;

	TSharedPtr<FAppleMouseController> MouseController;
	
	UE_API void HandleMouseControllerMovement(FIntVector2 Delta);

	FCocoaWindow* DraggedWindow;
	FCocoaWindow* WindowUnderCursor;

	TSharedPtr<FMacWindow> ActiveWindow;
    uint32 SystemResolutionX;
    uint32 SystemResolutionY;

	bool bSystemModalMode;

	/** The current set of modifier keys that are pressed. This is used to detect differences between left and right modifier keys on key up events*/
	uint32 ModifierKeysFlags;

	/** The current set of Cocoa modifier flags, used to detect when Mission Control has been invoked & returned so that we can synthesis the modifier events it steals */
	NSUInteger CurrentModifierFlags;

	bool bIsRightClickEmulationEnabled;
	bool bEmulatingRightClick;

	volatile int32 bIgnoreMouseMoveDelta;
	std::atomic<bool> bMouseInputNeedsReassociation;

	FCriticalSection WindowsToCloseMutex;
	TArray<FCocoaWindow*> CocoaWindowsToClose;
	TArray<TSharedRef<FMacWindow>> SlateWindowsToClose;

	TArray<FCocoaWindow*> WindowsRequiringTextInvalidation;

	TSharedPtr<FMacTextInputMethodSystem> TextInputMethodSystem;

	bool bIsWorkspaceSessionActive;

	/** Notification center observers */
	id AppActivationObserver;
	id AppDeactivationObserver;
	id WorkspaceActivationObserver;
	id WorkspaceDeactivationObserver;
	id WorkspaceActiveSpaceChangeObserver;
	id ScreensDidWakeObserver;
	id SystemDidWakeObserver;

	id EventMonitor;
	id MouseMovedEventMonitor;

#if WITH_EDITOR
	/** Holds the last gesture used to try and capture unique uses for gestures. */
	EGestureEvent LastGestureUsed;

	/** Stores the number of times a gesture has been used for analytics */
	int32 GestureUsage[(int32)EGestureEvent::Count];
#endif

	NSData* KeyBoardLayoutData;

#if WITH_ACCESSIBILITY
	/** Timer used to refresh the accessibility cache */
	NSTimer* AccessibilityCacheTimer;
	
	NSTimer* AccessibilityAnnouncementDelayTimer;
#endif
	
	NSEvent* LastNativeEvent;
	
	bool bDisplayReconfiguring;

	/** Game-thread-only move replays; ProcessDeferredEvents resumes work beyond the drain budget. */
	TCoalescingReentrantDispatcher<TSharedRef<FMacWindow>> WindowMoveDispatcher;

	friend class FMacWindow;
};

APPLICATIONCORE_API extern FMacApplication* MacApplication;

#undef UE_API
