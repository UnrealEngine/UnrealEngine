// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FSlateStyleSet;
class ISlateStyle;
struct FNavigationBarStyle;
struct FSlidingPanelAreaStyle;

namespace UE::Editor::DataStorage::NavigationContext
{

/**
 * Owns and registers the Slate style set for the Teds navigation history widgets.
 */
class TEDSNAVIGATIONCONTEXT_API FTedsNavigationContextStyle
{
public:
	/** Creates and registers the style set. Safe to call more than once. */
	static void Initialize();

	/** Unregisters and releases the style set. */
	static void Shutdown();

	/** The registered style set. Only valid between Initialize() and Shutdown(). */
	static const ISlateStyle& Get();

	/** The unique name the style set is registered under. */
	static FName GetStyleSetName();

	/** The style used by SNavigationBar and the SBreadcrumb widgets it lays out. */
	static const FNavigationBarStyle& GetNavigationBarStyle();

	/** The same as GetNavigationBarStyle(), with bigger icons and text. For an SNavigationBar given it as its Style. */
	static const FNavigationBarStyle& GetLargeNavigationBarStyle();

	/** The style used by the sliding panel area in SNavigationContent. */
	static const FSlidingPanelAreaStyle& GetNavigationContentPanelsStyle();

private:
	static TSharedRef<FSlateStyleSet> Create();

	static TSharedPtr<FSlateStyleSet> StyleInstance;
};

} // namespace UE::Editor::DataStorage::NavigationContext
