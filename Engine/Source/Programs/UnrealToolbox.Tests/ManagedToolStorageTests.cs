// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ManagedToolStorageTests : IDisposable
	{
		// The well-known Null SID has no members, so it cannot identify the test runner.
		const string OtherAccountSid = "S-1-0-0";

		readonly string _tempRoot = Path.Combine(
			TestDirectories.GetTempPath(),
			"UnrealToolbox.Tests",
			nameof(ManagedToolStorageTests),
			Guid.NewGuid().ToString("N"));

		public ManagedToolStorageTests()
		{
			Directory.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			try
			{
				Directory.Delete(_tempRoot, recursive: true);
			}
			catch (IOException)
			{
			}
			catch (UnauthorizedAccessException)
			{
			}
		}

		[Fact]
		public void NormalizeRootReturnsAbsolutePathWithoutTrailingSeparator()
		{
			string expected = Path.TrimEndingDirectorySeparator(Path.GetFullPath(_tempRoot));
			foreach (string value in new[] { expected, expected + Path.DirectorySeparatorChar })
			{
				Assert.True(ManagedToolStorage.TryNormalizeRoot(value, out string normalizedRoot, out string? error));
				Assert.Equal(expected, normalizedRoot);
				Assert.Null(error);
			}
		}

		[Fact]
		public void SelectedMissingRootUsesReachableParentProbeWithoutLeavingDirectories()
		{
			string selectedRoot = Path.Combine(_tempRoot, "one", "two");

			Assert.True(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string normalizedRoot, out string? error));
			Assert.Equal(Path.TrimEndingDirectorySeparator(Path.GetFullPath(selectedRoot)), normalizedRoot);
			Assert.Null(error);
			Assert.False(Directory.Exists(selectedRoot));
			Assert.False(Directory.Exists(Path.GetDirectoryName(selectedRoot)!));
		}

		[Fact]
		public void NonEmptyUnmarkedToolFolderIsRejectedAndPreserved()
		{
			string root = CreateRoot("unmarked");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			string sentinel = Path.Combine(toolDirectory, "keep.txt");
			File.WriteAllText(sentinel, "keep");
			bool writableProbeCalled = false;
			ManagedToolWritableProbe probe = (string _, out string? error) =>
			{
				writableProbeCalled = true;
				error = null;
				return true;
			};

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(root, toolId, probe, out string _, out string? error));
			Assert.Contains("not owned", error, StringComparison.OrdinalIgnoreCase);
			Assert.False(writableProbeCalled);
			Assert.Equal("keep", File.ReadAllText(sentinel));
		}

		[Fact]
		public void LegacyAdoptionRefusesUnknownDirectChildWithoutWritingMarker()
		{
			string root = CreateRoot("legacy-unknown");
			ToolId toolId = CreateToolId();
			ToolDeploymentId deploymentId = CreateDeploymentId("000000000000000000000001");
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(Path.Combine(toolDirectory, deploymentId.ToString()));
			File.WriteAllText(Path.Combine(toolDirectory, "unknown.txt"), "keep");

			Assert.False(ManagedToolStorage.TryAdoptLegacyToolDirectory(root, toolId, deploymentId, out string? error));
			Assert.Contains("unknown child: unknown.txt", error, StringComparison.OrdinalIgnoreCase);
			Assert.False(File.Exists(Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName)));
		}

		[Fact]
		public void BlankRelativeMalformedAndFileValuedRootsAreInvalid()
		{
			string filePath = Path.Combine(_tempRoot, "root-file");
			File.WriteAllText(filePath, "file");

			Assert.False(ManagedToolStorage.TryNormalizeRoot(" ", out string _, out string? blankError));
			Assert.NotNull(blankError);
			Assert.False(ManagedToolStorage.TryNormalizeRoot("relative-root", out string _, out string? relativeError));
			Assert.NotNull(relativeError);
			Assert.Equal(ManagedToolRootAvailability.Invalid, ManagedToolStorage.ProbeRoot(filePath).Availability);
			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(filePath, null, out string _, out string? fileError));
			Assert.NotNull(fileError);
		}

		[Fact]
		public void ProbeDistinguishesAvailableMissingAndInaccessible()
		{
			string existingRoot = CreateRoot("available");
			string missingRoot = Path.Combine(_tempRoot, "missing");

			Assert.Equal(ManagedToolRootAvailability.Available, ManagedToolStorage.ProbeRoot(existingRoot).Availability);
			Assert.Equal(ManagedToolRootAvailability.Missing, ManagedToolStorage.ProbeRoot(missingRoot).Availability);
			Assert.Equal(ManagedToolRootAvailability.Inaccessible, ManagedToolStorage.ProbePath("inaccessible", _ => throw new UnauthorizedAccessException()));
			Assert.Equal(ManagedToolRootAvailability.Inaccessible, ManagedToolStorage.ProbeRoot(existingRoot, _ => throw new IOException()).Availability);
		}

		[Fact]
		public void ChildPathBelowRegularFileAncestorIsInvalidAndNotSelectable()
		{
			string regularFile = Path.Combine(_tempRoot, "regular-file");
			File.WriteAllText(regularFile, "file");
			string selectedRoot = Path.Combine(regularFile, "child");

			Assert.Equal(ManagedToolRootAvailability.Invalid, ManagedToolStorage.ProbeRoot(selectedRoot).Availability);
			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string _, out string? error));
			Assert.NotNull(error);
		}

		[Fact]
		public void PersistedLinkRootsAndLinkedAncestorsAreInvalid()
		{
			string rootLinkTarget = CreateRoot("persisted-link-target");
			string linkedRoot = Path.Combine(_tempRoot, "persisted-link");
			CreateDirectorySymbolicLinkOrSkip(linkedRoot, rootLinkTarget);
			Assert.True(ManagedToolStorage.IsReparsePoint(linkedRoot));

			ManagedToolRootStatus linkedRootStatus = ManagedToolStorage.ProbeRoot(linkedRoot);
			Assert.Equal(ManagedToolRootAvailability.Invalid, linkedRootStatus.Availability);
			Assert.Contains("link", linkedRootStatus.Error, StringComparison.OrdinalIgnoreCase);

			string ancestorLinkTarget = CreateRoot("persisted-ancestor-link-target");
			string linkedAncestor = Path.Combine(_tempRoot, "persisted-ancestor-link");
			CreateDirectorySymbolicLinkOrSkip(linkedAncestor, ancestorLinkTarget);
			string rootBelowLinkedAncestor = Path.Combine(linkedAncestor, "managed");

			ManagedToolRootStatus ancestorLinkStatus = ManagedToolStorage.ProbeRoot(rootBelowLinkedAncestor);
			Assert.Equal(ManagedToolRootAvailability.Invalid, ancestorLinkStatus.Availability);
			Assert.Contains("link", ancestorLinkStatus.Error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void InaccessibleAncestorDuringSafetyValidationIsInaccessible()
		{
			string root = CreateRoot("inaccessible-ancestor-root");
			string inaccessibleAncestor = Path.GetDirectoryName(root)!;
			ManagedToolFileAttributesReader getAttributes = path =>
			{
				if (ManagedToolStorage.IsSamePath(path, inaccessibleAncestor))
				{
					throw new UnauthorizedAccessException();
				}
				return FileAttributes.Directory;
			};

			ManagedToolRootStatus status = ManagedToolStorage.ProbeRoot(root, getAttributes);

			Assert.Equal(ManagedToolRootAvailability.Inaccessible, status.Availability);
			Assert.False(String.IsNullOrWhiteSpace(status.Error));
		}

		[Fact]
		public void SelectedExistingRootMustPassInjectedWritableProbe()
		{
			string root = CreateRoot("existing-probe");
			string? probedRoot = null;
			ManagedToolWritableProbe probe = (string selectedRoot, out string? error) =>
			{
				probedRoot = selectedRoot;
				error = "write failed";
				return false;
			};

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(root, null, probe, out string normalizedRoot, out string? error));
			Assert.Equal(normalizedRoot, probedRoot);
			Assert.Equal("write failed", error);
		}

		[Fact]
		public void SelectedMissingRootMustPassInjectedWritableProbe()
		{
			string root = Path.Combine(_tempRoot, "missing-probe", "root");
			string? probedRoot = null;
			ManagedToolWritableProbe probe = (string selectedRoot, out string? error) =>
			{
				probedRoot = selectedRoot;
				error = "write failed";
				return false;
			};

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(root, null, probe, out string normalizedRoot, out string? error));
			Assert.Equal(normalizedRoot, probedRoot);
			Assert.Equal("write failed", error);
			Assert.False(Directory.Exists(root));
		}

		[Fact]
		public void SelectedMissingRootTestsInheritedChildWriteAccessWithoutLeavingDirectories()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string parent = CreateRoot("missing-root-inherited-access");
			string selectedRoot = Path.Combine(parent, "selected");
			DirectoryInfo parentInfo = new DirectoryInfo(parent);
			byte[] originalSecurityDescriptor = parentInfo.GetAccessControl().GetSecurityDescriptorBinaryForm();
			SecurityIdentifier currentUser = WindowsIdentity.GetCurrent().User!;
			FileSystemAccessRule denyFileCreation = new FileSystemAccessRule(
				currentUser,
				FileSystemRights.CreateFiles,
				InheritanceFlags.ContainerInherit,
				PropagationFlags.InheritOnly,
				AccessControlType.Deny);
			DirectorySecurity blockedSecurity = parentInfo.GetAccessControl();
			blockedSecurity.AddAccessRule(denyFileCreation);
			parentInfo.SetAccessControl(blockedSecurity);
			try
			{
				Assert.False(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string _, out string? error));
				Assert.Contains("not writable", error, StringComparison.OrdinalIgnoreCase);
				Assert.False(Directory.Exists(selectedRoot));
				Assert.Empty(Directory.EnumerateFileSystemEntries(parent));
			}
			finally
			{
				RestoreAccessControl(parentInfo, originalSecurityDescriptor);
			}
		}

		[Fact]
		public void SelectedMissingNestedRootTestsWriteAccessAtEveryDepthWithoutLeavingDirectories()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string parent = CreateRoot("missing-nested-root-inherited-access");
			string selectedRoot = Path.Combine(parent, "first", "second");
			DirectoryInfo parentInfo = new DirectoryInfo(parent);
			byte[] originalSecurityDescriptor = parentInfo.GetAccessControl().GetSecurityDescriptorBinaryForm();
			SecurityIdentifier currentUser = WindowsIdentity.GetCurrent().User!;
			FileSystemAccessRule denyNestedDirectoryCreation = new FileSystemAccessRule(
				currentUser,
				FileSystemRights.CreateDirectories,
				InheritanceFlags.ContainerInherit,
				PropagationFlags.InheritOnly | PropagationFlags.NoPropagateInherit,
				AccessControlType.Deny);
			DirectorySecurity blockedSecurity = parentInfo.GetAccessControl();
			blockedSecurity.AddAccessRule(denyNestedDirectoryCreation);
			parentInfo.SetAccessControl(blockedSecurity);
			try
			{
				Assert.False(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string _, out string? error));
				Assert.Contains("not writable", error, StringComparison.OrdinalIgnoreCase);
				Assert.False(Directory.Exists(selectedRoot));
				Assert.Empty(Directory.EnumerateFileSystemEntries(parent));
			}
			finally
			{
				RestoreAccessControl(parentInfo, originalSecurityDescriptor);
			}
		}

		[Theory]
		[InlineData("(A;;0x2;;;" + OtherAccountSid + ")")]
		[InlineData("(A;;0x40;;;" + OtherAccountSid + ")")]
		[InlineData("(A;;WD;;;" + OtherAccountSid + ")")]
		[InlineData("(A;OICIIO;0x1301bf;;;" + OtherAccountSid + ")")]
		[InlineData("(A;OICIIO;GA;;;" + OtherAccountSid + ")")]
		[InlineData("(A;OICI;0x1301bf;;;S-1-3-4)(A;OICI;0x1301bf;;;" + OtherAccountSid + ")")]
		public void RootThatAnotherAccountCanChangeIsRefusedForElevatedRuns(string accessEntries)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string root = CreateRoot("shared-root");
			TestDirectories.SetPrivateAccess(root, accessEntries);

			Assert.False(ManagedToolStorage.TryValidateOnlyTrustedCanChange(root, out string? error));
			Assert.Equal(ManagedToolStorage.SharedRootError, error);
		}

		// Only elevated runs check the permissions, so a shared root must not lock out tools that run as the user.
		[Fact]
		public void SelectedRootThatAnotherAccountCanChangeIsAccepted()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string root = CreateRoot("shared-root");
			TestDirectories.SetPrivateAccess(root, $"(A;OICI;0x1301bf;;;{OtherAccountSid})");

			Assert.True(ManagedToolStorage.TryValidateSelectedRoot(root, CreateToolId(), out string _, out string? error));
			Assert.Null(error);
		}

		// Windows grants a capability entry only together with a user or group entry, so it opens the folder to no other account.
		[Theory]
		[InlineData("(A;OICI;0x1200a9;;;" + OtherAccountSid + ")")]
		[InlineData("(A;OICI;FA;;;S-1-15-3-1024-1000-2000-3000)")]
		[InlineData("(A;OICI;0x1301bf;;;S-1-3-4)")]
		public void RootThatNoOtherAccountCanChangeIsAcceptedForElevatedRuns(string otherAccountEntries)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string root = CreateRoot("private-root");
			TestDirectories.SetPrivateAccess(root, otherAccountEntries);

			Assert.True(ManagedToolStorage.TryValidateOnlyTrustedCanChange(root, out string? error));
			Assert.Null(error);
		}

		[Fact]
		public void PathComparisonUsesPlatformCaseAndIgnoresTrailingSeparator()
		{
			string path = Path.Combine(_tempRoot, "comparison-lowercase");
			string alternateCase = path.ToUpperInvariant();

			Assert.Equal(!OperatingSystem.IsLinux(), ManagedToolStorage.IsSamePath(path, alternateCase));
			Assert.True(ManagedToolStorage.IsSamePath(path, path + Path.DirectorySeparatorChar));
		}

		[Fact]
		public void RootInsideOwnedToolFolderIsRejected()
		{
			string root = CreateRoot("owned-ancestor");
			ToolId ownerToolId = new ToolId("owner-tool");
			string toolDirectory = Path.Combine(root, ownerToolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			WriteMarker(toolDirectory, ownerToolId);
			string selectedRoot = Path.Combine(toolDirectory, "nested-root");

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string _, out string? error));
			Assert.Contains("owned", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void OwnedToolFolderCannotBeSelectedAsManagedRoot()
		{
			string root = CreateRoot("owned-root");
			ToolId ownerToolId = new ToolId("owner-tool");
			string ownedToolDirectory = Path.Combine(root, ownerToolId.ToString());
			Directory.CreateDirectory(ownedToolDirectory);
			WriteMarker(ownedToolDirectory, ownerToolId);

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(ownedToolDirectory, null, out string _, out string? error));
			Assert.Equal("The managed tools folder is an owned tool folder.", error);
		}

		[Fact]
		public void RootInsideFolderWithEmptyOwnershipMarkerIsRejected()
		{
			string root = CreateRoot("empty-owned-ancestor");
			string ownerDirectory = Path.Combine(root, "owner-tool");
			Directory.CreateDirectory(ownerDirectory);
			File.WriteAllBytes(Path.Combine(ownerDirectory, ManagedToolStorage.MarkerFileName), Array.Empty<byte>());

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(Path.Combine(ownerDirectory, "nested-root"), null, out string _, out string? error));
			Assert.Contains("owned", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void MatchingMarkerAllowsReuse()
		{
			string root = CreateRoot("matching-marker");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			WriteMarker(toolDirectory, toolId);

			Assert.True(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? error));
			Assert.Null(error);
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out error));
			Assert.Null(error);
		}

		[Fact]
		public void EmptyUnmarkedToolFolderIsClaimableButNotOwnedUntilClaimed()
		{
			string root = CreateRoot("empty-unmarked");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);

			Assert.True(ManagedToolStorage.TryValidateSelectedRoot(root, toolId, (string _, out string? error) =>
			{
				error = null;
				return true;
			}, out string _, out string? selectionError));
			Assert.Null(selectionError);
			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? ownershipError));
			Assert.Contains("not owned", ownershipError, StringComparison.OrdinalIgnoreCase);

			Assert.True(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out string? claimError));
			Assert.Null(claimError);
			Assert.True(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out ownershipError));
			Assert.Null(ownershipError);
		}

		[Fact]
		public void Utf16MarkerWithMatchingToolIdIsRejected()
		{
			string root = CreateRoot("utf16-marker");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			string markerPath = Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName);
			File.WriteAllText(markerPath, toolId.ToString(), Encoding.Unicode);
			Assert.True(File.ReadAllBytes(markerPath).AsSpan().StartsWith(Encoding.Unicode.Preamble));

			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? error));
			Assert.Contains("owned", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void OversizedMarkerIsRejectedWithoutReadingItsContents()
		{
			string root = CreateRoot("oversized-marker");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			File.WriteAllBytes(Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName), new byte[1024 * 1024]);

			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? error));
			Assert.Contains("not owned", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void MismatchedMarkerIsRejected()
		{
			string mismatchRoot = CreateRoot("mismatched-marker");
			ToolId toolId = CreateToolId();
			string mismatchToolDirectory = Path.Combine(mismatchRoot, toolId.ToString());
			Directory.CreateDirectory(mismatchToolDirectory);
			WriteMarker(mismatchToolDirectory, new ToolId("other-tool"));

			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(mismatchRoot, toolId, out string? mismatchError));
			Assert.Contains("owned", mismatchError, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void UnreadableMarkerIsRejectedWithoutChangingContents()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			ToolId toolId = CreateToolId();
			string unreadableRoot = CreateRoot("unreadable-marker");
			string unreadableToolDirectory = Path.Combine(unreadableRoot, toolId.ToString());
			Directory.CreateDirectory(unreadableToolDirectory);
			string markerPath = Path.Combine(unreadableToolDirectory, ManagedToolStorage.MarkerFileName);
			string markerContent = toolId.ToString();
			File.WriteAllText(markerPath, markerContent);

			using (FileStream markerLock = new FileStream(markerPath, FileMode.Open, FileAccess.Read, FileShare.None))
			{
				Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(unreadableRoot, toolId, out string? unreadableError));
				Assert.False(String.IsNullOrEmpty(unreadableError));
			}

			Assert.Equal(markerContent, File.ReadAllText(markerPath));
		}

		[Fact]
		public void MarkerFileLinksAndReparsePointsAreRejectedWithoutReadingTheirTargets()
		{
			string root = CreateRoot("marker-link");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(toolDirectory);
			string target = Path.Combine(_tempRoot, "marker-target");
			File.WriteAllText(target, toolId.ToString());
			string marker = Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName);
			CreateFileSymbolicLinkOrSkip(marker, target);

			Assert.True(ManagedToolStorage.IsReparsePoint(marker));
			Assert.False(ManagedToolStorage.TryValidateOwnedToolDirectory(root, toolId, out string? error));
			Assert.Contains("link", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void UninspectablePathIsTreatedAsUnsafe()
		{
			Assert.True(ManagedToolStorage.IsReparsePoint("\0"));
		}

		[Fact]
		public void ClaimWritesExactToolIdAtomically()
		{
			string root = CreateRoot("claim");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			string marker = Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName);

			Assert.True(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out string? error));
			Assert.Null(error);
			Assert.Equal(toolId.ToString(), File.ReadAllText(marker));
			Assert.False(File.Exists(marker + ".incoming"));
		}

		[Fact]
		public void ClaimRejectsMarkerCreatedAfterOwnershipValidation()
		{
			string root = CreateRoot("claim-marker-race");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			string marker = Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName);
			const string OtherToolId = "other-tool";

			Assert.False(ManagedToolStorage.TryClaimToolDirectory(root, toolId, () => File.WriteAllText(marker, OtherToolId), out string? error));
			Assert.Contains("not owned", error, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(OtherToolId, File.ReadAllText(marker));
		}

		[Fact]
		public void ClaimFailureRemovesOnlyTheEmptyDirectoryItCreated()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string root = CreateRoot("claim-failure");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			DirectoryInfo rootInfo = new DirectoryInfo(root);
			byte[] originalSecurityDescriptor = rootInfo.GetAccessControl().GetSecurityDescriptorBinaryForm();
			SecurityIdentifier currentUser = WindowsIdentity.GetCurrent().User!;
			FileSystemAccessRule denyFileCreation = new FileSystemAccessRule(
				currentUser,
				FileSystemRights.CreateFiles,
				InheritanceFlags.ContainerInherit,
				PropagationFlags.InheritOnly,
				AccessControlType.Deny);
			DirectorySecurity blockedSecurity = rootInfo.GetAccessControl();
			blockedSecurity.AddAccessRule(denyFileCreation);
			rootInfo.SetAccessControl(blockedSecurity);
			try
			{
				Assert.False(ManagedToolStorage.TryClaimToolDirectory(root, toolId, out string? error));
				Assert.NotNull(error);
				Assert.True(Directory.Exists(root));
				Assert.False(Directory.Exists(toolDirectory));
			}
			finally
			{
				RestoreAccessControl(rootInfo, originalSecurityDescriptor);
			}
		}

		[Fact]
		public void ToolAndDeploymentLinksOrReparsePointsAreRejected()
		{
			string linkRoot = CreateRoot("tool-link");
			ToolId toolId = CreateToolId();
			string targetToolDirectory = Path.Combine(_tempRoot, "tool-link-target");
			Directory.CreateDirectory(targetToolDirectory);
			CreateDirectorySymbolicLinkOrSkip(Path.Combine(linkRoot, toolId.ToString()), targetToolDirectory);

			Assert.False(ManagedToolStorage.TryClaimToolDirectory(linkRoot, toolId, out string? toolError));
			Assert.Contains("link", toolError, StringComparison.OrdinalIgnoreCase);

			string deploymentRoot = CreateRoot("deployment-link");
			ToolDeploymentId deploymentId = CreateDeploymentId("000000000000000000000001");
			string deploymentToolDirectory = Path.Combine(deploymentRoot, toolId.ToString());
			Directory.CreateDirectory(deploymentToolDirectory);
			string targetDeploymentDirectory = Path.Combine(_tempRoot, "deployment-link-target");
			Directory.CreateDirectory(targetDeploymentDirectory);
			CreateDirectorySymbolicLinkOrSkip(Path.Combine(deploymentToolDirectory, deploymentId.ToString()), targetDeploymentDirectory);

			Assert.False(ManagedToolStorage.TryAdoptLegacyToolDirectory(deploymentRoot, toolId, deploymentId, out string? deploymentError));
			Assert.Contains("link", deploymentError, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void AncestorLinksOrReparsePointsAreRejected()
		{
			string target = Path.Combine(_tempRoot, "ancestor-target");
			Directory.CreateDirectory(target);
			string linkedAncestor = Path.Combine(_tempRoot, "ancestor-link");
			CreateDirectorySymbolicLinkOrSkip(linkedAncestor, target);
			string selectedRoot = Path.Combine(linkedAncestor, "managed");

			Assert.False(ManagedToolStorage.TryValidateSelectedRoot(selectedRoot, null, out string _, out string? error));
			Assert.Contains("link", error, StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public void NestedDeploymentLinksOrReparsePointsBlockRenameAndDelete()
		{
			string root = CreateRoot("nested-link");
			ToolId toolId = CreateToolId();
			ToolDeploymentId deploymentId = CreateDeploymentId("000000000000000000000001");
			string toolDirectory = Path.Combine(root, toolId.ToString());
			string deploymentDirectory = Path.Combine(toolDirectory, deploymentId.ToString());
			Directory.CreateDirectory(deploymentDirectory);
			string target = Path.Combine(_tempRoot, "nested-link-target");
			Directory.CreateDirectory(target);
			CreateDirectorySymbolicLinkOrSkip(Path.Combine(deploymentDirectory, "nested"), target);

			Assert.False(ManagedToolStorage.TryAdoptLegacyToolDirectory(root, toolId, deploymentId, out string? error));
			Assert.Contains("link", error, StringComparison.OrdinalIgnoreCase);
			Assert.False(File.Exists(Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName)));
		}

		[Fact]
		public void ClaimFailureRemovesNewManagedRootDirectories()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			string rootParent = Path.Combine(_tempRoot, "failed-claim-root");
			string root = Path.Combine(rootParent, "nested");
			ToolId toolId = CreateToolId();
			string toolDirectory = Path.Combine(root, toolId.ToString());
			SecurityIdentifier currentUser = WindowsIdentity.GetCurrent().User!;

			Assert.False(ManagedToolStorage.TryClaimToolDirectory(root, toolId, () =>
			{
				DirectoryInfo toolDirectoryInfo = new DirectoryInfo(toolDirectory);
				DirectorySecurity blockedSecurity = toolDirectoryInfo.GetAccessControl();
				blockedSecurity.AddAccessRule(new FileSystemAccessRule(currentUser, FileSystemRights.CreateFiles, AccessControlType.Deny));
				toolDirectoryInfo.SetAccessControl(blockedSecurity);
			}, out string? error));
			Assert.NotNull(error);
			Assert.False(Directory.Exists(toolDirectory));
			Assert.False(Directory.Exists(root));
			Assert.False(Directory.Exists(rootParent));
		}

		[Fact]
		public void MissingDirectoryTreeReturnsAnActionableError()
		{
			Assert.False(ManagedToolStorage.TryValidateDirectoryTree(Path.Combine(_tempRoot, "missing-tree"), out string? error));
			Assert.Equal("The tool folder does not exist.", error);
		}

		[Fact]
		public void LegacyAdoptionAcceptsCanonicalLiveAndDeadDeploymentsWhenCurrentExists()
		{
			string root = CreateRoot("legacy-valid");
			ToolId toolId = CreateToolId();
			ToolDeploymentId deploymentId = CreateDeploymentId("000000000000000000000001");
			ToolDeploymentId previousDeploymentId = CreateDeploymentId("000000000000000000000002");
			ToolDeploymentId deadDeploymentId = CreateDeploymentId("000000000000000000000003");
			string toolDirectory = Path.Combine(root, toolId.ToString());
			Directory.CreateDirectory(Path.Combine(toolDirectory, deploymentId.ToString()));
			Directory.CreateDirectory(Path.Combine(toolDirectory, previousDeploymentId.ToString()));
			Directory.CreateDirectory(Path.Combine(toolDirectory, $"{deadDeploymentId}.dead"));

			Assert.True(ManagedToolStorage.TryAdoptLegacyToolDirectory(root, toolId, deploymentId, out string? error));
			Assert.Null(error);
			Assert.Equal(toolId.ToString(), File.ReadAllText(Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName)));
		}

		string CreateRoot(string name)
		{
			string root = Path.Combine(_tempRoot, name);
			Directory.CreateDirectory(root);
			return root;
		}

		static ToolId CreateToolId() => new ToolId("sample-tool");

		static ToolDeploymentId CreateDeploymentId(string value) => new ToolDeploymentId(BinaryId.Parse(value));

		static void CreateDirectorySymbolicLinkOrSkip(string path, string target)
		{
			bool created = false;
			try
			{
				Directory.CreateSymbolicLink(path, target);
				created = true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
			}
			Assert.SkipUnless(created, "The current user cannot create directory symbolic links.");
		}

		static void CreateFileSymbolicLinkOrSkip(string path, string target)
		{
			bool created = false;
			try
			{
				File.CreateSymbolicLink(path, target);
				created = true;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
			}
			Assert.SkipUnless(created, "The current user cannot create file symbolic links.");
		}

		static void WriteMarker(string toolDirectory, ToolId toolId)
		{
			File.WriteAllText(Path.Combine(toolDirectory, ManagedToolStorage.MarkerFileName), toolId.ToString());
		}

		static void RestoreAccessControl(DirectoryInfo directory, byte[] securityDescriptor)
		{
			DirectorySecurity security = new DirectorySecurity();
			security.SetSecurityDescriptorBinaryForm(securityDescriptor, AccessControlSections.Access);
			directory.SetAccessControl(security);
		}
	}
}
