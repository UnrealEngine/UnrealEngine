// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolDefines.h"
#include "Providers/NavigationToolProvider.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

struct FNavigationToolColumnView;
class FUICommandList;
struct FMovieSceneEditorData;
struct FNavigationToolBuiltInFilterParams;
struct FNavigationToolSaveState;

namespace UE::Sequencer::NavigationTool
{
	class FNavigationToolColumnExtender;
	class FNavigationToolItem;
	class INavigationTool;
}

class FLevelSequenceNavigationToolProvider : public UE::Sequencer::NavigationTool::FNavigationToolProvider
{
public:
	static const FName Identifier;

	static const FText AnimationColumnViewName;

	FLevelSequenceNavigationToolProvider();
	virtual ~FLevelSequenceNavigationToolProvider() override = default;

	//~ Begin INavigationToolProvider

	virtual FName GetIdentifier() const override;

	virtual TSet<TSubclassOf<UMovieSceneSequence>> GetSupportedSequenceClasses() const override;

	virtual FText GetDefaultColumnView() const override;

	virtual void BindCommands(const TSharedRef<FUICommandList>& InCommandList) override;

	virtual void OnActivate() override;
	virtual void OnDeactivate() override;

	virtual void OnExtendColumns(UE::Sequencer::NavigationTool::FNavigationToolColumnExtender& OutExtender) override;
	virtual void OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews) override;
	virtual void OnExtendItemChildren(UE::Sequencer::NavigationTool::INavigationTool& InTool
		, const UE::Sequencer::NavigationTool::FNavigationToolItemPtr& InParentItem
		, TArray<UE::Sequencer::NavigationTool::FNavigationToolItemPtr>& OutChildren
		, const bool bInRecursive) override;
	virtual void OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams) override;

	virtual FNavigationToolSaveState* GetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const override;
	virtual void SetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool
		, const FNavigationToolSaveState& InSaveState) const override;

	//~ End INavigationToolProvider

private:
	FMovieSceneEditorData* GetRootMovieSceneEditorData(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const;

	TSharedRef<FUICommandList> ToolCommands;
};
