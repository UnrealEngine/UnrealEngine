// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Bundles;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Utilities;
using Horde.Common.Rpc;
using JobDriver.Execution;
using JobDriver.Tests.Execution;
using JobDriver.Utility;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace JobDriver.Tests.Utility;

[TestClass]
public sealed class TempStorageTests : IDisposable
{
	private readonly List<DirectoryReference> _tempDirs = new();

	public void Dispose()
	{
		foreach (DirectoryReference dir in _tempDirs)
		{
			try
			{
				if (DirectoryReference.Exists(dir))
				{
					DirectoryReference.Delete(dir, true);
				}
			}
			catch (IOException)
			{
				// Best-effort cleanup of temp directories
			}
		}
	}

	private DirectoryReference CreateTempDir()
	{
		DirectoryReference dir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "horde-tempstorage-test-" + Guid.NewGuid().ToString("N")));
		DirectoryReference.CreateDirectory(dir);
		_tempDirs.Add(dir);
		return dir;
	}

	// A block archived relative to the Unreal root must extract back relative to the Unreal root, not
	// the workspace sync root, otherwise its manifest cannot be found when the Engine lives in a
	// subdirectory of the sync root (a non-default engine path). The two roots are identical in the
	// default layout, so the bug only reproduces with a prefixed engine path.
	[TestMethod]
	[DataRow("Engine", DisplayName = "Default engine path")]
	[DataRow("UE5/Engine", DisplayName = "Prefixed engine path")]
	public async Task ArchiveAndRetrieveBlockRoundTripAsync(string enginePath)
	{
		CancellationToken cancellationToken = CancellationToken.None;

		const string NodeName = "TestNode";
		const string BlockName = "TestBlock";
		const string FilePath = "Engine/Binaries/Win64/Sample.txt";
		const string Content = "sample build product";

		// Paths are derived from the workspace exactly as JobExecutor.ExecuteWithTempStorageAsync does.
		(DirectoryReference UnrealRoot, DirectoryReference ManifestDir) Layout(DirectoryReference workspace)
			=> (DirectoryReference.Combine(workspace, enginePath).ParentDirectory!, DirectoryReference.Combine(workspace, $"{enginePath}/Saved/BuildGraph"));

		RefName refName = new RefName("test-ref");
		BundleStorageNamespace storage = BundleStorageNamespace.CreateInMemory(NullLogger.Instance);

		// Producer: archive a build product rooted at the Unreal root.
		(DirectoryReference srcUnrealRoot, DirectoryReference srcManifestDir) = Layout(CreateTempDir());
		FileReference srcFile = FileReference.Combine(srcUnrealRoot, "Engine", "Binaries", "Win64", "Sample.txt");
		DirectoryReference.CreateDirectory(srcFile.Directory);
		DirectoryReference.CreateDirectory(DirectoryReference.Combine(srcManifestDir, NodeName));
		await File.WriteAllTextAsync(srcFile.FullName, Content, cancellationToken);

		IHashedBlobRef<DirectoryNode> rootRef;
		await using (IBlobWriter writer = storage.CreateBlobWriter(refName))
		{
			DirectoryNode root = new DirectoryNode();
			root.AddDirectory(await TempStorage.ArchiveBlockAsync(srcManifestDir, NodeName, BlockName, srcUnrealRoot, new[] { srcFile }, writer, NullLogger.Instance, cancellationToken));
			rootRef = await writer.WriteBlobAsync(root, cancellationToken: cancellationToken);
		}
		await storage.AddRefAsync(refName, rootRef, cancellationToken: cancellationToken);

		// Consumer: retrieve into a fresh workspace, with the Unreal root as the extract base (the fix).
		DirectoryReference dstWorkspace = CreateTempDir();
		(DirectoryReference dstUnrealRoot, DirectoryReference dstManifestDir) = Layout(dstWorkspace);

		JobRpcClientStub jobRpc = new JobRpcClientStub(NullLogger.Instance);
		jobRpc.GetArtifactResponses.Enqueue(new RpcGetJobArtifactResponse { Id = "65bd0655591b5d5d7d047b58", NamespaceId = "test-namespace", RefName = refName.ToString() });
		FakeHordeClient hordeClient = new FakeHordeClient(jobRpc);
		hordeClient.SetStorageNamespace(storage);

		// RetrieveBlockAsync throws if the manifest is extracted somewhere other than where it looks it
		// up, so a successful return is itself the core assertion; the restored file confirms the rest.
		(TempStorageBlockManifest manifest, bool fetchedFromTempStorage) = await TempStorage.RetrieveBlockAsync(hordeClient, JobId.Parse("65bd0655591b5d5d7d047b58"), JobStepId.Parse("1234"), NodeName, BlockName, dstUnrealRoot, dstManifestDir, true, NullLogger.Instance, cancellationToken);

		Assert.IsTrue(fetchedFromTempStorage);
		Assert.AreEqual(FilePath, manifest.Files.Single().RelativePath);
		Assert.AreEqual(Content, await File.ReadAllTextAsync(FileReference.Combine(dstUnrealRoot, "Engine", "Binaries", "Win64", "Sample.txt").FullName, cancellationToken));

		// For a prefixed engine path, nothing should land at the workspace-root location the bug produced.
		if (!String.Equals(enginePath, "Engine", StringComparison.Ordinal))
		{
			Assert.IsFalse(FileReference.Exists(FileReference.Combine(dstWorkspace, "Engine", "Binaries", "Win64", "Sample.txt")));
		}
	}

	[TestMethod]
	public void ShouldFlushExtractedFilesHonoursDisableEnvVar()
	{
		Dictionary<string, string> none = [];
		const string Key = HordeEnvKeys.DisableExtractFlush;

		// Flush by default
		Assert.IsTrue(JobExecutor.ShouldFlushExtractedFiles(none, none, null));

		// Each level can turn it off
		Assert.IsFalse(JobExecutor.ShouldFlushExtractedFiles(none, none, "1"));
		Assert.IsFalse(JobExecutor.ShouldFlushExtractedFiles(none, new Dictionary<string, string> { [Key] = "1" }, null));
		Assert.IsFalse(JobExecutor.ShouldFlushExtractedFiles(new Dictionary<string, string> { [Key] = "1" }, none, null));

		// Step env vars override agent type env vars, which override the machine environment
		Assert.IsTrue(JobExecutor.ShouldFlushExtractedFiles(new Dictionary<string, string> { [Key] = "0" }, new Dictionary<string, string> { [Key] = "1" }, "1"));
		Assert.IsTrue(JobExecutor.ShouldFlushExtractedFiles(none, new Dictionary<string, string> { [Key] = "0" }, "1"));

		// Names are matched case-insensitively, as Windows does for the step's child processes
		const string LowerKey = "ue_horde_disable_extract_flush"; // Lowercase form of HordeEnvKeys.DisableExtractFlush
		Assert.IsFalse(JobExecutor.ShouldFlushExtractedFiles(new Dictionary<string, string> { [LowerKey] = "1" }, none, null));
		Assert.IsFalse(JobExecutor.ShouldFlushExtractedFiles(none, new Dictionary<string, string> { [LowerKey] = "1" }, null));
	}
}
