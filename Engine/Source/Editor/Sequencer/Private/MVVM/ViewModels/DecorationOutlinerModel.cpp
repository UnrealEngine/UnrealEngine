// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/ViewModels/DecorationOutlinerModel.h"

#include "ISequencer.h"
#include "ISequencerDecorationEditor.h"
#include "SequencerLog.h"
#include "MovieSceneSection.h"
#include "SequencerCommonHelpers.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Decorations/IMovieSceneChannelDecoration.h"
#include "Decorations/IMovieSceneSectionProviderDecoration.h"
#include "MVVM/SectionModelStorageExtension.h"
#include "MVVM/ViewModels/CategoryModel.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/SequenceModel.h"
#include "MVVM/ViewModels/SectionModel.h"
#include "MVVM/ViewModels/SectionOutlinerModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/ViewModels/TrackModelLayoutBuilder.h"
#include "MVVM/ViewModels/ViewDensity.h"
#include "SSequencer.h"

#define LOCTEXT_NAMESPACE "DecorationOutlinerModel"

namespace UE::Sequencer
{
UE_SEQUENCER_DEFINE_CASTABLE(FDecorationOutlinerModel);
UE_SEQUENCER_DEFINE_CASTABLE(FDecorationCategoryModel);

FDecorationOutlinerModel::FDecorationOutlinerModel(UMovieSceneTrack* InParentTrack, UMovieSceneDecorationContainerObject* InDecorationContainer)
	: WeakParentTrack(InParentTrack)
	, WeakDecorationContainer(InDecorationContainer)
{
	RegisterChildList(&DecoratorList);
}

FDecorationOutlinerModel::~FDecorationOutlinerModel()
{
}

bool FDecorationOutlinerModel::NeedsReconstruct() const
{
	UMovieSceneDecorationContainerObject* Container = WeakDecorationContainer.Get();
	if (!Container)
	{
		return false;
	}

	TArrayView<const TObjectPtr<UObject>> CurrentDecorations = Container->GetDecorations();
	if (CurrentDecorations.Num() != LastConstructedDecorations.Num())
	{
		return true;
	}

	for (int32 Index = 0; Index < CurrentDecorations.Num(); ++Index)
	{
		if (CurrentDecorations[Index] != LastConstructedDecorations[Index].Get())
		{
			return true;
		}
	}

	// Check if any channel decoration flagged its proxy as dirty
	for (const TObjectPtr<UObject>& Decoration : CurrentDecorations)
	{
		if (IMovieSceneChannelDecoration* ChannelDecoration = Cast<IMovieSceneChannelDecoration>(Decoration.Get()))
		{
			if (ChannelDecoration->ConsumeDecorationChannelProxyDirty())
			{
				return true;
			}
		}
	}
	return false;
}

void FDecorationOutlinerModel::OnConstruct()
{
	if (!WeakParentTrack.IsValid() || !WeakDecorationContainer.IsValid())
	{
		return;
	}

	// Early out if we don't have shared data yet - this means we're being called
	// during AddChild() before we're fully integrated into the hierarchy.
	// The explicit OnConstruct() call after AddChild() will do the real work.
	if (!GetSharedData())
	{
		return;
	}

	// Get ISequencer pointer from the ancestor view model.
	TSharedPtr<FSequenceModel> SequenceModel = FindAncestorOfType<FSequenceModel>();
	if (!SequenceModel)
	{
		return;
	}

	FSectionModelStorageExtension* SectionModelStorage = SequenceModel->CastDynamic<FSectionModelStorageExtension>();
	if (!SectionModelStorage)
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = SequenceModel->GetSequencer();
	if (!Sequencer)
	{
		return;
	}
	
	TrackEditor = Sequencer->GetTrackEditor(WeakParentTrack.Get());
	FViewModelChildren OutlinerChildren = GetTopLevelChannels();

	FScopedViewModelListHead RecycledModels(AsShared(), EViewModelListType::Recycled);
	OutlinerChildren.MoveChildrenTo<IRecyclableExtension>(RecycledModels.GetChildren(), IRecyclableExtension::CallOnRecycle);
	FViewModelChildren RecycledChildren = RecycledModels.GetChildren();

	// Remove old channel models from their parent section models before destroying proxies.
	// Channel models are added to section models for ancestor lookup (see later in this function),
	// and section models are reused across OnConstruct() calls. Without this cleanup, old channels
	// with stale handles (pointing to destroyed proxies) would persist alongside new channels.
	for (const TWeakViewModelPtr<FChannelModel>& WeakChannel : TrackedChannelModels)
	{
		if (TViewModelPtr<FChannelModel> OldChannel = WeakChannel.Pin())
		{
			OldChannel->RemoveFromParent();
		}
	}
	TrackedChannelModels.Empty();

	// Clear old channel proxies before rebuilding
	ChannelDecorationProxies.Reset();

	TSharedPtr<FViewModel> OutlinerTail;
	for (TObjectPtr<UObject> Decoration : WeakDecorationContainer->GetDecorations())
	{
		// For decorations that have sections, create and add models for those sections.
		if (IMovieSceneSectionProviderDecoration* SectionProvider = Cast<IMovieSceneSectionProviderDecoration>(Decoration))
		{
			// Find the decoration editor for this decoration class
			// Decorations are generic and can go on any track, so we can't use the parent track's
			// track editor to create section interfaces. Instead, decoration editors are registered
			// via modular features for each decoration type that provides sections.
			ISequencerDecorationEditor* DecorationEditor = ISequencerDecorationEditor::FindDecorationEditor(Decoration->GetClass());
			if (!DecorationEditor)
			{
				UE_LOG(LogSequencer, Warning, TEXT("No decoration editor registered for decoration class %s. Sections will not be displayed."), *Decoration->GetClass()->GetName());
				continue;
			}

			for (UMovieSceneSection* Section : SectionProvider->GetSections())
			{
				if (!Section)
				{
					continue;
				}
				const TSharedPtr<ISequencerSection> SectionInterface = DecorationEditor->MakeSectionInterface(*Section, *WeakParentTrack.Get(), WeakParentTrack.Get()->FindObjectBindingGuid());
				if (!SectionInterface)
				{
					continue;
				}
				const TSharedPtr<FSectionModel> SectionModel = SectionModelStorage->CreateModelForSection(Section, SectionInterface.ToSharedRef());

				TSharedPtr<FSectionOutlinerModel> SectionOutlinerModel;
				// Search in RecycledChildren (where we moved existing models) rather than OutlinerChildren (which is now empty)
				for (TSharedPtr<FSectionOutlinerModel> ExistingOutliner : RecycledChildren.IterateSubList<FSectionOutlinerModel>())
				{
					if (ExistingOutliner && ExistingOutliner->GetSection() == Section)
					{
						SectionOutlinerModel = ExistingOutliner;
						break;
					}
				}

				if (!SectionOutlinerModel)
				{
					SectionOutlinerModel = MakeShared<FSectionOutlinerModel>(Section, SectionModel);
				}

				OutlinerChildren.InsertChild(SectionOutlinerModel, OutlinerTail);
				OutlinerTail = SectionOutlinerModel;

				SectionOutlinerModel->OnConstruct();
				SectionOutlinerModel->GetTrackAreaChildren().AddChild(SectionModel);
				SectionModel->SetLinkedOutlinerItem(SectionOutlinerModel);

				FTrackModelLayoutBuilder LayoutBuilder(SectionOutlinerModel);
				LayoutBuilder.RefreshLayout(SectionModel);

				// Refresh decorations after layout builder completes - the layout builder
				// recycles the outliner child list, so decorations must be added after.
				SectionOutlinerModel->RefreshDecorations();
			}
		}
		// For decorations that add channels to existing sections
		else if (IMovieSceneChannelDecoration* ChannelDecoration = Cast<IMovieSceneChannelDecoration>(Decoration))
		{
			if (!TrackEditor)
			{
				continue;
			}

			// Check if the decoration container is a section (for section-level decorations)
			UMovieSceneSection* ParentSection = Cast<UMovieSceneSection>(WeakDecorationContainer.Get());
			if (!ParentSection)
			{
				continue;
			}

			// Get or create the section model for the parent section
			// We need to use the section interface from the section model (which is kept alive by the model)
			// rather than creating a temporary one that would be destroyed when this function returns
			TSharedRef<ISequencerSection> NewSectionInterface = TrackEditor->MakeSectionInterface(*ParentSection, *WeakParentTrack.Get(), WeakParentTrack.Get()->FindObjectBindingGuid());
			const TSharedPtr<FSectionModel> SectionModel = SectionModelStorage->CreateModelForSection(ParentSection, NewSectionInterface);

			// Use the section interface from the section model - this ensures it stays alive
			// (CreateModelForSection may have returned an existing model with its own interface)
			TSharedPtr<ISequencerSection> SectionInterface = SectionModel->GetSectionInterface();

			// Get channels from the decoration
			FMovieSceneChannelProxyData ChannelProxyData;
			ChannelDecoration->PopulateChannelProxy(ChannelProxyData);

			// Build channel proxy and store it to keep channel handles valid
			TSharedPtr<FMovieSceneChannelProxy> ChannelProxyPtr = MakeShared<FMovieSceneChannelProxy>(MoveTemp(ChannelProxyData));
			ChannelDecorationProxies.Add(ChannelProxyPtr);
			FMovieSceneChannelProxy& ChannelProxy = *ChannelProxyPtr;

			// Get the display name from the decoration class
			FText DecorationDisplayName = Decoration->GetClass()->GetDisplayNameText();

			// Create a category group for this decoration's channels
			FName CategoryName(*Decoration->GetClass()->GetName());
			TSharedPtr<FDecorationCategoryModel> CategoryOutlinerModel;
			// Search in RecycledChildren (where we moved existing models) rather than OutlinerChildren (which is now empty)
			for (TSharedPtr<FDecorationCategoryModel> ExistingCategory : RecycledChildren.IterateSubList<FDecorationCategoryModel>())
			{
				if (ExistingCategory && ExistingCategory->GetCategoryName() == CategoryName)
				{
					CategoryOutlinerModel = ExistingCategory;
					break;
				}
			}

			if (!CategoryOutlinerModel)
			{
				CategoryOutlinerModel = MakeShared<FDecorationCategoryModel>(CategoryName, DecorationDisplayName, Decoration);
			}

			OutlinerChildren.InsertChild(CategoryOutlinerModel, OutlinerTail);
			OutlinerTail = CategoryOutlinerModel;

			// Collect all channels with their metadata for sorting
			struct FChannelSortData
			{
				FMovieSceneChannelHandle Handle;
				const FMovieSceneChannelMetaData* MetaData;
			};
			TArray<FChannelSortData> SortedChannels;

			for (const FMovieSceneChannelEntry& Entry : ChannelProxy.GetAllEntries())
			{
				TArrayView<const FMovieSceneChannelMetaData> AllMetaData = Entry.GetMetaData();

				for (int32 ChannelIndex = 0; ChannelIndex < AllMetaData.Num(); ++ChannelIndex)
				{
					FChannelSortData SortData;
					SortData.Handle = ChannelProxy.MakeHandle(Entry.GetChannelTypeName(), ChannelIndex);
					SortData.MetaData = &AllMetaData[ChannelIndex];
					SortedChannels.Add(SortData);
				}
			}

			// Sort by SortOrder
			SortedChannels.Sort([](const FChannelSortData& A, const FChannelSortData& B)
			{
				return A.MetaData->SortOrder < B.MetaData->SortOrder;
			});

			// Add channels from the decoration to the category in sorted order
			FViewModelChildren CategoryChildren = CategoryOutlinerModel->GetChildList(EViewModelListType::Outliner);
			TSharedPtr<FViewModel> ChannelTail;
			for (const FChannelSortData& ChannelData : SortedChannels)
			{
				const FMovieSceneChannelMetaData& MetaData = *ChannelData.MetaData;
				FMovieSceneChannelHandle ChannelHandle = ChannelData.Handle;

				// Create channel group outliner model
				FName ChannelName = MetaData.Name;
				TSharedPtr<FChannelGroupOutlinerModel> ChannelGroupModel;
				for (TSharedPtr<FChannelGroupOutlinerModel> ExistingGroup : CategoryChildren.IterateSubList<FChannelGroupOutlinerModel>())
				{
					if (ExistingGroup && ExistingGroup->GetChannelName() == ChannelName)
					{
						ChannelGroupModel = ExistingGroup;
						break;
					}
				}

				if (!ChannelGroupModel)
				{
					ChannelGroupModel = MakeShared<FChannelGroupOutlinerModel>(ChannelName, MetaData.DisplayText, MetaData.GetTooltipTextDelegate);
				}
				else
				{
					// Clear old channels when reusing an existing group to avoid stale handles
					// from a previous proxy that has been destroyed
					ChannelGroupModel->OnRecycle();
				}

				CategoryChildren.InsertChild(ChannelGroupModel, ChannelTail);
				ChannelTail = ChannelGroupModel;

				// Create channel model
				TSharedPtr<FChannelModel> ChannelModel = MakeShared<FChannelModel>(ChannelName, SectionInterface, ChannelHandle);
				ChannelGroupModel->AddChannel(ChannelModel);
				ChannelModel->SetLinkedOutlinerItem(ChannelGroupModel.ToSharedRef());
				ChannelModel->Initialize(SectionInterface, ChannelHandle);

				// Add channel model as child of section model so FindAncestorOfType<FSectionModel>() works
				// This is required for ArrangeVirtualTrackLaneView() to get the section range for key drawing
				SectionModel->GetChildList(FTrackModel::GetTopLevelChannelType()).AddChild(ChannelModel);

				// Track this channel so we can remove it from section model during cleanup
				TrackedChannelModels.Add(ChannelModel);
			}
		}
	}

	// Store the decoration state so NeedsReconstruct() can detect changes
	LastConstructedDecorations.Reset();
	for (const TObjectPtr<UObject>& Decoration : WeakDecorationContainer->GetDecorations())
	{
		LastConstructedDecorations.Add(Decoration);
	}
}

/*------------------------------------------------------------------------------------
	FOutlinerItemModel
 -----------------------------------------------------------------------------------*/
void FDecorationOutlinerModel::BuildContextMenu(FMenuBuilder& MenuBuilder)
{
	const TSharedPtr<FSequencerEditorViewModel> EditorViewModel = GetEditor();
	if (!EditorViewModel.IsValid())
	{
		return;
	}
	
	const TSharedPtr<FSequencer> Sequencer = EditorViewModel->GetSequencerImpl();
	if (!Sequencer.IsValid())
	{
		return;
	}
	
	if (WeakDecorationContainer.IsValid())
	{
		for (TObjectPtr<UObject> Decoration : WeakDecorationContainer->GetDecorations())
		{
			if (Decoration && Decoration->Implements<UMovieSceneSectionProviderDecoration>())
			{
				const TArray<TWeakObjectPtr<>> TrackAreaModels = SequencerHelpers::GetSectionObjectsFromTrackAreaModels(GetTrackAreaModelList());
				SequencerHelpers::BuildEditSectionMenu(Sequencer, TrackAreaModels, MenuBuilder, true);
			}
		}
	}
	FOutlinerItemModel::BuildContextMenu(MenuBuilder);
}

void FDecorationOutlinerModel::BuildSidebarMenu(FMenuBuilder& MenuBuilder)
{
	BuildContextMenu(MenuBuilder);
}

/*------------------------------------------------------------------------------------
	IOutlinerExtension
 -----------------------------------------------------------------------------------*/
FOutlinerSizing FDecorationOutlinerModel::GetOutlinerSizing() const
{
	const FViewDensityInfo Density = GetEditor()->GetViewDensity();
	float Height = Density.UniformHeight.Get(SequencerLayoutConstants::SectionAreaDefaultHeight);
	for (const TSharedPtr<FSectionModel> Section : DecoratorList.Iterate<FSectionModel>())
	{
		Height = Section->GetSectionInterface()->GetSectionHeight(Density);
		break;
	}
	return FOutlinerSizing(Height);
}

TSharedPtr<SWidget> FDecorationOutlinerModel::CreateOutlinerViewForColumn(const FCreateOutlinerViewParams& InParams,
																						const FName& InColumnName)
{
	if (TrackEditor)
	{
		const FBuildColumnWidgetParams Params(SharedThis(this), InParams);
		return TrackEditor->BuildOutlinerColumnWidget(Params, InColumnName);
	}
	return nullptr;
}

FText FDecorationOutlinerModel::GetLabel() const
{
	return LOCTEXT("ModifiersLabel", "Modifiers");
}

FViewModelChildren FDecorationOutlinerModel::GetTopLevelChannels()
{
	return GetChildrenForList(&DecoratorList);
}

/*------------------------------------------------------------------------------------
	ITrackAreaExtension
------------------------------------------------------------------------------------*/

FTrackAreaParameters FDecorationOutlinerModel::GetTrackAreaParameters() const
{
	FTrackAreaParameters Parameters;
	Parameters.LaneType = ETrackAreaLaneType::Inline;
	return Parameters;
}

FViewModelVariantIterator FDecorationOutlinerModel::GetTrackAreaModelList() const
{
	return &DecoratorList;
}

FViewModelVariantIterator FDecorationOutlinerModel::GetTopLevelChildTrackAreaModels() const
{
	return &DecoratorList;
}

/*------------------------------------------------------------------------------------
	IDeletableExtension
------------------------------------------------------------------------------------*/

bool FDecorationOutlinerModel::CanDelete(FText* OutErrorMessage) const
{
	// This outliner only exists if there are decorations to display, so assume that this outliner can always be deleted if it exists.
	return true;
}

void FDecorationOutlinerModel::Delete()
{
	UMovieSceneDecorationContainerObject* DecorationContainer = WeakDecorationContainer.Get();
	UMovieSceneTrack* ParentTrack = WeakParentTrack.Get();

	if (!DecorationContainer || !ParentTrack)
	{
		return;
	}

	ParentTrack->Modify();
	DecorationContainer->Modify();

	TArray<UClass*> DecorationsToRemove;

	for (const UObject* Decoration : DecorationContainer->GetDecorations())
	{
		if (Decoration)
		{
			DecorationsToRemove.Add(Decoration->GetClass());
		}
	}

	for (UClass* DecorationClass : DecorationsToRemove)
	{
		DecorationContainer->RemoveDecoration(DecorationClass);
	}
}

/*-----------------------------------------------------------------------------
	ILockableExtension
-----------------------------------------------------------------------------*/

ELockableLockState FDecorationOutlinerModel::GetLockState() const
{
	int32 NumSections = 0;
	int32 NumLockedSections = 0;
	
	for (const TViewModelPtr<FSectionModel>& Section : DecoratorList.Iterate<FSectionModel>())
	{
		++NumSections;

		const UMovieSceneSection* SectionObject = Section->GetSection();
		if (SectionObject && SectionObject->IsLocked())
		{
			++NumLockedSections;
		}
	}

	if (NumSections == 0 || NumLockedSections == 0)
	{
		return ELockableLockState::None;
	}

	return NumLockedSections == NumSections ? ELockableLockState::Locked : ELockableLockState::PartiallyLocked;
}

void FDecorationOutlinerModel::SetIsLocked(bool bIsLocked)
{
	for (const TViewModelPtr<FSectionModel>& Section : DecoratorList.Iterate<FSectionModel>())
	{
		UMovieSceneSection* SectionObject = Section->GetSection();
		if (SectionObject && SectionObject->IsLocked() != bIsLocked)
		{
			SectionObject->Modify();
			SectionObject->SetIsLocked(bIsLocked);
		}
	}
}


TArray<UObject*> FDecorationOutlinerModel::GetDecorations() const
{
	TArray<UObject*> Result;

	if (UMovieSceneDecorationContainerObject* Container = WeakDecorationContainer.Get())
	{
		for (const TObjectPtr<UObject>& Decoration : Container->GetDecorations())
		{
			if (Decoration)
			{
				Result.Add(Decoration.Get());
			}
		}
	}

	return Result;
}

void FDecorationOutlinerModel::DeleteDecoration(UClass* DecorationClass)
{
	UMovieSceneDecorationContainerObject* DecorationContainer = WeakDecorationContainer.Get();
	UMovieSceneTrack* ParentTrack = WeakParentTrack.Get();

	if (!DecorationContainer || !ParentTrack || !DecorationClass)
	{
		return;
	}

	ParentTrack->Modify();
	DecorationContainer->Modify();

	DecorationContainer->RemoveDecoration(DecorationClass);
}

/*------------------------------------------------------------------------------------
	FDecorationCategoryModel
 -----------------------------------------------------------------------------------*/

FDecorationCategoryModel::FDecorationCategoryModel(FName InCategoryName, const FText& InDisplayText, UObject* InDecoration)
	: FCategoryGroupModel(InCategoryName, InDisplayText, FGetMovieSceneTooltipText())
	, WeakDecoration(InDecoration)
{
}

bool FDecorationCategoryModel::CanDelete(FText* OutErrorMessage) const
{
	// Can delete if we have a valid decoration and parent decoration model
	if (!WeakDecoration.IsValid())
	{
		return false;
	}

	TSharedPtr<FDecorationOutlinerModel> DecorationModel = FindAncestorOfType<FDecorationOutlinerModel>();
	return DecorationModel.IsValid();
}

void FDecorationCategoryModel::Delete()
{
	if (!WeakDecoration.IsValid())
	{
		return;
	}

	TSharedPtr<FDecorationOutlinerModel> DecorationModel = FindAncestorOfType<FDecorationOutlinerModel>();
	if (DecorationModel)
	{
		DecorationModel->DeleteDecoration(WeakDecoration->GetClass());
	}
}

}

#undef LOCTEXT_NAMESPACE