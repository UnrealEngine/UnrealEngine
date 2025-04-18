// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Views/TreeDashboardViewFactory.h"

#include "Filters/GenericFilter.h"

class FUICommandList;

namespace UE::Audio::Insights
{
	enum class ESoundDashboardFilterFlags : uint32
	{
		None = 0,
		MetaSound = 1 << 0,
		SoundCue  = 1 << 1,
		ProceduralSource = 1 << 2,
		SoundWave = 1 << 3,
		SoundCueTemplate = 1 << 4,
		Pinned = 1 << 5,
		Hidden = 1 << 6
	};

	ENUM_CLASS_FLAGS(ESoundDashboardFilterFlags);

#if WITH_EDITOR
	enum class EMuteSoloMode : uint8
	{
		Mute,
		Solo
	};
#endif // WITH_EDITOR

	class FSoundDashboardFilter : public FGenericFilter<ESoundDashboardFilterFlags>
	{
	public:
		FSoundDashboardFilter(ESoundDashboardFilterFlags InFlags, 
			const FString& InName, 
			const FText& InDisplayName, 
			const FName& InIconName,
			const FText& InToolTipText, 
			FLinearColor InColor, 
			TSharedPtr<FFilterCategory> InCategory)
			: FGenericFilter<ESoundDashboardFilterFlags>(InCategory, InName, InDisplayName, FGenericFilter<ESoundDashboardFilterFlags>::FOnItemFiltered())
			, Flags(InFlags)
		{
			ToolTip  = InToolTipText;
			Color    = InColor;
			IconName = InIconName;
		}

		bool IsActive() const {	return bIsActive; }
		ESoundDashboardFilterFlags GetFlags() const { return Flags; }

	private:
		virtual void ActiveStateChanged(bool bActive) override { bIsActive = bActive; }
		virtual bool PassesFilter(ESoundDashboardFilterFlags InItem) const override { return EnumHasAnyFlags(InItem, Flags); }

		ESoundDashboardFilterFlags Flags;
		bool bIsActive = false;
	};

	class AUDIOINSIGHTS_API FSoundDashboardViewFactory : public FTraceTreeDashboardViewFactory
	{
	public:
		FSoundDashboardViewFactory();
		virtual ~FSoundDashboardViewFactory();

		virtual FName GetName() const override;
		virtual FText GetDisplayName() const override;
		virtual FSlateIcon GetIcon() const override;
		virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;
		virtual void ProcessEntries(FTraceTreeDashboardViewFactory::EProcessReason Reason) override;

	private:
		void BindCommands();

		virtual TSharedPtr<SWidget> GetFilterBarWidget() override;
		virtual TSharedPtr<SWidget> GetFilterBarButtonWidget() override;

		bool IsRootItem(const TSharedRef<IDashboardDataTreeViewEntry>& InEntry) const;
		bool EntryCanHaveChildren(const TSharedRef<IDashboardDataTreeViewEntry>& InEntry) const;

		TSharedRef<SWidget> GenerateWidgetForRootColumn(const TSharedRef<FTraceTreeDashboardViewFactory::SRowWidget>& InRowWidget, const TSharedRef<IDashboardDataTreeViewEntry>& InRowData, const FName& InColumn, const FText& InValueText);
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const TSharedRef<FTraceTreeDashboardViewFactory::SRowWidget>& InRowWidget, const TSharedRef<IDashboardDataTreeViewEntry>& InRowData, const FName& InColumn) override;
		
		virtual TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<IDashboardDataTreeViewEntry> Item, const TSharedRef<STableViewBase>& OwnerTable) override;

		virtual TSharedPtr<SWidget> OnConstructContextMenu() override;

		virtual const TMap<FName, FTraceTreeDashboardViewFactory::FHeaderRowColumnData>& GetHeaderRowColumns() const override;
		virtual const TMap<FName, FTraceTreeDashboardViewFactory::FColumnData>& GetColumns() const override;

		virtual void SortTable() override;

#if WITH_EDITOR
		TSharedRef<SWidget> MakeMuteSoloWidget();

		TSharedRef<SWidget> CreateMuteSoloButton(const TSharedRef<IDashboardDataTreeViewEntry>& InRowData,
			const FName& InColumn,
			TFunction<void(const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& /*InEntries*/)> MuteSoloToggleFunc,
			TFunctionRef<bool(const IDashboardDataTreeViewEntry& /*InEntry*/, const bool /*bInCheckChildren*/)> IsMuteSoloFunc);

		void ToggleMuteSoloEntries(const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& InEntries, const EMuteSoloMode InMuteSoloMode);

		TArray<TObjectPtr<UObject>> GetSelectedEditableAssets() const;
#endif // WITH_EDITOR

		void PinSound();

#if WITH_EDITOR
		void BrowseSoundAsset() const;
		void OpenSoundAsset() const;
#endif
		// @TODO UE-250399: Hide category pending to implement
		//void HideSound();

		TSharedPtr<FUICommandList> CommandList;
		TSharedPtr<SWidget> SoundsFilterBar;
		TSharedPtr<SWidget> SoundsFilterBarButton;

		ESoundDashboardFilterFlags SelectedFilterFlags = ESoundDashboardFilterFlags::None;
	};
} // namespace UE::Audio::Insights
