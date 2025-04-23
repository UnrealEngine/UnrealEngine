// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"
#include "UObject/WeakObjectPtr.h"

class FAvaSequencer;
class FUICommandList;
class IAvaSceneInterface;
class IAvaSequenceProvider;
class UAvaSequence;
class UObject;
struct FNavigationToolSaveState;

namespace UE::Sequencer::NavigationTool
{
	class FNavigationToolItem;
	class FNavigationToolItemDragDropOp;
	class INavigationTool;
}

namespace UE::AvaSequencer
{

class FAvaNavigationToolProvider : public UE::Sequencer::NavigationTool::FNavigationToolProvider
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

	virtual FNavigationToolSaveState* GetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const override;
	virtual void SetSaveState(const UE::Sequencer::NavigationTool::INavigationTool& InTool, const FNavigationToolSaveState& InSaveState) const override;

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

	//~ End INavigationToolProvider

private:
	static const FName ToolbarSectionName;
	static const FName ContextMenuSectionName;

	IAvaSceneInterface* GetSceneInterface(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const;
	IAvaSequenceProvider* GetSequenceProvider(const UE::Sequencer::NavigationTool::INavigationTool& InTool) const;

	void ExtendToolToolBar();
	void ExtendToolItemContextMenu();

	void RemoveToolToolBarExtension();
	void RemoveToolItemContextMenuExtension();

	void ExtendToolItemDragDropOp(UE::Sequencer::NavigationTool::FNavigationToolItemDragDropOp& InDragDropOp);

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
