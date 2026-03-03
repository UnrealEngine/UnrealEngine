// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include <type_traits>
#include "Filters/FilterBase.h"
#include "SceneOutlinerPublicTypes.h"
#include "DataStorage/Queries/Description.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

namespace UE::Editor::Outliner
{
	using namespace UE::Editor::DataStorage::Queries;
	class FTedsOutlinerImpl;
		
	class FTedsOutlinerFilter : public FFilterBase<SceneOutliner::FilterBarType>
	{
		friend class FTedsOutlinerImpl;
		
	public:
		/**
		 * Constructor for a TEDS Outliner Filter
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterToolTip Tooltip to describe the function of the Filter
		 * @param InFilterIconName Name of an icon in the App Style Set to display in the Add Filter Menu
		 * @param InCategory Group to place the filter in the Add Filter Menu
		 * @param InFilterQuery QueryHandle of a registered query to filter for (must be the same syntax as the Outliner Query)
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		TEDSOUTLINER_API FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, const FText& InFilterToolTip, const FName& InFilterIconName, 
			const TSharedPtr<FFilterCategory>& InCategory, const QueryHandle& InFilterQuery, const bool bInteractiveFilter = true);

		/**
		 * Constructor for a TEDS Outliner Filter
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterQuery QueryHandle of a registered query to filter for (must be the same syntax as the Outliner Query)
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		TEDSOUTLINER_API FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, const QueryHandle& InFilterQuery,
			const bool bInteractiveFilter = true);

		/**
		 * Constructor for a TEDS Outliner Filter
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterToolTip Tooltip to describe the function of the Filter
		 * @param InFilterIconName Name of an icon in the App Style Set to display in the Add Filter Menu
		 * @param InCategory Group to place the filter in the Add Filter Menu
		 * @param InFilterQuery QueryFunction to filter for, Batching should be used for improved performance if possible
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		TEDSOUTLINER_API FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, const FText& InFilterToolTip, const FName& InFilterIconName,
			const TSharedPtr<FFilterCategory>& InCategory, const TQueryFunction<bool>& InFilterQuery, const bool bInteractiveFilter = true);

		/**
		 * Constructor for a TEDS Outliner Filter
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterQuery QueryFunction to filter for, Batching should be used for improved performance if possible
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		TEDSOUTLINER_API FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, const TQueryFunction<bool>& InFilterQuery,
			const bool bInteractiveFilter = true);
		
		/**
		 * Constructor for a TEDS Outliner Filter
		 * Require that the template type cannot be one of the pre-defined FilterQuery types so it will pass to the defined
		 * constructor instead of this one.
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterToolTip Tooltip to describe the function of the Filter
		 * @param InFilterIconName Name of an icon in the App Style Set to display in the Add Filter Menu
		 * @param InCategory Group to place the filter in the Add Filter Menu
		 * @param InFilterQuery Function callback that checks the value of a column(s) and returns a bool of whether that row passes the filter
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		template< typename FilterFunction UE_REQUIRES(
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, QueryHandle> &&
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, Queries::TQueryFunction<bool>>) >
		FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, const FText& InFilterToolTip, const FName& InFilterIconName,
			const TSharedPtr<FFilterCategory>& InCategory, FilterFunction&& InFilterQuery, const bool bInteractiveFilter = true)
			: FTedsOutlinerFilter(
				InFilterName, 
				InFilterDisplayName, 
				InFilterToolTip, 
				InFilterIconName, 
				InCategory,
				Queries::BuildQueryFunction<bool>(Forward<FilterFunction>(InFilterQuery)),
				bInteractiveFilter)
		{}

		/**
		 * Constructor for a TEDS Outliner Filter
		 * Require that the template type cannot be one of the pre-defined FilterQuery types so it will pass to the defined
		 * constructor instead of this one.
		 * @param InFilterName FName Identifier of the Filter
		 * @param InFilterDisplayName Display Name to show on the Add Filter Menu and toggle button
		 * @param InFilterQuery Function callback that checks the value of a column(s) and returns a bool of whether that row passes the filter
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		template< typename FilterFunction UE_REQUIRES(
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, QueryHandle> &&
			!std::is_same_v<std::remove_cvref_t<FilterFunction>, Queries::TQueryFunction<bool>>) >
		FTedsOutlinerFilter(const FName& InFilterName, const FText& InFilterDisplayName, FilterFunction&& InFilterQuery,
			const bool bInteractiveFilter = true)
			: FTedsOutlinerFilter(
				InFilterName, 
				InFilterDisplayName, 
				FText::FromString(InFilterName.ToString()), 
				FName(), 
				nullptr,
				Queries::BuildQueryFunction<bool>(Forward<FilterFunction>(InFilterQuery)),
				bInteractiveFilter)
		{}

		/**
		 * Constructor for a TEDS Outliner Class Filter
		 * @param InClass UClass to filter for on the TypeInfo Column
		 * @param InCategory Group to place the filter in the Add Filter Menu
		 * @param bInteractiveFilter Whether this filter is visible in the Add Filter Menu and toggleable or is hidden and enabled by default
		 */
		TEDSOUTLINER_API FTedsOutlinerFilter(const UClass* InClass, const TSharedPtr<FFilterCategory>& InCategory = nullptr, const bool bInteractiveFilter = true);

