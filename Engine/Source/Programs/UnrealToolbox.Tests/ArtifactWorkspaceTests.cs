// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Artifacts;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ArtifactWorkspaceTests : IDisposable
	{
		readonly DirectoryReference _tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "ArtifactWorkspace", Guid.NewGuid().ToString("N")));

		public ArtifactWorkspaceTests()
		{
			DirectoryReference.CreateDirectory(_tempRoot);
		}

		public void Dispose()
		{
			Directory.Delete(_tempRoot.FullName, recursive: true);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PatchRefusesOrdinaryFolderWithoutDeletingUserFiles(bool nested)
		{
			DirectoryReference outputDir = DirectoryReference.Combine(_tempRoot, "download");
			string personalDirectory = nested ? Path.Combine(outputDir.FullName, "personal") : outputDir.FullName;
			Directory.CreateDirectory(personalDirectory);
			string personalFile = Path.Combine(personalDirectory, "notes.txt");
			const string personalData = "The only copy of the user's notes.";
			await File.WriteAllTextAsync(personalFile, personalData);

			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> artifact = await CreateArtifactAsync(blobWriter, "download.txt", "artifact contents");
			Exception? exception = await Record.ExceptionAsync(async () =>
			{
				Workspace workspace = await ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None);
				await workspace.ReconcileAsync();
				await workspace.SyncAsync(WorkspaceLayerId.Default, artifact, new ExtractOptions());
			});

			// Reconciliation must never adopt an ordinary folder and delete its unrelated data.
			Assert.True(File.Exists(personalFile), "Patching an ordinary folder must not delete unrelated user files.");
			Assert.Equal(personalData, await File.ReadAllTextAsync(personalFile));
			Assert.IsType<InvalidOperationException>(exception);
			Assert.False(Directory.Exists(Path.Combine(outputDir.FullName, ".horde")));
			Assert.False(File.Exists(Path.Combine(outputDir.FullName, "download.txt")));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task EmptyOrMissingFolderCanBecomePatchable(bool alreadyExists)
		{
			DirectoryReference outputDir = DirectoryReference.Combine(_tempRoot, "download");
			if (alreadyExists)
			{
				DirectoryReference.CreateDirectory(outputDir);
			}

			Workspace workspace = await ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None);
			Assert.NotNull(workspace);
			Assert.NotNull(await Workspace.TryOpenAsync(outputDir, NullLogger.Instance));
		}

		[Fact]
		public async Task FolderContainingOnlyAnEmptySubdirectoryIsNotAdopted()
		{
			DirectoryReference outputDir = DirectoryReference.Combine(_tempRoot, "download");
			string personalDirectory = Path.Combine(outputDir.FullName, "personal");
			Directory.CreateDirectory(personalDirectory);

			await Assert.ThrowsAsync<InvalidOperationException>(() => ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None));

			Assert.True(Directory.Exists(personalDirectory));
			Assert.False(Directory.Exists(Path.Combine(outputDir.FullName, ".horde")));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MissingOrCorruptWorkspaceMetadataDoesNotPermitAdoptingUserData(bool corruptMetadata)
		{
			DirectoryReference outputDir = DirectoryReference.Combine(_tempRoot, "download");
			string metadataDirectory = Path.Combine(outputDir.FullName, ".horde");
			Directory.CreateDirectory(metadataDirectory);
			string metadataFile = Path.Combine(metadataDirectory, "contents.dat");
			if (corruptMetadata)
			{
				await File.WriteAllBytesAsync(metadataFile, Array.Empty<byte>());
			}
			string personalFile = Path.Combine(outputDir.FullName, "notes.txt");
			await File.WriteAllTextAsync(personalFile, "saved notes");

			Exception? exception = await Record.ExceptionAsync(() => ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None));

			Assert.NotNull(exception);
			Assert.Equal("saved notes", await File.ReadAllTextAsync(personalFile));
			if (corruptMetadata)
			{
				Assert.Empty(await File.ReadAllBytesAsync(metadataFile));
			}
			else
			{
				Assert.False(File.Exists(metadataFile));
			}
		}

		[Fact]
		public async Task ExistingPatchableFolderStillUpdatesAndRemovesObsoleteArtifactFiles()
		{
			DirectoryReference outputDir = DirectoryReference.Combine(_tempRoot, "download");
			await using MemoryBlobWriter blobWriter = new MemoryBlobWriter(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> original = await CreateArtifactAsync(blobWriter, "obsolete.txt", "old artifact");
			Workspace workspace = await ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None);
			await workspace.SyncAsync(WorkspaceLayerId.Default, original, new ExtractOptions());
			Assert.Equal("old artifact", await File.ReadAllTextAsync(Path.Combine(outputDir.FullName, "obsolete.txt")));

			IHashedBlobRef<DirectoryNode> replacement = await CreateArtifactAsync(blobWriter, "current.txt", "new artifact");
			Workspace reopened = await ArtifactsPlugin.OpenPatchWorkspaceAsync(outputDir, NullLogger.Instance, CancellationToken.None);
			await reopened.ReconcileAsync();
			await reopened.SyncAsync(WorkspaceLayerId.Default, replacement, new ExtractOptions());

			Assert.False(File.Exists(Path.Combine(outputDir.FullName, "obsolete.txt")));
			Assert.Equal("new artifact", await File.ReadAllTextAsync(Path.Combine(outputDir.FullName, "current.txt")));
		}

		static async Task<IHashedBlobRef<DirectoryNode>> CreateArtifactAsync(IBlobWriter blobWriter, string fileName, string contents)
		{
			DirectoryNode node = new DirectoryNode();
			node.AddFile(fileName, FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes(contents)));
			return await blobWriter.WriteBlobAsync(node);
		}
	}
}
