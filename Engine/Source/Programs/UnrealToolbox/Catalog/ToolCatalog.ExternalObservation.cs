// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		// A timed-out filesystem call can finish later. Keep one read per item and at most four native reads.
#pragma warning disable CA2213
		readonly SemaphoreSlim _externalObservationSemaphore = new SemaphoreSlim(4);
#pragma warning restore CA2213
		readonly Func<string, FileAttributes> _externalFileAttributesReader;
		readonly WindowsInstalledVersion.PeFileVersionReader _peProductVersionReader;
		readonly TimeSpan _externalObservationTimeout;
		readonly TimeProvider _externalObservationTimeProvider;

		async Task RefreshExternalInstallationsAsync(CancellationToken cancellationToken)
		{
			Item[] items;
			lock (_workerThreadLockObject)
			{
				items = _items.Values.Where(item => item._state.ToolOwnedIntegration != null).ToArray();
			}
			await Parallel.ForEachAsync(items, new ParallelOptions { MaxDegreeOfParallelism = 4, CancellationToken = cancellationToken },
				async (item, token) =>
				{
					// One unexpected observation failure must not fail the marketplace refresh for every tool.
					try
					{
						await RefreshExternalInstallationAsync(item, token);
					}
					catch (Exception exception) when (exception is not OperationCanceledException)
					{
						_logger.LogWarning(exception, "Unable to refresh external installation for {ToolId}", item.Id);
					}
				});
		}

		async Task<ExternalToolObservation?> RefreshExternalInstallationAsync(Item item, CancellationToken cancellationToken, bool requireFresh = false)
		{
			TimeSpan waitTimeout;
			Task<ExternalToolObservation>? previousRead;
			lock (_workerThreadLockObject)
			{
				waitTimeout = item._state.ToolOwnedIntegration?.ReadDescriptor().ContractVersion == 2 ? TimeSpan.FromSeconds(125) : _externalObservationTimeout;
				previousRead = requireFresh ? item._externalObservationReadTask : null;
			}
			if (previousRead is { IsCompleted: false })
			{
				// Drain the pre-boundary read without creating a second native reader for this item.
				try
				{
					await previousRead.WaitAsync(waitTimeout, _externalObservationTimeProvider, cancellationToken).ConfigureAwait(false);
				}
				catch (TimeoutException)
				{
					_logger.LogWarning("Fresh installation observation postponed while the previous read is still running");
					return null;
				}
				catch (Exception exception) when (exception is not OperationCanceledException || !cancellationToken.IsCancellationRequested)
				{
					_logger.LogDebug(exception, "Previous installation observation ended before the fresh read");
				}
			}
			cancellationToken.ThrowIfCancellationRequested();
			ToolOwnedIntegration integration;
			Task<ExternalToolObservation> readTask;
			ToolOwnedIntegration? readIntegration;
			long generation;
			lock (_workerThreadLockObject)
			{
				if (item._state.ToolOwnedIntegration is not ToolOwnedIntegration currentIntegration)
				{
					return null;
				}
				integration = currentIntegration;
				if (item._externalObservationReadTask == null || item._externalObservationReadTask.IsCompleted)
				{
					item._externalObservationGeneration++;
					item._externalObservationReadIntegration = integration;
					item._externalObservationReadTask = Task.Run(async () =>
					{
						await _externalObservationSemaphore.WaitAsync(cancellationToken);
						try
						{
							ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
							if (descriptor.ContractVersion == 2)
							{
								if (_externalHostAdapters == null || descriptor.ExternalInstallation?.AdapterId is not string adapterId
									|| !_externalHostAdapters.IsAvailable(adapterId, descriptor.Platform))
								{
									return new ExternalToolObservation(Error: "The fixed host adapter is unavailable on this platform. Use the owner's setup guidance.");
								}
								using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
								timeout.CancelAfter(TimeSpan.FromSeconds(60));
								ExternalToolObservation installation = await _externalHostAdapters.ObserveAsync(descriptor, timeout.Token).ConfigureAwait(false);
								timeout.CancelAfter(TimeSpan.FromSeconds(60));
								try
								{
									return await _externalHostAdapters.CheckForUpdatesAsync(descriptor, installation, timeout.Token).WaitAsync(timeout.Token).ConfigureAwait(false);
								}
								catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
								{
									return installation with { UpdateError = "The update check timed out. Refresh status to try again." };
								}
								catch (Exception exception) when (exception is not OperationCanceledException)
								{
									_logger.LogWarning("Unable to check fixed host updates after observing the installation");
									return installation with { UpdateError = "The update source could not be checked. Refresh status to try again." };
								}
							}
							return ReadExternalInstallation(integration);
						}
						finally
						{
							_externalObservationSemaphore.Release();
						}
					}, cancellationToken);
				}
				readTask = item._externalObservationReadTask;
				readIntegration = item._externalObservationReadIntegration;
				// Coalesced callers share publication ownership. A new read or descriptor supersedes them.
				if (!ReferenceEquals(readIntegration, integration))
				{
					item._externalObservationGeneration++;
				}
				generation = item._externalObservationGeneration;
			}

			bool usesFixedHostAdapter = integration.ReadDescriptor().ContractVersion == 2;
			ExternalToolObservation observation;
			try
			{
				// The new read has its full budget after the pre-boundary read drains.
				observation = await readTask.WaitAsync(waitTimeout, _externalObservationTimeProvider, cancellationToken);
				if (!ReferenceEquals(readIntegration, integration))
				{
					observation = new ExternalToolObservation(Error: "The previous status check has finished. Refresh status to check the current descriptor.");
				}
			}
			catch (TimeoutException exception)
			{
				if (usesFixedHostAdapter)
				{
					_logger.LogWarning("Fixed host installation observation timed out");
				}
				else
				{
					_logger.LogWarning(exception, "External installation observation timed out for {ToolId} source {Source} revision {Revision}", item.Id, integration.Source, integration.Revision);
				}
				observation = new ExternalToolObservation(Error: "The installation status check timed out. Refresh status to try again.");
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				observation = new ExternalToolObservation(Error: "The previous status check was canceled. Refresh status to try again.");
			}
			catch (Exception exception) when (exception is not OperationCanceledException)
			{
				if (usesFixedHostAdapter)
				{
					_logger.LogWarning("Unable to observe fixed host installation");
				}
				else
				{
					_logger.LogWarning(exception, "Unable to observe external host {ToolId} source {Source} revision {Revision}", item.Id, integration.Source, integration.Revision);
				}
				observation = new ExternalToolObservation(Error: "The installation evidence could not be read. Refresh status before installing.");
			}
			cancellationToken.ThrowIfCancellationRequested();
			lock (_workerThreadLockObject)
			{
				if (!ReferenceEquals(item._state.ToolOwnedIntegration, integration))
				{
					return null;
				}
				if (item._externalObservationGeneration != generation)
				{
					// A later refresh owns publication, but this caller retains its own fresh evidence.
					return observation;
				}
				ExternalToolObservation? previous = item._state.ExternalObservation;
				if (observation.UpdateError != null)
				{
					observation = observation with { LatestVersion = previous?.LatestVersion, LastSuccessfulUpdateCheck = previous?.LastSuccessfulUpdateCheck };
				}
				if (observation.Presence == ExternalToolPresence.Unknown)
				{
					IReadOnlyList<ExternalHostInstallation> installations = observation.Installations.Count != 0
						? observation.Installations : previous?.Installations ?? Array.Empty<ExternalHostInstallation>();
					if (previous is { SelectedInstallationId: string selectedId }
						&& !installations.Any(installation => installation.Id == selectedId)
						&& previous.Installations.FirstOrDefault(installation => installation.Id == selectedId) is ExternalHostInstallation selected)
					{
						installations = installations.Append(selected).ToArray();
					}
					observation = observation with
					{
						ExecutablePath = observation.ExecutablePath ?? previous?.ExecutablePath,
						Version = previous?.Version,
						ApplicationVersion = previous?.ApplicationVersion,
						LastSuccessfulObservation = previous?.LastSuccessfulObservation,
						LastConfirmedPresence = previous?.LastConfirmedPresence ?? ExternalToolPresence.Unknown,
						IsStale = previous?.LastSuccessfulObservation != null,
						Installations = installations,
						SelectedInstallationId = observation.SelectedInstallationId ?? previous?.SelectedInstallationId,
					};
				}
				ExternalToolOperation? operation = item._state.ExternalOperation;
				if (!usesFixedHostAdapter && !item._state.ExternalProcessRunning && NeedsExternalRetryConfirmation(operation)
					&& Enum.IsDefined(operation!.Kind) && ExternalOutcomeObserved(operation.Kind, observation.Presence))
				{
					operation = operation with { Status = ExternalToolOperationStatus.Completed, Message = operation.Kind == ExternalToolOperationKind.Install
						? "Application installation observed. The application owns any remaining setup." : "Application removal observed." };
				}
				item._state = item._state with { ExternalObservation = observation, ExternalOperation = operation };
			}
			if (usesFixedHostAdapter)
			{
				_logger.LogInformation("Fixed host installation observation: {Presence}", observation.Presence);
			}
			else
			{
				_logger.LogInformation("External installation observation for {ToolId} source {Source} revision {Revision}: {Presence}", item.Id, integration.Source, integration.Revision, observation.Presence);
			}
			if (observation.Presence == ExternalToolPresence.Present && integration.ReadDescriptor().RunCommand?.GetWorkspaceTemplate() != null)
			{
				StartProjectContextPreparation(startRefresh: false);
			}
			PostMainThreadUpdate();
			return observation;
		}

		ExternalToolObservation ReadExternalInstallation(ToolOwnedIntegration integration)
		{
			if (!_isWindows())
			{
				return new ExternalToolObservation(Error: "This installation descriptor requires Windows.");
			}
			ToolOwnedToolDescriptor descriptor = integration.ReadDescriptor();
			string executable = Environment.ExpandEnvironmentVariables(descriptor.ExternalInstallation!.ExecutablePath);
			try
			{
				if (!Path.IsPathFullyQualified(executable))
				{
					throw new InvalidDataException("The external executable path did not resolve to an absolute path.");
				}
				executable = Path.GetFullPath(executable);
				FileAttributes attributes = _externalFileAttributesReader(executable);
				if ((attributes & FileAttributes.Directory) != 0)
				{
					throw new InvalidDataException("The declared executable is a directory.");
				}
			}
			catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException)
			{
				return new ExternalToolObservation(ExternalToolPresence.Absent, executable, LastSuccessfulObservation: DateTimeOffset.UtcNow, LastConfirmedPresence: ExternalToolPresence.Absent);
			}
			catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException or NotSupportedException or System.Security.SecurityException)
			{
				_logger.LogWarning(exception, "Unable to observe external installation for {ToolId} source {Source} revision {Revision}", integration.ToolId, integration.Source, integration.Revision);
				return new ExternalToolObservation(ExecutablePath: executable, Error: "The installation could not be checked. Refresh status or use the owner's management instructions.");
			}

			string? versionError = null;
			void LogVersionFailure(Exception exception)
			{
				versionError = "The installed version could not be read. Launch remains available.";
				_logger.LogWarning(exception, "Unable to observe external version for {ToolId} source {Source} revision {Revision}", integration.ToolId, integration.Source, integration.Revision);
			}
			ToolInstalledVersionConfig? versionConfig = descriptor.InstalledVersion;
			EpicGames.Core.DirectoryReference applicationDirectory = new EpicGames.Core.DirectoryReference(Path.GetDirectoryName(executable)!);
			string? version = versionConfig switch
			{
				{ WindowsProductVersionPath: not null } => WindowsInstalledVersion.ReadPeProductVersion(true, applicationDirectory, versionConfig.WindowsProductVersionPath, _peProductVersionReader, LogVersionFailure),
				{ WindowsFileVersionPath: not null } => WindowsInstalledVersion.ReadPeFileVersion(true, applicationDirectory, versionConfig.WindowsFileVersionPath, _peFileVersionReader ?? (path => FileVersionInfo.GetVersionInfo(path).FileVersion), LogVersionFailure),
				{ WindowsArpDisplayVersion: not null } when OperatingSystem.IsWindows() => WindowsInstalledVersion.ReadArpDisplayVersion(versionConfig.WindowsArpDisplayVersion, LogVersionFailure),
				_ => null,
			};
			return new ExternalToolObservation(ExternalToolPresence.Present, executable, version, DateTimeOffset.UtcNow, versionError, ExternalToolPresence.Present);
		}

		async Task RefreshExternalStatusAsync(Item item, CancellationToken cancellationToken)
		{
			await RefreshExternalInstallationAsync(item, cancellationToken);
			await SaveStateAsync(cancellationToken);
		}

		ItemState LoadToolOwnedItemState(JsonItemState jsonItem, ToolSourceInfo source)
		{
			try
			{
				if (jsonItem.Current != null || jsonItem.LatestMarketplace != null || jsonItem.MsiProductId != null
					|| jsonItem.ManagedToolsRoot != null || jsonItem.MsiLifecycleIntent != null || source.Kind == ToolSourceKind.UnrealGameSync)
				{
					throw new InvalidDataException("Tool-owned state cannot contain managed installation records.");
				}
				JsonToolOwnedState saved = jsonItem.ToolOwned!.Value.Deserialize<JsonToolOwnedState>(s_jsonSerializerOptions)
					?? throw new InvalidDataException("Tool-owned state is missing.");
				if (saved.Descriptor.ValueKind != JsonValueKind.Object)
				{
					throw new InvalidDataException("The cached descriptor must be an object.");
				}
				ToolOwnedToolDescriptor descriptor = saved.Descriptor.Deserialize<ToolOwnedToolDescriptor>(ToolManifestJson.DeserializerOptions)
					?? throw new InvalidDataException("The cached descriptor is missing.");
				ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor, saved.Source ?? throw new InvalidDataException("The cached source is missing."));
				if (integration.ToolId != jsonItem.Id || !Equals(integration.Source, source))
				{
					throw new InvalidDataException("The cached descriptor does not match its source and ToolId.");
				}
				ExternalToolObservation previous = saved.Observation ?? new ExternalToolObservation();
				ExternalToolObservation observation = previous with { Presence = ExternalToolPresence.Unknown, IsStale = previous.LastSuccessfulObservation != null, Error = "Refresh status to check this installation after restart." };
				ExternalToolOperation? operation = saved.Operation;
				if (operation is { Status: ExternalToolOperationStatus.Preparing or ExternalToolOperationStatus.Running or ExternalToolOperationStatus.AwaitingObservation })
				{
					operation = operation with { Status = ExternalToolOperationStatus.Unknown, Message = "Owner handoff was interrupted by restart. It may still be running. Refresh status before a deliberate retry." };
					_logger.LogInformation("Restored uncertain owner handoff for {ToolId} source {Source} revision {Revision} intent {Intent} operation {OperationId}",
						integration.ToolId, source, operation.Revision, operation.Kind, operation.Id);
				}
				return new ItemState(integration.Name, integration.Description, null, null, null, MarketplaceSource: source,
					IsPinned: jsonItem.IsPinned, PinOrder: jsonItem.PinOrder, ToolOwnedIntegration: integration, ExternalObservation: observation,
					LifecycleTransitionBlocked: jsonItem.LifecycleTransitionBlocked) { ExternalOperation = operation };
			}
			catch (Exception exception) when (exception is JsonException or InvalidDataException or ArgumentException)
			{
				_logger.LogWarning(exception, "Unable to restore tool-owned descriptor for {ToolId} source {Source}", jsonItem.Id, source);
				return new ItemState(jsonItem.Name, jsonItem.Description, null, null, null, MarketplaceSource: source,
					IsPinned: jsonItem.IsPinned, PinOrder: jsonItem.PinOrder, LifecycleError: "The cached tool-owned descriptor is invalid. Refresh its trusted source.", LifecycleTransitionBlocked: true,
					InvalidToolOwnedState: jsonItem.ToolOwned);
			}
		}
	}
}
