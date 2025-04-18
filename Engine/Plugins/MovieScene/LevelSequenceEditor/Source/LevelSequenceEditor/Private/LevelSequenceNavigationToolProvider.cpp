// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelSequenceNavigationToolProvider.h"
#include "ISequencer.h"
#include "ISourceControlModule.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Tools/NavigationTool/Columns/NavigationToolColorColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolColumnExtender.h"
#include "Tools/NavigationTool/Columns/NavigationToolCommentColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolHBiasColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolInTimeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolItemsColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLabelColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLengthColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolLockColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolMarkerVisibilityColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolOutTimeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolPlayheadColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolRevisionControlColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolStartFrameOffsetColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolTakeColumn.h"
#include "Tools/NavigationTool/Columns/NavigationToolDeactiveStateColumn.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolBuiltInFilterParams.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilterBase.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolSettings.h"

#define LOCTEXT_NAMESPACE "LevelSequenceNavigationToolProvider"

namespace UE::Sequencer::NavigationTool
{

const FName FLevelSequenceNavigationToolProvider::Identifier = TEXT("LevelSequence");

const FName FLevelSequenceNavigationToolProvider::AnimationColumnViewId = TEXT("Animation");

FLevelSequenceNavigationToolProvider::FLevelSequenceNavigationToolProvider()
	: ToolCommands(MakeShared<FUICommandList>())
{
}

FName FLevelSequenceNavigationToolProvider::GetIdentifier() const
{
	return Identifier;
}

TSet<TSubclassOf<UMovieSceneSequence>> FLevelSequenceNavigationToolProvider::GetSupportedSequenceClasses() const
{
	return { ULevelSequence::StaticClass() };
}

FName FLevelSequenceNavigationToolProvider::GetDefaultColumnView() const
{
	return AnimationColumnViewId;
}

void FLevelSequenceNavigationToolProvider::BindCommands(const TSharedRef<FUICommandList>& InCommandList)
{
	InCommandList->Append(ToolCommands);
}

void FLevelSequenceNavigationToolProvider::OnActivate()
{
	// @TODO: Move from core Navigation Tool
	/*ExtendToolToolBar();
	ExtendToolItemContextMenu();

	DragDropInitializedDelegate = FNavigationToolExtender::OnItemDragDropOpInitialized()
		.AddSP(this, &FAvaNavigationToolProvider::ExtendToolItemDragDropOp);*/
}

void FLevelSequenceNavigationToolProvider::OnDeactivate()
{
	// @TODO: Move from core Navigation Tool
	/*RemoveToolToolBarExtension();
	RemoveToolItemContextMenuExtension();

	FNavigationToolExtender::OnItemDragDropOpInitialized()
		.Remove(DragDropInitializedDelegate);*/
}

void FLevelSequenceNavigationToolProvider::OnExtendColumns(FNavigationToolColumnExtender& OutExtender)
{
	OutExtender.AddColumn<FNavigationToolPlayheadColumn>();
	OutExtender.AddColumn<FNavigationToolDeactiveStateColumn>();
	OutExtender.AddColumn<FNavigationToolMarkerVisibilityColumn>();
	OutExtender.AddColumn<FNavigationToolLockColumn>();
	OutExtender.AddColumn<FNavigationToolColorColumn>();
	OutExtender.AddColumn<FNavigationToolLabelColumn>();
	OutExtender.AddColumn<FNavigationToolItemsColumn>();
	OutExtender.AddColumn<FNavigationToolInTimeColumn>();
	OutExtender.AddColumn<FNavigationToolOutTimeColumn>();
	OutExtender.AddColumn<FNavigationToolLengthColumn>();
	OutExtender.AddColumn<FNavigationToolHBiasColumn>();
	OutExtender.AddColumn<FNavigationToolStartFrameOffsetColumn>();
	OutExtender.AddColumn<FNavigationToolTakeColumn>();
	OutExtender.AddColumn<FNavigationToolCommentColumn>();

	ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
	if (SourceControlModule.IsEnabled())
	{
		OutExtender.AddColumn<FNavigationToolRevisionControlColumn>();
	}

	FNavigationToolProvider::OnExtendColumns(OutExtender);
}

void FLevelSequenceNavigationToolProvider::OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews)
{
	FNavigationToolColumnView& AnimationColumnView = OutColumnViews
		.FindOrAdd(FNavigationToolColumnView(AnimationColumnViewId));

	AnimationColumnView.VisibleColumns =
		{
			FNavigationToolPlayheadColumn::GetStaticTypeId().ToName(),
			FNavigationToolColorColumn::GetStaticTypeId().ToName(),
			FNavigationToolLabelColumn::GetStaticTypeId().ToName(),
			FNavigationToolItemsColumn::GetStaticTypeId().ToName(),
			FNavigationToolInTimeColumn::GetStaticTypeId().ToName(),
			FNavigationToolOutTimeColumn::GetStaticTypeId().ToName(),
			FNavigationToolHBiasColumn::GetStaticTypeId().ToName()
		};

	FNavigationToolProvider::OnExtendColumnViews(OutColumnViews);
}

