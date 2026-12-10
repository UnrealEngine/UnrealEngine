// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.Versioning;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;

namespace UnrealToolbox
{
	internal enum ManagedToolRootAvailability
	{
		Available,
		Missing,
		Inaccessible,
		Invalid,
	}

	internal sealed record class ManagedToolRootStatus(
		string? NormalizedRoot,
		ManagedToolRootAvailability Availability,
		string? Error);

	internal delegate ManagedToolRootStatus ManagedToolRootProbe(string persistedRoot);
	internal delegate ManagedToolRootAvailability ManagedToolPathProbe(string path);
	internal delegate FileAttributes ManagedToolFileAttributesReader(string path);
	internal delegate bool ManagedToolWritableProbe(string selectedRoot, out string? error);

	internal static class ManagedToolStorage
	{
		internal const string MarkerFileName = ".unrealtoolbox-owned";
		internal const string SharedRootError = "This tool runs as administrator, so other users must not be able to change its managed tools folder. For an installed tool, repair permissions on its recorded folder. For a new install, choose a folder with that protection.";

		const FileSystemRights GenericAllRight = (FileSystemRights)0x10000000;
		const FileSystemRights GenericWriteRight = (FileSystemRights)0x40000000;
		const string TrustedInstallerSid = "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";

		internal static bool TryNormalizeRoot(string? value, out string normalizedRoot, out string? error)
		{
			normalizedRoot = String.Empty;
			if (String.IsNullOrWhiteSpace(value))
			{
				error = "A managed tools folder is required.";
				return false;
			}
			if (!Path.IsPathFullyQualified(value))
			{
				error = "The managed tools folder must be an absolute path.";
				return false;
			}

			try
			{
				normalizedRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(value));
				error = null;
				return true;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				error = "The managed tools folder path is invalid.";
				return false;
			}
		}

		internal static ManagedToolRootStatus ProbeRoot(string persistedRoot)
			=> ProbeRoot(persistedRoot, File.GetAttributes);

		internal static ManagedToolRootStatus ProbeRoot(string persistedRoot, ManagedToolFileAttributesReader getAttributes)
		{
			if (!TryNormalizeRoot(persistedRoot, out string normalizedRoot, out string? error))
			{
				return new ManagedToolRootStatus(null, ManagedToolRootAvailability.Invalid, error);
			}

			ManagedToolRootAvailability availability = ProbeDirectory(normalizedRoot, getAttributes, out error);
			if ((availability == ManagedToolRootAvailability.Available || availability == ManagedToolRootAvailability.Missing)
				&& !TryValidatePathAndExistingAncestors(normalizedRoot, requireDirectory: true, getAttributes, out bool _, out ManagedToolRootAvailability validationAvailability, out error))
			{
				availability = validationAvailability;
			}
			return new ManagedToolRootStatus(normalizedRoot, availability, error);
		}

		internal static ManagedToolRootAvailability ProbePath(string path)
			=> ProbePath(path, File.GetAttributes);

		internal static ManagedToolRootAvailability ProbePath(string path, ManagedToolFileAttributesReader getAttributes)
		{
			try
			{
				getAttributes(path);
				return ManagedToolRootAvailability.Available;
			}
			catch (Exception ex) when (IsMissing(ex))
			{
				return ManagedToolRootAvailability.Missing;
			}
			catch (Exception ex) when (ex is UnauthorizedAccessException || ex is IOException)
			{
				return ManagedToolRootAvailability.Inaccessible;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException)
			{
				return ManagedToolRootAvailability.Invalid;
			}
		}

		internal static bool TryValidateSelectedRoot(string selectedRoot, ToolId? toolId, out string normalizedRoot, out string? error)
			=> TryValidateSelectedRoot(selectedRoot, toolId, ProbeWritable, out normalizedRoot, out error);

