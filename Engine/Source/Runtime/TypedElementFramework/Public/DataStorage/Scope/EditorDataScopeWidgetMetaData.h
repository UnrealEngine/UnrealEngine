// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "Types/ISlateMetaData.h"

class SWidget;

#define UE_API TYPEDELEMENTFRAMEWORK_API

namespace UE::Editor::DataStorage
{
	/**
	 * Attaches an Editor Scope Tree row to a Slate widget, so the widget and anything built from it can find the scope
	 * being edited without holding a RowHandle themselves. Built on FSlateTedsRowMetaData, so the widget row it creates
	 * is removed once the returned metadata is released.
	 *
	 * Attach at most one of these to a widget. GetWidgetScopeRow reads the widget's first FSlateTedsRowMetaData, so a
	 * second one is never seen.
	 */
	UE_EXPERIMENTAL(6.0, "TEDS widget-scope metadata is experimental and subject to change or removal in future releases.")
	[[nodiscard]] UE_API TSharedRef<ISlateMetaData> MakeWidgetScopeMetaData(RowHandle ScopeRow);

	/** The scope row attached to Widget by MakeWidgetScopeMetaData, or InvalidRowHandle when it has none. */
	UE_EXPERIMENTAL(6.0, "TEDS widget-scope metadata is experimental and subject to change or removal in future releases.")
	[[nodiscard]] UE_API RowHandle GetWidgetScopeRow(const SWidget& Widget);
}

#undef UE_API
