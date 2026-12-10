// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Perforce.Fixture;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using JobDriver.Execution;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using SyncOptions = JobDriver.Execution.SyncOptions;

namespace JobDriver.Tests.Execution;

[TestClass]
public class ConformDispatchTest
{
	[TestMethod]
	public void IsManagedWorkspace_ClassifiesByMaterializerName()
	{
		// No materializer named (or the explicit ManagedWorkspace name) -> ManagedWorkspace path
		Assert.IsTrue(ConformExecutor.IsManagedWorkspace(""));
		Assert.IsTrue(ConformExecutor.IsManagedWorkspace("useHaveTable=false"));
		Assert.IsTrue(ConformExecutor.IsManagedWorkspace("name=managedWorkspace"));
		Assert.IsTrue(ConformExecutor.IsManagedWorkspace("name=ManagedWorkspace&numParallelSyncThreads=4"));

		// Any other named materializer resolves through the factory list
		Assert.IsFalse(ConformExecutor.IsManagedWorkspace("name=perforce"));
		Assert.IsFalse(ConformExecutor.IsManagedWorkspace("name=Perforce&syncThreads=8"));
		Assert.IsFalse(ConformExecutor.IsManagedWorkspace("name=Lore&branch=main"));
		Assert.IsFalse(ConformExecutor.IsManagedWorkspace("?name=Lore&branch=main&repository=Foo"));
	}
}

[TestClass]
public class ConformOrphanedDirectoryTest
{
	/// <summary>
	/// A materializer factory that also handles orphaned directories, answering per directory name
	/// </summary>
	sealed class FakeOrphanHandler(Dictionary<string, OrphanedDirectoryAction> actions, string? throwFor = null) : IWorkspaceMaterializerFactory, IOrphanedWorkspaceHandler
	{
		public List<string> Asked { get; } = [];

		public Task<IWorkspaceMaterializer?> CreateMaterializerAsync(string name, RpcAgentWorkspace workspaceInfo, EpicGames.Core.DirectoryReference workingDir, bool forAutoSdk = false, CancellationToken cancellationToken = default)
			=> Task.FromResult<IWorkspaceMaterializer?>(null);

		public Task<OrphanedDirectoryAction> ReleaseOrphanedDirectoryAsync(EpicGames.Core.DirectoryReference directory, ILogger logger, CancellationToken cancellationToken)
		{
			string name = directory.GetDirectoryName();
			Asked.Add(name);
			if (name == throwFor)
			{
				throw new InvalidOperationException("cannot inspect");
			}
			return Task.FromResult(actions.TryGetValue(name, out OrphanedDirectoryAction action) ? action : OrphanedDirectoryAction.NotHandled);
		}
	}

	[TestMethod]
	public async Task ReleaseOrphanedDirectories_KeepsWhatHandlersCannotReleaseAsync()
	{
		EpicGames.Core.DirectoryReference workingDir = new(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "ConformOrphanTest_" + Guid.NewGuid().ToString("N")));
		try
		{
			foreach (string name in new[] { "Claimed", "Mounted", "Released", "Plain", "Broken" })
			{
				EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(workingDir, name));
			}

			FakeOrphanHandler handler = new(new Dictionary<string, OrphanedDirectoryAction>
			{
				["Mounted"] = OrphanedDirectoryAction.Keep,
				["Released"] = OrphanedDirectoryAction.Released,
			}, throwFor: "Broken");
			List<IWorkspaceMaterializerFactory> factories = [handler];
			List<EpicGames.Core.DirectoryReference> claimed = [EpicGames.Core.DirectoryReference.Combine(workingDir, "Claimed")];

			List<EpicGames.Core.DirectoryReference> keep = await ConformExecutor.ReleaseOrphanedDirectoriesAsync(factories, workingDir, claimed, Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, CancellationToken.None);

