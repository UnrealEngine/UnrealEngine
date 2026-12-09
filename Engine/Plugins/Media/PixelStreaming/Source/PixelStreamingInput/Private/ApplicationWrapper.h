// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GenericPlatform/GenericApplication.h"
#include "Widgets/SWindow.h"

namespace UE::PixelStreamingInput
{
	/**
	 * Wrap the GenericApplication layer so we can replace the cursor and override
	 * certain behavior.
	 */
	class FPixelStreamingApplicationWrapper : public GenericApplication
	{
	public:
		FPixelStreamingApplicationWrapper(TSharedPtr<GenericApplication> InWrappedApplication);

		/**
		 * Functions passed directly to the wrapped application.
		 */
		virtual void SetMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InMessageHandler) override { WrappedApplication->SetMessageHandler(InMessageHandler); }
		virtual void PollGameDeviceState(const float TimeDelta) override { WrappedApplication->PollGameDeviceState(TimeDelta); }
		virtual void PumpMessages(const float TimeDelta) override { WrappedApplication->PumpMessages(TimeDelta); }
		virtual void ProcessDeferredEvents(const float TimeDelta) override { WrappedApplication->ProcessDeferredEvents(TimeDelta); }
		virtual void Tick(const float TimeDelta) override { WrappedApplication->Tick(TimeDelta); }
		virtual TSharedRef<FGenericWindow> MakeWindow() override { return WrappedApplication->MakeWindow(); }
		virtual void InitializeWindow(const TSharedRef<FGenericWindow>& Window, const TSharedRef<FGenericWindowDefinition>& InDefinition, const TSharedPtr<FGenericWindow>& InParent, const bool bShowImmediately) override { WrappedApplication->InitializeWindow(Window, InDefinition, InParent, bShowImmediately); }
		virtual void SetCapture(const TSharedPtr<FGenericWindow>& InWindow) override { WrappedApplication->SetCapture(InWindow); }
		virtual void* GetCapture(void) const override { return WrappedApplication->GetCapture(); }
		virtual FModifierKeysState GetModifierKeys() const override { return WrappedApplication->GetModifierKeys(); }
		virtual void SetHighPrecisionMouseMode(const bool Enable, const TSharedPtr<FGenericWindow>& InWindow) override { WrappedApplication->SetHighPrecisionMouseMode(Enable, InWindow); };
		virtual bool IsUsingHighPrecisionMouseMode() const override { return WrappedApplication->IsUsingHighPrecisionMouseMode(); }
		virtual bool IsUsingTrackpad() const override { return WrappedApplication->IsUsingTrackpad(); }
		virtual bool IsGamepadAttached() const override { return WrappedApplication->IsGamepadAttached(); }
		virtual bool IsKeyboardAttached() const override { return WrappedApplication->IsKeyboardAttached(); }
		virtual void RegisterConsoleCommandListener(const FOnConsoleCommandListener& InListener) override { WrappedApplication->RegisterConsoleCommandListener(InListener); }
		virtual void AddPendingConsoleCommand(const FString& InCommand) override { WrappedApplication->AddPendingConsoleCommand(InCommand); }
		virtual FPlatformRect GetWorkArea(const FPlatformRect& CurrentWindow) const override { return WrappedApplication->GetWorkArea(CurrentWindow); }
		virtual bool TryCalculatePopupWindowPosition(const FPlatformRect& InAnchor, const FVector2D& InSize, const FVector2D& ProposedPlacement, const EPopUpOrientation::Type Orientation, /*OUT*/ FVector2D* const CalculatedPopUpPosition) const override { return WrappedApplication->TryCalculatePopupWindowPosition(InAnchor, InSize, ProposedPlacement, Orientation, CalculatedPopUpPosition); }
		virtual void GetInitialDisplayMetrics(FDisplayMetrics& OutDisplayMetrics) const override { WrappedApplication->GetInitialDisplayMetrics(OutDisplayMetrics); }
		virtual EWindowTitleAlignment::Type GetWindowTitleAlignment() const override { return WrappedApplication->GetWindowTitleAlignment(); }
		virtual EWindowTransparency GetWindowTransparencySupport() const override { return WrappedApplication->GetWindowTransparencySupport(); }
		virtual void DestroyApplication() override { WrappedApplication->DestroyApplication(); }
		virtual IInputInterface* GetInputInterface() override { return WrappedApplication->GetInputInterface(); }
		virtual ITextInputMethodSystem* GetTextInputMethodSystem() override { return WrappedApplication->GetTextInputMethodSystem(); }
		virtual void SendAnalytics(IAnalyticsProvider* Provider) override { WrappedApplication->SendAnalytics(Provider); }
		virtual bool SupportsSystemHelp() const override { return WrappedApplication->SupportsSystemHelp(); }
		virtual void ShowSystemHelp() override { WrappedApplication->ShowSystemHelp(); }
		virtual bool ApplicationLicenseValid(FPlatformUserId PlatformUser = PLATFORMUSERID_NONE) override { return WrappedApplication->ApplicationLicenseValid(PlatformUser); }

		/**
		 * Functions with overridden behavior.
		 */
		virtual bool IsMouseAttached() const override { return bMouseAlwaysAttached ? true : WrappedApplication->IsMouseAttached(); }
		virtual bool IsCursorDirectlyOverSlateWindow() const override { return true; }
		virtual TSharedPtr<FGenericWindow> GetWindowUnderCursor() override;

		/**
		 * Custom functions
		 */
		virtual void SetTargetWindow(TWeakPtr<SWindow> InTargetWindow);

		TSharedPtr<GenericApplication> WrappedApplication;
		TWeakPtr<SWindow> TargetWindow;
		bool bMouseAlwaysAttached;
	};

	/**
	 * When reading input from a browser then the cursor position will be sent
	 * across with mouse events. We want to use this position and avoid getting the
	 * cursor position from the operating system. This is not relevant to touch
	 * events.
	 */
	class FCursor : public ICursor
	{
	public:
		FCursor() {}
		virtual ~FCursor() = default;
		virtual FVector2D GetPosition() const override { return Position; }
		virtual void SetPosition(const int32 X, const int32 Y) override { Position = FVector2D(X, Y); };
		virtual void SetType(const EMouseCursor::Type InNewCursor) override{};
		virtual EMouseCursor::Type GetType() const override { return EMouseCursor::Type::Default; };
		virtual void GetSize(int32& Width, int32& Height) const override{};
		virtual void Show(bool bShow) override{};
		virtual void Lock(const RECT* const Bounds) override{};
		virtual void SetTypeShape(EMouseCursor::Type InCursorType, void* CursorHandle) override{};

	private:
		/** The cursor position sent across with mouse events. */
		FVector2D Position;
	};
} // namespace UE::PixelStreamingInput