// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/EditorSysConfigAssistantDelegates.h"
#include "Widgets/SCompoundWidget.h"

class SUniformWrapPanel;

class SEditorSysConfigAssistantFeatureGrid;

template <>
struct TWidgetTypeTraits<SEditorSysConfigAssistantFeatureGrid>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Shows one card per system config feature row in a reflowing grid. The grid reads its rows from the editor data
 * storage and observes row add/remove, so cards appear and disappear as the subsystem creates and removes rows.
 */
class SEditorSysConfigAssistantFeatureGrid
	: public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SEditorSysConfigAssistantFeatureGrid) { }
		SLATE_EVENT(FOnApplySysConfigChange, OnApplySysConfigChange)
		SLATE_EVENT(FOnRefreshSysConfigFeature, OnRefreshSysConfigFeature)
		SLATE_EVENT(FOnIgnoreSysConfigFeature, OnIgnoreSysConfigFeature)
		SLATE_EVENT(FOnRestoreSysConfigFeature, OnRestoreSysConfigFeature)
	SLATE_END_ARGS()

public:

	virtual ~SEditorSysConfigAssistantFeatureGrid() override;

	void Construct(const FArguments& InArgs);

protected:

	// SWidget
	virtual bool CustomPrepass(float LayoutScaleMultiplier) override;
	// ~SWidget

private:

	/** Rebuilds one card per feature row currently in the data storage. */
	void RebuildCards();

	TSharedPtr<SUniformWrapPanel> CardPanel;

	FOnApplySysConfigChange OnApplySysConfigChange;
	FOnRefreshSysConfigFeature OnRefreshSysConfigFeature;
	FOnIgnoreSysConfigFeature OnIgnoreSysConfigFeature;
	FOnRestoreSysConfigFeature OnRestoreSysConfigFeature;

	/** Lists every feature row; run to build the cards. */
	UE::Editor::DataStorage::QueryHandle EnumerateRowsQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	/** Observer queries that flag a rebuild when a feature row is added or removed. */
	UE::Editor::DataStorage::QueryHandle RowAddedQuery = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle RowRemovedQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	/** Set by the row observers; consumed in the next CustomPrepass. */
	bool bCardsNeedRebuild = false;
};
