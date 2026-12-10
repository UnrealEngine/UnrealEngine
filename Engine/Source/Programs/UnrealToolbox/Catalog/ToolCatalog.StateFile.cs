// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed class ZeroFilledCatalogException : IOException
	{
		public FileReference File { get; }

		public ZeroFilledCatalogException(FileReference file)
			: base($"Tool catalog state file {file} contains only zero bytes.")
		{
			File = file;
		}
	}

	internal enum CatalogRecoveryAction
	{
		Cancel,
		RestoreBackup,
		Reset,
	}

	partial class ToolCatalog
	{
		internal static bool IsZeroFilledState(ReadOnlySpan<byte> data)
			=> !data.IsEmpty && data.IndexOfAnyExcept((byte)0) < 0;

		internal static FileReference GetStateBackupFile(FileReference file)
			=> FileReference.Combine(file.Directory, $".{file.GetFileName()}.bak");

		internal static async Task WriteStateFileAsync(FileReference file, byte[] data, ILogger logger, CancellationToken cancellationToken)
		{
			// Save the serialized snapshot, never a copy of a possibly damaged primary file.
			FileReference backup = GetStateBackupFile(file);
			try
			{
				await ReplaceStateFileAsync(backup, data, cancellationToken).ConfigureAwait(false);
				if (OperatingSystem.IsWindows())
				{
					File.SetAttributes(backup.FullName, File.GetAttributes(backup.FullName) | FileAttributes.Hidden);
				}
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning(exception, "Unable to update or hide catalog backup {BackupFile}", backup);
			}
			await ReplaceStateFileAsync(file, data, cancellationToken).ConfigureAwait(false);
		}

		static async Task ReplaceStateFileAsync(FileReference file, byte[] data, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			DirectoryReference.CreateDirectory(file.Directory);
			string incoming = file.FullName + ".incoming";
			using (FileStream stream = new FileStream(incoming, FileMode.Create, FileAccess.Write, FileShare.None))
			{
				await stream.WriteAsync(data, cancellationToken).ConfigureAwait(false);
#pragma warning disable CA1849 // FlushAsync cannot request a disk flush.
				stream.Flush(flushToDisk: true);
#pragma warning restore CA1849
			}
			await CommitStateFileAsync(() =>
			{
				if (FileReference.Exists(file))
				{
					File.Replace(incoming, file.FullName, null);
				}
				else
				{
					File.Move(incoming, file.FullName);
				}
			}, cancellationToken).ConfigureAwait(false);
		}

		internal static async Task CommitStateFileAsync(Action commit, CancellationToken cancellationToken)
		{
			const int SharingViolation = unchecked((int)0x80070020);
			const int LockViolation = unchecked((int)0x80070021);
			const int UnableToRemoveReplaced = unchecked((int)0x80070497);
			for (int attempt = 0; ; attempt++)
			{
				cancellationToken.ThrowIfCancellationRequested();
				try
				{
					commit();
					return;
				}
				catch (IOException exception) when (OperatingSystem.IsWindows() && attempt < 5
					&& exception.HResult is SharingViolation or LockViolation or UnableToRemoveReplaced)
				{
					// These errors retain both file names. Retry the flushed snapshot without rewriting it.
					await Task.Delay(TimeSpan.FromMilliseconds(50 << attempt), cancellationToken).ConfigureAwait(false);
				}
			}
		}

		internal static bool HasValidStateBackup(FileReference file)
		{
			try
			{
				ReadBackupState(FileReference.ReadAllBytes(GetStateBackupFile(file)));
				return true;
			}
			catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException or InvalidDataException
				or JsonException or ArgumentException or FormatException)
			{
				return false;
			}
		}

		static JsonState ReadBackupState(byte[] data)
		{
			using JsonDocument document = JsonDocument.Parse(data, new JsonDocumentOptions { AllowTrailingCommas = true });
			if (document.RootElement.ValueKind != JsonValueKind.Object
				|| !document.RootElement.EnumerateObject().Any(property => String.Equals(property.Name, "items", StringComparison.OrdinalIgnoreCase) && property.Value.ValueKind == JsonValueKind.Array))
			{
				throw new InvalidDataException("The catalog backup does not contain a tool list.");
			}
			JsonState? state = document.Deserialize<JsonState>(s_jsonSerializerOptions);
			HashSet<ToolId> ids = new HashSet<ToolId>();
			if (state?.Items == null || state.Items.Any(item => item == null || item.Id.IsEmpty || !ids.Add(item.Id)
				|| item.Name == null || item.Description == null
				|| (!String.IsNullOrWhiteSpace(item.ManagedToolsRoot) && !ManagedToolStorage.TryNormalizeRoot(item.ManagedToolsRoot, out string _, out string? _))
				|| (item.SourceKind.HasValue && !Enum.IsDefined(item.SourceKind.Value))
				|| (item.Current != null && item.Current.Id.Id.Equals(default(BinaryId)))
				|| (item.LatestMarketplace != null && item.LatestMarketplace.Id.Id.Equals(default(BinaryId)))
				|| (item.MsiLifecycleIntent != null && !IsValidMsiLifecycleIntent(item.MsiLifecycleIntent))))
			{
				throw new InvalidDataException("The catalog backup contains invalid tool records.");
			}
			return state;
		}

		internal static async Task<bool> RecoverStateAsync(FileReference file, DirectoryReference toolsDir, string? configuredRoot, CatalogRecoveryAction action, ILogger logger, CancellationToken cancellationToken)
		{
			if (action == CatalogRecoveryAction.Cancel)
			{
				return false;
			}
			if (action != CatalogRecoveryAction.RestoreBackup && action != CatalogRecoveryAction.Reset)
			{
				throw new ArgumentOutOfRangeException(nameof(action));
			}
			cancellationToken.ThrowIfCancellationRequested();
			byte[] damagedData = await FileReference.ReadAllBytesAsync(file, cancellationToken).ConfigureAwait(false);
			if (!IsZeroFilledState(damagedData))
			{
				throw new InvalidOperationException("The saved catalog has changed. Restart Toolbox before attempting recovery.");
			}

			FileReference backup = GetStateBackupFile(file);
			byte[] recoveredData = action == CatalogRecoveryAction.RestoreBackup
				? await FileReference.ReadAllBytesAsync(backup, cancellationToken).ConfigureAwait(false)
				: JsonSerializer.SerializeToUtf8Bytes(new JsonState(), s_jsonSerializerOptions);
			JsonState state = ReadBackupState(recoveredData);
			string recoveryId = Guid.NewGuid().ToString("N");
			DirectoryReference evidenceDir = DirectoryReference.Combine(file.Directory, "CatalogRecovery", recoveryId);
			await ReplaceStateFileAsync(FileReference.Combine(evidenceDir, file.GetFileName()), damagedData, cancellationToken).ConfigureAwait(false);
			foreach (FileReference original in new[] { new FileReference(file.FullName + ".incoming"), backup, new FileReference(backup.FullName + ".incoming") })
			{
				if (FileReference.Exists(original))
				{
					byte[] originalData = await FileReference.ReadAllBytesAsync(original, cancellationToken).ConfigureAwait(false);
					await ReplaceStateFileAsync(FileReference.Combine(evidenceDir, original.GetFileName()), originalData, cancellationToken).ConfigureAwait(false);
				}
			}

			PreserveUntrackedDeployments(state, toolsDir, configuredRoot, recoveryId, cancellationToken);
			await WriteStateFileAsync(file, recoveredData, logger, cancellationToken).ConfigureAwait(false);
			return true;
		}

		static void PreserveUntrackedDeployments(JsonState state, DirectoryReference toolsDir, string? configuredRoot, string recoveryId, CancellationToken cancellationToken)
		{
			HashSet<string> roots = new HashSet<string>(ProjectContextPath.Comparer) { toolsDir.FullName };
			HashSet<string> trackedDirectories = new HashSet<string>(ProjectContextPath.Comparer);
			if (!String.IsNullOrWhiteSpace(configuredRoot))
			{
				roots.Add(NormalizeRecoveryRoot(configuredRoot));
			}
			foreach (JsonItemState item in state.Items)
			{
				string root = item.SourceKind == ToolSourceKind.UnrealGameSync || String.IsNullOrWhiteSpace(item.ManagedToolsRoot)
					? toolsDir.FullName : NormalizeRecoveryRoot(item.ManagedToolsRoot);
				roots.Add(root);
				if (item.Current != null)
				{
					trackedDirectories.Add(ManagedToolStorage.GetDeploymentDirectory(root, item.Id, item.Current.Id).FullName);
				}
				if (item.MsiLifecycleIntent is MsiLifecycleIntent intent)
				{
					string intentRoot = NormalizeRecoveryRoot(intent.ManagedStagingRoot);
					roots.Add(intentRoot);
					trackedDirectories.Add(ManagedToolStorage.GetDeploymentDirectory(intentRoot, item.Id, intent.DeploymentId).FullName);
				}
			}

			// Check every root before relocating any deployment.
			List<(string Root, string RecoveryRoot)> recoveryRoots = new List<(string, string)>();
			foreach (string root in roots)
			{
				ManagedToolRootStatus status = ManagedToolStorage.ProbeRoot(root);
				if (status.Availability == ManagedToolRootAvailability.Missing)
				{
					continue;
				}
				if (status.Availability != ManagedToolRootAvailability.Available)
				{
					throw new IOException($"Cannot preserve tool files in {root}. Make the location available before recovery.");
				}
				string recoveryRoot = Path.Combine(root, ".catalog-recovery", recoveryId);
				ManagedToolRootAvailability recoveryAvailability = ManagedToolStorage.ProbeRoot(recoveryRoot).Availability;
				if (recoveryAvailability != ManagedToolRootAvailability.Available && recoveryAvailability != ManagedToolRootAvailability.Missing)
				{
					throw new IOException($"Cannot preserve tool files in {recoveryRoot}.");
				}
				recoveryRoots.Add((root, recoveryRoot));
			}
			foreach ((string root, string recoveryRoot) in recoveryRoots)
			{
				foreach (DirectoryInfo toolDirectory in new DirectoryInfo(root).EnumerateDirectories().ToList())
				{
					cancellationToken.ThrowIfCancellationRequested();
					// Nested managed roots are handled by their own preservation pass.
					if (toolDirectory.Name == ".catalog-recovery" || (toolDirectory.Attributes & FileAttributes.ReparsePoint) != 0
						|| roots.Any(nestedRoot => ProjectContextPath.TryGetRelativePath(toolDirectory.FullName, nestedRoot, out _)))
					{
						continue;
					}
					ToolId toolId;
					try
					{
						toolId = new ToolId(toolDirectory.Name);
					}
					catch (ArgumentException)
					{
						continue;
					}
					bool owned = ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? _);
					if (!owned && !ManagedToolStorage.IsSamePath(root, toolsDir.FullName))
					{
						continue;
					}
					foreach (DirectoryInfo deploymentDirectory in toolDirectory.EnumerateDirectories().ToList())
					{
						if (trackedDirectories.Contains(deploymentDirectory.FullName) || (deploymentDirectory.Attributes & FileAttributes.ReparsePoint) != 0)
						{
							continue;
						}
						// Keep untracked files outside both normal cleanup and startup staging cleanup.
						string destination = Path.Combine(recoveryRoot, toolDirectory.Name, deploymentDirectory.Name);
						Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
						Directory.Move(deploymentDirectory.FullName, destination);
					}
				}
			}
		}

		static string NormalizeRecoveryRoot(string root)
		{
			if (!ManagedToolStorage.TryNormalizeRoot(root, out string normalizedRoot, out string? error))
			{
				throw new InvalidDataException(error ?? "The catalog contains an invalid tool location.");
			}
			return normalizedRoot;
		}
	}
}
