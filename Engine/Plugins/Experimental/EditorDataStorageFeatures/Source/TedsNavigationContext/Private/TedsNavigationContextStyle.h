// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FSlateStyleSet;
class ISlateStyle;
struct FNavigationBarStyle;

namespace UE::Editor::DataStorage::NavigationContext
{

/**
 * Owns and registers the Slate style set for the Teds navigation history widgets.
 */
class FTedsNavigationContextStyle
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

private:
	static TSharedRef<FSlateStyleSet> Create();

	static TSharedPtr<FSlateStyleSet> StyleInstance;
};

} // namespace UE::Editor::DataStorage::NavigationContext