		internal static bool TryValidateSelectedRoot(string selectedRoot, ToolId? toolId, ManagedToolWritableProbe probeWritable, out string normalizedRoot, out string? error)
		{
			if (!TryNormalizeRoot(selectedRoot, out normalizedRoot, out error))
			{
				return false;
			}
			if (!TryValidatePathAndExistingAncestors(normalizedRoot, requireDirectory: true, out bool _, out error))
			{
				return false;
			}

			ManagedToolRootAvailability availability = ProbeRoot(normalizedRoot).Availability;
			if (availability == ManagedToolRootAvailability.Invalid)
			{
				error = "The managed tools folder must be a directory.";
				return false;
			}
			if (availability == ManagedToolRootAvailability.Inaccessible)
			{
				error = "The managed tools folder cannot be reached.";
				return false;
			}
			if (!TryValidateNotOwnedAncestor(normalizedRoot, out error))
			{
				return false;
			}

			if (toolId.HasValue && !TryValidateClaimableToolDirectory(normalizedRoot, toolId.Value, out error))
			{
				return false;
			}
			if (!probeWritable(normalizedRoot, out error))
			{
				error ??= "The managed tools folder is not writable.";
				return false;
			}

			error = null;
			return true;
		}

		internal static DirectoryReference GetToolDirectory(string normalizedRoot, ToolId toolId)
			=> DirectoryReference.Combine(new DirectoryReference(normalizedRoot), toolId.ToString());