			CollectionAssert.AreEquivalent(new[] { "Mounted", "Broken" }, keep.Select(x => x.GetDirectoryName()).ToArray(), "A directory a handler keeps, or failed to inspect, survives conform");
			CollectionAssert.DoesNotContain(handler.Asked, "Claimed", "Directories a workspace claims are never offered");
		}
		finally
		{
			if (EpicGames.Core.DirectoryReference.Exists(workingDir))
			{
				EpicGames.Core.DirectoryReference.Delete(workingDir, true);
			}
		}
	}

	[TestMethod]
	public async Task ReleaseOrphanedDirectories_GuardFileKeepsDirectoryWithoutItsDriverAsync()
	{
		// Conform runs the driver of the workspaces the agent is moving to; the one that can release an
		// orphaned directory may not be loaded, so the guard file alone must keep it
		EpicGames.Core.DirectoryReference workingDir = new(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "ConformGuardTest_" + Guid.NewGuid().ToString("N")));
		try
		{
			EpicGames.Core.DirectoryReference guarded = EpicGames.Core.DirectoryReference.Combine(workingDir, "Guarded");
			EpicGames.Core.DirectoryReference plain = EpicGames.Core.DirectoryReference.Combine(workingDir, "Plain");
			EpicGames.Core.DirectoryReference.CreateDirectory(guarded);
			EpicGames.Core.DirectoryReference.CreateDirectory(plain);
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(guarded.FullName, IOrphanedWorkspaceHandler.GuardFileName), "guard");

			List<IWorkspaceMaterializerFactory> noHandlers = [];
			List<EpicGames.Core.DirectoryReference> keep = await ConformExecutor.ReleaseOrphanedDirectoriesAsync(noHandlers, workingDir, [], Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, CancellationToken.None);

			CollectionAssert.AreEquivalent(new[] { "Guarded" }, keep.Select(x => x.GetDirectoryName()).ToArray());
		}
		finally
		{
			if (EpicGames.Core.DirectoryReference.Exists(workingDir))
			{
				EpicGames.Core.DirectoryReference.Delete(workingDir, true);
			}
		}
	}

	[TestMethod]
	public async Task ReleaseOrphanedDirectories_GuardKeepsOnlyTheEntriesItNamesAsync()
	{
		// A stranded SWFS instance must not also strand a files-on-disk clone beside it
		EpicGames.Core.DirectoryReference workingDir = new(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "ConformGuardTest_" + Guid.NewGuid().ToString("N")));
		try
		{
			EpicGames.Core.DirectoryReference workspace = EpicGames.Core.DirectoryReference.Combine(workingDir, "Workspace");
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(workspace, "SyncVfs"));
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(workspace, "Sync", "Engine"));
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(workspace.FullName, "SyncVfs", "mounted.txt"), "mounted");
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(workspace.FullName, "Sync", "Engine", "file.txt"), "plain");
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(workspace.FullName, "State.json"), "{}");
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(workspace.FullName, IOrphanedWorkspaceHandler.GuardFileName), "# comment\nSyncVfs\n../Escape\n");

			List<IWorkspaceMaterializerFactory> noHandlers = [];
			List<EpicGames.Core.DirectoryReference> keep = await ConformExecutor.ReleaseOrphanedDirectoriesAsync(noHandlers, workingDir, [], Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, CancellationToken.None);

			CollectionAssert.AreEquivalent(new[] { "Workspace" }, keep.Select(x => x.GetDirectoryName()).ToArray());
			Assert.IsTrue(System.IO.File.Exists(System.IO.Path.Combine(workspace.FullName, "SyncVfs", "mounted.txt")), "The guarded entry is untouched");
			Assert.IsTrue(System.IO.File.Exists(System.IO.Path.Combine(workspace.FullName, IOrphanedWorkspaceHandler.GuardFileName)));
			Assert.IsFalse(System.IO.Directory.Exists(System.IO.Path.Combine(workspace.FullName, "Sync")), "The rest is reclaimed");
			Assert.IsFalse(System.IO.File.Exists(System.IO.Path.Combine(workspace.FullName, "State.json")));
		}
		finally
		{
			if (EpicGames.Core.DirectoryReference.Exists(workingDir))
			{
				EpicGames.Core.DirectoryReference.Delete(workingDir, true);
			}
		}
	}

	[TestMethod]
	public async Task ReleaseOrphanedDirectories_ReleasedOverridesGuardFileAsync()
	{
		EpicGames.Core.DirectoryReference workingDir = new(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "ConformGuardTest_" + Guid.NewGuid().ToString("N")));
		try
		{
			EpicGames.Core.DirectoryReference released = EpicGames.Core.DirectoryReference.Combine(workingDir, "Released");
			EpicGames.Core.DirectoryReference.CreateDirectory(released);
			await System.IO.File.WriteAllTextAsync(System.IO.Path.Combine(released.FullName, IOrphanedWorkspaceHandler.GuardFileName), "guard");

			FakeOrphanHandler handler = new(new Dictionary<string, OrphanedDirectoryAction> { ["Released"] = OrphanedDirectoryAction.Released });
			List<IWorkspaceMaterializerFactory> factories = [handler];
			List<EpicGames.Core.DirectoryReference> keep = await ConformExecutor.ReleaseOrphanedDirectoriesAsync(factories, workingDir, [], Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, CancellationToken.None);

			Assert.AreEqual(0, keep.Count, "A handler that released the resource lets conform delete the directory");
		}
		finally
		{
			if (EpicGames.Core.DirectoryReference.Exists(workingDir))
			{
				EpicGames.Core.DirectoryReference.Delete(workingDir, true);
			}
		}
	}
}

