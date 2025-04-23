// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/DragDropOps/Handlers/NavigationToolItemDropHandler.h"

class IAvaSequencer;
enum class EItemDropZone;
template<typename OptionalType> struct TOptional;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolAvaSequenceDropHandler : public FNavigationToolItemDropHandler
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolAvaSequenceDropHandler, FNavigationToolItemDropHandler);

	FNavigationToolAvaSequenceDropHandler(const TWeakPtr<IAvaSequencer>& InWeakAvaSequencer);

protected:
	//~ Begin FNavigationToolItemDropHandler
	virtual bool IsDraggedItemSupported(const FNavigationToolItemPtr& InDraggedItem) const override;
	virtual TOptional<EItemDropZone> CanDrop(const EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem) const override;
	virtual bool Drop(const EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem) override;
	//~ End FNavigationToolItemDropHandler

	void MoveItems(const EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem);

	void DuplicateItems(const TArray<FNavigationToolItemPtr>& InItems
		, const FNavigationToolItemPtr& InRelativeItem
		, const TOptional<EItemDropZone>& InRelativeDropZone);

	TWeakPtr<IAvaSequencer> WeakAvaSequencer;
};

} // UE::Sequencer::NavigationTool
