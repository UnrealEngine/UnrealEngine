// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Formats.Tar;
using System.IO.Compression;
using System.Text;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using HordeCommon;
using HordeServer.Server;
using HordeServer.Storage;
using HordeServer.Tools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using ZstdSharp;
using ZstdDecompressionParameter = ZstdSharp.Unsafe.ZSTD_dParameter;

namespace HordeServer.Tests.Tools
{
	[TestClass]
	public class ToolTests : ServerTestSetup
	{
		readonly ToolId _toolId = new ToolId("ugs");

		[TestInitialize]
		public async Task AddPluginsAsync()
		{
			AddPlugin<StoragePlugin>();
			AddPlugin<ToolsPlugin>();

			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control" });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);
		}

		[TestMethod]
		public async Task AddToolAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();

			ITool tool = Deref(await collection.GetAsync(_toolId));
			Assert.AreEqual(tool.Id, new ToolId("ugs"));
			Assert.AreEqual("UnrealGameSync", tool.Name);
			Assert.AreEqual("Tool for syncing content from source control", tool.Description);

			ITool tool2 = Deref(await collection.GetAsync(tool.Id));
			Assert.AreEqual(tool.Id, tool2.Id);
			Assert.AreEqual(tool.Name, tool2.Name);
			Assert.AreEqual(tool.Description, tool2.Description);
		}

		[TestMethod]
		public async Task AddDeploymentAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();

			ITool tool = Deref(await collection.GetAsync(_toolId));
			Assert.AreEqual(new ToolId("ugs"), tool.Id);
			Assert.AreEqual("UnrealGameSync", tool.Name);
			Assert.AreEqual("Tool for syncing content from source control", tool.Description);
			Assert.AreEqual(0, tool.Deployments.Count);

			const string FileName = "test.txt";
			byte[] fileData = Encoding.UTF8.GetBytes("hello world");

