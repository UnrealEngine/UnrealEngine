// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;
using System.Text.Json;
using System.Text.Json.Serialization;

#nullable enable

namespace UnrealToolbox
{
	internal enum MsiLifecycleOperation
	{
		Install,
		Update,
		Uninstall,
		Repair,
	}

	[JsonConverter(typeof(MsiLifecycleIntentConverter))]
	internal sealed record MsiLifecycleIntent(
		MsiLifecycleOperation Operation,
		string ManagedStagingRoot,
		ToolDeploymentId DeploymentId,
		string MarketplaceVersion,
		string ExpectedProductCode,
		string? PreviousProductCode,
		string? DeclaredUpgradeCode,
		MsiInstallContext? IntendedInstallContext,
		string? IntendedUserSid,
		bool HasOperation = true,
		bool HasDeploymentId = true,
		string? InstallHandoff = null,
		string? ExpectedPackageCode = null,
		Guid? ToolboxOperationId = null,
		bool ToolboxRetryAllowed = false,
		string? ExpectedPackageSha256 = null);

	internal sealed class MsiLifecycleIntentConverter : JsonConverter<MsiLifecycleIntent>
	{
		public override MsiLifecycleIntent Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			using JsonDocument document = JsonDocument.ParseValue(ref reader);
			JsonElement value = document.RootElement;
			if (value.ValueKind != JsonValueKind.Object)
			{
				throw new JsonException("MSI lifecycle intent must be an object.");
			}

			bool hasOperation = TryGetProperty(value, "operation", out JsonElement operationValue) && operationValue.ValueKind != JsonValueKind.Null;
			bool hasDeploymentId = TryGetProperty(value, "deploymentId", out JsonElement deploymentIdValue) && deploymentIdValue.ValueKind != JsonValueKind.Null;
			return new MsiLifecycleIntent(
				hasOperation ? operationValue.Deserialize<MsiLifecycleOperation>(options) : default,
				GetProperty<string>(value, "managedStagingRoot", options) ?? String.Empty,
				hasDeploymentId ? deploymentIdValue.Deserialize<ToolDeploymentId>(options) : default,
				GetProperty<string>(value, "marketplaceVersion", options) ?? String.Empty,
				GetProperty<string>(value, "expectedProductCode", options) ?? String.Empty,
				GetProperty<string>(value, "previousProductCode", options),
				GetProperty<string>(value, "declaredUpgradeCode", options),
				GetProperty<MsiInstallContext?>(value, "intendedInstallContext", options),
				GetProperty<string>(value, "intendedUserSid", options),
				hasOperation,
				hasDeploymentId,
				GetProperty<string>(value, "installHandoff", options),
				GetProperty<string>(value, "expectedPackageCode", options),
				GetProperty<Guid?>(value, "toolboxOperationId", options),
				GetProperty<bool>(value, "toolboxRetryAllowed", options),
				GetProperty<string>(value, "expectedPackageSha256", options));
		}

		public override void Write(Utf8JsonWriter writer, MsiLifecycleIntent value, JsonSerializerOptions options)
		{
			writer.WriteStartObject();
			if (value.HasOperation)
			{
				WriteProperty(writer, "operation", value.Operation, options);
			}
			WriteProperty(writer, "managedStagingRoot", value.ManagedStagingRoot, options);
			if (value.HasDeploymentId)
			{
				WriteProperty(writer, "deploymentId", value.DeploymentId, options);
			}
			WriteProperty(writer, "marketplaceVersion", value.MarketplaceVersion, options);
			WriteProperty(writer, "expectedProductCode", value.ExpectedProductCode, options);
			if (value.PreviousProductCode != null)
			{
				WriteProperty(writer, "previousProductCode", value.PreviousProductCode, options);
			}
			if (value.DeclaredUpgradeCode != null)
			{
				WriteProperty(writer, "declaredUpgradeCode", value.DeclaredUpgradeCode, options);
			}
			if (value.IntendedInstallContext.HasValue)
			{
				WriteProperty(writer, "intendedInstallContext", value.IntendedInstallContext.Value, options);
			}
			if (value.IntendedUserSid != null)
			{
				WriteProperty(writer, "intendedUserSid", value.IntendedUserSid, options);
			}
			if (value.InstallHandoff != null)
			{
				WriteProperty(writer, "installHandoff", value.InstallHandoff, options);
			}
			if (value.ExpectedPackageCode != null)
			{
				WriteProperty(writer, "expectedPackageCode", value.ExpectedPackageCode, options);
			}
			if (value.ToolboxOperationId.HasValue)
			{
				WriteProperty(writer, "toolboxOperationId", value.ToolboxOperationId, options);
			}
			if (value.ToolboxRetryAllowed)
			{
				WriteProperty(writer, "toolboxRetryAllowed", true, options);
			}
			if (value.ExpectedPackageSha256 != null)
			{
				WriteProperty(writer, "expectedPackageSha256", value.ExpectedPackageSha256, options);
			}
			writer.WriteEndObject();
		}

