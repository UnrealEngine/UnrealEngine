// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "NavigationToolDefines.h"
#include "Providers/NavigationToolProvider.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FAvaSequencer;
class FUICommandList;
class IAvaSceneInterface;
class IAvaSequenceProvider;
class UAvaSequence;
class UObject;
struct FNavigationToolSaveState;

namespace UE::SequenceNavigator
{
	class FNavigationToolItem;
	class FNavigationToolItemDragDropOp;
	class INavigationTool;
}

namespace UE::AvaSequencer
{

class FAvaNavigationToolProvider : public UE::SequenceNavigator::FNavigationToolProvider
{
public:
	static const FName Identifier;

	static const FText MotionDesignColumnViewName;

	FAvaNavigationToolProvider(const TSharedRef<FAvaSequencer>& InAvaSequencer);
	virtual ~FAvaNavigationToolProvider() override = default;

	//~ Begin INavigationToolProvider

	virtual FName GetIdentifier() const override;

	virtual TSet<TSubclassOf<UMovieSceneSequence>> GetSupportedSequenceClasses() const override;

	virtual FText GetDefaultColumnView() const override;

	virtual FNavigationToolSaveState* GetSaveState(const UE::SequenceNavigator::INavigationTool& InTool) const override;
	virtual void SetSaveState(const UE::SequenceNavigator::INavigationTool& InTool, const FNavigationToolSaveState& InSaveState) const override;

	virtual void BindCommands(const TSharedRef<FUICommandList>& InCommandList) override;

	virtual void OnActivate() override;
	virtual void OnDeactivate() override;

	virtual void OnExtendColumns(UE::SequenceNavigator::FNavigationToolColumnExtender& OutExtender) override;
	virtual void OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews) override;
	virtual void OnExtendItemChildren(UE::SequenceNavigator::INavigationTool& InTool
		, const UE::SequenceNavigator::FNavigationToolItemPtr& InParentItem
		, TArray<UE::SequenceNavigator::FNavigationToolItemPtr>& OutChildren
		, const bool bInRecursive) override;
	virtual void OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams) override;

	//~ End INavigationToolProvider

private:
	static const FName ToolbarSectionName;
	static const FName ContextMenuSectionName;

	IAvaSceneInterface* GetSceneInterface(const UE::SequenceNavigator::INavigationTool& InTool) const;
	IAvaSequenceProvider* GetSequenceProvider(const UE::SequenceNavigator::INavigationTool& InTool) const;

	void ExtendToolToolBar();
	void ExtendToolItemContextMenu();

	void RemoveToolToolBarExtension();
	void RemoveToolItemContextMenuExtension();

	void ExtendToolItemDragDropOp(UE::SequenceNavigator::FNavigationToolItemDragDropOp& InDragDropOp);

	void OnSequenceAdded(UAvaSequence* const InAvaSequence);

	void GeneratePresetMenu(UToolMenu* const InToolMenu);

	bool CanRelabelSequence() const;
	void RelabelSequence();

	bool CanAddSequenceToSelection() const;
	void AddSequenceToSelection();

	TWeakPtr<FAvaSequencer> WeakAvaSequencer;

	TSharedRef<FUICommandList> ToolCommands;

	FDelegateHandle DragDropInitializedDelegate;
};

} // UE::AvaSequencer