			byte[] zipData;
			using (MemoryStream stream = new MemoryStream())
			{
				using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Create))
				{
					ZipArchiveEntry entry = archive.CreateEntry(FileName);
					await using (Stream entryStream = await entry.OpenAsync())
					{
						await entryStream.WriteAsync(fileData);
					}
				}
				zipData = stream.ToArray();
			}

			ToolDeploymentId deploymentId;
			using (MemoryStream stream = new MemoryStream(zipData))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0", Duration = TimeSpan.FromMinutes(5.0), CreatePaused = true }, stream, CancellationToken.None));
				Assert.AreEqual(1, tool.Deployments.Count);
				Assert.IsNull(tool.Deployments[0].StartedAt);
				Assert.AreEqual(ToolDeploymentPreparation.Pending, tool.Deployments[0].Preparation);
				deploymentId = tool.Deployments[^1].Id;
			}

			// A deployment created paused stays paused once it has been prepared
			tool = await BuildArchivesAsync();
			Assert.AreEqual(ToolDeploymentPreparation.Ready, tool.Deployments[0].Preparation);
			Assert.AreEqual(ToolDeploymentState.Paused, tool.Deployments[0].State);

			// Check that the deployment doesn't do anything until started
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			await clock.AdvanceAsync(TimeSpan.FromHours(1.0));

			tool = Deref(await collection.GetAsync(tool.Id));
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.IsNull(tool.Deployments[0].StartedAt);

			// Start the deployment
			IToolDeployment deployment = tool.Deployments[0];
			deployment = Deref(await deployment.UpdateAsync(ToolDeploymentState.Active));
			tool = Deref(await collection.GetAsync(tool.Id));
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.IsNotNull(tool.Deployments[0].StartedAt);
			Assert.IsTrue(Math.Abs((tool.Deployments[0].StartedAt!.Value - clock.UtcNow).TotalSeconds) < 1.0);

			// Check it updates
			await clock.AdvanceAsync(TimeSpan.FromMinutes(2.5));
			deployment = Deref(await deployment.UpdateAsync(ToolDeploymentState.Paused));
			tool = Deref(await collection.GetAsync(tool.Id));
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.IsNull(deployment.StartedAt);
			Assert.IsTrue((deployment.Progress - 0.5) < 0.1);

			// Check it stays paused
			await clock.AdvanceAsync(TimeSpan.FromHours(1.0));
			tool = Deref(await collection.GetAsync(tool.Id));
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.IsNull(tool.Deployments[0].StartedAt);
			Assert.IsTrue((tool.Deployments[0].Progress - 0.5) < 0.1);

			// Get the deployment data
			using Stream dataStream = await tool.Deployments[0].OpenZipStreamAsync(CancellationToken.None);
			using (ZipArchive archive = new ZipArchive(dataStream, ZipArchiveMode.Read))
			{
				ZipArchiveEntry entry = archive.Entries.First();
				Assert.AreEqual(FileName, entry.Name);

				byte[] outputFileData;
				using (MemoryStream stream = new MemoryStream())
				{
					await using Stream entryStream = await entry.OpenAsync();
					await entryStream.CopyToAsync(stream);
					outputFileData = stream.ToArray();
				}

				Assert.IsTrue(fileData.AsSpan().SequenceEqual(outputFileData.AsSpan()));
			}
		}

		[TestMethod]
		public async Task MaxDeploymentsExceededPurgesOldestAsync()
		{
			// Reconfigure the tool with a low MaxDeployments limit
			const int MaxDeployments = 3;

			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control", MaxDeployments = MaxDeployments });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);

			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			// Create more deployments than the limit
			List<string> versions = new List<string>();
			for (int i = 0; i < MaxDeployments + 2; i++)
			{
				string version = $"{i + 1}.0";
				versions.Add(version);

				byte[] zipData = await CreateZipFileDataAsync($"file-{version}.txt", $"content-{version}");
				using MemoryStream stream = new MemoryStream(zipData);
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = version }, stream, CancellationToken.None));

				// Deployments only count towards the limit once they are ready
				tool = await BuildArchivesAsync();
			}

			// Verify only MaxDeployments remain and they are the most recent ones
			tool = Deref(await collection.GetAsync(_toolId));
			Assert.AreEqual(MaxDeployments, tool.Deployments.Count);

			List<string> expectedVersions = versions.Skip(versions.Count - MaxDeployments).ToList();
			for (int i = 0; i < MaxDeployments; i++)
			{
				Assert.AreEqual(expectedVersions[i], tool.Deployments[i].Version);
			}
		}

		[TestMethod]
		public async Task DeploymentCreatesArchiveAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			const string FileName = "test.txt";
			const string FileData = "hello world";

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync(FileName, FileData)))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			// Creating the deployment must not wait for the archive to be built
			Assert.IsNull(((IToolDeploymentInternal)tool.Deployments[^1]).PrecomputedBlob);
			Assert.AreEqual(ToolDeploymentPreparation.Pending, tool.Deployments[^1].Preparation);

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			PrecomputedToolBlob? archive = ((IToolDeploymentInternal)deployment).PrecomputedBlob;
			Assert.IsNotNull(archive);
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.AreEqual(ToolDeploymentState.Complete, deployment.State);
			Assert.IsTrue(archive.Value.Length > 0);

			// The recorded hash and length must describe exactly the bytes that were stored
			IStorageBackend storageBackend = tool.GetStorageBackend();
			byte[] archiveData = await storageBackend.ReadBytesAsync(archive.Value.Locator);
			Assert.AreEqual(archive.Value.Length, (long)archiveData.Length);
			Assert.AreEqual(archive.Value.Hash, IoHash.Compute(archiveData));

			List<TarEntryInfo> entries = await ReadArchiveAsync(archiveData);
			Assert.AreEqual(1, entries.Count);
			Assert.AreEqual(FileName, entries[0].Name);
			Assert.AreEqual(FileData, Encoding.UTF8.GetString(entries[0].Data));
		}

		[TestMethod]
		public async Task ArchiveIsAnchoredByRefAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			PrecomputedToolBlob archive = GetPrecomputedBlob(deployment);

			// Read through the backend rather than the namespace: the namespace resolves a ref target into a
			// bundle export handle, which a deliberately flat blob is not.
			IStorageBackend storageBackend = tool.GetStorageBackend();
			HashedBlobRefValue? target = await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id));
			Assert.IsNotNull(target);
			Assert.AreEqual(archive.Locator, target.Locator);
			Assert.AreEqual(archive.Hash, target.Hash);
		}

		[TestMethod]
		public async Task ArchiveDecodesWithStandardWindowLimitAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			byte[] archiveData = await tool.GetStorageBackend().ReadBytesAsync(GetPrecomputedBlob(deployment).Locator);

			// Standard zstd decoders refuse frames needing a window larger than 2^27 unless given an explicit
			// memory limit, so a frame that decodes under that cap is one that plain 'tar --zstd -xf' can read.
			using MemoryStream inputStream = new MemoryStream(archiveData);
			await using DecompressionStream decompressionStream = new DecompressionStream(inputStream);
			decompressionStream.SetParameter(ZstdDecompressionParameter.ZSTD_d_windowLogMax, 27);

			using MemoryStream outputStream = new MemoryStream();
			await decompressionStream.CopyToAsync(outputStream);
			Assert.IsTrue(outputStream.Length > 0);
		}

		[TestMethod]
		public async Task ArchivePreservesExecutableBitAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			byte[] zipData = await CreateZipFileDataAsync([("run.sh", "#!/bin/sh", true), ("readme.txt", "docs", false)]);
			using (MemoryStream stream = new MemoryStream(zipData))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			byte[] archiveData = await tool.GetStorageBackend().ReadBytesAsync(GetPrecomputedBlob(deployment).Locator);

			List<TarEntryInfo> entries = await ReadArchiveAsync(archiveData);
			Assert.AreEqual(2, entries.Count);

			// Matches the permissions written by the zip download path
			TarEntryInfo executable = entries.First(x => x.Name == "run.sh");
			Assert.AreEqual("775", Convert.ToString((int)executable.Mode, 8));

			TarEntryInfo regular = entries.First(x => x.Name == "readme.txt");
			Assert.AreEqual("664", Convert.ToString((int)regular.Mode, 8));
		}

		[TestMethod]
		public async Task MaxDeploymentsExceededRemovesArchiveRefAsync()
		{
			const int MaxDeployments = 2;

			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control", MaxDeployments = MaxDeployments });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);

			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			List<ToolDeploymentId> deploymentIds = new List<ToolDeploymentId>();
			for (int idx = 0; idx < MaxDeployments + 1; idx++)
			{
				using MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync($"file-{idx}.txt", $"content-{idx}"));
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = $"{idx + 1}.0" }, stream, CancellationToken.None));
				deploymentIds.Add(tool.Deployments[^1].Id);

				// Build each archive before the next deployment is created, so that the oldest deployment is
				// pruned while it has an archive to clean up
				tool = await BuildArchivesAsync();
			}

			IStorageBackend storageBackend = tool.GetStorageBackend();

			// The oldest deployment was popped, so its archive ref should no longer anchor the blob
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deploymentIds[0])));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deploymentIds[0], "zip")));

			foreach (ToolDeploymentId retainedId in deploymentIds.Skip(1))
			{
				Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, retainedId)));
				Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, retainedId, "zip")));
			}
		}

		[TestMethod]
		public async Task MaxDeploymentsExceededBeforeArchiveIsBuiltRemovesNothingAsync()
		{
			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control", MaxDeployments = 1 });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);

			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			// Both deployments are created before the service gets a chance to run, so the first one is pruned
			// while its archive is still pending and must never gain one
			List<ToolDeploymentId> deploymentIds = new List<ToolDeploymentId>();
			for (int idx = 0; idx < 2; idx++)
			{
				using MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync($"file-{idx}.txt", $"content-{idx}"));
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = $"{idx + 1}.0" }, stream, CancellationToken.None));
				deploymentIds.Add(tool.Deployments[^1].Id);
			}

			tool = await BuildArchivesAsync();
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.AreEqual(deploymentIds[1], tool.Deployments[0].Id);

			IStorageBackend storageBackend = tool.GetStorageBackend();
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deploymentIds[0])));
			Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deploymentIds[1])));
		}

		[TestMethod]
		public async Task ReducingMaxDeploymentsRemovesAllPrunedArchiveRefsAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			List<ToolDeploymentId> deploymentIds = new List<ToolDeploymentId>();
			for (int idx = 0; idx < 3; idx++)
			{
				using MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync($"file-{idx}.txt", $"content-{idx}"));
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = $"{idx + 1}.0" }, stream, CancellationToken.None));
				deploymentIds.Add(tool.Deployments[^1].Id);
				tool = await BuildArchivesAsync();
			}

			// Reducing the limit below the current count makes a single creation prune several deployments.
			// Every pruned deployment must have its own ref removed, rather than repeatedly removing the oldest one.
			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control", MaxDeployments = 1 });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);

			tool = Deref(await collection.GetAsync(_toolId));
			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("latest.txt", "latest")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "4.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			Assert.AreEqual(1, tool.Deployments.Count);
			IStorageBackend storageBackend = tool.GetStorageBackend();
			foreach (ToolDeploymentId deploymentId in deploymentIds)
			{
				Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deploymentId)));
			}
			Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, tool.Deployments[0].Id)));
		}

		[TestMethod]
		public async Task CancellingDeploymentRemovesRefsAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			IStorageBackend storageBackend = tool.GetStorageBackend();
			Assert.IsNotNull(await storageBackend.TryReadRefAsync(deployment.RefName));
			Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id)));
			Assert.IsNotNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));

			Assert.IsNull(await deployment.UpdateAsync(ToolDeploymentState.Cancelled));

			Assert.IsNull(await storageBackend.TryReadRefAsync(deployment.RefName));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id)));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));
		}

		[TestMethod]
		public async Task CancellingDeploymentBeforeArchiveIsBuiltRemovesRefsAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			// Cancel while the archive is still pending, then let the service run. A deployment which is already
			// gone must not leave an anchored archive ref behind, since nothing would ever remove it.
			IToolDeployment deployment = tool.Deployments[^1];
			Assert.IsNull(await deployment.UpdateAsync(ToolDeploymentState.Cancelled));

			tool = await BuildArchivesAsync();
			Assert.AreEqual(0, tool.Deployments.Count);

			IStorageBackend storageBackend = tool.GetStorageBackend();
			Assert.IsNull(await storageBackend.TryReadRefAsync(deployment.RefName));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id)));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));
		}

		[TestMethod]
		public async Task ArchiveHandlesNestedAndLongPathsAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			// Longer than the 100 character limit of the classic tar name field, so this only round-trips if the
			// archive is written in a format which supports extended names
			const string LongPath = "bin/subdir/deeply/nested/path/that/is/quite/long/for/pax/testing/purposes/well/beyond/the/classic/ustar/one-hundred/character/limit/payload.bin";

			byte[] zipData = await CreateZipFileDataAsync([
				("run.sh", "#!/bin/sh\necho hi\n", true),
				("docs/readme.txt", "documentation", false),
				(LongPath, "payload", false),
			]);

			using (MemoryStream stream = new MemoryStream(zipData))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			byte[] archiveData = await tool.GetStorageBackend().ReadBytesAsync(GetPrecomputedBlob(deployment).Locator);

			List<TarEntryInfo> entries = await ReadArchiveAsync(archiveData);
			Assert.AreEqual(3, entries.Count);
			Assert.AreEqual("documentation", Encoding.UTF8.GetString(entries.First(x => x.Name == "docs/readme.txt").Data));
			Assert.AreEqual("payload", Encoding.UTF8.GetString(entries.First(x => x.Name == LongPath).Data));
		}

		[TestMethod]
		public async Task ArchiveIsDeterministicAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			// Identical input must produce an identical archive, so that the persisted hash is a stable
			// description of the content rather than of when it happened to be built
			byte[] zipData = await CreateZipFileDataAsync([("run.sh", "#!/bin/sh", true), ("docs/readme.txt", "documentation", false)]);

			for (int idx = 0; idx < 2; idx++)
			{
				using MemoryStream stream = new MemoryStream(zipData);
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = $"{idx + 1}.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();
			Assert.AreEqual(2, tool.Deployments.Count);
			Assert.AreEqual(GetPrecomputedBlob(tool.Deployments[0]).Hash, GetPrecomputedBlob(tool.Deployments[1]).Hash);
		}

		[TestMethod]
		public async Task RepeatedPassesLeaveExistingArchivesAloneAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();
			PrecomputedToolBlob archive = GetPrecomputedBlob(tool.Deployments[^1]);

			// A deployment which already has an archive must not be rebuilt on every pass
			tool = await BuildArchivesAsync();
			Assert.AreEqual(archive, GetPrecomputedBlob(tool.Deployments[^1]));
			Assert.IsNotNull(await tool.GetStorageBackend().TryReadRefAsync(GetArchiveRefName(tool.Id, tool.Deployments[^1].Id)));
		}

		[TestMethod]
		public async Task ArchiveHandlesEmptyAndZeroLengthFilesAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync([("empty.txt", "", false), ("nonempty.txt", "x", false)])))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			byte[] archiveData = await tool.GetStorageBackend().ReadBytesAsync(GetPrecomputedBlob(deployment).Locator);

			List<TarEntryInfo> entries = await ReadArchiveAsync(archiveData);
			Assert.AreEqual(2, entries.Count);
			Assert.AreEqual(0, entries.First(x => x.Name == "empty.txt").Data.Length);
			Assert.AreEqual(1, entries.First(x => x.Name == "nonempty.txt").Data.Length);
		}

		[TestMethod]
		public async Task PendingDeploymentIsNotSelectedAsync()
		{
			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			ToolDeploymentId firstId = tool.Deployments[^1].Id;

			tool = await CreateDeploymentAsync("2.0");
			ToolDeploymentId secondId = tool.Deployments[^1].Id;
			Assert.AreEqual(ToolDeploymentPreparation.Pending, tool.Deployments[^1].Preparation);
			Assert.AreEqual(ToolDeploymentState.Paused, tool.Deployments[^1].State);

			// Every selector keeps returning the previous deployment, including phase zero
			DateTime utcNow = ServiceProvider.GetRequiredService<FakeClock>().UtcNow;
			Assert.AreEqual(firstId, tool.GetCurrentDeployment(0.0, utcNow)!.Id);
			Assert.AreEqual(firstId, tool.GetCurrentDeployment(0.5, utcNow)!.Id);
			Assert.AreEqual(firstId, tool.GetCurrentDeployment(1.0, utcNow)!.Id);
			Assert.AreEqual(firstId, tool.GetLatestReadyDeployment()!.Id);

			tool = await BuildArchivesAsync();
			Assert.AreEqual(secondId, tool.GetCurrentDeployment(0.0, utcNow)!.Id);
			Assert.AreEqual(secondId, tool.GetCurrentDeployment(1.0, utcNow)!.Id);
			Assert.AreEqual(secondId, tool.GetLatestReadyDeployment()!.Id);
		}

		[TestMethod]
		public async Task FirstDeploymentIsNotSelectedUntilReadyAsync()
		{
			ITool tool = await CreateDeploymentAsync("1.0");

			DateTime utcNow = ServiceProvider.GetRequiredService<FakeClock>().UtcNow;
			Assert.IsNull(tool.GetCurrentDeployment(0.0, utcNow));
			Assert.IsNull(tool.GetCurrentDeployment(1.0, utcNow));
			Assert.IsNull(tool.GetLatestReadyDeployment());

			tool = await BuildArchivesAsync();
			Assert.IsNotNull(tool.GetCurrentDeployment(0.0, utcNow));
		}

		[TestMethod]
		public async Task RolloutStartsWhenReadyAsync()
		{
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();

			ITool tool = await CreateDeploymentAsync("1.0", duration: TimeSpan.FromMinutes(10.0));
			Assert.IsNull(tool.Deployments[^1].StartedAt);

			// Time spent waiting to be prepared does not count towards the rollout
			await clock.AdvanceAsync(TimeSpan.FromMinutes(7.0));
			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			Assert.IsNotNull(deployment.StartedAt);
			Assert.IsTrue(Math.Abs((deployment.StartedAt.Value - clock.UtcNow).TotalSeconds) < 1.0);
			Assert.AreEqual(ToolDeploymentState.Active, deployment.State);
			Assert.AreEqual(0.0, deployment.GetProgressValue(clock.UtcNow), 0.01);

			await clock.AdvanceAsync(TimeSpan.FromMinutes(5.0));
			Assert.AreEqual(0.5, deployment.GetProgressValue(clock.UtcNow), 0.001);
		}

		[TestMethod]
		public async Task PauseDuringPreparationKeepsDeploymentPausedAsync()
		{
			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			ToolDeploymentId firstId = tool.Deployments[^1].Id;

			tool = await CreateDeploymentAsync("2.0");
			IToolDeployment deployment = Deref(await tool.Deployments[^1].UpdateAsync(ToolDeploymentState.Paused));
			Assert.AreEqual(ToolDeploymentPreparation.Pending, deployment.Preparation);

			tool = await BuildArchivesAsync();
			deployment = tool.Deployments[^1];
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.AreEqual(ToolDeploymentState.Paused, deployment.State);
			Assert.IsNull(deployment.StartedAt);

			// A ready deployment which has not started rolling out serves no phase, not even zero
			DateTime utcNow = ServiceProvider.GetRequiredService<FakeClock>().UtcNow;
			Assert.AreEqual(firstId, tool.GetCurrentDeployment(0.0, utcNow)!.Id);

			deployment = Deref(await deployment.UpdateAsync(ToolDeploymentState.Active));
			tool = Deref(await ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(_toolId));
			Assert.AreEqual(deployment.Id, tool.GetCurrentDeployment(1.0, utcNow)!.Id);
		}

		[TestMethod]
		public async Task ActivatingBeforeReadyConflictsAsync()
		{
			ITool tool = await CreateDeploymentAsync("1.0", createPaused: true);
			IToolDeployment deployment = tool.Deployments[^1];

			await Assert.ThrowsExactlyAsync<ToolDeploymentConflictException>(() => deployment.UpdateAsync(ToolDeploymentState.Active));
			await Assert.ThrowsExactlyAsync<ToolDeploymentConflictException>(() => deployment.UpdateAsync(ToolDeploymentState.Complete));

			tool = await BuildArchivesAsync();
			Assert.AreEqual(ToolDeploymentState.Paused, tool.Deployments[^1].State);
		}

		[TestMethod]
		public async Task OlderDeploymentReadyLaterDoesNotDisplaceNewerAsync()
		{
			await CreateDeploymentAsync("1.0");
			ITool tool = await CreateDeploymentAsync("2.0");
			ToolDeploymentId newerId = tool.Deployments[^1].Id;

			// Both are prepared in one pass, and the older deployment is committed last
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			tool = await BuildArchivesAsync();
			Assert.IsTrue(tool.Deployments.All(x => x.IsReady()));

			await clock.AdvanceAsync(TimeSpan.FromMinutes(1.0));
			Assert.AreEqual(newerId, tool.GetCurrentDeployment(0.5, clock.UtcNow)!.Id);
			Assert.AreEqual(newerId, tool.GetLatestReadyDeployment()!.Id);
		}

		[TestMethod]
		public async Task MaxDeploymentsOneKeepsServingDeploymentAsync()
		{
			await SetToolConfigAsync(new ToolConfig(_toolId) { Name = "UnrealGameSync", MaxDeployments = 1 });

			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			ToolDeploymentId firstId = tool.Deployments[^1].Id;

			// Uploading a replacement must not remove the only deployment clients can download
			tool = await CreateDeploymentAsync("2.0", duration: TimeSpan.FromMinutes(10.0));
			ToolDeploymentId secondId = tool.Deployments[^1].Id;
			Assert.AreEqual(2, tool.Deployments.Count);

			// Once ready, the replacement rolls out gradually, so the previous deployment is still serving
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			tool = await BuildArchivesAsync();
			Assert.AreEqual(2, tool.Deployments.Count);
			await clock.AdvanceAsync(TimeSpan.FromMinutes(5.0));
			Assert.AreEqual(firstId, tool.GetCurrentDeployment(0.9, clock.UtcNow)!.Id);
			Assert.AreEqual(secondId, tool.GetCurrentDeployment(0.1, clock.UtcNow)!.Id);

			// After the rollout completes the previous deployment is pruned by the next pass
			await clock.AdvanceAsync(TimeSpan.FromMinutes(10.0));
			tool = await BuildArchivesAsync();
			Assert.AreEqual(1, tool.Deployments.Count);
			Assert.AreEqual(secondId, tool.Deployments[0].Id);
			Assert.IsNull(await tool.GetStorageBackend().TryReadRefAsync(GetArchiveRefName(tool.Id, firstId)));
		}

		[TestMethod]
		public async Task StagedDeploymentWaitingForActivationIsNotPrunedAsync()
		{
			await SetToolConfigAsync(new ToolConfig(_toolId) { Name = "UnrealGameSync", MaxDeployments = 1 });

			await CreateDeploymentAsync("1.0");
			await BuildArchivesAsync();

			ITool tool = await CreateDeploymentAsync("2.0", createPaused: true);
			ToolDeploymentId stagedId = tool.Deployments[^1].Id;

			await BuildArchivesAsync();
			tool = await BuildArchivesAsync();
			Assert.AreEqual(2, tool.Deployments.Count);
			Assert.AreEqual(stagedId, tool.Deployments[^1].Id);
		}

		[TestMethod]
		public async Task StagedDeploymentLimitRejectsUploadsAsync()
		{
			await SetToolConfigAsync(new ToolConfig(_toolId) { Name = "UnrealGameSync", MaxStagedDeployments = 2 });

			await CreateDeploymentAsync("1.0");
			ITool tool = await CreateDeploymentAsync("2.0");

			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync("test.txt", "3.0")))
			{
				await Assert.ThrowsExactlyAsync<ToolDeploymentConflictException>(() => tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "3.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();
			Assert.AreEqual(2, tool.Deployments.Count);
			await CreateDeploymentAsync("3.0");
		}

		[TestMethod]
		public async Task PrecomputedZipMatchesZipBuiltOnTheFlyAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			byte[] zipData = await CreateZipFileDataAsync([("run.sh", "#!/bin/sh", true), ("docs/readme.txt", "documentation", false), ("empty.txt", "", false)]);
			using (MemoryStream stream = new MemoryStream(zipData))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = await BuildArchivesAsync();
			IToolDeployment deployment = tool.Deployments[^1];
			PrecomputedToolBlob zip = GetPrecomputedZip(deployment);

			// The recorded hash and length must describe exactly the bytes that were stored
			byte[] storedData = await tool.GetStorageBackend().ReadBytesAsync(zip.Locator);
			Assert.AreEqual(zip.Length, (long)storedData.Length);
			Assert.AreEqual(zip.Hash, IoHash.Compute(storedData));

			// Agents must get exactly what they got before precomputed zips existed: the same entries, content and
			// modes, which the same bytes guarantee
			byte[] onTheFlyData = await ReadAllAsync(deployment.Content.AsZipStream());
			Assert.IsTrue(storedData.AsSpan().SequenceEqual(onTheFlyData));

			using ZipArchive archive = new ZipArchive(new MemoryStream(storedData), ZipArchiveMode.Read);
			CollectionAssert.AreEquivalent(new[] { "run.sh", "docs/readme.txt", "empty.txt" }, archive.Entries.Select(x => x.FullName).ToArray());
			Assert.AreEqual("775", Convert.ToString((archive.GetEntry("run.sh")!.ExternalAttributes >> 16) & 0x1ff, 8));
			Assert.AreEqual("664", Convert.ToString((archive.GetEntry("docs/readme.txt")!.ExternalAttributes >> 16) & 0x1ff, 8));

			// The zip is anchored like the tar archive
			HashedBlobRefValue? target = await tool.GetStorageBackend().TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip"));
			Assert.IsNotNull(target);
			Assert.AreEqual(zip.Locator, target.Locator);
			Assert.AreEqual(zip.Hash, target.Hash);
		}

		[TestMethod]
		public async Task ZipDownloadIsServedFromPrecomputedZipAsync()
		{
			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			IToolDeployment deployment = tool.Deployments[^1];

			// A zip built on the fly has the same bytes, so mark the stored one to tell them apart
			await WriteBlobAsync(tool, GetPrecomputedZip(deployment).Locator, [1, 2, 3]);
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await ReadAllAsync(await deployment.OpenZipStreamAsync(CancellationToken.None)));
		}

		[TestMethod]
		public async Task DisabledPrecomputedZipsAreBuiltOnTheFlyAsync()
		{
			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			IToolDeployment deployment = tool.Deployments[^1];

			// The kill switch must take effect for a deployment which already has a precomputed zip, even a broken one
			await WriteBlobAsync(tool, GetPrecomputedZip(deployment).Locator, [1, 2, 3]);
			ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value.EnablePrecomputedToolZips = false;

			using ZipArchive archive = new ZipArchive(new MemoryStream(await ReadAllAsync(await deployment.OpenZipStreamAsync(CancellationToken.None))), ZipArchiveMode.Read);
			Assert.AreEqual("file-1.0.txt", archive.Entries.Single().FullName);
		}

		[TestMethod]
		public async Task DisabledPrecomputedZipsDoNotHoldBackPublishingAsync()
		{
			ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value.EnablePrecomputedToolZips = false;

			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.IsNotNull(((IToolDeploymentInternal)deployment).PrecomputedBlob);
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
		}

		[TestMethod]
		public async Task FailedZipBuildKeepsDeploymentPendingAsync()
		{
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			ToolCollection toolCollection = ServiceProvider.GetRequiredService<ToolCollection>();
			toolCollection.OnArchiveSpooledAsync = (format, _) => (format == ToolArchiveFormat.Zip) ? throw new InvalidOperationException("Simulated failure") : Task.CompletedTask;

			ITool tool = await CreateDeploymentAsync("1.0");
			tool = await BuildArchivesAsync();

			// The tar archive is kept, but the deployment is not published without its zip
			IToolDeployment deployment = tool.Deployments[^1];
			Assert.IsNotNull(((IToolDeploymentInternal)deployment).PrecomputedBlob);
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
			Assert.AreEqual(ToolDeploymentPreparation.Pending, deployment.Preparation);
			Assert.IsNull(deployment.StartedAt);
			Assert.IsNull(tool.GetCurrentDeployment(0.0, clock.UtcNow));
			Assert.IsNull(await tool.GetStorageBackend().TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));

			// Once a later attempt succeeds, only the zip is built and the deployment is published
			toolCollection.OnArchiveSpooledAsync = (format, _) => (format == ToolArchiveFormat.TarZstd) ? throw new InvalidOperationException("Tar archive must not be rebuilt") : Task.CompletedTask;
			await clock.AdvanceAsync(TimeSpan.FromMinutes(10.0));
			tool = await BuildArchivesAsync();

			deployment = tool.Deployments[^1];
			Assert.IsNotNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.AreEqual(deployment.Id, tool.GetCurrentDeployment(0.0, clock.UtcNow)!.Id);
		}

		[TestMethod]
		public async Task DisablingPrecomputedZipsPublishesDeploymentWaitingForZipAsync()
		{
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			ServiceProvider.GetRequiredService<ToolCollection>().OnArchiveSpooledAsync = (format, _) => (format == ToolArchiveFormat.Zip) ? throw new InvalidOperationException("Simulated failure") : Task.CompletedTask;

			await CreateDeploymentAsync("1.0");
			ITool tool = await BuildArchivesAsync();
			Assert.AreEqual(ToolDeploymentPreparation.Pending, tool.Deployments[^1].Preparation);

			// The deployment already has its tar archive, so the kill switch leaves nothing to build, only to publish
			ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value.EnablePrecomputedToolZips = false;
			await clock.AdvanceAsync(TimeSpan.FromMinutes(10.0));
			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
			Assert.AreEqual(deployment.Id, tool.GetCurrentDeployment(0.0, clock.UtcNow)!.Id);
		}

		[TestMethod]
		public async Task FailedZipVerificationKeepsDeploymentPendingAsync()
		{
			// Swap the spooled zip for one of different content, as a stand-in for any defect in building it
			byte[] otherZipData = await CreateZipFileDataAsync("file-1.0.txt", "other content");
			ServiceProvider.GetRequiredService<ToolCollection>().OnArchiveSpooledAsync = async (format, stream) =>
			{
				if (format == ToolArchiveFormat.Zip)
				{
					stream.SetLength(0);
					await stream.WriteAsync(otherZipData);
				}
			};

			ITool tool = await CreateDeploymentAsync("1.0");
			tool = await BuildArchivesAsync();

			IToolDeployment deployment = tool.Deployments[^1];
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
			Assert.AreEqual(ToolDeploymentPreparation.Pending, deployment.Preparation);
			Assert.IsNull(await tool.GetStorageBackend().TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));
		}

		[TestMethod]
		public async Task VerifyZipRejectsMismatchesAsync()
		{
			ITool tool = Deref(await ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(_toolId));
			using (MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync([("run.sh", "#!/bin/sh", true), ("docs/readme.txt", "documentation", false)])))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}
			IBlobRef<DirectoryNode> content = tool.Deployments[^1].Content;

			const int Executable = 0b_111_111_101;
			const int Regular = 0b_110_110_100;

			await ToolCollection.VerifyZipAsync(new MemoryStream(CreateZip([("run.sh", "#!/bin/sh", Executable), ("docs/readme.txt", "documentation", Regular)])), content, CancellationToken.None);

			byte[][] badZips =
			[
				CreateZip([("run.sh", "#!/bin/sh", Regular), ("docs/readme.txt", "documentation", Regular)]), // Missing executable bit
				CreateZip([("run.sh", "#!/bin/sh", Executable), ("docs/readme.txt", "documentation", Executable)]), // Unexpected executable bit
				CreateZip([("run.sh", "#!/bin/sh", Executable)]), // Missing file
				CreateZip([("run.sh", "#!/bin/sh", Executable), ("docs/readme.txt", "documentation", Regular), ("extra.txt", "", Regular)]), // Extra file
				CreateZip([("run.sh", "#!/bin/sh", Executable), ("docs/readme.txt", "Documentation", Regular)]), // Same length, different content
				CreateZip([("run.sh", "#!/bin/sh", Executable), ("docs/readme.txt", "documentation!", Regular)]), // Different length
				CreateZip([("run.sh", "#!/bin/sh", Executable), ("readme.txt", "documentation", Regular)]), // Wrong path
			];
			foreach (byte[] badZip in badZips)
			{
				await Assert.ThrowsExactlyAsync<InvalidDataException>(() => ToolCollection.VerifyZipAsync(new MemoryStream(badZip), content, CancellationToken.None));
			}
		}

		[TestMethod]
		public async Task PublishedDeploymentGetsZipBackfilledAsync()
		{
			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			ToolsServerConfig serverConfig = ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value;

			// Stands in for a deployment published before precomputed zips existed
			serverConfig.EnablePrecomputedToolZips = false;
			await CreateDeploymentAsync("1.0", duration: TimeSpan.FromMinutes(10.0));
			ITool tool = await BuildArchivesAsync();
			IToolDeployment deployment = tool.Deployments[^1];
			DateTime? startedAt = deployment.StartedAt;
			Assert.IsNotNull(startedAt);
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedZip);

			serverConfig.EnablePrecomputedToolZips = true;
			await clock.AdvanceAsync(TimeSpan.FromMinutes(2.0));
			tool = await BuildArchivesAsync();

			// Backfilling must leave readiness and the rollout alone
			deployment = tool.Deployments[^1];
			Assert.IsNotNull(((IToolDeploymentInternal)deployment).PrecomputedZip);
			Assert.AreEqual(ToolDeploymentPreparation.Ready, deployment.Preparation);
			Assert.AreEqual(startedAt, deployment.StartedAt);
			Assert.AreEqual(ToolDeploymentState.Active, deployment.State);
			Assert.AreEqual(0.2, deployment.GetProgressValue(clock.UtcNow), 0.01);

			// Zip downloads are served from the backfilled zip from now on
			await WriteBlobAsync(tool, GetPrecomputedZip(deployment).Locator, [1, 2, 3]);
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await ReadAllAsync(await deployment.OpenZipStreamAsync(CancellationToken.None)));
		}

		[TestMethod]
		public async Task PendingDeploymentIsBuiltBeforeBackfillAsync()
		{
			ToolsServerConfig serverConfig = ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value;

			serverConfig.EnablePrecomputedToolZips = false;
			await CreateDeploymentAsync("1.0");
			await CreateDeploymentAsync("2.0");
			await BuildArchivesAsync();
			serverConfig.EnablePrecomputedToolZips = true;

			ITool tool = await CreateDeploymentAsync("3.0");

			IReadOnlyList<ToolDeploymentRef> deploymentRefs = await ServiceProvider.GetRequiredService<ToolCollection>().FindDeploymentsWithoutArchivesAsync(CancellationToken.None);
			CollectionAssert.AreEqual(new[] { tool.Deployments[2].Id, tool.Deployments[1].Id, tool.Deployments[0].Id }, deploymentRefs.Select(x => x.DeploymentId).ToArray());
		}

		[TestMethod]
		public async Task CancellingDeploymentDuringZipBuildRemovesRefsAsync()
		{
			ITool tool = await CreateDeploymentAsync("1.0");
			IToolDeployment deployment = tool.Deployments[^1];

			// The tar archive has already been anchored by the time the zip is built
			ServiceProvider.GetRequiredService<ToolCollection>().OnArchiveSpooledAsync = async (format, _) =>
			{
				if (format == ToolArchiveFormat.Zip)
				{
					Assert.IsNull(await deployment.UpdateAsync(ToolDeploymentState.Cancelled));
				}
			};

			tool = await BuildArchivesAsync();
			Assert.AreEqual(0, tool.Deployments.Count);

			IStorageBackend storageBackend = tool.GetStorageBackend();
			Assert.IsNull(await storageBackend.TryReadRefAsync(deployment.RefName));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id)));
			Assert.IsNull(await storageBackend.TryReadRefAsync(GetArchiveRefName(tool.Id, deployment.Id, "zip")));
		}

		static async Task WriteBlobAsync(ITool tool, BlobLocator locator, byte[] data)
		{
			using MemoryStream stream = new MemoryStream(data);
			await tool.GetStorageBackend().WriteBlobAsync(locator, stream, Array.Empty<BlobLocator>());
		}

		static async Task<byte[]> ReadAllAsync(Stream stream)
		{
			await using (stream)
			{
				using MemoryStream target = new MemoryStream();
				await stream.CopyToAsync(target);
				return target.ToArray();
			}
		}

		static byte[] CreateZip(IEnumerable<(string Name, string Data, int Mode)> files)
		{
			using MemoryStream stream = new MemoryStream();
			using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Create))
			{
				foreach ((string name, string data, int mode) in files)
				{
					ZipArchiveEntry entry = archive.CreateEntry(name);
					entry.ExternalAttributes = mode << 16;
					using Stream entryStream = entry.Open();
					entryStream.Write(Encoding.UTF8.GetBytes(data));
				}
			}
			return stream.ToArray();
		}

		async Task<ITool> CreateDeploymentAsync(string version, TimeSpan duration = default, bool createPaused = false)
		{
			ITool tool = Deref(await ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(_toolId));
			using MemoryStream stream = new MemoryStream(await CreateZipFileDataAsync($"file-{version}.txt", $"content-{version}"));
			return Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = version, Duration = duration, CreatePaused = createPaused }, stream, CancellationToken.None));
		}

		async Task SetToolConfigAsync(ToolConfig toolConfig)
		{
			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(toolConfig);

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);
		}

		/// <summary>
		/// Runs the background service which builds precomputed archives, then re-reads the tool. Archives are
		/// no longer created as part of publishing a deployment, and a tool object is a snapshot of the document
		/// as it was when it was read.
		/// </summary>
		async Task<ITool> BuildArchivesAsync()
		{
			await ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);
			return Deref(await ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(_toolId));
		}

		static RefName GetArchiveRefName(ToolId toolId, ToolDeploymentId deploymentId, string suffix = "tar.zst")
			=> new RefName($"{toolId}/{deploymentId}/{suffix}");

		static PrecomputedToolBlob GetPrecomputedBlob(IToolDeployment deployment)
			=> ((IToolDeploymentInternal)deployment).PrecomputedBlob!.Value;

		static PrecomputedToolBlob GetPrecomputedZip(IToolDeployment deployment)
			=> ((IToolDeploymentInternal)deployment).PrecomputedZip!.Value;

		internal record struct TarEntryInfo(string Name, UnixFileMode Mode, byte[] Data);

		internal static async Task<List<TarEntryInfo>> ReadArchiveAsync(byte[] archiveData)
		{
			List<TarEntryInfo> entries = new List<TarEntryInfo>();

			using MemoryStream inputStream = new MemoryStream(archiveData);
			await using DecompressionStream decompressionStream = new DecompressionStream(inputStream);
			await using TarReader reader = new TarReader(decompressionStream);

			for (TarEntry? entry = await reader.GetNextEntryAsync(); entry != null; entry = await reader.GetNextEntryAsync())
			{
				using MemoryStream entryData = new MemoryStream();
				if (entry.DataStream != null)
				{
					await entry.DataStream.CopyToAsync(entryData);
				}
				entries.Add(new TarEntryInfo(entry.Name, entry.Mode, entryData.ToArray()));
			}

			return entries;
		}

		public static Task<byte[]> CreateZipFileDataAsync(string fileName, string fileData)
			=> CreateZipFileDataAsync([(fileName, fileData, false)]);

		public static async Task<byte[]> CreateZipFileDataAsync(IEnumerable<(string Name, string Data, bool Executable)> files)
		{
			using MemoryStream stream = new();
			using (ZipArchive archive = new(stream, ZipArchiveMode.Create))
			{
				foreach ((string name, string data, bool executable) in files)
				{
					ZipArchiveEntry entry = archive.CreateEntry(name);
					if (executable)
					{
						entry.ExternalAttributes |= 0b_111_111_101 << 16;
					}

					await using (Stream entryStream = await entry.OpenAsync())
					{
						await entryStream.WriteAsync(Encoding.UTF8.GetBytes(data));
					}
				}
			}
			return stream.ToArray();
		}
	}

	/// <summary>
	/// Verifies that deployments are refused when they could never be prepared
	/// </summary>
	[TestClass]
	public class ToolArchiveDisabledTests : ServerTestSetup
	{
		readonly ToolId _toolId = new ToolId("ugs");

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);
			services.Configure<ToolsServerConfig>(x => x.EnablePrecomputedToolBlobs = false);
		}

		[TestInitialize]
		public async Task AddPluginsAsync()
		{
			AddPlugin<StoragePlugin>();
			AddPlugin<ToolsPlugin>();

			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control" });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);
		}

		[TestMethod]
		public async Task DeploymentIsRejectedAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await ToolTests.CreateZipFileDataAsync("test.txt", "hello world")))
			{
				await Assert.ThrowsExactlyAsync<ToolDeploymentConflictException>(() => tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			tool = Deref(await collection.GetAsync(_toolId));
			Assert.AreEqual(0, tool.Deployments.Count);
		}
	}

	/// <summary>
	/// Verifies that a deployment whose archive cannot be built is never published
	/// </summary>
	[TestClass]
	public class ToolArchiveFailureTests : ServerTestSetup
	{
		readonly ToolId _toolId = new ToolId("ugs");

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);

			// Deliberately invalid, to force archive creation to throw
			services.Configure<ToolsServerConfig>(x => x.PrecomputedToolBlobWorkers = -1);
		}

		[TestInitialize]
		public async Task AddPluginsAsync()
		{
			AddPlugin<StoragePlugin>();
			AddPlugin<ToolsPlugin>();

			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Clear();
			storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Clear();
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

			ToolsConfig toolsConfig = new ToolsConfig();
			toolsConfig.Tools.Add(new ToolConfig(_toolId) { Name = "UnrealGameSync", Description = "Tool for syncing content from source control" });

			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.AddStorageConfig(storageConfig);
			globalConfig.Plugins.AddToolsConfig(toolsConfig);
			await SetConfigAsync(globalConfig);
		}

		[TestMethod]
		public async Task DeploymentIsNotPublishedWithoutArchiveAsync()
		{
			IToolCollection collection = ServiceProvider.GetRequiredService<IToolCollection>();
			ITool tool = Deref(await collection.GetAsync(_toolId));

			using (MemoryStream stream = new MemoryStream(await ToolTests.CreateZipFileDataAsync("test.txt", "hello world")))
			{
				tool = Deref(await tool.CreateDeploymentAsync(new ToolDeploymentConfig { Version = "1.0" }, stream, CancellationToken.None));
			}

			FakeClock clock = ServiceProvider.GetRequiredService<FakeClock>();
			await ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);
			tool = Deref(await collection.GetAsync(_toolId));

			Assert.AreEqual(1, tool.Deployments.Count);
			IToolDeployment deployment = tool.Deployments[^1];
			Assert.IsNull(((IToolDeploymentInternal)deployment).PrecomputedBlob);
			Assert.AreEqual(ToolDeploymentPreparation.Pending, deployment.Preparation);
			Assert.IsNull(deployment.StartedAt);
			Assert.IsNull(tool.GetCurrentDeployment(0.0, clock.UtcNow));

			// The deployment content itself must still be intact, ready for a later attempt
			using Stream dataStream = await deployment.OpenZipStreamAsync(CancellationToken.None);
			using ZipArchive archive = new ZipArchive(dataStream, ZipArchiveMode.Read);
			Assert.AreEqual("test.txt", archive.Entries.First().Name);
		}
	}
}
