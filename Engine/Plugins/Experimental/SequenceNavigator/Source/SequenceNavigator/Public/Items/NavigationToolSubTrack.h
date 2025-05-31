// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extensions/IMarkerVisibilityExtension.h"
#include "Extensions/ISequenceInactivableExtension.h"
#include "NavigationToolTrack.h"

#define UE_API SEQUENCENAVIGATOR_API

class UMovieSceneSequence;
class UMovieSceneSection;
class UMovieSceneSubTrack;

namespace UE::SequenceNavigator
{

class FNavigationToolSubTrack
	: public FNavigationToolTrack
	, public ISequenceInactivableExtension
	, public IMarkerVisibilityExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolSubTrack
		, FNavigationToolTrack
		, ISequenceInactivableExtension
		, IMarkerVisibilityExtension);

	UE_API FNavigationToolSubTrack(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UMovieSceneSubTrack* const InSubTrack
		, const TWeakObjectPtr<UMovieSceneSequence>& InSequence
		, const TWeakObjectPtr<UMovieSceneSection>& InSection
        , const int32 InSubSectionIndex);

	//~ Begin INavigationToolItem
	UE_API virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	UE_API virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	UE_API virtual FReply AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	//~ End INavigationToolItem

	UE_API UMovieSceneSubTrack* GetSubTrack() const;

	//~ Begin ISequenceDeactivatableExtension
	UE_API virtual EItemSequenceInactiveState GetInactiveState() const override;
	UE_API virtual void SetIsInactive(const bool bInIsInactive) override;
	//~ End ISequenceDeactivatableExtension

	//~ Begin IMarkerVisibilityExtension
	UE_API virtual EItemMarkerVisibility GetMarkerVisibility() const override;
	UE_API virtual void SetMarkerVisibility(const bool bInVisible) override;
	//~ End IMarkerVisibilityExtension
};

} // namespace UE::SequenceNavigator

#undef UE_API
