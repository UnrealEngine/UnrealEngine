// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/WidgetPath.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWindow.h"

// Tests for FSlateApplication (Framework/Application): navigation, reply processing and mouse capture in states
// (no source widget, unknown user, no pointer event, destroyed captor, ...) that used to crash, and the fixed behavior.

namespace UE::Slate::Test::Application
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	/** Builds a widget path [Window, Widget] for a window that was never added to the application (no native window). */
	FWidgetPath MakeDetachedPath(const TSharedRef<SWindow>& Window, const TSharedRef<SWidget>& Widget)
	{
		const FGeometry WindowGeometry = FGeometry::MakeRoot(FVector2f(64.f, 64.f), FSlateLayoutTransform());
		FArrangedChildren Arranged(EVisibility::Visible);
		Arranged.AddWidget(FArrangedWidget(Window, WindowGeometry));
		Arranged.AddWidget(FArrangedWidget(Widget, WindowGeometry));
		return FWidgetPath(Window, Arranged);
	}

	class FTestMetaData : public ISlateMetaData
	{
	public:
		SLATE_METADATA_TYPE(FTestMetaData, ISlateMetaData)
	};
}

// FSlateApplication::NavigateFromWidget dereferenced the (optional) null navigation source for logging,
// and indexed Users with an unregistered user index.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateApplicationNavigateFromNullSourceTest, "Slate.Application.Navigation.NavigateFromNullSource", UE::Slate::Test::Application::TestFlags)
bool FSlateApplicationNavigateFromNullSourceTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}

	// A virtual user without focus. A new user can inherit the all-users focus, so clear it explicitly.
	TSharedRef<FSlateVirtualUserHandle> Handle = FSlateApplication::Get().FindOrCreateVirtualUser(7);
	const uint32 UserIndex = (uint32)Handle->GetUserIndex();
	// FSlateApplication only keeps a weak pointer to the handle, so another reference means the user is in use
	// (e.g. by a widget interaction component); don't clear its focus.
	if (Handle.GetSharedReferenceCount() > 1)
	{
		AddInfo(TEXT("Skipped the no-focus case: virtual user 7 is already in use."));
	}
	else
	{
		FSlateApplication::Get().ClearUserFocus(UserIndex);
		TestEqual(TEXT("Navigating from the focus of a user without focus fails"),
			FSlateApplication::Get().NavigateFromWidget(UserIndex, nullptr, TArray<EUINavigation>{ EUINavigation::Right }), EUINavigation::Invalid);
	}

	// An index that is not a registered user.
	TestEqual(TEXT("Navigating for an unknown user fails"),
		FSlateApplication::Get().NavigateFromWidget(UserIndex + 1000, nullptr, TArray<EUINavigation>{ EUINavigation::Right }), EUINavigation::Invalid);
	return true;
}

// FSlateApplication::GetPendingNavigationContext dereferenced a stored null context.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateApplicationNullPendingNavigationContextTest, "Slate.Application.Navigation.NullPendingNavigationContext", UE::Slate::Test::Application::TestFlags)
bool FSlateApplicationNullPendingNavigationContextTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::Application;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}

	const uint32 UserIndex = 77;
	FSlateApplication::Get().SetPendingNavigationContext(UserIndex, nullptr);
	TestFalse(TEXT("A null context is reported as no context"), FSlateApplication::Get().GetPendingNavigationContext<FTestMetaData>(UserIndex).IsValid());

	FSlateApplication::Get().SetPendingNavigationContext(UserIndex, MakeShared<FTestMetaData>());
	TestTrue(TEXT("A valid context is returned"), FSlateApplication::Get().GetPendingNavigationContext<FTestMetaData>(UserIndex).IsValid());

	FSlateApplication::Get().ClearPendingNavigationContext(UserIndex);
	return true;
}

