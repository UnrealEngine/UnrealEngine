// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

namespace UE::WidgetFinder
{
	/**
	 * Any widget carrying a SlateCore FTagMetaData with this name, and its subtree, is excluded from the
	 * finder. Namespaced so it only matches our own opt-out, unlike the engine's
	 * FInvisibleToWidgetReflectorMetaData, which also hides designer and game-overlay subtrees worth
	 * capturing.
	 */
	inline const FLazyName IgnoreWidgetTreeTag = "WidgetFinder.IgnoreWidgetTree";
}
