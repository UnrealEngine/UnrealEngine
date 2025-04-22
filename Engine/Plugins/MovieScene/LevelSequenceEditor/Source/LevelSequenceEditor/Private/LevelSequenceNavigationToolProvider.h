// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"
#include "UObject/WeakObjectPtr.h"

class FUICommandList;
struct FMovieSceneEditorData;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolItem;
class INavigationTool;

class FLevelSequenceNavigationToolProvider : public FNavigationToolProvider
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

	virtual void OnExtendColumns(FNavigationToolColumnExtender& OutExtender) override;
	virtual void OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews) override;
	virtual void OnExtendItemChildren(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, TArray<FNavigationToolItemPtr>& OutChildren
		, const bool bInRecursive) override;
	virtual void OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams) override;

	virtual FNavigationToolSaveState* GetSaveState(const INavigationTool& InTool) const override;
	virtual void SetSaveState(const INavigationTool& InTool, const FNavigationToolSaveState& InSaveState) const override;

	//~ End INavigationToolProvider

private:
	FMovieSceneEditorData* GetRootMovieSceneEditorData(const INavigationTool& InTool) const;

	TSharedRef<FUICommandList> ToolCommands;
};

}