[TestClass]
public class ConformTest : BasePerforceFixtureTest
{
	private static Tracer NoOpTracer { get; } = TracerProvider.Default.GetTracer("NoOp");

	private readonly ILogger _logger;
	private readonly IServiceProvider _serviceProvider;
	private readonly ManagedWorkspaceMaterializerFactory _mwMatFactory;
	private readonly PerforceMaterializerFactory _p4MatFactory;
	private readonly List<IWorkspaceMaterializerFactory> _materializerFactories;

	public ConformTest()
	{
		_logger = LoggerFactory.CreateLogger("ConformExecutor");
		ServiceCollection services = [];
		services.AddSingleton<Tracer>(NoOpTracer);
		services.AddLogging(builder => 
		{
			builder.AddConsole();
			builder.AddDebug();
			builder.SetMinimumLevel(LogLevel.Debug);
		});
		_serviceProvider = services.BuildServiceProvider();
		_mwMatFactory = new ManagedWorkspaceMaterializerFactory(_serviceProvider);
		_p4MatFactory = new PerforceMaterializerFactory(_serviceProvider);
		_materializerFactories = [_mwMatFactory, _p4MatFactory];
	}

	[TestMethod]
	public async Task ConformAsync()
	{
		RpcAgentWorkspace rawMw = CreateAgentWorkspace("mw");
		RpcAgentWorkspace rawPm = CreateAgentWorkspace("pm", "name=perforce");

		IWorkspaceMaterializer? mwm = await _mwMatFactory.CreateMaterializerAsync(ManagedWorkspaceMaterializer.TypeName, rawMw, TempDir, false, CancellationToken.None);
		IWorkspaceMaterializer? pm = await _p4MatFactory.CreateMaterializerAsync(PerforceMaterializer.TypeName, rawPm, TempDir, false, CancellationToken.None);
		Assert.IsNotNull(mwm);
		Assert.IsNotNull(pm);

		// Sync and verify workspaces to a random CL
		ChangelistFixture syncedCl = Fixture.StreamFooMain.GetChangelist(5);
		await mwm.SyncAsync(syncedCl.Number, -1, new SyncOptions(), CancellationToken.None);
		await pm.SyncAsync(syncedCl.Number, -1, new SyncOptions(), CancellationToken.None);
		syncedCl.AssertDepotFiles(mwm.SyncDir.FullName);
		syncedCl.AssertDepotFiles(pm.SyncDir.FullName);

		// Conform the workspaces, which also results in them syncing to latest CL of the stream
		List<RpcAgentWorkspace> workspaces = [rawMw, rawPm];
		ConformExecutor executor = CreateConformExecutor(workspaces);
		await executor.ExecuteAsync(CancellationToken.None);
		
		// Verify synced files (nothing missing/added, except what's at latest CL)
		ChangelistFixture conformedCl = Fixture.StreamFooMain.Head;
		conformedCl.AssertDepotFiles(mwm.SyncDir.FullName);
		conformedCl.AssertDepotFiles(pm.SyncDir.FullName);
	}

	private RpcAgentWorkspace CreateAgentWorkspace(string identifer, string method = "")
	{
		return new RpcAgentWorkspace
		{
			ServerAndPort = PerforceConnection.ServerAndPort,
			UserName = PerforceConnection.UserName,
			Password = PerforceConnection.Settings.Password,
			Identifier = identifer,
			Stream = Fixture.StreamFooMain.Root,
			MinScratchSpace = 1,
			Method = method
		};
	}

	private ConformExecutor CreateConformExecutor(List<RpcAgentWorkspace> workspaces)
	{
		ConformTask conformTask = new () { LogId = "222222222222222222222222", RemoveUntrackedFiles = false };
		conformTask.Workspaces.AddRange(workspaces);

		LeaseId leaseId = LeaseId.Parse("111111111111111111111111");
		JobRpcClientStub jobRpcClientStub = new (_logger);
		FakeHordeClient hordeClient = new (jobRpcClientStub);
		return new ConformExecutor(hordeClient, _materializerFactories, TempDir, new AgentId("agent1"), leaseId, conformTask,
			new DriverSettings(),
			NoOpTracer, _logger);
	}
}