		internal static DirectoryReference GetDeploymentDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId)
			=> DirectoryReference.Combine(GetToolDirectory(normalizedRoot, toolId), deploymentId.ToString());

		internal static bool TryValidateDeploymentDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId, out string? error)
			=> TryValidatePathAndExistingAncestors(GetDeploymentDirectory(normalizedRoot, toolId, deploymentId).FullName, requireDirectory: true, out bool _, out error);

		internal static bool TryValidateOwnedToolDirectory(string normalizedRoot, ToolId toolId, out string? error)
			=> TryValidateToolDirectory(normalizedRoot, toolId, allowClaim: false, out error);

		static bool TryValidateClaimableToolDirectory(string normalizedRoot, ToolId toolId, out string? error)
			=> TryValidateToolDirectory(normalizedRoot, toolId, allowClaim: true, out error);

		static bool TryValidateToolDirectory(string normalizedRoot, ToolId toolId, bool allowClaim, out string? error)
		{
			string toolDirectory = GetToolDirectory(normalizedRoot, toolId).FullName;
			if (!TryValidatePathAndExistingAncestors(toolDirectory, requireDirectory: true, out bool exists, out error))
			{
				return false;
			}
			if (!exists)
			{
				if (!allowClaim)
				{
					return Fail(out error, $"The tool folder is not owned by Unreal Toolbox: {toolDirectory}");
				}
				error = null;
				return true;
			}

			string markerPath = Path.Combine(toolDirectory, MarkerFileName);
			if (!TryGetAttributes(markerPath, out FileAttributes markerAttributes, out bool markerExists, out error))
			{
				return false;
			}
			if (markerExists)
			{
				if (!TryValidateRegularFile(markerPath, markerAttributes, out error))
				{
					return false;
				}
				return TryReadMatchingMarker(markerPath, toolId, out error);
			}

			try
			{
				if (new DirectoryInfo(toolDirectory).EnumerateFileSystemInfos().Any())
				{
					return Fail(out error, $"The tool folder is not owned by Unreal Toolbox: {toolDirectory}");
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Fail(out error, "The tool folder cannot be inspected.");
			}

			if (!allowClaim)
			{
				return Fail(out error, $"The tool folder is not owned by Unreal Toolbox: {toolDirectory}");
			}
			error = null;
			return true;
		}

		internal static bool TryClaimToolDirectory(string normalizedRoot, ToolId toolId, out string? error)
			=> TryClaimToolDirectory(normalizedRoot, toolId, null, out error);

		internal static bool TryClaimToolDirectory(string normalizedRoot, ToolId toolId, Action? beforeMarkerCheck, out string? error)
		{
			if (!TryValidatePathAndExistingAncestors(normalizedRoot, requireDirectory: true, out bool rootExists, out error))
			{
				return false;
			}

			List<string>? createdRootDirectories = null;
			if (!rootExists)
			{
				string? existingParent = FindNearestExistingParent(normalizedRoot);
				if (existingParent != null)
				{
					createdRootDirectories = new List<string>();
					string? candidate = normalizedRoot;
					while (candidate != null && !IsSamePath(candidate, existingParent))
					{
						createdRootDirectories.Add(candidate);
						candidate = Path.GetDirectoryName(candidate);
					}
				}
			}

			string? toolDirectory = null;
			bool createdToolDirectory = false;
			bool claimSucceeded = false;
			try
			{
				try
				{
					Directory.CreateDirectory(normalizedRoot);
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
				{
					return Fail(out error, "The managed tools folder cannot be created.");
				}
				if (!TryValidatePathAndExistingAncestors(normalizedRoot, requireDirectory: true, out bool _, out error))
				{
					return false;
				}

				toolDirectory = GetToolDirectory(normalizedRoot, toolId).FullName;
				if (!TryValidatePathAndExistingAncestors(toolDirectory, requireDirectory: true, out bool toolDirectoryExists, out error))
				{
					return false;
				}

				if (!toolDirectoryExists)
				{
					try
					{
						Directory.CreateDirectory(toolDirectory);
						createdToolDirectory = true;
					}
					catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
					{
						return Fail(out error, "The tool folder cannot be created.");
					}
				}

				if (!TryValidateClaimableToolDirectory(normalizedRoot, toolId, out error))
				{
					return false;
				}

				beforeMarkerCheck?.Invoke();
				string markerPath = Path.Combine(toolDirectory, MarkerFileName);
				if (!TryGetAttributes(markerPath, out FileAttributes markerAttributes, out bool markerExists, out error))
				{
					return false;
				}
				if (markerExists)
				{
					if (!TryValidateRegularFile(markerPath, markerAttributes, out error)
						|| !TryReadMatchingMarker(markerPath, toolId, out error))
					{
						return false;
					}
					claimSucceeded = true;
					return true;
				}

				if (!TryWriteMarker(markerPath, toolId, out error))
				{
					return false;
				}

				claimSucceeded = true;
				error = null;
				return true;
			}
			finally
			{
				if (!claimSucceeded)
				{
					TryDeleteCreatedEmptyDirectory(toolDirectory, createdToolDirectory);
					if (createdRootDirectories != null)
					{
						foreach (string createdRootDirectory in createdRootDirectories)
						{
							TryDeleteCreatedEmptyDirectory(createdRootDirectory, createdDirectory: true);
						}
					}
				}
			}
		}

		internal static bool TryAdoptLegacyToolDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId, out string? error)
			=> TryAdoptLegacyToolDirectory(normalizedRoot, toolId, deploymentId, null, out error);

		internal static bool TryAdoptLegacyToolDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId, Action? beforeWrite, out string? error)
		{
			if (!TryValidateLegacyToolDirectory(normalizedRoot, toolId, deploymentId, out bool alreadyOwned, out error))
			{
				return false;
			}
			if (alreadyOwned)
			{
				return true;
			}
			beforeWrite?.Invoke();
			return TryWriteMarker(Path.Combine(GetToolDirectory(normalizedRoot, toolId).FullName, MarkerFileName), toolId, out error);
		}

		internal static bool TryValidateLegacyToolDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId, out string? error)
			=> TryValidateLegacyToolDirectory(normalizedRoot, toolId, deploymentId, out _, out error);

		static bool TryValidateLegacyToolDirectory(string normalizedRoot, ToolId toolId, ToolDeploymentId deploymentId, out bool alreadyOwned, out string? error)
		{
			alreadyOwned = false;
			string toolDirectory = GetToolDirectory(normalizedRoot, toolId).FullName;
			if (!TryValidatePathAndExistingAncestors(toolDirectory, requireDirectory: true, out bool toolDirectoryExists, out error))
			{
				return false;
			}
			if (!toolDirectoryExists)
			{
				return Fail(out error, "The legacy tool folder does not exist.");
			}

			string markerPath = Path.Combine(toolDirectory, MarkerFileName);
			if (!TryGetAttributes(markerPath, out FileAttributes markerAttributes, out bool markerExists, out error))
			{
				return false;
			}
			if (markerExists)
			{
				if (!TryValidateRegularFile(markerPath, markerAttributes, out error))
				{
					return false;
				}
				alreadyOwned = TryReadMatchingMarker(markerPath, toolId, out error);
				return alreadyOwned;
			}

			bool hasCurrentDeployment = false;
			try
			{
				foreach (FileSystemInfo entry in new DirectoryInfo(toolDirectory).EnumerateFileSystemInfos())
				{
					if (!IsCanonicalDeploymentDirectoryName(entry.Name))
					{
						return Fail(out error, $"The legacy tool folder has an unknown child: {entry.Name}");
					}
					if (!TryValidatePathAndExistingAncestors(entry.FullName, requireDirectory: true, out bool entryExists, out error) || !entryExists)
					{
						return false;
					}
					hasCurrentDeployment |= String.Equals(entry.Name, deploymentId.ToString(), StringComparison.Ordinal);
					if (!TryValidateDirectoryTree(entry.FullName, out error))
					{
						return false;
					}
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Fail(out error, "The legacy tool folder cannot be inspected.");
			}
			if (!hasCurrentDeployment)
			{
				return Fail(out error, "The legacy tool folder does not contain the current deployment.");
			}

			error = null;
			return true;
		}

		internal static bool IsSamePath(string left, string right)
			=> String.Equals(Path.TrimEndingDirectorySeparator(left), Path.TrimEndingDirectorySeparator(right), ProjectContextPath.Comparison);

		internal static bool IsReparsePoint(string path)
		{
			try
			{
				return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;
			}
			catch (Exception ex) when (IsMissing(ex))
			{
				return false;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException || ex is NotSupportedException)
			{
				return true;
			}
		}

		static ManagedToolRootAvailability ProbeDirectory(string path, ManagedToolFileAttributesReader getAttributes, out string? error)
		{
			try
			{
				FileAttributes attributes = getAttributes(path);
				if ((attributes & FileAttributes.Directory) == 0)
				{
					error = "The managed tools folder is not a directory.";
					return ManagedToolRootAvailability.Invalid;
				}
				error = null;
				return ManagedToolRootAvailability.Available;
			}
			catch (Exception ex) when (IsMissing(ex))
			{
				string? parent = Path.GetDirectoryName(path);
				while (parent != null && !IsSamePath(parent, path))
				{
					try
					{
						FileAttributes parentAttributes = getAttributes(parent);
						if ((parentAttributes & FileAttributes.Directory) == 0)
						{
							error = "The managed tools folder is not a directory.";
							return ManagedToolRootAvailability.Invalid;
						}
						error = null;
						return ManagedToolRootAvailability.Missing;
					}
					catch (Exception parentException) when (IsMissing(parentException))
					{
					}
					catch (Exception parentException) when (parentException is UnauthorizedAccessException || parentException is IOException)
					{
						error = "The managed tools folder cannot be reached.";
						return ManagedToolRootAvailability.Inaccessible;
					}
					catch (Exception parentException) when (parentException is ArgumentException || parentException is NotSupportedException)
					{
						error = "The managed tools folder path is invalid.";
						return ManagedToolRootAvailability.Invalid;
					}
					string? nextParent = Path.GetDirectoryName(parent);
					if (nextParent == null || IsSamePath(nextParent, parent))
					{
						break;
					}
					parent = nextParent;
				}
				error = "The managed tools folder cannot be reached.";
				return ManagedToolRootAvailability.Inaccessible;
			}
			catch (Exception ex) when (ex is UnauthorizedAccessException || ex is IOException)
			{
				error = "The managed tools folder cannot be reached.";
				return ManagedToolRootAvailability.Inaccessible;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException)
			{
				error = "The managed tools folder path is invalid.";
				return ManagedToolRootAvailability.Invalid;
			}
		}

		static bool ProbeWritable(string selectedRoot, out string? error)
		{
			ManagedToolRootStatus status = ProbeRoot(selectedRoot);
			string probeDirectory = selectedRoot;
			List<string>? createdProbeDirectories = null;
			if (status.Availability == ManagedToolRootAvailability.Missing)
			{
				string? existingParent = FindNearestExistingParent(selectedRoot);
				if (existingParent == null)
				{
					error = "The managed tools folder cannot be reached.";
					return false;
				}
				int missingDirectoryCount = Path.GetRelativePath(existingParent, selectedRoot).Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar).Length;
				createdProbeDirectories = new List<string>(missingDirectoryCount);
				probeDirectory = existingParent;
				for (int idx = 0; idx < missingDirectoryCount; idx++)
				{
					probeDirectory = Path.Combine(probeDirectory, $".unrealtoolbox-write-{Guid.NewGuid():N}");
					createdProbeDirectories.Add(probeDirectory);
				}
			}
			else if (status.Availability != ManagedToolRootAvailability.Available)
			{
				error = status.Error ?? "The managed tools folder cannot be reached.";
				return false;
			}

			try
			{
				if (createdProbeDirectories != null)
				{
					Directory.CreateDirectory(probeDirectory);
					if (!TryValidatePathAndExistingAncestors(probeDirectory, requireDirectory: true, out bool exists, out error) || !exists)
					{
						return false;
					}
				}
				string probePath = Path.Combine(probeDirectory, $".unrealtoolbox-write-{Guid.NewGuid():N}");
				using FileStream stream = new FileStream(probePath, FileMode.CreateNew, FileAccess.Write, FileShare.None, bufferSize: 1, FileOptions.DeleteOnClose);
				error = null;
				return true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				error = "The managed tools folder is not writable.";
				return false;
			}
			finally
			{
				if (createdProbeDirectories != null)
				{
					for (int idx = createdProbeDirectories.Count - 1; idx >= 0; idx--)
					{
						TryDeleteCreatedEmptyDirectory(createdProbeDirectories[idx], createdDirectory: true);
					}
				}
			}
		}

		static string? FindNearestExistingParent(string path)
		{
			string? candidate = Path.GetDirectoryName(path);
			while (candidate != null)
			{
				ManagedToolRootAvailability availability = ProbePath(candidate);
				if (availability == ManagedToolRootAvailability.Available)
				{
					return candidate;
				}
				if (availability != ManagedToolRootAvailability.Missing)
				{
					return null;
				}
				string? parent = Path.GetDirectoryName(candidate);
				if (parent == null || IsSamePath(parent, candidate))
				{
					return null;
				}
				candidate = parent;
			}
			return null;
		}

		static bool TryValidateNotOwnedAncestor(string selectedRoot, out string? error)
		{
			string? candidate = selectedRoot;
			while (candidate != null)
			{
				string markerPath = Path.Combine(candidate, MarkerFileName);
				if (!TryGetAttributes(markerPath, out FileAttributes markerAttributes, out bool markerExists, out error))
				{
					return false;
				}
				if (markerExists)
				{
					if (!TryValidateRegularFile(markerPath, markerAttributes, out error))
					{
						return false;
					}
					return Fail(out error, IsSamePath(candidate, selectedRoot)
						? "The managed tools folder is an owned tool folder."
						: "The managed tools folder is inside an owned tool folder.");
				}

				string? parent = Path.GetDirectoryName(candidate);
				if (parent == null || IsSamePath(parent, candidate))
				{
					break;
				}
				candidate = parent;
			}
			error = null;
			return true;
		}

		// Ignoring deny entries is conservative and can refuse a folder that Windows protects from changes by other users.
		[SupportedOSPlatform("windows")]
		internal static bool TryValidateOnlyTrustedCanChange(string root, out string? error)
		{
			// Each right lets another user plant or replace a file that Toolbox later runs elevated. Inheritable entries count because new tool files receive them.
			const FileSystemRights ChangeRights = FileSystemRights.CreateFiles | FileSystemRights.CreateDirectories | FileSystemRights.DeleteSubdirectoriesAndFiles
				| FileSystemRights.Delete | FileSystemRights.ChangePermissions | FileSystemRights.TakeOwnership | GenericWriteRight | GenericAllRight;

			try
			{
				using WindowsIdentity identity = WindowsIdentity.GetCurrent();
				SecurityIdentifier? currentUser = identity.User;
				DirectorySecurity security = new DirectoryInfo(root).GetAccessControl(AccessControlSections.Owner | AccessControlSections.Access);
				// The owner can rewrite the entries at any time, whatever they say now.
				if (currentUser == null || security.GetOwner(typeof(SecurityIdentifier)) is not SecurityIdentifier owner || !IsTrustedToChange(owner, currentUser))
				{
					return Fail(out error, SharedRootError);
				}
				foreach (FileSystemAccessRule rule in security.GetAccessRules(includeExplicit: true, includeInherited: true, typeof(SecurityIdentifier)))
				{
					SecurityIdentifier sid = (SecurityIdentifier)rule.IdentityReference;
					// OWNER RIGHTS applies to the owner validated above.
					if (rule.AccessControlType == AccessControlType.Allow && (rule.FileSystemRights & ChangeRights) != 0
						&& !sid.IsWellKnown(WellKnownSidType.WinCreatorOwnerRightsSid) && !IsTrustedToChange(sid, currentUser))
					{
						return Fail(out error, SharedRootError);
					}
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Fail(out error, "The managed tools folder permissions cannot be read.");
			}

			error = null;
			return true;
		}

		// CREATOR OWNER becomes the account that creates each child, and only trusted accounts can create one here.
		// App package and capability entries (S-1-15) grant nothing alone: Windows also requires a user or group entry, which is checked separately.
		[SupportedOSPlatform("windows")]
		static bool IsTrustedToChange(SecurityIdentifier sid, SecurityIdentifier currentUser)
			=> sid == currentUser
				|| sid.IsWellKnown(WellKnownSidType.LocalSystemSid)
				|| sid.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid)
				|| sid.IsWellKnown(WellKnownSidType.CreatorOwnerSid)
				|| sid.Value == TrustedInstallerSid
				|| sid.Value.StartsWith("S-1-15-", StringComparison.Ordinal);

		static bool TryValidatePathAndExistingAncestors(string path, bool requireDirectory, out bool pathExists, out string? error)
			=> TryValidatePathAndExistingAncestors(path, requireDirectory, File.GetAttributes, out pathExists, out error);

		static bool TryValidatePathAndExistingAncestors(string path, bool requireDirectory, ManagedToolFileAttributesReader getAttributes, out bool pathExists, out string? error)
			=> TryValidatePathAndExistingAncestors(path, requireDirectory, getAttributes, out pathExists, out ManagedToolRootAvailability _, out error);

		static bool TryValidatePathAndExistingAncestors(string path, bool requireDirectory, ManagedToolFileAttributesReader getAttributes, out bool pathExists, out ManagedToolRootAvailability failureAvailability, out string? error)
		{
			pathExists = false;
			failureAvailability = ManagedToolRootAvailability.Invalid;
			string? candidate = path;
			while (candidate != null)
			{
				if (!TryGetAttributes(candidate, getAttributes, out FileAttributes attributes, out bool exists, out failureAvailability, out error))
				{
					return false;
				}
				if (exists)
				{
					if (!TryValidateSafeExistingPath(candidate, attributes, out failureAvailability, out error))
					{
						return false;
					}
					if (IsSamePath(candidate, path))
					{
						pathExists = true;
						if (requireDirectory && (attributes & FileAttributes.Directory) == 0)
						{
							return Fail(out error, "The managed tools folder must be a directory.");
						}
					}
				}

				string? parent = Path.GetDirectoryName(candidate);
				if (parent == null || IsSamePath(parent, candidate))
				{
					break;
				}
				candidate = parent;
			}
			error = null;
			return true;
		}

		static bool TryGetAttributes(string path, out FileAttributes attributes, out bool exists, out string? error)
			=> TryGetAttributes(path, File.GetAttributes, out attributes, out exists, out error);

		static bool TryGetAttributes(string path, ManagedToolFileAttributesReader getAttributes, out FileAttributes attributes, out bool exists, out string? error)
			=> TryGetAttributes(path, getAttributes, out attributes, out exists, out ManagedToolRootAvailability _, out error);

		static bool TryGetAttributes(string path, ManagedToolFileAttributesReader getAttributes, out FileAttributes attributes, out bool exists, out ManagedToolRootAvailability failureAvailability, out string? error)
		{
			failureAvailability = ManagedToolRootAvailability.Invalid;
			try
			{
				attributes = getAttributes(path);
				exists = true;
				error = null;
				return true;
			}
			catch (Exception ex) when (IsMissing(ex))
			{
				attributes = default;
				exists = false;
				error = null;
				return true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				attributes = default;
				exists = false;
				failureAvailability = ManagedToolRootAvailability.Inaccessible;
				error = "The managed tools folder cannot be reached.";
				return false;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException)
			{
				attributes = default;
				exists = false;
				error = "The managed tools folder path is invalid.";
				return false;
			}
		}

		static bool TryValidateSafeExistingPath(string path, FileAttributes attributes, out string? error)
			=> TryValidateSafeExistingPath(path, attributes, out ManagedToolRootAvailability _, out error);

		static bool TryValidateSafeExistingPath(string path, FileAttributes attributes, out ManagedToolRootAvailability failureAvailability, out string? error)
		{
			failureAvailability = ManagedToolRootAvailability.Invalid;
			if ((attributes & FileAttributes.ReparsePoint) != 0)
			{
				return Fail(out error, $"The managed tools folder contains a link: {path}");
			}

			try
			{
				FileSystemInfo info = (attributes & FileAttributes.Directory) != 0 ? new DirectoryInfo(path) : new FileInfo(path);
				if (info.LinkTarget != null)
				{
					return Fail(out error, $"The managed tools folder contains a link: {path}");
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				failureAvailability = ManagedToolRootAvailability.Inaccessible;
				return Fail(out error, "The managed tools folder cannot be inspected.");
			}

			error = null;
			return true;
		}

		static bool TryValidateRegularFile(string path, FileAttributes attributes, out string? error)
		{
			if ((attributes & FileAttributes.Directory) != 0)
			{
				return Fail(out error, $"The ownership marker is not a regular file: {path}");
			}
			return TryValidateSafeExistingPath(path, attributes, out error);
		}

		static bool TryReadMatchingMarker(string markerPath, ToolId toolId, out string? error)
		{
			byte[] expectedData = Encoding.UTF8.GetBytes(toolId.ToString());
			if (!TryReadMarker(markerPath, expectedData.Length, out byte[] markerData, out error))
			{
				return false;
			}
			if (!markerData.AsSpan().SequenceEqual(expectedData))
			{
				return Fail(out error, "The tool folder is not owned by this tool.");
			}
			error = null;
			return true;
		}

		static bool TryReadMarker(string markerPath, int expectedLength, out byte[] markerData, out string? error)
		{
			markerData = Array.Empty<byte>();
			if (!TryValidatePathAndExistingAncestors(markerPath, requireDirectory: false, out bool markerExists, out error))
			{
				return false;
			}
			if (!markerExists)
			{
				return Fail(out error, "The ownership marker does not exist.");
			}
			if (!TryGetAttributes(markerPath, out FileAttributes attributes, out bool exists, out error))
			{
				return false;
			}
			if (!exists)
			{
				return Fail(out error, "The ownership marker does not exist.");
			}
			if (!TryValidateRegularFile(markerPath, attributes, out error))
			{
				return false;
			}

			try
			{
				using FileStream stream = new FileStream(markerPath, FileMode.Open, FileAccess.Read, FileShare.Read);
				if (stream.Length != expectedLength)
				{
					return Fail(out error, "The tool folder is not owned by this tool.");
				}
				markerData = new byte[expectedLength];
				stream.ReadExactly(markerData);
				error = null;
				return true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Fail(out error, "The ownership marker cannot be read.");
			}
		}

		static bool TryWriteMarker(string markerPath, ToolId toolId, out string? error)
		{
			if (!TryValidatePathAndExistingAncestors(markerPath, requireDirectory: false, out bool markerExists, out error))
			{
				return false;
			}
			if (markerExists)
			{
				return Fail(out error, "The ownership marker already exists.");
			}

			try
			{
				using (FileTransactionStream stream = FileTransaction.OpenWrite(new FileReference(markerPath)))
				{
					byte[] markerData = Encoding.UTF8.GetBytes(toolId.ToString());
					stream.Write(markerData);
					stream.CompleteTransaction();
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is InvalidOperationException)
			{
				return Fail(out error, "The ownership marker could not be written.");
			}

			error = null;
			return true;
		}

		internal static bool TryValidateDirectoryTree(string directory, out string? error)
		{
			if (!TryValidatePathAndExistingAncestors(directory, requireDirectory: true, out bool exists, out error))
			{
				return false;
			}
			if (!exists)
			{
				return Fail(out error, "The tool folder does not exist.");
			}
			return TryValidateDirectoryContents(directory, out error);
		}

		static bool TryValidateDirectoryContents(string directory, out string? error)
		{
			try
			{
				Stack<string> pendingDirectories = new Stack<string>();
				pendingDirectories.Push(directory);
				while (pendingDirectories.TryPop(out string? currentDirectory))
				{
					foreach (FileSystemInfo entry in new DirectoryInfo(currentDirectory).EnumerateFileSystemInfos())
					{
						FileAttributes attributes = entry.Attributes;
						if (!TryValidateSafeExistingPath(entry.FullName, attributes, out error))
						{
							return false;
						}
						if ((attributes & FileAttributes.Directory) != 0)
						{
							pendingDirectories.Push(entry.FullName);
						}
					}
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				return Fail(out error, "The tool folder cannot be inspected.");
			}

			error = null;
			return true;
		}

		internal static bool IsCanonicalDeploymentDirectoryName(string name)
		{
			string binaryIdText = name.EndsWith(".dead", StringComparison.Ordinal)
				? name[..^".dead".Length]
				: name;
			return BinaryId.TryParse(binaryIdText, out BinaryId binaryId)
				&& String.Equals(binaryIdText, binaryId.ToString(), StringComparison.Ordinal);
		}

		static void TryDeleteCreatedEmptyDirectory(string? directory, bool createdDirectory)
		{
			if (!createdDirectory || directory == null || !TryValidatePathAndExistingAncestors(directory, requireDirectory: true, out bool exists, out string? _)
				|| !exists)
			{
				return;
			}

			try
			{
				if (!new DirectoryInfo(directory).EnumerateFileSystemInfos().Any())
				{
					if (!TryValidatePathAndExistingAncestors(directory, requireDirectory: true, out bool pathExists, out string? _) || !pathExists)
					{
						return;
					}
					Directory.Delete(directory);
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
			}
		}

		static bool IsMissing(Exception exception)
			=> exception is FileNotFoundException || exception is DirectoryNotFoundException;

		static bool Fail(out string? error, string message)
		{
			error = message;
			return false;
		}
	}
}
