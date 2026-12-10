// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		ToolConfig LoadToolConfig(DirectoryReference toolDir, string? marketplaceVersion = null)
		{
			FileReference configFile = FileReference.Combine(toolDir, "Toolbox.json");
			if (!FileReference.Exists(configFile))
			{
				return new ToolConfig();
			}

			try
			{
				byte[] data = FileReference.ReadAllBytes(configFile);
				ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(data, ToolManifestJson.RuntimeDeserializerOptions)
					?? throw new InvalidDataException("Toolbox.json must contain a JSON object.");
				ToolManifestValidationResult validationResult = ToolManifestValidator.Validate(config, toolDir, marketplaceVersion);
				ToolManifestValidationIssue? firstError = validationResult.Issues.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
				if (firstError != null)
				{
					throw new InvalidDataException($"Toolbox.json is invalid: {firstError.Path}: {firstError.Message}");
				}
				MsiInstallerManifest.LoadForRuntimeIfPresent(configFile, toolDir);
				return config;
			}
			catch (JsonException ex)
			{
				_logger.LogError(ex, "Error reading {File}: {Message}", configFile, ex.Message);
				throw new InvalidDataException("Toolbox.json is malformed.", ex);
			}
			catch (InvalidDataException ex)
			{
				_logger.LogError(ex, "Error reading {File}: {Message}", configFile, ex.Message);
				throw;
			}
		}

		Dictionary<ToolId, Item> LoadState()
		{
			Dictionary<ToolId, Item> items = new Dictionary<ToolId, Item>();

			byte[]? data;
			try
			{
				data = FileTransaction.ReadAllBytes(_configFile);
			}
			catch (Exception ex)
			{
				throw new InvalidDataException($"Unable to load tool catalog state file {_configFile}.", ex);
			}
			if (data == null)
			{
				if (FileReference.Exists(_configFile))
				{
					throw new InvalidDataException($"Unable to read tool catalog state file {_configFile}.");
				}
				return items;
			}

			if (IsZeroFilledState(data))
			{
				throw new ZeroFilledCatalogException(_configFile);
			}

			JsonState? state;
			try
			{
				state = JsonSerializer.Deserialize<JsonState>(data, s_jsonSerializerOptions);
			}
			catch (Exception ex)
			{
				throw new InvalidDataException($"Unable to load tool catalog state file {_configFile}.", ex);
			}
			if (state == null || state.Items == null)
			{
				throw new InvalidDataException($"Unable to deserialize tool catalog state file {_configFile}.");
			}

			HashSet<ToolId> recoveredMsiInstallToolIds = new HashSet<ToolId>();
			if (ReconcileMsiLifecycleIntents(state, recoveredMsiInstallToolIds))
			{
				SaveState(state);
			}

			_autoUpdate = state.AutoUpdate;
			bool manifestMsiPolicyHydrated = false;
			foreach (JsonItemState? jsonItem in state.Items)
			{
				if (jsonItem == null)
				{
					throw new InvalidDataException($"Tool catalog state file {_configFile} contains a null item.");
				}
				ItemState itemState = LoadItemState(jsonItem, recoveredMsiInstallToolIds.Contains(jsonItem.Id), out bool itemManifestMsiPolicyHydrated);
				manifestMsiPolicyHydrated |= itemManifestMsiPolicyHydrated;
				Item item = new Item(this, jsonItem.Id, itemState);
				try
				{
					items.Add(jsonItem.Id, item);
				}
				catch (ArgumentException ex)
				{
					throw new InvalidDataException($"Tool catalog state file {_configFile} contains a duplicate tool id {jsonItem.Id}.", ex);
				}
			}
			if (manifestMsiPolicyHydrated)
			{
				SaveState(state);
			}

			return items;
		}

		ItemState LoadItemState(JsonItemState jsonItem, bool requiresManifestMsiPolicyHydration, out bool manifestMsiPolicyHydrated, bool allowLegacyAdoption = true)
		{
			manifestMsiPolicyHydrated = false;
			bool? autoUpdateOverride = ReadAutoUpdateOverride(jsonItem);
			ToolSourceInfo source = (jsonItem.SourceKind != null)
				? new ToolSourceInfo(jsonItem.SourceKind.Value, jsonItem.SourceDetail ?? String.Empty)
				: new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			if (jsonItem.ToolOwned.HasValue)
			{
				return LoadToolOwnedItemState(jsonItem, source) with { AutoUpdateOverride = autoUpdateOverride };
			}
			string? managedToolsRoot = source.Kind == ToolSourceKind.UnrealGameSync ? null : jsonItem.ManagedToolsRoot;
			CurrentToolDeploymentInfo? current = null;
			string? lifecycleError = null;
			string? currentMsiProductCode = null;
			string? currentMsiUpgradeCode = null;
			MsiInstallContext? currentMsiInstallContext = null;
			string? currentMsiUserSid = null;
			string? currentMsiPackageSha256 = null;
			bool currentMsiManualInstall = false;
			bool currentMsiRequiresElevation = false;
			MsiLifecycleIntent? msiLifecycleIntent = source.Kind == ToolSourceKind.UnrealGameSync ? null : jsonItem.MsiLifecycleIntent;
			bool hasInvalidMsiLifecycleIntent = msiLifecycleIntent != null && !IsValidMsiLifecycleIntent(msiLifecycleIntent);
			bool msiLifecycleBlocked = msiLifecycleIntent != null || jsonItem.CurrentMsiRequiresToolbox == true;
			bool hasPersistedManifestMsiPolicy = jsonItem.CurrentMsiManualInstall.HasValue
				&& jsonItem.CurrentMsiRequiresElevation.HasValue;
			bool isLegacyMsi = jsonItem.CurrentMsiIsManifest.HasValue
				? !jsonItem.CurrentMsiIsManifest.Value
				: !hasPersistedManifestMsiPolicy && !String.IsNullOrEmpty(jsonItem.MsiProductId);
			bool isManifestMsi = jsonItem.CurrentMsiIsManifest.HasValue
				? jsonItem.CurrentMsiIsManifest.Value
				: requiresManifestMsiPolicyHydration
					|| hasPersistedManifestMsiPolicy
					|| (!isLegacyMsi && jsonItem.CurrentMsiProductCode != null);
			requiresManifestMsiPolicyHydration |= jsonItem.CurrentMsiIsManifest == true
				&& jsonItem.CurrentMsiProductCode != null
				&& !hasPersistedManifestMsiPolicy;
			bool hasValidManifestMsiState = false;

			if (isManifestMsi && jsonItem.CurrentMsiProductCode == null)
			{
				_logger.LogWarning("Ignoring manifest MSI lifecycle policy for tool {ToolId} because ProductCode is absent", jsonItem.Id);
			}
			else if (isManifestMsi && jsonItem.CurrentMsiProductCode != null)
			{
				if (!MsiProductCode.TryNormalize(jsonItem.CurrentMsiProductCode, out string normalizedProductCode))
				{
					_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} deployment {DeploymentId} because ProductCode is invalid", jsonItem.Id, jsonItem.Current?.Id);
				}
				else if ((!jsonItem.CurrentMsiManualInstall.HasValue || !jsonItem.CurrentMsiRequiresElevation.HasValue) && !requiresManifestMsiPolicyHydration)
				{
					_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} deployment {DeploymentId} because lifecycle policy is incomplete", jsonItem.Id, jsonItem.Current?.Id);
				}
				else
				{
					currentMsiProductCode = normalizedProductCode;
					currentMsiUpgradeCode = jsonItem.CurrentMsiUpgradeCode;
					currentMsiInstallContext = jsonItem.CurrentMsiInstallContext;
					currentMsiUserSid = jsonItem.CurrentMsiUserSid;
					currentMsiPackageSha256 = jsonItem.CurrentMsiPackageSha256;
					if (jsonItem.CurrentMsiManualInstall.HasValue && jsonItem.CurrentMsiRequiresElevation.HasValue)
					{
						hasValidManifestMsiState = !requiresManifestMsiPolicyHydration;
						currentMsiManualInstall = jsonItem.CurrentMsiManualInstall.Value;
						currentMsiRequiresElevation = jsonItem.CurrentMsiRequiresElevation.Value;
					}
				}
			}
			else if (isLegacyMsi && jsonItem.CurrentMsiProductCode != null)
			{
				if (!MsiProductCode.TryNormalize(jsonItem.CurrentMsiProductCode, out string normalizedProductCode))
				{
					_logger.LogWarning("Ignoring legacy MSI registration state for tool {ToolId} deployment {DeploymentId} because ProductCode is invalid", jsonItem.Id, jsonItem.Current?.Id);
				}
				else
				{
					currentMsiProductCode = normalizedProductCode;
					currentMsiInstallContext = jsonItem.CurrentMsiInstallContext;
					currentMsiUserSid = jsonItem.CurrentMsiUserSid;
					currentMsiPackageSha256 = jsonItem.CurrentMsiPackageSha256;
				}
			}

			if (jsonItem.Current != null)
			{
				bool invalidManifestMsiState = isManifestMsi
					&& jsonItem.CurrentMsiProductCode != null
					&& !hasValidManifestMsiState
					&& !requiresManifestMsiPolicyHydration;
				bool hasExternalMsiState = isLegacyMsi || hasValidManifestMsiState;
				if (source.Kind == ToolSourceKind.UnrealGameSync)
				{
					DirectoryReference toolDir = GetToolDir(jsonItem.Id, jsonItem.Current.Id);
					if (invalidManifestMsiState)
					{
						currentMsiProductCode = null;
						currentMsiUpgradeCode = null;
						currentMsiInstallContext = null;
						currentMsiUserSid = null;
						currentMsiPackageSha256 = null;
						currentMsiManualInstall = false;
						currentMsiRequiresElevation = false;
					}
					else if (String.IsNullOrEmpty(jsonItem.MsiProductId) && !DirectoryReference.Exists(toolDir))
					{
						if (Guid.TryParse(jsonItem.Current.Version, out Guid toolGuid))
						{
							ToolConfig toolConfig = new ToolConfig();
							toolConfig.Hidden = true;
							toolConfig.UninstallCommand = UnrealGameSyncMarketplace.CreateUninstallCommand(toolGuid, UnrealGameSyncInterop.DefaultUgsExe);
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, toolConfig);
						}
						else
						{
							_logger.LogWarning("Ignoring installed state for tool {ToolId} deployment {DeploymentId} because directory {ToolDir} does not exist", jsonItem.Id, jsonItem.Current.Id, toolDir);
						}
					}
					else
					{
						try
						{
							ToolConfig toolConfig = LoadToolConfig(toolDir, jsonItem.Current.Version);
							if (Guid.TryParse(jsonItem.Current.Version, out Guid toolGuid))
							{
								toolConfig.UninstallCommand = UnrealGameSyncMarketplace.CreateUninstallCommand(toolGuid, UnrealGameSyncInterop.DefaultUgsExe);
							}
							if (requiresManifestMsiPolicyHydration)
							{
								MsiInstallerDeclaration? installer = LoadManifestMsiInstaller(toolDir);
								if (installer == null || !String.Equals(installer.ProductCode, currentMsiProductCode, StringComparison.Ordinal))
								{
									throw new InvalidDataException($"Tool {jsonItem.Id} recovered an MSI product without a matching manifest installer declaration.");
								}
								currentMsiManualInstall = installer.Config.ManualInstall;
								currentMsiRequiresElevation = installer.Config.RequiresElevation;
								hasValidManifestMsiState = true;
								jsonItem.CurrentMsiManualInstall = currentMsiManualInstall;
								jsonItem.CurrentMsiRequiresElevation = currentMsiRequiresElevation;
								jsonItem.CurrentMsiIsManifest = true;
								manifestMsiPolicyHydrated = true;
							}
							if (hasValidManifestMsiState)
							{
								toolConfig.ManualInstall = currentMsiManualInstall;
								toolConfig.RequiresElevation = currentMsiRequiresElevation;
							}
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, toolDir, toolConfig);
						}
						catch (Exception ex)
						{
							_logger.LogWarning(ex, "Ignoring invalid tool manifest for {ToolId} deployment {DeploymentId}", jsonItem.Id, jsonItem.Current.Id);
							lifecycleError = ex.Message;
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
						}
					}
				}
				else
				{
					managedToolsRoot ??= _toolsDir.FullName;
					ManagedToolRootStatus rootStatus = _managedToolRootProbe(managedToolsRoot);
					if (rootStatus.Availability != ManagedToolRootAvailability.Available || rootStatus.NormalizedRoot == null)
					{
						lifecycleError = rootStatus.Error ?? rootStatus.Availability switch
						{
							ManagedToolRootAvailability.Missing => "The managed tools folder is missing.",
							ManagedToolRootAvailability.Inaccessible => "The managed tools folder cannot be reached.",
							_ => "The managed tools folder path is invalid.",
						};
						current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
					}
					else
					{
						DirectoryReference toolDir = ManagedToolStorage.GetDeploymentDirectory(rootStatus.NormalizedRoot, jsonItem.Id, jsonItem.Current.Id);
						bool ownsToolDirectory = ManagedToolStorage.TryValidateOwnedToolDirectory(rootStatus.NormalizedRoot, jsonItem.Id, out string? ownershipError);
						if (!ownsToolDirectory && allowLegacyAdoption && !UnrealGameSyncMarketplace.IsSyntheticDeployment(jsonItem.Current.Id, jsonItem.Current.Version))
						{
							ownsToolDirectory = ManagedToolStorage.TryAdoptLegacyToolDirectory(rootStatus.NormalizedRoot, jsonItem.Id, jsonItem.Current.Id, out ownershipError);
						}
						if (!ownsToolDirectory)
						{
							lifecycleError = ownershipError ?? "The managed tool folder is not owned by Unreal Toolbox.";
							current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
						}
						else
						{
							ManagedToolRootAvailability deploymentAvailability = _managedToolPathProbe(toolDir.FullName);
							if (ManagedToolStorage.IsReparsePoint(toolDir.FullName))
							{
								lifecycleError = "The managed tool deployment is a link.";
								current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
							}
							else if (deploymentAvailability == ManagedToolRootAvailability.Missing)
							{
								if (hasExternalMsiState)
								{
									ToolConfig toolConfig = new ToolConfig
									{
										ManualInstall = currentMsiManualInstall,
										RequiresElevation = currentMsiRequiresElevation,
									};
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, toolConfig);
								}
								else
								{
									_logger.LogWarning("Ignoring installed state for tool {ToolId} deployment {DeploymentId} because directory {ToolDir} does not exist", jsonItem.Id, jsonItem.Current.Id, toolDir);
								}
							}
							else if (deploymentAvailability != ManagedToolRootAvailability.Available)
							{
								lifecycleError = deploymentAvailability == ManagedToolRootAvailability.Inaccessible
									? "The managed tool deployment cannot be reached."
									: "The managed tool deployment path is invalid.";
								current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
							}
							else if (invalidManifestMsiState)
							{
								currentMsiProductCode = null;
								currentMsiUpgradeCode = null;
								currentMsiInstallContext = null;
								currentMsiUserSid = null;
								currentMsiPackageSha256 = null;
								currentMsiManualInstall = false;
								currentMsiRequiresElevation = false;
							}
							else
							{
							try
							{
								ToolConfig toolConfig = LoadToolConfig(toolDir, jsonItem.Current.Version);
								if (requiresManifestMsiPolicyHydration)
								{
									MsiInstallerDeclaration? installer = LoadManifestMsiInstaller(toolDir);
									if (installer == null || !String.Equals(installer.ProductCode, currentMsiProductCode, StringComparison.Ordinal))
									{
										throw new InvalidDataException($"Tool {jsonItem.Id} recovered an MSI product without a matching manifest installer declaration.");
									}
									currentMsiManualInstall = installer.Config.ManualInstall;
									currentMsiRequiresElevation = installer.Config.RequiresElevation;
									hasValidManifestMsiState = true;
									jsonItem.CurrentMsiManualInstall = currentMsiManualInstall;
									jsonItem.CurrentMsiRequiresElevation = currentMsiRequiresElevation;
									jsonItem.CurrentMsiIsManifest = true;
									manifestMsiPolicyHydrated = true;
								}
								if (hasValidManifestMsiState)
									{
										toolConfig.ManualInstall = currentMsiManualInstall;
										toolConfig.RequiresElevation = currentMsiRequiresElevation;
									}
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, toolDir, toolConfig);
								}
								catch (Exception ex)
								{
									_logger.LogWarning(ex, "Ignoring invalid tool manifest for {ToolId} deployment {DeploymentId}", jsonItem.Id, jsonItem.Current.Id);
									lifecycleError = ex.Message;
									current = new CurrentToolDeploymentInfo(jsonItem.Current.Id, jsonItem.Current.Version, null, new ToolConfig());
								}
							}
						}
					}
				}
			}
			else if (isManifestMsi)
			{
				_logger.LogWarning("Ignoring manifest MSI state for tool {ToolId} because no current deployment was persisted", jsonItem.Id);
				currentMsiProductCode = null;
				currentMsiManualInstall = false;
				currentMsiRequiresElevation = false;
			}

			MarketplaceToolDeployment? latestMarketplace = jsonItem.LatestMarketplace?.ToCachedMarketplaceDeployment();
			if (hasInvalidMsiLifecycleIntent)
			{
				lifecycleError ??= "MSI lifecycle intent is invalid.";
			}
			else if (msiLifecycleIntent != null && msiLifecycleIntent.InstallHandoff == null)
			{
				lifecycleError ??= msiLifecycleIntent.ToolboxOperationId.HasValue
					? RetiredToolboxOwnedMsiMessage
					: "MSI lifecycle recovery is required.";
			}
			if (jsonItem.CurrentMsiRequiresToolbox == true)
			{
				lifecycleError ??= RetiredToolboxOwnedMsiMessage;
			}
			PendingToolDeploymentInfo? pendingHandoff = !hasInvalidMsiLifecycleIntent && msiLifecycleIntent?.InstallHandoff != null
				? new PendingToolDeploymentInfo(true, "Installation handoff needs recovery. Retry the same release to resume.", new ToolDeploymentInfo(msiLifecycleIntent.DeploymentId, msiLifecycleIntent.MarketplaceVersion), ShowLogLink: true)
				: null;
			bool sourceIdentityUnverified = !jsonItem.SourceKind.HasValue || String.IsNullOrWhiteSpace(jsonItem.SourceDetail)
				|| (jsonItem.SourceIdentityUnverified ?? String.Equals(jsonItem.SourceDetail, source.Kind.ToString(), StringComparison.Ordinal));
			return new ItemState(jsonItem.Name, jsonItem.Description, jsonItem.MsiProductId, current, pendingHandoff, latestMarketplace, source, jsonItem.IsPinned, jsonItem.PinOrder, jsonItem.DependencyNames, jsonItem.DependencyIds, CurrentMsiProductCode: currentMsiProductCode, CurrentMsiManualInstall: currentMsiManualInstall, CurrentMsiRequiresElevation: currentMsiRequiresElevation, ManagedToolsRoot: managedToolsRoot, LifecycleError: lifecycleError, CurrentMsiUpgradeCode: currentMsiUpgradeCode, CurrentMsiInstallContext: currentMsiInstallContext, CurrentMsiUserSid: currentMsiUserSid, CurrentMsiPackageSha256: currentMsiPackageSha256, MsiLifecycleIntent: msiLifecycleIntent, MsiLifecycleBlocked: msiLifecycleBlocked, IsManifestMsi: isManifestMsi, HasValidManifestMsiPolicy: hasValidManifestMsiState, CurrentMsiRequiresToolbox: jsonItem.CurrentMsiRequiresToolbox == true, LifecycleTransitionBlocked: jsonItem.LifecycleTransitionBlocked, SourceIdentityUnverified: sourceIdentityUnverified)
			{
				AutoUpdateOverride = autoUpdateOverride,
				PostInstallPending = current != null && jsonItem.PostInstallPending,
				Pending = current != null && jsonItem.PostInstallPending
					? new PendingToolDeploymentInfo(true, "The installed version is available. Retry to finish setup.", new ToolDeploymentInfo(current.Id, current.Version), ShowLogLink: true)
					: pendingHandoff,
			};
		}

		async Task SaveStateAsync(CancellationToken cancellationToken)
		{
			using ToolboxSentry.Operation? operation = _sentry.StartChild("catalog.persist");
			try
			{
				await _stateWriteSemaphore.WaitAsync(cancellationToken);
			}
			catch (Exception ex)
			{
				operation?.Fail(ex, capture: false);
				throw;
			}
			try
			{
				await SaveStateContentsAsync(cancellationToken);
				operation?.SetOutcome("success");
			}
			catch (Exception ex)
			{
				operation?.Fail(ex, capture: false);
				throw;
			}
			finally
			{
				_stateWriteSemaphore.Release();
			}
		}

		async Task SaveStateInBackgroundAsync()
		{
			try
			{
				await SaveStateAsync(CancellationToken.None);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to save catalog state in the background to {ConfigFile}", _configFile);
			}
		}

		byte[] GetStateData(Item? recoveryItem = null, ItemState? recoveredState = null, ToolId? preferenceToolId = null, bool? preference = null,
			Dictionary<ToolId, ExternalToolOperation>? externalActivity = null)
		{
			JsonState state;
			lock (_workerThreadLockObject)
			{
				state = new JsonState();
				state.AutoUpdate = _autoUpdate;
				foreach (Item item in _items.Values)
				{
					ItemState serialized = item == recoveryItem && recoveredState != null ? ApplyDeploymentState(item._state, recoveredState) : item._state;
					if (item.Id == preferenceToolId)
					{
						serialized = serialized with { AutoUpdateOverride = preference };
					}
					bool retainPreference = serialized.AutoUpdateOverride.HasValue || _preferenceSaveTargets.ContainsKey(item.Id);
					// Hidden tools retain their install location for a future marketplace relisting.
					if ((!IsUnavailableAndUninstalled(item) || serialized.ManagedToolsRoot != null || retainPreference)
						&& (serialized.Current != null || serialized.IsPinned || serialized.MarketplaceSource != null || serialized.LatestMarketplace != null || serialized.ManagedToolsRoot != null || serialized.MsiLifecycleIntent != null || serialized.ToolOwnedIntegration != null || serialized.InvalidToolOwnedState != null || retainPreference)
						&& !item.Id.ToString().StartsWith("local-", StringComparison.Ordinal))
					{
						state.Items.Add(new JsonItemState(item.Id, serialized));
						if (serialized.ExternalOperation is ExternalToolOperation operation)
						{
							externalActivity?.Add(item.Id, operation);
						}
					}
				}
			}

			return JsonSerializer.SerializeToUtf8Bytes(state, s_jsonSerializerOptions);
		}

		void SaveState()
		{
			byte[] data = GetStateData();
			WriteStateFileAsync(_configFile, data, _logger, CancellationToken.None).GetAwaiter().GetResult();
		}

		async Task SaveStateContentsAsync(CancellationToken cancellationToken, Item? recoveryItem = null, ItemState? recoveredState = null)
		{
			Dictionary<ToolId, ExternalToolOperation>? externalActivity = _activity == null ? null : new Dictionary<ToolId, ExternalToolOperation>();
			byte[] data = GetStateData(recoveryItem, recoveredState, externalActivity: externalActivity);

			DirectoryReference.CreateDirectory(_configFile.Directory);
			await _stateWriter(_configFile, data, cancellationToken);
			if (externalActivity != null)
			{
				RecordCommittedExternalActivity(externalActivity);
			}
		}

		void SaveState(JsonState state)
		{
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(state, s_jsonSerializerOptions);
			WriteStateFileAsync(_configFile, data, _logger, CancellationToken.None).GetAwaiter().GetResult();
		}
	}
}
