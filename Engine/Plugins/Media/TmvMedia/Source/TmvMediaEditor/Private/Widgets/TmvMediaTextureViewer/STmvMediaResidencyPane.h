// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "TmvMediaResidency.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class STmvMediaSlotMap;
template <typename OptionType> class SComboBox;

/**
 * Tile residency of the virtualized mip buffers in shared tile pools: a picker over a media's live buffers, a
 * summary line, and the slot map of the selected buffer's pool.
 */
class STmvMediaResidencyPane : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STmvMediaResidencyPane) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The media whose buffers the picker lists: unset for every media's, none for no buffer. Changing it resets the selection. */
	void SetSource(TOptional<FName> InSource);

	/** Forgets the picked buffer and mip level, e.g. for another texture. */
	void ResetSelection();

	/** Re-captures the buffers and the selected buffer's pool. */
	void Refresh();

private:
	struct FBufferOption
	{
		int64 BufferId = 0;
		int32 FrameId = INDEX_NONE;
		int32 MipLevel = 0;
		FText Label;
	};

	bool IsShown(const FTmvMediaMipBufferInfo& InBuffer) const;
	void RefreshOptions();
	void SelectBuffer();
	FText MakeSummary(const FTmvMediaMipBufferInfo& InBuffer, const FTmvMediaTilePoolInfo& InPool) const;
	const FTmvMediaMipBufferInfo* FindSelectedBuffer() const;

	TSharedRef<SWidget> OnGenerateBufferRow(TSharedPtr<FBufferOption> InOption) const;
	void OnBufferSelectionChanged(TSharedPtr<FBufferOption> InOption, ESelectInfo::Type InSelectInfo);
	FText GetSelectedBufferLabel() const;

	TArray<FTmvMediaMipBufferInfo> Buffers;
	TArray<TSharedPtr<FBufferOption>> Options;
	TSharedPtr<SComboBox<TSharedPtr<FBufferOption>>> BufferCombo;
	TSharedPtr<STmvMediaSlotMap> SlotMap;
	FText Summary;

	int64 SelectedBufferId = 0;

	/** The mip level picked, or -1 until one is. When the selected buffer goes away, the pane moves to the newest of this mip. */
	int32 SelectedMipLevel = INDEX_NONE;

	TOptional<FName> Source;
};