void FLevelSequenceNavigationToolProvider::OnExtendItemChildren(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, TArray<FNavigationToolItemPtr>& OutChildren
	, const bool bInRecursive)
{
	FNavigationToolProvider::OnExtendItemChildren(InTool, InParentItem, OutChildren, bInRecursive);

	// Only extending root item
	if (InParentItem->GetItemId() != FNavigationToolItemId::RootId)
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSequence* const RootSequence = Sequencer->GetRootMovieSceneSequence();
	if (!IsValid(RootSequence))
	{
		return;
	}

	const TSharedRef<FLevelSequenceNavigationToolProvider> Provider = SharedThis(this);

	const FNavigationToolItemPtr NewItem = InTool.FindOrAdd<FNavigationToolSequence>(Provider, InParentItem, RootSequence, nullptr, 0);
	const FNavigationToolItemFlagGuard Guard(NewItem, ENavigationToolItemFlags::IgnorePendingKill);
	OutChildren.Add(NewItem);
	if (bInRecursive)
	{
		NewItem->FindChildren(OutChildren, bInRecursive);
	}
}

void FLevelSequenceNavigationToolProvider::OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams)
{
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateSequenceFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateTrackFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateBindingFilter());
	OutFilterParams.Add(FNavigationToolBuiltInFilterParams::CreateMarkerFilter());

	FNavigationToolProvider::OnExtendBuiltInFilters(OutFilterParams);
}

FMovieSceneEditorData* FLevelSequenceNavigationToolProvider::GetRootMovieSceneEditorData(const INavigationTool& InTool) const
{
	const TSharedPtr<ISequencer> Sequencer = InTool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}

	UMovieSceneSequence* const RootMovieSceneSequence = Sequencer->GetRootMovieSceneSequence();
	if (!IsValid(RootMovieSceneSequence))
	{
		return nullptr;
	}

	UMovieScene* const RootMovieScene = RootMovieSceneSequence->GetMovieScene();
	if (!IsValid(RootMovieScene))
	{
		return nullptr;
	}

	return &RootMovieScene->GetEditorData();
}

FNavigationToolSaveState* FLevelSequenceNavigationToolProvider::GetSaveState(const INavigationTool& InTool) const
{
	if (FMovieSceneEditorData* const EditorData = GetRootMovieSceneEditorData(InTool))
	{
		return &EditorData->NavigationToolState;
	}
	return nullptr;
}

void FLevelSequenceNavigationToolProvider::SetSaveState(const INavigationTool& InTool, const FNavigationToolSaveState& InSaveState) const
{
	if (FMovieSceneEditorData* const EditorData = GetRootMovieSceneEditorData(InTool))
	{
		EditorData->NavigationToolState = InSaveState;
	}
}

}

#undef LOCTEXT_NAMESPACE
