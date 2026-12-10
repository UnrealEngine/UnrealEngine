// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyle.h"

/** Slate style set of the Dataflow Tools plugin. */
class DATAFLOWTOOLS_API FDataflowToolsStyle
{
public:
	/** Creates and registers the style set. */
	static void Initialize();

	/** Unregisters and releases the style set. */
	static void Shutdown();

	/** Returns the style set. */
	static TSharedPtr<class ISlateStyle> Get();

	/** Returns the style set name. */
	static FName GetStyleSetName();

private:
	/** The style set, valid between Initialize and Shutdown. */
	static TSharedPtr<class FSlateStyleSet> StyleSet;
};
