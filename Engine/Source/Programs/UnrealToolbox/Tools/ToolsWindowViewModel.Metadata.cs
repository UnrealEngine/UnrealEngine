// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox
{
	partial class ToolsWindowViewModel
	{
		public ObservableCollection<ToolsWindowItemViewModel> AdditionalItems { get; } = new ObservableCollection<ToolsWindowItemViewModel>();
		public bool HasMetadata => MetadataContext != null;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(HasMetadata))]
		object? _metadataContext;

		bool IsMetadataRefreshing
		{
			get
			{
				bool refreshing = false;
				GetMetadataRefreshState(ref refreshing);
				return refreshing;
			}
		}

		string AdditionalItemsHint
		{
			get
			{
				string hint = String.Empty;
				GetAdditionalItemsHint(ref hint);
				return hint;
			}
		}

		bool MatchesMetadataSearch(ToolsWindowItemViewModel item)
		{
			bool matches = false;
			MatchAdditionalSearch(item, ref matches);
			return matches;
		}

		bool MatchesMetadataSearch(ToolExtensionItemViewModel item)
		{
			bool matches = false;
			MatchAdditionalSearch(item, ref matches);
			return matches;
		}

		bool MatchesMetadataSource(IToolCatalogItem item)
		{
			bool matches = false;
			MatchAdditionalSource(item, ref matches);
			return matches;
		}

		partial void RefreshMetadata();
		partial void DisposeMetadata();
		partial void UpdateAdditionalItems();
		partial void AddAdditionalItems(List<ToolsWindowItemViewModel> matched);
		partial void AddAdditionalSources(List<SourceFilterEntry> selectedSources);
		partial void GetMetadataRefreshState(ref bool refreshing);
		partial void GetAdditionalItemsHint(ref string hint);
		partial void GetAdditionalItemDescription(ToolsWindowItemViewModel item, ref string detail);
		partial void MatchAdditionalSearch(ToolsWindowItemViewModel item, ref bool matches);
		partial void MatchAdditionalSearch(ToolExtensionItemViewModel item, ref bool matches);
		partial void MatchAdditionalSource(IToolCatalogItem item, ref bool matches);
	}
}
