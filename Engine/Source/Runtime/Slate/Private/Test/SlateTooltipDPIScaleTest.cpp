// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

// FSlateUser only manages tooltip DPI on Windows, the one platform whose windows change DPI after creation (see SetTooltipDPIScaleFromPlacement).
#if WITH_AUTOMATION_WORKER && PLATFORM_WINDOWS

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/App.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SToolTip.h"
#include "Widgets/SWindow.h"

namespace UE::Slate::Test::TooltipDPIScale
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** Lets the test place the cursor user's pointer without moving the real OS cursor. */
	class FMockCursor : public ICursor
	{
	public:
		virtual FVector2D GetPosition() const override
		{
			return Position;
		}
		virtual void SetPosition(const int32 X, const int32 Y) override
		{
			Position = FVector2D(X, Y);
		}
		virtual void SetType(const EMouseCursor::Type InNewCursor) override
		{
		}
		virtual EMouseCursor::Type GetType() const override
		{
			return EMouseCursor::Default;
		}
		virtual void GetSize(int32& Width, int32& Height) const override
		{
			Width = 16;
			Height = 16;
		}
		virtual void Show(bool bShow) override
		{
		}
		virtual void Lock(const RECT* const Bounds) override
		{
		}
		virtual void SetTypeShape(EMouseCursor::Type InCursorType, void* CursorHandle) override
		{
		}

		FVector2D Position = FVector2D::ZeroVector;
	};

	/**
	 * Puts the cursor user on a mock cursor and a clean tooltip pool for the duration of a test, and restores both afterwards.
	 * Also places a small topmost window under the cursor, so the widgets the user finds under it, and the tooltip they provide, are the test's own.
	 */
	class FScopedTooltipTestUser
	{
	public:
		FScopedTooltipTestUser(const FVector2f& CursorPosition, const TSharedPtr<SToolTip>& CursorTargetTooltip)
			: User(FSlateApplication::Get().GetCursorUser().ToSharedRef())
			, OriginalCursor(User->GetCursor())
			, MockCursor(MakeShared<FMockCursor>())
			, bOriginalAllowTooltips(FSlateApplication::Get().GetAllowTooltips())
		{
			User->CloseTooltip();
			User->ResetTooltipWindow();
			User->OverrideCursor(MockCursor);
			FSlateApplication::Get().SetAllowTooltips(true);

			const FVector2f CursorTargetSize(240.0f, 160.0f);
			CursorTarget = SNew(SWindow)
				.Type(EWindowType::Normal)
				.CreateTitleBar(false)
				.UseOSWindowBorder(false)
				.HasCloseButton(false)
				.SupportsMaximize(false)
				.SupportsMinimize(false)
				.IsTopmostWindow(true)
				.FocusWhenFirstShown(false)
				.ActivationPolicy(EWindowActivationPolicy::Never)
				.SizingRule(ESizingRule::FixedSize)
				.AutoCenter(EAutoCenter::None)
				.AdjustInitialSizeAndPositionForDPIScale(false)
				.ScreenPosition(CursorPosition - 0.5f * CursorTargetSize)
				.ClientSize(CursorTargetSize)
				[
					SNew(SBox)
					.Visibility(EVisibility::Visible)
					.ToolTip(CursorTargetTooltip)
				];
			FSlateApplication::Get().AddWindow(CursorTarget.ToSharedRef(), /*bShowImmediately*/true);

			// Hit testing only finds widgets that have been painted; until then the cursor would fall through to whatever lies beneath.
			FSlateApplication::Get().ForceRedrawWindow(CursorTarget.ToSharedRef());

			SetCursorPosition(CursorPosition);
		}

		~FScopedTooltipTestUser()
		{
			User->CloseTooltip();
			User->ResetTooltipWindow();
			User->OverrideCursor(OriginalCursor);
			FSlateApplication::Get().SetAllowTooltips(bOriginalAllowTooltips);
			FSlateApplication::Get().RequestDestroyWindow(CursorTarget.ToSharedRef());
		}

		void SetCursorPosition(const FVector2f& CursorPosition)
		{
			MockCursor->Position = FVector2D(CursorPosition);
			User->SetPointerPosition(FSlateApplication::CursorPointerIndex, CursorPosition);
		}

		const TSharedRef<FSlateUser> User;

	private:
		const TSharedPtr<ICursor> OriginalCursor;
		const TSharedRef<FMockCursor> MockCursor;
		const bool bOriginalAllowTooltips;
		TSharedPtr<SWindow> CursorTarget;
	};

	/** Tooltip with a fixed layout size, so its desired size in desktop pixels is exactly that size times the window's layout scale. */
	TSharedRef<SToolTip> MakeFixedSizeTooltip(const FVector2f& LayoutSize, const bool bIsInteractive)
	{
		return SNew(SToolTip)
			.IsInteractive(bIsInteractive)
			.BorderImage(FCoreStyle::Get().GetBrush("NoBorder"))
			.TextMargin(FMargin(0.0f))
			[
				SNew(SBox)
				.WidthOverride(LayoutSize.X)
				.HeightOverride(LayoutSize.Y)
			];
	}

	/** Finds the window from the user's tooltip pool that houses its active interactive tooltip. */
	TSharedPtr<SWindow> FindInteractiveTooltipWindow(const FSlateUser& User)
	{
		for (const TSharedRef<SWindow>& Window : FSlateApplication::Get().GetTopLevelWindows())
		{
			if (Window->GetType() == EWindowType::ToolTip && User.IsWindowHousingInteractiveTooltip(Window))
			{
				return Window;
			}
		}
		return nullptr;
	}

	/** Mirrors what FWindowsApplication does with WM_DPICHANGED, which Windows sends whenever it attributes a window to a monitor of a different DPI. */
	void SimulatePlatformDPIChange(SWindow& Window, const float NewDPIScale)
	{
		const TSharedPtr<FGenericWindow> NativeWindow = Window.GetNativeWindow();
		if (NativeWindow && !NativeWindow->IsManualManageDPIChanges())
		{
			NativeWindow->SetDPIScaleFactor(NewDPIScale);
		}
	}

	/** FAutomationTestBase::TestEqual has no 2D vector overload. */
	FVector ToTestVector(const FVector2f& Vector)
	{
		return FVector(Vector.X, Vector.Y, 0.0);
	}

	/** Lays the window out the way FSlateApplication::DrawPrepass does every frame. */
	FVector2f PrepassAtWindowScale(SWindow& Window)
	{
		Window.SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window.GetDPIScaleFactor());
		return Window.GetDesiredSizeDesktopPixels();
	}

	// UE-395479: a tooltip keeps the DPI scale of the monitor it is placed on, even when the platform reports another DPI for its window.
	// Windows does that through WM_DPICHANGED for a window overhanging a neighbouring monitor, and following it makes placement and DPI feed back into each other.
	// Needs native windows but only one monitor: the test plays the OS's part by pushing a foreign DPI onto the window.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTooltipDPIScaleFollowsPlacementTest, "Slate.User.Tooltip.DPIScaleFollowsPlacement", TestFlags)

	bool FTooltipDPIScaleFollowsPlacementTest::RunTest(const FString& Parameters)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetCursorUser().IsValid())
		{
			AddInfo(TEXT("Skipped: needs an initialized FSlateApplication with a cursor user."));
			return true;
		}

		FDisplayMetrics DisplayMetrics;
		FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);
		const FPlatformRect& WorkArea = DisplayMetrics.PrimaryDisplayWorkAreaRect;
		const FVector2f Anchor(static_cast<float>(WorkArea.Left + 200), static_cast<float>(WorkArea.Top + 200));
		const float AnchorDPIScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(Anchor.X, Anchor.Y);
		const float ForeignDPIScale = AnchorDPIScale + 0.5f;
		const FVector2f LayoutSize(200.0f, 40.0f);

		FScopedTooltipTestUser TestUser(Anchor, /*CursorTargetTooltip*/nullptr);

		// An interactive tooltip survives UpdateToolTip without the widget under the cursor providing it, which lets the test drive the per-frame path.
		const TSharedRef<SToolTip> InteractiveTooltip = MakeFixedSizeTooltip(LayoutSize, /*bIsInteractive*/true);
		TestUser.User->ShowTooltip(InteractiveTooltip, Anchor);

		const TSharedPtr<SWindow> TooltipWindow = FindInteractiveTooltipWindow(*TestUser.User);
		if (!TestNotNull(TEXT("ShowTooltip shows a tooltip window"), TooltipWindow.Get()))
		{
			return false;
		}

		// Headless (-nullrhi) windows have no OS window, so there is no platform DPI to fight.
		const float ScaleAtSummon = TooltipWindow->GetDPIScaleFactor();
		TooltipWindow->GetNativeWindow()->SetDPIScaleFactor(ForeignDPIScale);
		const bool bPlatformAcceptsScaleOverride = FMath::IsNearlyEqual(TooltipWindow->GetDPIScaleFactor(), ForeignDPIScale);
		TooltipWindow->GetNativeWindow()->SetDPIScaleFactor(ScaleAtSummon);
		if (!bPlatformAcceptsScaleOverride)
		{
			AddInfo(TEXT("Skipped: the tooltip's native window ignores DPI scale overrides (headless -nullrhi windows)."));
			return true;
		}

		TestEqual(TEXT("A summoned tooltip is laid out at the DPI of the monitor it is placed on"), TooltipWindow->GetDPIScaleFactor(), AnchorDPIScale);
		TestTrue(TEXT("The tooltip window handles DPI changes itself, so the platform cannot rescale it"), TooltipWindow->GetNativeWindow()->IsManualManageDPIChanges());
		const FVector2f ExpectedDesiredSize = PrepassAtWindowScale(*TooltipWindow);

		// The first update places the tooltip, which sets its scale again; after it the interactive tooltip stays where it is and keeps its scale,
		// so the update below can only keep the anchor's scale if the platform's change was refused.
		FSlateApplication::Get().UpdateToolTip(/*bAllowSpawningOfNewToolTips*/false);

		// The OS attributes the window to a neighbouring monitor of another DPI.
		SimulatePlatformDPIChange(*TooltipWindow, ForeignDPIScale);
		FSlateApplication::Get().UpdateToolTip(/*bAllowSpawningOfNewToolTips*/false);
		if (!TestTrue(TEXT("The interactive tooltip is still showing after UpdateToolTip"), TestUser.User->IsWindowHousingInteractiveTooltip(TooltipWindow.ToSharedRef())))
		{
			return false;
		}
		TestEqual(TEXT("A DPI change the platform reports for the tooltip window does not change the tooltip's layout scale"), TooltipWindow->GetDPIScaleFactor(), AnchorDPIScale);
		TestEqual(TEXT("A DPI change the platform reports for the tooltip window does not change the tooltip's size"), ToTestVector(PrepassAtWindowScale(*TooltipWindow)), ToTestVector(ExpectedDesiredSize));

		// The pooled window can also carry a scale over from wherever it was last used; summoning a tooltip into it restores the placement monitor's scale.
		TooltipWindow->GetNativeWindow()->SetDPIScaleFactor(ForeignDPIScale);
		const TSharedRef<SToolTip> NonInteractiveTooltip = MakeFixedSizeTooltip(LayoutSize, /*bIsInteractive*/false);
		TestUser.User->ShowTooltip(NonInteractiveTooltip, Anchor);
		TestEqual(TEXT("Summoning a tooltip into the pooled window restores the DPI of the monitor it is placed on"), TooltipWindow->GetDPIScaleFactor(), AnchorDPIScale);
		TestEqual(TEXT("Summoning a tooltip into the pooled window lays it out at the DPI of the monitor it is placed on"), ToTestVector(TooltipWindow->GetDesiredSizeDesktopPixels()), ToTestVector(ExpectedDesiredSize));

		return true;
	}

	/** Two monitors sharing a vertical edge, the one on the left having the lower DPI: the arrangement where the tooltip used to jitter. */
	struct FMixedDPIBorder
	{
		FPlatformRect LowDPIWorkArea;
		FPlatformRect HighDPIWorkArea;
		float LowDPIScale = 1.0f;
		float HighDPIScale = 1.0f;
		int32 SharedTop = 0;
		int32 SharedBottom = 0;
	};

	TOptional<FMixedDPIBorder> FindMixedDPIBorder()
	{
		FDisplayMetrics DisplayMetrics;
		FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);

		for (const FMonitorInfo& Left : DisplayMetrics.MonitorInfo)
		{
			for (const FMonitorInfo& Right : DisplayMetrics.MonitorInfo)
			{
				const int32 SharedTop = FMath::Max(Left.WorkArea.Top, Right.WorkArea.Top);
				const int32 SharedBottom = FMath::Min(Left.WorkArea.Bottom, Right.WorkArea.Bottom);
				if (Left.WorkArea.Right != Right.DisplayRect.Left || SharedBottom - SharedTop < 1024)
				{
					continue;
				}

				const float LeftScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(static_cast<float>(Left.WorkArea.Right - 1), static_cast<float>(SharedTop + 1));
				const float RightScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(static_cast<float>(Right.DisplayRect.Left), static_cast<float>(SharedTop + 1));
				if (LeftScale < RightScale)
				{
					FMixedDPIBorder Border;
					Border.LowDPIWorkArea = Left.WorkArea;
					Border.HighDPIWorkArea = Right.WorkArea;
					Border.LowDPIScale = LeftScale;
					Border.HighDPIScale = RightScale;
					Border.SharedTop = SharedTop;
					Border.SharedBottom = SharedBottom;
					return Border;
				}
			}
		}
		return {};
	}

	/** What FWatchTooltipDPIScaleCommand watches, and the scales it expects. */
	struct FTooltipDPIScaleWatch
	{
		/** Where the cursor rests, and the scale the tooltip it summons must keep there. */
		FVector2f CursorPosition = FVector2f::ZeroVector;
		float ExpectedScale = 1.0f;

		/** Optionally, where the cursor moves after the watch, the scale the tooltip must follow it to, and the left edge of the monitor it must follow it onto. */
		TOptional<FVector2f> FollowCursorPosition;
		float FollowExpectedScale = 1.0f;
		float FollowMinPositionX = 0.0f;
	};

	/** Runs one frame of the real application per update and records the tooltip window's DPI scale, so the platform's own monitor attribution is in the loop. */
	class FWatchTooltipDPIScaleCommand : public IAutomationLatentCommand
	{
	public:
		FWatchTooltipDPIScaleCommand(FAutomationTestBase& InTest, const FTooltipDPIScaleWatch& InWatch, const TSharedRef<SToolTip>& InWatchedTooltip)
			: Test(InTest)
			, Watch(InWatch)
			, CursorPosition(InWatch.CursorPosition)
			, ExpectedCursorPosition(InWatch.CursorPosition)
			, NarrowTooltip(InWatchedTooltip)
			, TestUser(MakeShared<FScopedTooltipTestUser>(InWatch.CursorPosition, InWatchedTooltip))
		{
		}

		virtual bool Update() override
		{
			// Long enough for both the wide tooltip that grows the pooled window and the narrow one to show and settle.
			constexpr int32 WideTooltipFrames = 15;
			constexpr int32 SettleFrames = 15;
			constexpr int32 WatchedFrames = 90;

			if (Frame == 0)
			{
				// The wide tooltip makes the pooled native window keep a retained size (SWindow::MakeToolTipWindow sets bSizeWillChangeOften),
				// which is what lets the window overhang the neighbouring monitor while its content is clamped against the shared edge.
				WideTooltip = MakeFixedSizeTooltip(FVector2f(600.0f, 40.0f), /*bIsInteractive*/true);
				TestUser->User->ShowTooltip(WideTooltip.ToSharedRef(), CursorPosition);
				PooledTooltipWindow = FindInteractiveTooltipWindow(*TestUser->User);
			}
			else if (Frame == WideTooltipFrames)
			{
				// Non-interactive tooltips are placed from the cursor every frame, as for a hovered widget.
				// Summon it off the cursor like FSlateUser::UpdateTooltip does, or the cursor counts as being over the tooltip and it closes.
				const FVector2f TooltipOffsetFromMouse(12.0f, 8.0f);
				TestUser->User->ShowTooltip(NarrowTooltip, CursorPosition + TooltipOffsetFromMouse);
			}
			else if (Frame > WideTooltipFrames)
			{
				if (!TestUser->User->GetPreviousCursorPosition().Equals(ExpectedCursorPosition))
				{
					Test.AddError(FString::Printf(TEXT("The real mouse moved over the editor at frame %d and took the tooltip with it; rerun without touching the mouse."), Frame));
					return true;
				}

				const TSharedPtr<SWindow> TooltipWindow = PooledTooltipWindow.Pin();
				if (!TooltipWindow || !TooltipWindow->IsVisible())
				{
					Test.AddError(FString::Printf(TEXT("The tooltip stopped showing at frame %d, so its DPI scale could not be watched (application active: %d). The editor must be the active application, with the real cursor off its windows."), Frame, FSlateApplication::Get().IsActive()));
					return true;
				}

				const float Scale = TooltipWindow->GetDPIScaleFactor();
				const FVector2f Position = TooltipWindow->GetPositionInScreen();
				const FVector2f Size = TooltipWindow->GetDesiredSizeDesktopPixels();
				Test.AddInfo(FString::Printf(TEXT("Frame %d: scale %.2f, position (%.0f, %.0f), size (%.0f, %.0f)"), Frame, Scale, Position.X, Position.Y, Size.X, Size.Y));

				if (Frame > WideTooltipFrames + SettleFrames)
				{
					if (!FMath::IsNearlyEqual(Scale, PreviousScale))
					{
						++ScaleChanges;
					}
					LastScale = Scale;
				}
				PreviousScale = Scale;

				constexpr int32 WatchEndFrame = WideTooltipFrames + SettleFrames + WatchedFrames;
				if (Frame == WatchEndFrame)
				{
					Test.TestEqual(TEXT("The tooltip keeps a stable DPI scale (scale changes over the watched frames)"), ScaleChanges, 0);
					Test.TestEqual(TEXT("The tooltip is laid out at the DPI of the monitor it is placed on"), LastScale, Watch.ExpectedScale);
					if (!Watch.FollowCursorPosition.IsSet())
					{
						return true;
					}

					// The tooltip window owns its DPI scale, so following the cursor onto the other monitor has to rescale it from Slate.
					ExpectedCursorPosition = Watch.FollowCursorPosition.GetValue();
					TestUser->SetCursorPosition(ExpectedCursorPosition);
				}
				else if (Frame >= WatchEndFrame + SettleFrames)
				{
					Test.TestEqual(TEXT("A tooltip following the cursor onto another monitor is laid out at that monitor's DPI"), Scale, Watch.FollowExpectedScale);
					Test.TestTrue(TEXT("A tooltip following the cursor onto another monitor is placed on that monitor"), Position.X >= Watch.FollowMinPositionX);
					return true;
				}
			}

			++Frame;
			return false;
		}

	private:
		FAutomationTestBase& Test;
		const FTooltipDPIScaleWatch Watch;
		const FVector2f CursorPosition;
		FVector2f ExpectedCursorPosition;

		// The user only keeps weak references to the tooltips it shows; the narrow one is owned by the widget under the cursor, as in real use.
		const TSharedRef<SToolTip> NarrowTooltip;
		TSharedPtr<SToolTip> WideTooltip;

		const TSharedRef<FScopedTooltipTestUser> TestUser;
		TWeakPtr<SWindow> PooledTooltipWindow;
		int32 Frame = 0;
		int32 ScaleChanges = 0;
		float PreviousScale = 0.0f;
		float LastScale = 0.0f;
	};

	// UE-395479 on real hardware: needs a lower-DPI monitor with a higher-DPI one sharing its right edge, and skips otherwise.
	// The OS attributes the tooltip window to whichever monitor overlaps more of its native rect, so this goes through the same attribution as a user's tooltip.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTooltipMixedDPIBorderTest, "Slate.User.Tooltip.MixedDPIBorderIsStable", TestFlags)

	bool FTooltipMixedDPIBorderTest::RunTest(const FString& Parameters)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetCursorUser().IsValid())
		{
			AddInfo(TEXT("Skipped: needs an initialized FSlateApplication with a cursor user."));
			return true;
		}

		// Headless windows have no native counterpart for the OS to attribute to a monitor.
		if (!FApp::CanEverRender())
		{
			AddInfo(TEXT("Skipped: needs native windows, which headless (-nullrhi) runs do not create."));
			return true;
		}

		const TOptional<FMixedDPIBorder> Border = FindMixedDPIBorder();
		if (!Border.IsSet())
		{
			AddInfo(TEXT("Skipped: needs a monitor with a higher-DPI monitor sharing its right edge."));
			return true;
		}

		// Wide enough to overhang the neighbour by more than its own width at the low DPI, narrow enough not to at the high one,
		// given the 512 pixels the pooled window keeps once a wider tooltip has been shown.
		const float RetainedHalfWidth = 256.0f;
		const float NarrowLayoutWidth = 0.5f * (RetainedHalfWidth / Border->HighDPIScale + RetainedHalfWidth / Border->LowDPIScale);
		const FVector2f CursorPosition(static_cast<float>(Border->LowDPIWorkArea.Right - 30), static_cast<float>(Border->SharedTop + 200));

		FTooltipDPIScaleWatch Watch;
		Watch.CursorPosition = CursorPosition;
		Watch.ExpectedScale = Border->LowDPIScale;
		Watch.FollowCursorPosition = FVector2f(static_cast<float>(Border->LowDPIWorkArea.Right + 60), CursorPosition.Y);
		Watch.FollowExpectedScale = Border->HighDPIScale;
		Watch.FollowMinPositionX = static_cast<float>(Border->LowDPIWorkArea.Right);

		AddInfo(FString::Printf(TEXT("Watching the edge at x=%d between DPI scales %.2f and %.2f"), Border->LowDPIWorkArea.Right, Border->LowDPIScale, Border->HighDPIScale));
		ADD_LATENT_AUTOMATION_COMMAND(FWatchTooltipDPIScaleCommand(*this, Watch, MakeFixedSizeTooltip(FVector2f(NarrowLayoutWidth, 40.0f), /*bIsInteractive*/false)));
		return true;
	}

	// UE-395479 on real hardware: a tooltip wider than the higher-DPI monitor it is placed on, only at that monitor's DPI.
	// Fitting it pushes its top-left corner onto the lower-DPI monitor on the left, so a DPI taken from the fitted location, rather than from the target it is fitted from,
	// shrinks it until it fits, which brings the corner back, and so on.
	// Needs a lower-DPI monitor with a higher-DPI one sharing its right edge, and skips otherwise.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTooltipOversizedAtMixedDPIBorderTest, "Slate.User.Tooltip.OversizedAtMixedDPIBorderIsStable", TestFlags)

	bool FTooltipOversizedAtMixedDPIBorderTest::RunTest(const FString& Parameters)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetCursorUser().IsValid())
		{
			AddInfo(TEXT("Skipped: needs an initialized FSlateApplication with a cursor user."));
			return true;
		}

		if (!FApp::CanEverRender())
		{
			AddInfo(TEXT("Skipped: needs native windows, which headless (-nullrhi) runs do not create."));
			return true;
		}

		const TOptional<FMixedDPIBorder> Border = FindMixedDPIBorder();
		if (!Border.IsSet())
		{
			AddInfo(TEXT("Skipped: needs a monitor with a higher-DPI monitor sharing its right edge."));
			return true;
		}

		// Wider than the higher-DPI monitor's work area at its DPI, narrower at the lower DPI.
		const float HighDPIWorkAreaWidth = static_cast<float>(Border->HighDPIWorkArea.Right - Border->HighDPIWorkArea.Left);
		const float OversizedLayoutWidth = 0.5f * (HighDPIWorkAreaWidth / Border->HighDPIScale + HighDPIWorkAreaWidth / Border->LowDPIScale);

		// Near the left edge of the higher-DPI monitor, so that at the lower DPI the tooltip fits to the right of the cursor.
		const FVector2f CursorPosition(static_cast<float>(Border->HighDPIWorkArea.Left + 100), static_cast<float>(Border->SharedTop + 200));

		FTooltipDPIScaleWatch Watch;
		Watch.CursorPosition = CursorPosition;
		Watch.ExpectedScale = Border->HighDPIScale;

		AddInfo(FString::Printf(TEXT("Watching a %.0f-unit-wide tooltip on the monitor right of x=%d, between DPI scales %.2f and %.2f"), OversizedLayoutWidth, Border->HighDPIWorkArea.Left, Border->LowDPIScale, Border->HighDPIScale));
		ADD_LATENT_AUTOMATION_COMMAND(FWatchTooltipDPIScaleCommand(*this, Watch, MakeFixedSizeTooltip(FVector2f(OversizedLayoutWidth, 40.0f), /*bIsInteractive*/false)));
		return true;
	}
} // namespace UE::Slate::Test::TooltipDPIScale

#endif // WITH_AUTOMATION_WORKER && PLATFORM_WINDOWS
