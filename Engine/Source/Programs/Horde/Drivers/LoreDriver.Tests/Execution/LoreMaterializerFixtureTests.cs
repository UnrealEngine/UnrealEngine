// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Lore.Fixture;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using LoreDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;

namespace LoreDriver.Tests.Execution
{
	/// <summary>
	/// Runs LoreMaterializer against the Lore fixture server (see EpicGames.Lore.Fixture/start.sh).
	/// Inconclusive unless EPICGAMES_LORE_FIXTURE_SERVER_URL is set. These tests pin what ends up on disk, so
	/// they keep holding when the commands the materializer runs change.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public class LoreMaterializerFixtureTests : BaseLoreFixtureTest
	{
		private static readonly TracerProvider s_tracerProvider = OpenTelemetry.Sdk.CreateTracerProviderBuilder().Build();
		private static readonly Tracer s_tracer = s_tracerProvider.GetTracer("LoreDriver.Tests");
		private static readonly ILogger<LoreMaterializer> s_logger = NullLogger<LoreMaterializer>.Instance;

		private const int Head = LoreFixture.LastMainRevision;

		private RpcAgentWorkspace? _workspace;
		private List<string>? _commands;

		private string MaterializerDir => Path.Join(TempDir, "materializer");

		[TestMethod]
		public async Task Sync_FirstSync_ClonesRevisionAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			await SyncAsync(materializer, 5);

			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 5);
			Assert.IsTrue(commands.Any(IsClone));
		}

		[TestMethod]
		public async Task Sync_ThroughRevisions_MatchesSnapshotAndStaysIncrementalAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			await SyncAsync(materializer, 1);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 1);
			Assert.AreEqual(1, commands.Count(IsClone));

			for (int revision = 2; revision <= 5; revision++)
			{
				await SyncAsync(materializer, revision);
				AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, revision);
			}

			Assert.AreEqual(1, commands.Count(IsClone));
		}

		[TestMethod]
		public async Task Sync_SecondMaterializerOnSameDirectory_StaysIncrementalAsync()
		{
			using (LoreMaterializer first = CreateMaterializer(out _))
			{
				await SyncAsync(first, 2);
			}

			using LoreMaterializer second = CreateMaterializer(out List<string> commands);
			await SyncAsync(second, 4);

			AssertWorkspace(second.SyncDir.FullName, LoreFixture.MainBranch, 4);
			Assert.IsFalse(commands.Any(IsClone));
		}

		[TestMethod]
		public async Task Sync_UntrackedFilesSurviveJobSyncAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			await SyncAsync(materializer, 3);

			string untracked = Path.Join(materializer.SyncDir.FullName, "Intermediate", "build.txt");
			Directory.CreateDirectory(Path.GetDirectoryName(untracked)!);
			await File.WriteAllTextAsync(untracked, "job output");

			await SyncAsync(materializer, 4);

			Assert.AreEqual("job output", await File.ReadAllTextAsync(untracked));
			File.Delete(untracked);
			Directory.Delete(Path.GetDirectoryName(untracked)!);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 4);
		}

		[TestMethod]
		public async Task Sync_UntrackedAndIgnoredFilesSurviveJobSyncWithIgnoreFileAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			await SyncAsync(materializer, 5);
			string root = materializer.SyncDir.FullName;

			Dictionary<string, string> extras = new Dictionary<string, string>
			{
				["Notes/untracked.txt"] = "untracked and not ignored",
				["Intermediate/obj.txt"] = "ignored directory",
				["scratch.tmp"] = "ignored by pattern",
			};
			foreach ((string path, string content) in extras)
			{
				Directory.CreateDirectory(Path.GetDirectoryName(Path.Join(root, path))!);
				await File.WriteAllTextAsync(Path.Join(root, path), content);
			}

			// Back to a revision without .loreignore, forward to one with it, then a sync to the same revision
			foreach (int revision in new[] { 4, 5, 5 })
			{
				await SyncAsync(materializer, revision);
				foreach ((string path, string content) in extras)
				{
					Assert.AreEqual(content, await File.ReadAllTextAsync(Path.Join(root, path)));
				}
			}

			foreach (string path in extras.Keys)
			{
				File.Delete(Path.Join(root, path));
			}
			Directory.Delete(Path.Join(root, "Notes"));
			Directory.Delete(Path.Join(root, "Intermediate"));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task Conform_RemoveUntracked_RestoresHeadExactlyAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			await SyncAsync(materializer, 5);
			string root = materializer.SyncDir.FullName;

			// A modified tracked file, an untracked file, and files that .loreignore (added in revision 5) ignores
			await File.WriteAllTextAsync(Path.Join(root, "main.cpp"), "modified by a job");
			await File.WriteAllTextAsync(Path.Join(root, "untracked.txt"), "untracked");
			await File.WriteAllTextAsync(Path.Join(root, "scratch.tmp"), "ignored by pattern");
			Directory.CreateDirectory(Path.Join(root, "Intermediate"));
			await File.WriteAllTextAsync(Path.Join(root, "Intermediate", "obj.txt"), "ignored directory");
			Directory.CreateDirectory(Path.Join(root, "Empty", "Nested"));
			commands.Clear();

			await materializer.ConformAsync(true, TestContext.CancellationTokenSource.Token);

			AssertWorkspace(root, LoreFixture.MainBranch, Head);
			Assert.IsFalse(commands.Any(IsClone));
		}

		[TestMethod]
		public async Task Sync_ViewChange_ClonesAgainAsync()
		{
			using (LoreMaterializer first = CreateMaterializer(out _))
			{
				await SyncAsync(first, 5);
				Assert.IsTrue(File.Exists(Path.Join(first.SyncDir.FullName, "Excluded", "big.bin")));
			}

			using LoreMaterializer second = CreateMaterializer(out List<string> commands, "Excluded/");
			await SyncAsync(second, 5);

			Assert.IsTrue(commands.Any(IsClone));
			AssertWorkspace(second.SyncDir.FullName, LoreFixture.MainBranch, 5, "Excluded");
		}

		[TestMethod]
		public async Task Sync_ByRevisionNumber_MatchesSnapshotAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			await SyncByNumberAsync(materializer, 2);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 2);
			await SyncByNumberAsync(materializer, 5);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 5);

			Assert.AreEqual(1, commands.Count(IsClone));
		}

		[TestMethod]
		public async Task Sync_ByRevisionNumberOnPreflightBranch_MatchesSnapshotAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _, branch: LoreFixture.PreflightBranch);

			await SyncByNumberAsync(materializer, LoreFixture.PreflightRevision, LoreFixture.PreflightBranch);

			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
		}

		[TestMethod]
		public async Task Sync_BySignatureAcrossBranches_MatchesSnapshotAsync()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 5);

			await SyncAsync(materializer, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);

			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 5);

			Assert.AreEqual(1, commands.Count(IsClone));
		}

		/// <summary>
		/// Syncs a main revision the way the agent does: the workspace carries the signature of the revision
		/// </summary>
		private Task SyncAsync(LoreMaterializer materializer, int number) => SyncAsync(materializer, LoreFixture.MainBranch, number);

		private async Task SyncAsync(LoreMaterializer materializer, string branch, int number)
		{
			string signature = await GetSignatureAsync(branch, number);
			_workspace!.RevisionHash = signature;
			await SyncAndAssertRevisionArgumentAsync(materializer, number, signature);
		}

		/// <summary>
		/// Syncs, and checks that the clone or sync command the materializer ran names the expected revision.
		/// Without this a sync that fell back to branch@number would still pass, when the workspace looks the same.
		/// </summary>
		private async Task SyncAndAssertRevisionArgumentAsync(LoreMaterializer materializer, int number, string expectedRevision)
		{
			int before = _commands!.Count;
			await materializer.SyncAsync(number, 0, new SyncOptions(), TestContext.CancellationTokenSource.Token);

			List<string> issued = [.. _commands.Skip(before).Where(x => IsClone(x) || x.StartsWith("sync ", StringComparison.Ordinal))];
			Assert.IsTrue(issued.Count > 0);
			Assert.IsTrue(issued.All(x => x.Contains(expectedRevision, StringComparison.Ordinal)));
		}

		/// <summary>
		/// Syncs by revision number, as for a job created before the server sent signatures
		/// </summary>
		private async Task SyncByNumberAsync(LoreMaterializer materializer, int number, string branch = LoreFixture.MainBranch)
		{
			_workspace!.RevisionHash = String.Empty;
			await SyncAndAssertRevisionArgumentAsync(materializer, number, LoreFixture.Spec(branch, number));
		}

		private static bool IsClone(string arguments) => arguments.StartsWith("repository clone ", StringComparison.Ordinal);

		private LoreMaterializer CreateMaterializer(out List<string> commands, string? viewEntry = null, string branch = LoreFixture.MainBranch)
		{
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Identifier = "fixture-workspace",
				Stream = "//Fixture/Main",
				ServerAndPort = ServerUrl
			};
			_workspace = workspace;
			if (viewEntry != null)
			{
				workspace.View.Add(viewEntry);
			}

			LoreMaterializerOptions options = new LoreMaterializerOptions(MaterializerDir, workspace, repository: LoreFixture.RepositoryName, branch: branch, loreExecutablePath: LoreCli);
			LoreMaterializer materializer = new LoreMaterializer(options, s_tracer, s_logger);
			List<string> recorded = new List<string>();
			materializer.OnCommand = recorded.Add;
			commands = recorded;
			_commands = recorded;
			return materializer;
		}
	}
}