		static bool TryGetProperty(JsonElement value, string name, out JsonElement propertyValue)
		{
			foreach (JsonProperty property in value.EnumerateObject())
			{
				if (String.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase))
				{
					propertyValue = property.Value;
					return true;
				}
			}
			propertyValue = default;
			return false;
		}

		static T? GetProperty<T>(JsonElement value, string name, JsonSerializerOptions options)
			=> TryGetProperty(value, name, out JsonElement propertyValue) ? propertyValue.Deserialize<T>(options) : default;

		static void WriteProperty<T>(Utf8JsonWriter writer, string name, T value, JsonSerializerOptions options)
		{
			writer.WritePropertyName(name);
			JsonSerializer.Serialize(writer, value, options);
		}
	}

	partial class ToolCatalog
	{
		class JsonState
		{
			public bool AutoUpdate { get; set; }
			public List<JsonItemState> Items { get; set; } = new List<JsonItemState>();
		}

		class JsonToolOwnedState
		{
			public ToolSourceInfo? Source { get; set; }
			public JsonElement Descriptor { get; set; }
			public ExternalToolObservation? Observation { get; set; }
			public ExternalToolOperation? Operation { get; set; }
		}

		class JsonItemState
		{
			public ToolId Id { get; set; }
			public string Name { get; set; }
			public string Description { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? MsiProductId { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? CurrentMsiProductCode { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiIsManifest { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? CurrentMsiUpgradeCode { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public MsiInstallContext? CurrentMsiInstallContext { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? CurrentMsiUserSid { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? CurrentMsiPackageSha256 { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiManualInstall { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiRequiresElevation { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? CurrentMsiRequiresToolbox { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public string? ManagedToolsRoot { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public MsiLifecycleIntent? MsiLifecycleIntent { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public JsonElement? ToolOwned { get; set; }
			public JsonDeploymentState? Current { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
			public bool PostInstallPending { get; set; }
			public JsonDeploymentState? LatestMarketplace { get; set; }
			public ToolSourceKind? SourceKind { get; set; }
			public string? SourceDetail { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public bool? SourceIdentityUnverified { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
			public bool LifecycleTransitionBlocked { get; set; }
			public bool IsPinned { get; set; }
			public int PinOrder { get; set; }
			[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
			public JsonElement? AutoUpdateOverride { get; set; }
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
				ToolOwned = state.ToolOwnedIntegration is ToolOwnedIntegration integration
					? JsonSerializer.SerializeToElement(new JsonToolOwnedState
					{
						Source = integration.Source,
						Descriptor = JsonSerializer.SerializeToElement(integration.ReadDescriptor(), ToolManifestJson.SerializerOptions),
						Observation = state.ExternalObservation,
						Operation = state.ExternalOperation,
					}, s_jsonSerializerOptions)
					: state.InvalidToolOwnedState;
				MsiProductId = state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync ? null : state.MsiProductId;
				Current = (state.Current == null) ? null : new JsonDeploymentState(state.Current);
				PostInstallPending = state.Current != null && state.PostInstallPending;
				if (state.Current != null
					&& state.CurrentMsiProductCode != null
					&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync)
				{
					CurrentMsiProductCode = state.CurrentMsiProductCode;
					CurrentMsiIsManifest = state.IsManifestMsi;
					CurrentMsiUpgradeCode = state.CurrentMsiUpgradeCode;
					CurrentMsiInstallContext = state.CurrentMsiInstallContext;
					CurrentMsiUserSid = state.CurrentMsiUserSid;
					CurrentMsiPackageSha256 = state.CurrentMsiPackageSha256;
					if (state.IsManifestMsi && state.HasValidManifestMsiPolicy)
					{
						CurrentMsiManualInstall = state.CurrentMsiManualInstall;
						CurrentMsiRequiresElevation = state.CurrentMsiRequiresElevation;
						CurrentMsiRequiresToolbox = state.CurrentMsiRequiresToolbox ? true : null;
					}
				}
				LatestMarketplace = (state.LatestMarketplace == null) ? null : new JsonDeploymentState(state.LatestMarketplace);
				SourceKind = state.MarketplaceSource?.Kind;
				SourceDetail = state.MarketplaceSource?.Detail;
				SourceIdentityUnverified = state.MarketplaceSource == null ? null : state.SourceIdentityUnverified;
				LifecycleTransitionBlocked = state.LifecycleTransitionBlocked;
				if (!id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase)
					&& state.MarketplaceSource?.Kind != ToolSourceKind.UnrealGameSync)
				{
					ManagedToolsRoot = state.ManagedToolsRoot;
				}
				MsiLifecycleIntent = state.MarketplaceSource?.Kind == ToolSourceKind.UnrealGameSync
					? null
					: state.MsiLifecycleIntent;
				IsPinned = state.IsPinned;
				PinOrder = state.PinOrder;
				AutoUpdateOverride = state.AutoUpdateOverride.HasValue ? JsonSerializer.SerializeToElement(state.AutoUpdateOverride.Value) : null;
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