		virtual ~FTedsOutlinerFilter() override = default;

		void SetCategory(const TSharedPtr<FFilterCategory>& InCategory);
		
		bool IsClassFilter() const { return bIsClassFilter; }

		bool IsInteractiveFilter() const { return bInteractiveFilter; }
		
		/** Returns the system name for this filter */
		virtual TEDSOUTLINER_API FString GetName() const override;

		/** Returns the human-readable name for this filter */
		virtual TEDSOUTLINER_API FText GetDisplayName() const override;

		/** Returns the tooltip for this filter, shown in the filters menu */
		virtual TEDSOUTLINER_API FText GetToolTipText() const override;

		/** Returns the color this filter button will be when displayed as a button */
		virtual TEDSOUTLINER_API FLinearColor GetColor() const override;

		/** Returns the name of the icon to use in menu entries */
		virtual TEDSOUTLINER_API FName GetIconName() const override;

		/** If true, the filter will be active in the FilterBar when it is inactive in the UI (i.e the filter pill is grayed out) */
		virtual TEDSOUTLINER_API bool IsInverseFilter() const override;

		/** Notification that the filter became active or inactive */
		virtual TEDSOUTLINER_API void ActiveStateChanged(bool bActive) override;

		/** Called when the right-click context menu is being built for this filter */
		virtual TEDSOUTLINER_API void ModifyContextMenu(FMenuBuilder& MenuBuilder) override;
		
		/** Can be overriden for custom FilterBar subclasses to save settings, currently not implemented in any generic Filter Bar */
		virtual TEDSOUTLINER_API void SaveSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) const override;

		/** Can be overridden for custom FilterBar subclasses to load settings, currently not implemented in any generic Filter Bar */
		virtual TEDSOUTLINER_API void LoadSettings(const FString& IniFilename, const FString& IniSection, const FString& SettingsString) override;
		
		/** Returns whether the specified Item passes the Filter's restrictions */
		virtual TEDSOUTLINER_API bool PassesFilter(SceneOutliner::FilterBarType InItem ) const override;

	protected:
		/** Sets a SceneOutlinerImpl to be used by this Filter */
		void SetSceneOutlinerImpl(const TSharedPtr<FTedsOutlinerImpl>& InTedsOutlinerImpl);
	
		FName FilterName;
		FText FilterDisplayName;
		FText FilterToolTip;
		FName FilterIconName;

		const bool bIsClassFilter;
		const bool bInteractiveFilter;

		TWeakPtr<FTedsOutlinerImpl> TedsOutlinerImpl;
		TVariant<QueryHandle, TQueryFunction<bool>> FilterQuery;
	};
} // namespace UE::Editor::Outliner

#endif
