// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IColumnBehavior.h"
#include "IColumnWidgetFactory.h"
#include "UObject/NameTypes.h"

namespace UE::SandboxedEditing
{
template<typename TRowData>
struct TColumnInfo
{
	TSharedRef<IColumnBehavior<TRowData>> Behavior;
	TSharedRef<IColumnWidgetFactory<TRowData>> WidgetFactory;

	explicit TColumnInfo(const TSharedRef<IColumnBehavior<TRowData>>& Behavior, const TSharedRef<IColumnWidgetFactory<TRowData>>& WidgetFactory
		)
		: Behavior(Behavior), WidgetFactory(WidgetFactory)
	{}
};
}
