// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/DecorationModelStorageExtension.h"

#include "MVVM/ViewModels/DecorationOutlinerModel.h"
#include "MVVM/ViewModels/SectionOutlinerModel.h"
#include "MVVM/ViewModels/ViewModelHierarchy.h"
#include "SequencerCommonHelpers.h"

namespace UE::Sequencer
{

FDecorationModelStorageExtension::FDecorationModelStorageExtension()
{
}

void FDecorationModelStorageExtension::OnReinitialize()
{
	for (auto It = ContainerToModel.CreateIterator(); It; ++It)
	{
		if (It.Key().ResolveObjectPtr() == nullptr || It.Value().Pin().Get() == nullptr)
		{
			It.RemoveCurrent();
		}
	}
	ContainerToModel.Compact();
}

TSharedPtr<FDecorationOutlinerModel> FDecorationModelStorageExtension::FindOrCreateModel(
	UMovieSceneDecorationContainerObject* Container,
	UMovieSceneTrack* ParentTrack,
	bool& bOutNewlyCreated)
{
	bOutNewlyCreated = false;

	if (!Container || !ParentTrack)
	{
		return nullptr;
	}

	FObjectKey ContainerKey(Container);
	if (TSharedPtr<FDecorationOutlinerModel> Existing = ContainerToModel.FindRef(ContainerKey).Pin())
	{
		return Existing;
	}

	TSharedPtr<FDecorationOutlinerModel> NewModel = MakeShared<FDecorationOutlinerModel>(ParentTrack, Container);
	ContainerToModel.Add(ContainerKey, NewModel);
	bOutNewlyCreated = true;
	return NewModel;
}

TSharedPtr<FDecorationOutlinerModel> FDecorationModelStorageExtension::FindModel(
	const UMovieSceneDecorationContainerObject* Container) const
{
	FObjectKey ContainerKey(Container);
	return ContainerToModel.FindRef(ContainerKey).Pin();
}

TSharedPtr<FDecorationOutlinerModel> FDecorationModelStorageExtension::SyncDecorationModel(
	UMovieSceneDecorationContainerObject* Container,
	UMovieSceneTrack* ParentTrack,
	FViewModelChildren& OutlinerChildren)
{
	if (!Container || !ParentTrack)
	{
		return nullptr;
	}

	TSharedPtr<FDecorationOutlinerModel> Result;

	if (SequencerHelpers::HasOutlinerVisibleDecorations(Container))
	{
		bool bNewlyCreated = false;
		TSharedPtr<FDecorationOutlinerModel> Model = FindOrCreateModel(Container, ParentTrack, bNewlyCreated);
		if (Model)
		{
			OutlinerChildren.AddChild(Model);
			// New models get OnConstruct via the framework (SetSharedData). For existing models,
			// only reconstruct if the container's decorations actually changed, otherwise keep
			// existing children intact to avoid flickering during layout-only rebuilds (e.g. drags).
			if (!bNewlyCreated && Model->NeedsReconstruct())
			{
				Model->OnConstruct();
			}
		}
		Result = Model;
	}
	else
	{
		// Container has no visible decorations - remove any stale model
		if (TSharedPtr<FDecorationOutlinerModel> StaleModel = FindModel(Container))
		{
			StaleModel->RemoveFromParent();
		}
	}

	// Clean up stale decoration models on section outliners. When decorations are
	// removed from a section (e.g. via Delete), the event fires before the decoration
	// is actually removed from the container, so the event-driven cleanup can't detect
	// the change. This deferred check catches it during the subsequent rebuild.
	// Only does removal - creation/adoption is handled by RefreshDecorations after
	// layout builders complete (avoids AddChild flickering on every rebuild).
	for (TSharedPtr<FSectionOutlinerModel> SectionOutliner : OutlinerChildren.IterateSubList<FSectionOutlinerModel>())
	{
		if (!SectionOutliner)
		{
			continue;
		}

		UMovieSceneSection* Section = SectionOutliner->GetSection();
		if (Section && !SequencerHelpers::HasOutlinerVisibleDecorations(Section))
		{
			if (TSharedPtr<FDecorationOutlinerModel> StaleModel = FindModel(Section))
			{
				StaleModel->RemoveFromParent();
			}
		}
	}

	return Result;
}

} // namespace UE::Sequencer
