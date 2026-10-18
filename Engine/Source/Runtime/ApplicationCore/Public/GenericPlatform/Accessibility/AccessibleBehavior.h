// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/** Whether a widget should be included in accessibility, and if so, how its text should be retrieved. */
enum class EAccessibleBehavior : uint8
{
	/** Not accessible. */
	NotAccessible,
	/** Accessible, for the implementing library to decide what it means. Given all data about a particular widget, it should try to choose the most-relevant text automatically. */
	Auto,
	/** Accessible, and traverse all child widgets and concat their summary text together. */
	Summary,
	/** Accessible, and retrieve manually-assigned text from a TAttribute. */
	Custom,
	/** Accessible, and use the tooltip's accessible text. */
	ToolTip
};
