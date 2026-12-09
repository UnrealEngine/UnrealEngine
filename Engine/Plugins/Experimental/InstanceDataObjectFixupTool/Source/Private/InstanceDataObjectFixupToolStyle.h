// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyle.h"
#include "Templates/UniquePtr.h"

/**
 * Style set shared by this plugin's widgets. Keys are prefixed with the tool that reads them, so
 * each tool owns a namespace within the one style set.
 */
class FInstanceDataObjectFixupToolStyle
{
public:
	static void Initialize();
	static void Shutdown();

	static const ISlateStyle& Get();

private:
	static TUniquePtr<FSlateStyleSet> Create();

	static TUniquePtr<FSlateStyleSet> StyleInstance;
};