// FSlateApplication::ProcessReply dereferenced WidgetsUnderMouse (WidgetUnderCursor navigation) and InMouseEvent (DetectDrag)
// for replies that are not for a pointer event, where both are null.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateApplicationProcessReplyWithoutPointerEventTest, "Slate.Application.ProcessReply.ReplyWithoutPointerEvent", UE::Slate::Test::Application::TestFlags)
bool FSlateApplicationProcessReplyWithoutPointerEventTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}

	TSharedRef<FSlateVirtualUserHandle> Handle = FSlateApplication::Get().FindOrCreateVirtualUser(8);
	const uint32 UserIndex = (uint32)Handle->GetUserIndex();
	TSharedRef<SBox> Widget = SNew(SBox);

	// Navigation from the widget under the cursor, as returned from OnFocusReceived.
	FSlateApplication::Get().ProcessReply(FWidgetPath(), FReply::Handled().SetNavigation(EUINavigation::Next, ENavigationGenesis::User, ENavigationSource::WidgetUnderCursor), nullptr, nullptr, UserIndex);

	// Drag detection requested from a key event reply.
	AddExpectedMessage(TEXT("Ignoring DetectDrag request"), EAutomationExpectedMessageFlags::Contains, 1);
	FSlateApplication::Get().ProcessReply(FWidgetPath(), FReply::Handled().DetectDrag(Widget, EKeys::LeftMouseButton), nullptr, nullptr, UserIndex);

	TestFalse(TEXT("No drag detection was started"), FSlateApplication::Get().GetUser(UserIndex)->IsDetectingDrag(FSlateApplication::CursorPointerIndex));
	return true;
}

// FSlateApplication::ProcessMouseButtonDownEvent called Widgets.Last() on the captor path, which is empty when the captor's
// window is gone while it held capture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateApplicationMouseDownWithDestroyedCaptorTest, "Slate.Application.MouseCapture.MouseDownWithDestroyedCaptor", UE::Slate::Test::Application::TestFlags)
bool FSlateApplicationMouseDownWithDestroyedCaptorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::Application;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized."));
		return true;
	}

	TSharedRef<FSlateVirtualUserHandle> Handle = FSlateApplication::Get().FindOrCreateVirtualUser(9);
	const int32 UserIndex = Handle->GetUserIndex();
	TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetUser(UserIndex);
	if (!TestTrue(TEXT("The virtual user exists"), User.IsValid()))
	{
		return false;
	}

	const uint32 PointerIndex = FSlateApplication::CursorPointerIndex;
	// FindOrCreateVirtualUser can return a user that is in use (e.g. by a widget interaction component); don't steal its capture.
	if (User->HasCapture(PointerIndex))
	{
		AddInfo(TEXT("Skipped: virtual user 9 already has a pointer capture."));
		return true;
	}
	{
		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(64.f, 64.f));
		TSharedRef<SBox> Captor = SNew(SBox);
		Window->SetContent(Captor);
		const FWidgetPath Path = MakeDetachedPath(Window, Captor);
		TestTrue(TEXT("The captor took capture"), User->SetPointerCaptor(PointerIndex, Captor, Path));
	}
	// The window and the captor are destroyed now, while the user still holds the (weak) capture path.
	TestTrue(TEXT("The user still reports a capture path"), User->HasCapture(PointerIndex));

	// Far outside of any window, so the uncaptured route does not hit editor UI.
	const FVector2f Position(-100000.f, -100000.f);
	const TSet<FKey> PressedButtons = { EKeys::RightMouseButton };
	const FPointerEvent DownEvent((uint32)UserIndex, PointerIndex, Position, Position, PressedButtons, EKeys::RightMouseButton, 0.f, FModifierKeysState());
	FSlateApplication::Get().ProcessMouseButtonDownEvent(nullptr, DownEvent);
	// Checked before the mouse up, which resolves (and releases) the stale captor path on its own.
	TestFalse(TEXT("The dead capture was released by the mouse down"), User->HasCapture(PointerIndex));

	const FPointerEvent UpEvent((uint32)UserIndex, PointerIndex, Position, Position, TSet<FKey>(), EKeys::RightMouseButton, 0.f, FModifierKeysState());
	FSlateApplication::Get().ProcessMouseButtonUpEvent(UpEvent);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
