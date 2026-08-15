// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Horde.Tools;
using System.Text.Json.Serialization;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		class JsonState
		{
			public bool AutoUpdate { get; set; }
			public List<JsonItemState> Items { get; set; } = new List<JsonItemState>();
		}

		class JsonItemState
		{
			public ToolId Id { get; set; }
			public string Name { get; set; }
			public string Description { get; set; }
			public string? MsiProductId { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? CurrentMsiProductCode { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiManualInstall { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiRequiresElevation { get; set; }
			public JsonDeploymentState? Current { get; set; }
			public JsonDeploymentState? LatestMarketplace { get; set; }
			public ToolSourceKind? SourceKind { get; set; }
			public string? SourceDetail { get; set; }
			public bool IsPinned { get; set; }
			public int PinOrder { get; set; }
			public List<string>? DependencyNames { get; set; }
			public List<ToolId>? DependencyIds { get; set; }

			public JsonItemState()
			{
				Name = String.Empty;
				Description = String.Empty;
			}

			public JsonItemState(ToolId id, ItemState state)
			{
				Id = id;
				Name = state.Name;
				Description = state.Description;
				MsiProductId = state.MsiProductId;
				Current = (state.Current == null) ? null : new JsonDeploymentState(state.Current);
				if (state.Current != null && state.CurrentMsiProductCode != null)
				{
					CurrentMsiProductCode = state.CurrentMsiProductCode;
					CurrentMsiManualInstall = state.CurrentMsiManualInstall;
					CurrentMsiRequiresElevation = state.CurrentMsiRequiresElevation;
				}
				LatestMarketplace = (state.LatestMarketplace == null) ? null : new JsonDeploymentState(state.LatestMarketplace);
				SourceKind = state.MarketplaceSource?.Kind;
				SourceDetail = state.MarketplaceSource?.Detail;
				IsPinned = state.IsPinned;
				PinOrder = state.PinOrder;
				DependencyNames = state.DependencyNames?.ToList();
				DependencyIds = state.DependencyIds?.ToList();
			}
		}

		class JsonDeploymentState
		{
			public ToolDeploymentId Id { get; set; }
			public string Version { get; set; }

			public JsonDeploymentState()
			{
				Version = String.Empty;
			}

			public JsonDeploymentState(ToolDeploymentInfo current)
			{
				Id = current.Id;
				Version = current.Version;
			}

			public JsonDeploymentState(MarketplaceToolDeployment deployment)
			{
				Id = deployment.Id;
				Version = deployment.Version;
			}

			public ToolDeploymentInfo ToToolDeploymentInfo()
				=> new ToolDeploymentInfo(Id, Version);

			public MarketplaceToolDeployment ToCachedMarketplaceDeployment()
				=> new MarketplaceToolDeployment(Id, Version)
				{
					IsCached = true,
					ExtractAsync = (_, _) => throw new InvalidOperationException("Cached marketplace metadata must be refreshed before install."),
				};
		}
	}
}
