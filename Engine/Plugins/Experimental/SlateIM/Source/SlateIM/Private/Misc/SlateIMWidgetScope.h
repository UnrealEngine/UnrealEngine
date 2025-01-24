// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SlateIMManager.h"
	
namespace SlateIM
{
	template<typename WidgetType>
	struct FWidgetScope
	{
		FWidgetScope(const FMargin DefaultPadding = Defaults::Padding,
			const EHorizontalAlignment DefaultHAlign = Defaults::HAlign,
			const EVerticalAlignment DefaultVAlign = Defaults::VAlign,
			const bool bDefaultAutoSize = Defaults::bAutoSize,
			const float DefaultMinWidth = Defaults::MinWidth,
			const float DefaultMinHeight = Defaults::MinHeight,
			const float DefaultMaxWidth = Defaults::MaxWidth,
			const float DefaultMaxHeight = Defaults::MaxHeight)
			: Widget(FSlateIMManager::Get().BeginIMWidget<WidgetType>())
			, AlignmentData(FSlateIMManager::Get().GetCurrentAlignmentData(DefaultPadding, DefaultHAlign, DefaultVAlign, bDefaultAutoSize, DefaultMinWidth, DefaultMinHeight, DefaultMaxWidth, DefaultMaxHeight))
			, DataHash()
			, bIsSlotDirty(false)
		{
			HashStringView(FSlateIMManager::Get().GetCurrentRoot().CurrentToolTip);
		}

		FWidgetScope(const bool bAutoSize)
			: FWidgetScope(Defaults::Padding, Defaults::HAlign, Defaults::VAlign, bAutoSize)
		{
		}

		FWidgetScope(const TSharedPtr<SWidget> ExpectedWidget,
			const FMargin DefaultPadding = Defaults::Padding,
			const EHorizontalAlignment DefaultHAlign = Defaults::HAlign,
			const EVerticalAlignment DefaultVAlign = Defaults::VAlign,
			const bool bDefaultAutoSize = Defaults::bAutoSize,
			const float DefaultMinWidth = Defaults::MinWidth,
			const float DefaultMinHeight = Defaults::MinHeight,
			const float DefaultMaxWidth = Defaults::MaxWidth,
			const float DefaultMaxHeight = Defaults::MaxHeight)
			: Widget(FSlateIMManager::Get().BeginCustomWidget(ExpectedWidget))
			, AlignmentData(FSlateIMManager::Get().GetCurrentAlignmentData(DefaultPadding, DefaultHAlign, DefaultVAlign, bDefaultAutoSize, DefaultMinWidth, DefaultMinHeight, DefaultMaxWidth, DefaultMaxHeight))
			, DataHash()
			, bIsSlotDirty(false)
		{
			HashStringView(FSlateIMManager::Get().GetCurrentRoot().CurrentToolTip);
		}

		~FWidgetScope()
		{
			FRootNode& CurrentRoot = FSlateIMManager::Get().GetMutableCurrentRoot();

			FWidgetHash CurrentHash = CurrentRoot.GetWidgetHash();

			bIsSlotDirty |= (CurrentHash.AlignmentHash != AlignmentData.Hash);

			if (bIsSlotDirty)
			{
				FSlateIMManager::Get().UpdateCurrentChild(Widget ? FSlateIMChild(Widget.ToSharedRef()) : FSlateIMChild(), AlignmentData);
			}

			if constexpr (std::is_base_of_v<SWidget, WidgetType>)
			{
				if (Widget)
				{
					Widget->SetEnabled(CurrentRoot.bCurrentEnabledState);

					DataHash = HashBuilder.Finalize();

					if (CurrentHash.DataHash != DataHash)
					{
						Widget->SetToolTipText(FText::FromStringView(CurrentRoot.CurrentToolTip));
						CurrentRoot.SetDataHash(DataHash);
					}

					CurrentRoot.SetNextToolTip(FStringView());
				}
				
				constexpr bool bResetAlignmentData = true;
				FSlateIMManager::Get().EndWidget(bResetAlignmentData);
			}
			else
			{
				DataHash = HashBuilder.Finalize();

				if (CurrentHash.DataHash != DataHash)
				{
					CurrentRoot.SetDataHash(DataHash);
				}

				// This "widget" is virtual, let the next widget use the current alignment data
				constexpr bool bResetAlignmentData = false;
				FSlateIMManager::Get().EndWidget(bResetAlignmentData);
			}
		}

		TSharedPtr<WidgetType> GetWidget() { return Widget; }

		void UpdateWidget(TSharedPtr<WidgetType> NewWidget)
		{
			Widget = NewWidget;
			bIsSlotDirty = true;
		}

		template<typename T>
		void HashData(const T& Data)
		{
			HashBuilder.Update(reinterpret_cast<const char*>(&Data), sizeof(T));
		}

		void HashStringView(const FStringView& String)
		{
			HashBuilder.Update(reinterpret_cast<const char*>(String.GetData()), String.Len() * sizeof(TCHAR));
		}

		bool IsDataHashDirty() const
		{
			DataHash = HashBuilder.Finalize();
			return FSlateIMManager::Get().GetCurrentRoot().GetWidgetHash().DataHash != DataHash;
		}

	private:
		TSharedPtr<WidgetType> Widget;
		FSlateIMSlotData AlignmentData;
		FXxHash64Builder HashBuilder;
		mutable FXxHash64 DataHash;
		bool bIsSlotDirty = false;
	};
}
