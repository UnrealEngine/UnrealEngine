// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_CEF3

#include "CEF/CEFBrowserPopupFeatures.h"
#include "CoreTypes.h"

/**
 * A default-built set of popup features is what a browser hands on when CEF told it nothing, so it has to describe a
 * plain window rather than a bare one.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserPopupFeaturesDefaultsTest, "System.Engine.WebBrowser.PopupFeatures.Defaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserPopupFeaturesDefaultsTest::RunTest(const FString&)
{
	const FCEFBrowserPopupFeatures Features;

	TestFalse(TEXT("a default popup asks for no horizontal position"), Features.IsXSet());
	TestFalse(TEXT("a default popup asks for no vertical position"), Features.IsYSet());
	TestFalse(TEXT("a default popup asks for no width"), Features.IsWidthSet());
	TestFalse(TEXT("a default popup asks for no height"), Features.IsHeightSet());
	TestEqual(TEXT("a default popup has no horizontal position"), Features.GetX(), 0);
	TestEqual(TEXT("a default popup has no vertical position"), Features.GetY(), 0);
	TestEqual(TEXT("a default popup has no width"), Features.GetWidth(), 0);
	TestEqual(TEXT("a default popup has no height"), Features.GetHeight(), 0);

	TestTrue(TEXT("a default popup shows the menu bar"), Features.IsMenuBarVisible());
	TestFalse(TEXT("a default popup hides the status bar"), Features.IsStatusBarVisible());
	TestTrue(TEXT("a default popup shows the tool bar"), Features.IsToolBarVisible());
	TestTrue(TEXT("a default popup shows the location bar"), Features.IsLocationBarVisible());
	TestTrue(TEXT("a default popup shows scrollbars"), Features.IsScrollbarsVisible());
	TestTrue(TEXT("a default popup is resizable"), Features.IsResizable());
	TestFalse(TEXT("a default popup is not fullscreen"), Features.IsFullscreen());
	TestFalse(TEXT("a default popup is not a dialog"), Features.IsDialog());
	TestEqual(TEXT("a default popup asks for no extra features"), Features.GetAdditionalFeatures().Num(), 0);

	return true;
}

/**
 * Built from what CEF reported, the geometry is carried over as given and CEF's single isPopup flag decides whether
 * the window keeps its browser chrome. The features CEF stopped reporting take fixed values whatever the page asked.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserPopupFeaturesFromCefTest, "System.Engine.WebBrowser.PopupFeatures.FromCef",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserPopupFeaturesFromCefTest::RunTest(const FString&)
{
	// CEF's own constructor zeroes the fields, and sizes the struct where the version in use expects it.
	CefPopupFeatures Reported;
	Reported.x = 12;
	Reported.xSet = 1;
	Reported.y = 34;
	Reported.ySet = 1;
	Reported.width = 640;
	Reported.widthSet = 1;
	Reported.height = 480;
	Reported.heightSet = 0;
	Reported.isPopup = 0;

	const FCEFBrowserPopupFeatures Windowed(Reported);
	TestEqual(TEXT("the horizontal position comes from CEF"), Windowed.GetX(), 12);
	TestTrue(TEXT("the horizontal position is marked as asked for"), Windowed.IsXSet());
	TestEqual(TEXT("the vertical position comes from CEF"), Windowed.GetY(), 34);
	TestTrue(TEXT("the vertical position is marked as asked for"), Windowed.IsYSet());
	TestEqual(TEXT("the width comes from CEF"), Windowed.GetWidth(), 640);
	TestTrue(TEXT("the width is marked as asked for"), Windowed.IsWidthSet());
	// A dimension CEF did not ask for is still carried, so a caller that ignores the flag gets CEF's own value.
	TestEqual(TEXT("the height comes from CEF even unasked for"), Windowed.GetHeight(), 480);
	TestFalse(TEXT("the height is marked as not asked for"), Windowed.IsHeightSet());

	TestTrue(TEXT("a window CEF did not call a popup shows the menu bar"), Windowed.IsMenuBarVisible());
	TestTrue(TEXT("a window CEF did not call a popup shows the status bar"), Windowed.IsStatusBarVisible());
	TestTrue(TEXT("a window CEF did not call a popup shows the tool bar"), Windowed.IsToolBarVisible());
	TestTrue(TEXT("a window CEF did not call a popup shows scrollbars"), Windowed.IsScrollbarsVisible());

	Reported.isPopup = 1;
	FCEFBrowserPopupFeatures Popup(Reported);
	TestFalse(TEXT("a popup hides the menu bar"), Popup.IsMenuBarVisible());
	TestFalse(TEXT("a popup hides the status bar"), Popup.IsStatusBarVisible());
	TestFalse(TEXT("a popup hides the tool bar"), Popup.IsToolBarVisible());
	TestFalse(TEXT("a popup hides scrollbars"), Popup.IsScrollbarsVisible());
	TestEqual(TEXT("a popup keeps the geometry CEF reported"), Popup.GetWidth(), 640);

	// CEF no longer reports these, so they hold their historic values and isPopup must not reach them.
	TestFalse(TEXT("a popup built from CEF hides the location bar"), Popup.IsLocationBarVisible());
	TestFalse(TEXT("a popup built from CEF is not resizable"), Popup.IsResizable());
	TestFalse(TEXT("a popup built from CEF is not fullscreen"), Popup.IsFullscreen());
	TestFalse(TEXT("a popup built from CEF is not a dialog"), Popup.IsDialog());

	Popup.SetResizable(true);
	TestTrue(TEXT("the owner can make a popup resizable after the fact"), Popup.IsResizable());

	return true;
}

#endif
