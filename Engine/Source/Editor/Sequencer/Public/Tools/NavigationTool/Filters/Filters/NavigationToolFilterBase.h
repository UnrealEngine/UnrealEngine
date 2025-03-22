// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/FilterBase.h"
#include "Filters/SequencerFilterBase.h"
#include "GameFramework/Actor.h"
#include "Misc/IFilter.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Filters/INavigationToolFilterBar.h"
#include "Tools/NavigationTool/Items/NavigationToolTrack.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "NavigationToolFilterBase.generated.h"

UENUM()
enum class ENavigationToolFilterMode : uint8
{
	None = 0,

	/** Navigation Tool Item type matches the Filter Type */
	MatchesType = 1 << 0,

	/** Navigation Tool Item contains an item (as a descendant/child) of that type*/
	ContainerOfType = 1 << 1,
};
ENUM_CLASS_FLAGS(ENavigationToolFilterMode);

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolFilter : public FSequencerFilterBase<FNavigationToolItemPtr>
{
public:
	SEQUENCER_API FNavigationToolFilter(INavigationToolFilterBar& InOutFilterInterface, TSharedPtr<FFilterCategory>&& InCategory = nullptr);

	//~ Begin IFilter
	SEQUENCER_API virtual bool PassesFilter(const FNavigationToolItemPtr InItem) const override { return true; };
	//~ End IFilter

	//~ Begin FSequencerFilterBase
	SEQUENCER_API virtual INavigationToolFilterBar& GetFilterInterface() const override;
	//~ End FSequencerFilterBase
};

//////////////////////////////////////////////////////////////////////////
//

/** Base filter for filtering items based on their item class */
template<typename InItemType>
class FNavigationToolFilter_ItemType : public FNavigationToolFilter
{
public:
	FNavigationToolFilter_ItemType(INavigationToolFilterBar& InOutFilterInterface, TSharedPtr<FFilterCategory> InCategory)
		: FNavigationToolFilter(InOutFilterInterface, MoveTemp(InCategory))
	{}

	//~ Begin IFilter
	virtual bool PassesFilter(const FNavigationToolItemPtr InItem) const override
	{
		return InItem->CastTo<InItemType>() != nullptr;
	}
	//~ End IFilter
};

}
