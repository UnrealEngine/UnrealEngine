// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Lore.Fixture;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using LoreDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using JsonObject = System.Text.Json.Nodes.JsonObject;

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
		private Action<string>? _onCommand;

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
			Assert.AreEqual(1, commands.Count(IsWalk));
			Assert.AreEqual(1, commands.Count(IsFullReset));
		}

		[TestMethod]
		public async Task Sync_ViewChanged_Reclones_Async()
		{
			using (LoreMaterializer first = CreateMaterializer(out _))
			{
				await SyncAsync(first, 5);
				Assert.IsTrue(File.Exists(Path.Join(first.SyncDir.FullName, "Excluded", "big.bin")));
			}

			using LoreMaterializer second = CreateMaterializer(out List<string> commands, "Excluded/");
			await SyncAsync(second, 5);

			Assert.IsTrue(commands.Any(IsClone));
			Assert.IsFalse(commands.Any(IsWalk));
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

		#region Syncs and branches

		[TestMethod]
		public async Task Sync_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			for (int revision = 1; revision <= Head; revision++)
			{
				await SyncAsync(materializer, revision);
				AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, revision);
			}

			await SyncAsync(materializer, Head);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, Head);

			Assert.AreEqual(1, commands.Count(IsClone));
			Assert.IsFalse(commands.Any(IsWalk));
		}

		[TestMethod]
		public async Task Sync_CaseOnlyRename_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;

			await SyncAsync(materializer, LoreFixture.MainBranch, 7);
			CollectionAssert.AreEqual(new[] { "Readme.txt" }, ListNames(root, "Readme.txt"));

			commands.Clear();
			await SyncAsync(materializer, LoreFixture.MainBranch, 8);

			// A directory listing, since File.Exists ignores case on Windows
			CollectionAssert.AreEqual(new[] { "README.txt" }, ListNames(root, "Readme.txt"));
			Assert.IsFalse(commands.Any(IsClone));
			AssertWorkspace(root, LoreFixture.MainBranch, 8);
		}

		[TestMethod]
		public async Task Sync_Backwards_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;

			await SyncAsync(materializer, 5);
			await SyncAsync(materializer, 2);

			// Revision 3 deleted unused.cpp and revision 4 renamed common.h to shared.h
			Assert.IsTrue(File.Exists(Path.Join(root, "unused.cpp")));
			Assert.IsTrue(File.Exists(Path.Join(root, "common.h")));
			Assert.IsFalse(File.Exists(Path.Join(root, "shared.h")));
			AssertWorkspace(root, LoreFixture.MainBranch, 2);
		}

		[TestMethod]
		public async Task Sync_PreflightRoundTrip_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;

			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			AssertWorkspace(root, LoreFixture.MainBranch, 5);

			await SyncAsync(materializer, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
			Assert.IsTrue(File.Exists(Path.Join(root, "Preflight", "only.txt")));
			Assert.IsFalse(File.Exists(Path.Join(root, "Data", "data.txt")));
			Assert.IsTrue(File.Exists(Path.Join(root, "main.hpp")));
			Assert.IsFalse(File.Exists(Path.Join(root, "main.h")));
			AssertWorkspace(root, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);

			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			AssertWorkspace(root, LoreFixture.MainBranch, 5);

			Assert.AreEqual(1, commands.Count(IsClone));
			Assert.IsFalse(commands.Any(IsWalk));
		}

		[TestMethod]
		public async Task Sync_PreflightToNewerMain_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);

			await SyncAsync(materializer, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);

			await SyncAsync(materializer, LoreFixture.MainBranch, Head);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, Head);

			Assert.AreEqual(1, commands.Count(IsClone));
			Assert.IsFalse(commands.Any(IsWalk));
		}

		[TestMethod]
		public async Task Sync_KeepUntracked_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 3);

			Dictionary<string, string> extras = new Dictionary<string, string>
			{
				["Notes/untracked.txt"] = "untracked and not ignored",
				["Source/A/generated.cpp"] = "untracked next to tracked files",
				["Logs/job.log"] = "ignored from revision 6",
				["Intermediate/obj.txt"] = "ignored from revision 5",
			};
			foreach ((string path, string content) in extras)
			{
				WriteFile(root, path, content);
			}

			foreach (int revision in new[] { 4, 5, 6 })
			{
				await SyncAsync(materializer, revision);
				foreach ((string path, string content) in extras)
				{
					Assert.AreEqual(content, await File.ReadAllTextAsync(Path.Join(root, path)));
				}
			}

			Assert.AreEqual(1, commands.Count(IsClone));
			Assert.IsFalse(commands.Any(IsWalk));
			DeleteExtras(root, extras.Keys);
			AssertWorkspace(root, LoreFixture.MainBranch, 6);
		}

		[TestMethod]
		public async Task Sync_UntrackedFileWhereTargetAddsFile_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 4);
			WriteFile(root, ".loreignore", "an untracked file where revision 5 adds one");

			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsPlainSync));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(issued.Any(IsClone));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task Sync_DirectoryKeptForUntrackedFiles_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			WriteFile(root, "Data/untracked.txt", "build output next to a tracked file");

			// The preflight commit deletes Data/data.txt, the only tracked file in Data
			await SyncAsync(materializer, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);

			Assert.IsFalse(File.Exists(Path.Join(root, "Data", "data.txt")));
			Assert.AreEqual("build output next to a tracked file", await File.ReadAllTextAsync(Path.Join(root, "Data", "untracked.txt")));
			Assert.IsFalse(commands.Any(IsWalk));

			// Lore tracks the empty Data directory, so only the file goes
			File.Delete(Path.Join(root, "Data", "untracked.txt"));
			AssertWorkspace(root, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
		}

		[TestMethod]
		public async Task Sync_ExecutableBitOnly_Async()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("File modes only exist on Unix");
			}

			using LoreMaterializer materializer = CreateMaterializer(out _);
			string runScript = Path.Join(materializer.SyncDir.FullName, "Tools", "run.sh");
			await SyncAsync(materializer, 5);
			Assert.IsFalse(IsExecutable(runScript));

			await SyncAsync(materializer, 6);

			Assert.IsTrue(IsExecutable(runScript));
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 6);
		}

		[TestMethod]
		public async Task Sync_ZeroByteFile_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string empty = Path.Join(materializer.SyncDir.FullName, "Data", "empty.txt");
			await SyncAsync(materializer, 5);
			Assert.IsFalse(File.Exists(empty));

			await SyncAsync(materializer, 6);
			Assert.AreEqual(0, new FileInfo(empty).Length);

			await SyncAsync(materializer, 6);
			Assert.AreEqual(0, new FileInfo(empty).Length);
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 6);
		}

		[TestMethod]
		public async Task Sync_IgnoreFileChanges_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			WriteFile(root, "Logs/job.log", "not ignored in revision 5, ignored in revision 6");

			// Revision 6 adds Logs/ to .loreignore; revision 4 has no .loreignore
			foreach (int revision in new[] { 6, 5, 4, 6 })
			{
				await SyncAsync(materializer, revision);
				Assert.AreEqual("not ignored in revision 5, ignored in revision 6", await File.ReadAllTextAsync(Path.Join(root, "Logs", "job.log")));
			}

			DeleteExtras(root, ["Logs/job.log"]);
			AssertWorkspace(root, LoreFixture.MainBranch, 6);
		}

		#endregion

		#region Accepted risks

		[TestMethod]
		public async Task Sync_ModifiedTrackedFile_KeptUntilChanged_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 4);
			WriteFile(root, "Source/A/B/c.cpp", "modified, untouched by the target");
			WriteFile(root, "main.h", "modified, changed by the target");

			// Revision 5 changes main.h but not c.cpp
			await SyncAsync(materializer, 5);
			Assert.AreEqual("modified, untouched by the target", await File.ReadAllTextAsync(Path.Join(root, "Source", "A", "B", "c.cpp")));
			Assert.AreEqual(SnapshotContent(LoreFixture.MainBranch, 5, "main.h"), await File.ReadAllTextAsync(Path.Join(root, "main.h")));

			commands.Clear();
			await materializer.ConformAsync(false, TestContext.CancellationTokenSource.Token);
			Assert.AreEqual("modified, untouched by the target", await File.ReadAllTextAsync(Path.Join(root, "Source", "A", "B", "c.cpp")));
			Assert.IsFalse(commands.Any(IsWalk));

			await materializer.ConformAsync(true, TestContext.CancellationTokenSource.Token);
			AssertWorkspace(root, LoreFixture.MainBranch, Head);
		}

		[TestMethod]
		public async Task Sync_DeletedTrackedFile_MissingUntilFullConform_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			string deleted = Path.Join(root, "Source", "A", "B", "c.cpp");
			await SyncAsync(materializer, 5);
			File.Delete(deleted);

			await SyncAsync(materializer, 6);
			Assert.IsFalse(File.Exists(deleted));

			commands.Clear();
			await materializer.ConformAsync(false, TestContext.CancellationTokenSource.Token);
			Assert.IsFalse(File.Exists(deleted));
			Assert.IsFalse(commands.Any(IsWalk));

			await materializer.ConformAsync(true, TestContext.CancellationTokenSource.Token);
			AssertWorkspace(root, LoreFixture.MainBranch, Head);
		}

		[TestMethod]
		public async Task Sync_ModifiedFileRenamedByTarget_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 3);
			WriteFile(root, "common.h", "modified locally");

			// Revision 4 renames common.h to shared.h without changing the content, which Lore applies as a
			// rename so the modification moves with the file
			await SyncAsync(materializer, 4);

			Assert.IsFalse(File.Exists(Path.Join(root, "common.h")));
			Assert.AreEqual("modified locally", await File.ReadAllTextAsync(Path.Join(root, "shared.h")));
		}

		#endregion

		#region Failures and the ladder

		[TestMethod]
		public async Task Sync_UntrackedFileWhereTargetAddsDirectory_ResetSyncRepairs_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, LoreFixture.MainBranch, 5);

			// The preflight commit adds Preflight/only.txt: a plain sync fails where a file is in the way
			// and the reset sync replaces the file
			WriteFile(root, "Preflight", "a file where the target adds a directory");

			List<string> issued = await SyncCapturingAsync(materializer, LoreFixture.PreflightRevision, LoreFixture.PreflightBranch);

			Assert.AreEqual(1, issued.Count(IsPlainSync));
			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsTrue(issued.FindIndex(IsPlainSync) < issued.FindIndex(IsResetSync));
			Assert.IsTrue(Directory.Exists(Path.Join(root, "Preflight")));
			Assert.AreEqual(1, Directory.GetFileSystemEntries(Path.Join(root, "Preflight")).Length);
			Assert.IsTrue(File.Exists(Path.Join(root, "Preflight", "only.txt")));
			AssertWorkspace(root, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
		}

		[TestMethod]
		public async Task Sync_ResetSyncFails_Reclones_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			WriteFile(root, "Preflight", "a file where the target adds a directory");

			// Take the repository metadata away when the reset sync is about to run, so it fails too
			_onCommand = command =>
			{
				if (IsResetSync(command))
				{
					Directory.Delete(Path.Join(root, ".lore"), true);
				}
			};

			List<string> issued = await SyncCapturingAsync(materializer, LoreFixture.PreflightRevision, LoreFixture.PreflightBranch);

			Assert.AreEqual(1, issued.Count(IsPlainSync));
			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.AreEqual(1, issued.Count(IsClone));
			Assert.IsTrue(issued.FindIndex(IsPlainSync) < issued.FindIndex(IsResetSync));
			Assert.IsTrue(issued.FindIndex(IsResetSync) < issued.FindIndex(IsClone));
			AssertWorkspace(root, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
		}

		#endregion

		#region Step inputs and dirty files

		[TestMethod]
		public async Task PreserveTrackedFiles_RestoresStepInputs_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);

			// Step inputs: a tracked file the step overwrote, a tracked file it deleted, untracked files (one in a new directory)
			WriteFile(root, "main.cpp", "overwritten by a step");
			File.Delete(Path.Join(root, "shared.h"));
			WriteFile(root, "Source/A/input.txt", "untracked step input");
			WriteFile(root, "Generated/input.txt", "untracked step input in a new directory");

			WriteFile(root, "Data/data.txt", "modified by something else");
			WriteFile(root, "Notes/other.txt", "untracked, not a step input");

			string outside = Path.Join(TempDir, "outside", "input.txt");
			WriteFile(TempDir, "outside/input.txt", "outside the workspace");

			HashSet<FileReference> files = new HashSet<FileReference>
			{
				new FileReference(Path.Join(root, "main.cpp")),
				new FileReference(Path.Join(root, "shared.h")),
				new FileReference(Path.Join(root, "Source", "A", "input.txt")),
				new FileReference(Path.Join(root, "Generated", "input.txt")),
				new FileReference(outside),
			};
			commands.Clear();

			int count = await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(4, count);
			CollectionAssert.AreEquivalent(new[] { outside }, files.Select(x => x.FullName).ToList());
			Assert.AreEqual(SnapshotContent(LoreFixture.MainBranch, 5, "main.cpp"), await File.ReadAllTextAsync(Path.Join(root, "main.cpp")));
			Assert.AreEqual(SnapshotContent(LoreFixture.MainBranch, 5, "shared.h"), await File.ReadAllTextAsync(Path.Join(root, "shared.h")));
			Assert.IsFalse(File.Exists(Path.Join(root, "Source", "A", "input.txt")));
			Assert.IsFalse(File.Exists(Path.Join(root, "Generated", "input.txt")));
			Assert.IsTrue(Directory.Exists(Path.Join(root, "Generated")));
			Assert.AreEqual(0, Directory.GetFileSystemEntries(Path.Join(root, "Generated")).Length);
			Assert.AreEqual("outside the workspace", await File.ReadAllTextAsync(outside));
			Assert.AreEqual("modified by something else", await File.ReadAllTextAsync(Path.Join(root, "Data", "data.txt")));
			Assert.AreEqual("untracked, not a step input", await File.ReadAllTextAsync(Path.Join(root, "Notes", "other.txt")));

			Assert.AreEqual(1, commands.Count);
			Assert.AreEqual(1, commands.Count(IsTargetedReset));
			Assert.IsFalse(commands.Any(x => x.Contains("--force", StringComparison.Ordinal)));
			Assert.IsTrue(commands.Single().Contains("--purge", StringComparison.Ordinal));

			DeleteExtras(root, ["Notes/other.txt"]);
			Directory.Delete(Path.Join(root, "Generated"));
			WriteFile(root, "Data/data.txt", SnapshotContent(LoreFixture.MainBranch, 5, "Data/data.txt"));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_ThenFinalizeWithRemoveUntracked_LeavesSnapshot_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			(string root, HashSet<FileReference> files) = await SyncWithStepInputsAsync(materializer);

			int count = await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token);
			await materializer.FinalizeAsync(TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(2, count);
			Assert.AreEqual(0, files.Count);
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(LoreMaterializer.TransactionStatus.Clean, state!.Status);
			Assert.AreEqual(0, state.DirtyFiles.Count);
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_ThenFinalizeWithRemoveUntrackedDeletesWorkspace_RecordsNothing_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			(string root, HashSet<FileReference> files) = await SyncWithStepInputsAsync(materializer);

			await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token);

			// Without its metadata the workspace cannot be purged, so the clean deletes it
			DeleteDirectory(Path.Join(root, ".lore"));
			await materializer.FinalizeAsync(TestContext.CancellationTokenSource.Token);

			Assert.IsFalse(Directory.Exists(root));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);

			using LoreMaterializer next = CreateMaterializer(out _);
			List<string> issued = await SyncCapturingAsync(next, 5, LoreFixture.MainBranch);
			Assert.AreEqual(1, issued.Count(IsClone));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_Empty_DoesNotRunLore_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			await SyncAsync(materializer, 5);
			commands.Clear();

			Assert.AreEqual(0, await materializer.PreserveTrackedFilesAsync([], NullLogger.Instance, TestContext.CancellationTokenSource.Token));

			Assert.AreEqual(0, commands.Count);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_ResetFails_RecordsDirtyFiles_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			WriteFile(root, "main.cpp", "overwritten by a step");
			WriteFile(root, "Notes/input.txt", "untracked step input");
			string tracked = Path.Join(root, "main.cpp");
			string untracked = Path.Join(root, "Notes", "input.txt");
			HashSet<FileReference> files = [new FileReference(tracked), new FileReference(untracked)];
			_onCommand = BreakTargetsFile;
			commands.Clear();

			int count = await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(0, count);
			Assert.AreEqual(2, files.Count);
			Assert.AreEqual(1, commands.Count(IsTargetedReset));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			CollectionAssert.AreEquivalent(new[] { tracked, untracked }, state!.DirtyFiles.Select(x => x.LocalFile).ToList());

			foreach (FileReference file in files)
			{
				File.Delete(file.FullName);
			}

			_onCommand = null;
			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(issued.Any(IsClone));
			state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);
			Directory.Delete(Path.Join(root, "Notes"));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task Sync_DirtyFileChangedByTarget_EndsOnTarget_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 4);

			// main.cpp is also changed by revision 5, c.cpp is not, and run.sh is missing
			WriteFile(root, "main.cpp", "left behind by the last job");
			WriteFile(root, "Source/A/B/c.cpp", "left behind by the last job");
			File.Delete(Path.Join(root, "Tools", "run.sh"));
			SetDirtyFiles(root, "main.cpp", "Source/A/B/c.cpp", "Tools/run.sh");

			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsPlainSync));
			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.IsTrue(issued.FindIndex(IsPlainSync) < issued.FindIndex(IsTargetedReset));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsFalse(issued.Single(IsTargetedReset).Contains("--force", StringComparison.Ordinal));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);

			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(LoreMaterializer.TransactionStatus.Clean, state!.Status);
			Assert.AreEqual(0, state.DirtyFiles.Count);
		}

		[TestMethod]
		[DataRow(true, 5)]
		[DataRow(false, 5)]
		[DataRow(true, 6)]
		[DataRow(false, 6)]
		public async Task Finalize_TargetedResetFailed_NextSyncLeavesNoFilesBehind_Async(bool executorDeletesLeftovers, int nextNumber)
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);

			WriteFile(root, "main.cpp", "overwritten by a step");
			WriteFile(root, "Notes/input.txt", "untracked step input");
			string tracked = Path.Join(root, "main.cpp");
			string untracked = Path.Join(root, "Notes", "input.txt");
			HashSet<FileReference> files = [new FileReference(tracked), new FileReference(untracked)];
			_onCommand = BreakTargetsFile;
			Assert.AreEqual(0, await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token));
			_onCommand = null;

			// The base executor deletes what is left in the set, or the job is cut short before it does
			if (executorDeletesLeftovers)
			{
				foreach (FileReference file in files)
				{
					File.Delete(file.FullName);
				}
			}

			await materializer.FinalizeAsync(TestContext.CancellationTokenSource.Token);

			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			CollectionAssert.AreEquivalent(new[] { tracked, untracked }, state!.DirtyFiles.Select(x => x.LocalFile).ToList());

			using LoreMaterializer next = CreateMaterializer(out _);
			List<string> issued = await SyncCapturingAsync(next, nextNumber, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsFalse(File.Exists(untracked));
			Directory.Delete(Path.Join(root, "Notes"));
			AssertWorkspace(root, LoreFixture.MainBranch, nextNumber);
			state = await next.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);
		}

		[TestMethod]
		public async Task Sync_ResetOfDirtyFilesFailsAtStartOfJob_DeletesUntrackedAndDropsList_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 4);

			WriteFile(root, "main.cpp", "left behind by the last job");
			WriteFile(root, "Source/A/B/c.cpp", "left behind by the last job");
			WriteFile(root, "Notes/input.txt", "untracked step input");
			SetDirtyFiles(root, "main.cpp", "Source/A/B/c.cpp", "Notes/input.txt");

			_onCommand = BreakTargetsFile;
			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.IsTrue(issued.FindIndex(IsTargetedReset) < issued.FindIndex(IsResetSync));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsFalse(File.Exists(Path.Join(root, "Notes", "input.txt")));
			Assert.AreEqual(SnapshotContent(LoreFixture.MainBranch, 5, "main.cpp"), await File.ReadAllTextAsync(Path.Join(root, "main.cpp")));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);

			await materializer.FinalizeAsync(TestContext.CancellationTokenSource.Token);
			_onCommand = null;
			using LoreMaterializer next = CreateMaterializer(out _);
			issued = await SyncCapturingAsync(next, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsPlainSync));
			Assert.IsFalse(issued.Any(IsTargetedReset));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(issued.Any(IsClone));
			Directory.Delete(Path.Join(root, "Notes"));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task Sync_ResetOfDirtyFilesFails_DeletesIgnoredFileButNotNestedOrOutsideFiles_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 4);

			string nested = Path.Join(root, "Vendor", "Nested");
			await CloneNestedRepositoryAsync(nested);
			string outside = Path.Join(TempDir, "outside.txt");
			await File.WriteAllTextAsync(outside, "outside the workspace");
			WriteFile(root, "scratch.tmp", "ignored by pattern");
			Directory.CreateDirectory(Path.Join(root, "Notes", "dir"));
			SetDirtyFiles(root, "Vendor/Nested/main.cpp", "Notes/dir", "Notes/missing.txt", "scratch.tmp");
			EditState(state => state["DirtyFiles"]!.AsArray().Add(new JsonObject { ["ClientFile"] = outside, ["LocalFile"] = outside }));
			_onCommand = BreakTargetsFile;

			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.IsTrue(File.Exists(Path.Join(nested, "main.cpp")));
			Assert.IsTrue(Directory.Exists(Path.Join(root, "Notes", "dir")));
			Assert.AreEqual("outside the workspace", await File.ReadAllTextAsync(outside));
			Assert.IsFalse(File.Exists(Path.Join(root, "scratch.tmp")));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);
		}

		[TestMethod]
		public async Task PreserveTrackedFiles_InsideNestedRepository_LeavesFileAlone_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			string nested = Path.Join(root, "Vendor", "Nested");
			await CloneNestedRepositoryAsync(nested);
			string file = Path.Join(nested, "main.cpp");
			await File.WriteAllTextAsync(file, "modified in the nested repository");
			HashSet<FileReference> files = [new FileReference(file)];
			commands.Clear();

			int count = await materializer.PreserveTrackedFilesAsync(files, NullLogger.Instance, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(0, commands.Count(IsTargetedReset));
			Assert.AreEqual(1, count);
			Assert.AreEqual(0, files.Count);
			Assert.AreEqual("modified in the nested repository", await File.ReadAllTextAsync(file));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);
		}

		[TestMethod]
		public async Task Sync_DirtyFileOutsideWorkspace_ResetByPathStillWorks_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			string outside = Path.Join(TempDir, "outside.txt");
			await File.WriteAllTextAsync(outside, "outside the workspace");
			WriteFile(root, "main.cpp", "left behind by the last job");
			SetDirtyFiles(root, "main.cpp");
			EditState(state => state["DirtyFiles"]!.AsArray().Add(new JsonObject { ["ClientFile"] = outside, ["LocalFile"] = outside }));

			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.AreEqual(0, issued.Count(IsResetSync));
			Assert.AreEqual("outside the workspace", await File.ReadAllTextAsync(outside));
			AssertWorkspace(root, LoreFixture.MainBranch, 5);
		}

		[TestMethod]
		public async Task Sync_DirtyFileInsideNestedRepository_LeavesFileAlone_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			string nested = Path.Join(root, "Vendor", "Nested");
			await CloneNestedRepositoryAsync(nested);
			string file = Path.Join(nested, "main.cpp");
			await File.WriteAllTextAsync(file, "modified in the nested repository");
			SetDirtyFiles(root, "Vendor/Nested/main.cpp");

			List<string> issued = await SyncCapturingAsync(materializer, 5, LoreFixture.MainBranch);

			Assert.AreEqual(0, issued.Count(IsTargetedReset));
			Assert.AreEqual("modified in the nested repository", await File.ReadAllTextAsync(file));
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(0, state!.DirtyFiles.Count);
		}

		#endregion

		#region Interruptions

		[TestMethod]
		[DataRow(LoreFixture.PreflightBranch, LoreFixture.PreflightRevision, new string[0], DisplayName = "Same target")]
		[DataRow(LoreFixture.MainBranch, 6, new[] { "Preflight/only.txt", "main.hpp" }, DisplayName = "New target")]
		public async Task Sync_InterruptedSync_RepairsWithReset_Async(string branch, int number, string[] untrackedLeftBehind)
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SimulateInterruptedSyncAsync(materializer, "sync");

			// The recorded revision is still main@5, so only a reset sync checks the files
			List<string> issued = await SyncCapturingAsync(materializer, number, branch);

			AssertRepairedByResetSync(root, issued);

			// Files only the interrupted target had stay behind as untracked files, until a full conform
			foreach (string path in untrackedLeftBehind)
			{
				Assert.IsTrue(File.Exists(Path.Join(root, path)));
			}
			DeleteExtras(root, untrackedLeftBehind);
			File.Delete(Path.Join(root, "Excluded", "big.bin.~loretemp"));
			AssertWorkspace(root, branch, number);
		}

		[TestMethod]
		[DataRow("Version", 3)]
		[DataRow("Vfs", "swfs")]
		public async Task Sync_InterruptedSync_OtherTrustCheckFails_Reclones_Async(string property, object value)
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			await SimulateInterruptedSyncAsync(materializer, "sync");
			EditState(state => state[property] = JsonValue.Create(value));

			List<string> issued = await SyncCapturingAsync(materializer, 6, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsClone));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(File.Exists(Path.Join(materializer.SyncDir.FullName, "Notes", "keep.txt")));
			AssertWorkspace(materializer.SyncDir.FullName, LoreFixture.MainBranch, 6);
		}

		[TestMethod]
		public async Task Sync_InterruptedSync_ViewChanged_Reclones_Async()
		{
			using (LoreMaterializer first = CreateMaterializer(out _))
			{
				await SimulateInterruptedSyncAsync(first, "sync");
			}

			using LoreMaterializer second = CreateMaterializer(out _, "Excluded/");
			List<string> issued = await SyncCapturingAsync(second, 6, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsClone));
			Assert.IsFalse(issued.Any(IsWalk));
			Assert.IsFalse(File.Exists(Path.Join(second.SyncDir.FullName, "Notes", "keep.txt")));
			AssertWorkspace(second.SyncDir.FullName, LoreFixture.MainBranch, 6, "Excluded");
		}

		[TestMethod]
		public async Task Sync_RecordsOperationWhileRunning_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			await SyncAsync(materializer, 5);

			List<LoreMaterializer.State?> duringSync = [];
			_onCommand = command =>
			{
				if (IsPlainSync(command))
				{
					duringSync.Add(materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token).GetAwaiter().GetResult());
				}
			};

			await SyncAsync(materializer, 6);

			Assert.AreEqual(1, duringSync.Count);
			Assert.AreEqual(LoreMaterializer.TransactionStatus.Dirty, duringSync[0]!.Status);
			Assert.AreEqual("sync", duringSync[0]!.Operation);
			LoreMaterializer.State? after = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(LoreMaterializer.TransactionStatus.Clean, after!.Status);
			Assert.IsNull(after.Operation);
		}

		[TestMethod]
		public async Task Sync_InterruptedBeforeTargetedReset_ResetSyncThenRestoresDirtyFiles_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);

			WriteFile(root, "main.cpp", "left behind by the last job");
			File.Delete(Path.Join(root, "Source", "A", "B", "c.cpp"));
			SetDirtyFiles(root, "main.cpp", "Source/A/B/c.cpp");
			EditState(state =>
			{
				state["Status"] = (int)LoreMaterializer.TransactionStatus.Dirty;
				state["Operation"] = "sync";
			});

			List<string> issued = await SyncCapturingAsync(materializer, 6, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.AreEqual(1, issued.Count(IsTargetedReset));
			Assert.IsTrue(issued.FindIndex(IsResetSync) < issued.FindIndex(IsTargetedReset));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsFalse(issued.Any(IsFullReset));
			AssertWorkspace(root, LoreFixture.MainBranch, 6);
			LoreMaterializer.State? state = await materializer.LoadStateForTestAsync(TestContext.CancellationTokenSource.Token);
			Assert.AreEqual(LoreMaterializer.TransactionStatus.Clean, state!.Status);
			Assert.AreEqual(0, state.DirtyFiles.Count);
		}

		[TestMethod]
		[DataRow("clone")]
		[DataRow(null)]
		public async Task Sync_InterruptedClone_Reclones_Async(string? operation)
		{
			// Operation=clone, or state without an Operation as an older agent wrote it (null)
			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SimulateInterruptedSyncAsync(materializer, operation);

			List<string> issued = await SyncCapturingAsync(materializer, 6, LoreFixture.MainBranch);

			Assert.AreEqual(1, issued.Count(IsClone));
			Assert.IsFalse(File.Exists(Path.Join(root, "Notes", "keep.txt")));
			AssertWorkspace(root, LoreFixture.MainBranch, 6);
		}

		#endregion

		#region Conforms

		[TestMethod]
		public async Task Conform_KeepUntracked_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);
			WriteFile(root, "main.cpp", "modified by a job");
			WriteFile(root, "Notes/untracked.txt", "untracked");
			WriteFile(root, "Intermediate/obj.txt", "ignored directory");
			commands.Clear();

			await materializer.ConformAsync(false, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(1, commands.Count(IsPlainSync));
			Assert.IsTrue(commands.Single(IsPlainSync).Contains("@HEAD", StringComparison.Ordinal));
			Assert.IsFalse(commands.Any(IsWalk));
			Assert.IsFalse(commands.Any(IsClone));

			Assert.IsTrue(File.Exists(Path.Join(root, "Data", "empty.txt")));
			Assert.AreEqual("modified by a job", await File.ReadAllTextAsync(Path.Join(root, "main.cpp")));
			Assert.AreEqual("untracked", await File.ReadAllTextAsync(Path.Join(root, "Notes", "untracked.txt")));
			Assert.AreEqual("ignored directory", await File.ReadAllTextAsync(Path.Join(root, "Intermediate", "obj.txt")));
			DeleteExtras(root, ["Notes/untracked.txt", "Intermediate/obj.txt"]);
			WriteFile(root, "main.cpp", SnapshotContent(LoreFixture.MainBranch, Head, "main.cpp"));
			AssertWorkspace(root, LoreFixture.MainBranch, Head);
		}

		[TestMethod]
		public async Task Conform_RemoveUntracked_Async()
		{
			if (OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("Creating a symbolic link needs a privilege on Windows");
			}

			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands, "Excluded/");
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, 5);

			WriteFile(root, "main.cpp", "modified by a job");
			File.Delete(Path.Join(root, "Source", "A", "B", "c.cpp"));
			WriteFile(root, "untracked.txt", "untracked");
			WriteFile(root, "scratch.tmp", "ignored by pattern");
			WriteFile(root, "Intermediate/obj.txt", "ignored directory");
			WriteFile(root, "Excluded/big.bin", "excluded by the view");
			Directory.CreateDirectory(Path.Join(root, "Empty", "Nested"));
			string nested = Path.Join(root, "Vendor", "Nested");
			await CloneNestedRepositoryAsync(nested);
			string link = Path.Join(root, "link.txt");
			File.CreateSymbolicLink(link, "main.cpp");
			commands.Clear();

			await materializer.ConformAsync(true, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(1, commands.Count(IsWalk));
			Assert.AreEqual(1, commands.Count(IsFullReset));
			Assert.IsFalse(commands.Any(IsResetSync));
			Assert.IsFalse(commands.Any(IsClone));
			Assert.IsTrue(commands.FindIndex(IsFullReset) < commands.FindIndex(IsPlainSync));

			Assert.IsTrue(File.Exists(Path.Join(nested, "main.cpp")));
			Assert.IsTrue(Directory.Exists(Path.Join(nested, ".lore")));
			Assert.IsNotNull(new FileInfo(link).LinkTarget);
			File.Delete(link);
			DeleteDirectory(nested);
			Directory.Delete(Path.Join(root, "Vendor"));
			AssertWorkspace(root, LoreFixture.MainBranch, Head, "Excluded");
		}

		[TestMethod]
		public async Task Conform_RemoveUntracked_AfterInterruptedSync_PurgesThenPlainSyncs_Async()
		{
			using LoreMaterializer materializer = CreateMaterializer(out List<string> commands);
			string root = materializer.SyncDir.FullName;
			await SimulateInterruptedSyncAsync(materializer, "sync");
			commands.Clear();

			await materializer.ConformAsync(true, TestContext.CancellationTokenSource.Token);

			Assert.AreEqual(1, commands.Count(IsWalk));
			Assert.AreEqual(1, commands.Count(IsFullReset));
			Assert.IsFalse(commands.Any(IsResetSync));
			Assert.IsFalse(commands.Any(IsClone));
			Assert.AreEqual(1, commands.Count(IsPlainSync));
			Assert.IsTrue(commands.FindIndex(IsFullReset) < commands.FindIndex(IsPlainSync));
			Assert.IsFalse(File.Exists(Path.Join(root, "Notes", "keep.txt")));
			Assert.IsFalse(File.Exists(Path.Join(root, "Preflight", "only.txt")));

			// The temp file of a tracked path survives a purge (a known Lore behavior)
			File.Delete(Path.Join(root, "Excluded", "big.bin.~loretemp"));
			AssertWorkspace(root, LoreFixture.MainBranch, Head);
		}

		#endregion

		#region Windows only

		[TestMethod]
		public async Task Sync_LockedFileDeletedByTarget_Async()
		{
			if (!OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("A file open without sharing blocks a delete on Windows only");
			}

			using LoreMaterializer materializer = CreateMaterializer(out _);
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, LoreFixture.MainBranch, 5);

			// The preflight commit deletes Data/data.txt. Lore retries a locked file for about 15 minutes
			// so a lock released after a few seconds does not fail the sync.
			await using FileStream locked = new FileStream(Path.Join(root, "Data", "data.txt"), FileMode.Open, FileAccess.Read, FileShare.None);
			Task release = Task.Run(async () =>
			{
				await Task.Delay(TimeSpan.FromSeconds(5));
				await locked.DisposeAsync();
			});
			try
			{
				await SyncAsync(materializer, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
			}
			finally
			{
				await release;
			}

			AssertWorkspace(root, LoreFixture.PreflightBranch, LoreFixture.PreflightRevision);
		}

		#endregion

		#region Helpers

		private static string[] ListNames(string root, string name)
			=> [.. Directory.EnumerateFileSystemEntries(root).Select(x => Path.GetFileName(x)).Where(x => String.Equals(x, name, StringComparison.OrdinalIgnoreCase))];

		private static bool IsExecutable(string path) => !OperatingSystem.IsWindows() && (File.GetUnixFileMode(path) & UnixFileMode.UserExecute) != 0;

		private static void WriteFile(string root, string path, string content)
		{
			string fullPath = Path.Join(root, path);
			Directory.CreateDirectory(Path.GetDirectoryName(fullPath)!);
			File.WriteAllText(fullPath, content);
		}

		/// <summary>
		/// Deletes untracked files, and the directories that are left empty
		/// </summary>
		private static void DeleteExtras(string root, IEnumerable<string> paths)
		{
			foreach (string path in paths)
			{
				File.Delete(Path.Join(root, path));
				string? directory = Path.GetDirectoryName(Path.Join(root, path));
				while (directory != null && directory.Length > root.Length && Directory.Exists(directory) && !Directory.EnumerateFileSystemEntries(directory).Any())
				{
					Directory.Delete(directory);
					directory = Path.GetDirectoryName(directory);
				}
			}
		}

		/// <summary>
		/// Deletes a directory with a Lore repository in it, whose files under .lore may be read-only
		/// </summary>
		private void DeleteDirectory(string directory)
		{
			LoreFixture.TryDeleteDirectory(directory, TestContext.WriteLine);
		}

		private static string SnapshotContent(string branch, int number, string path)
		{
			return LoreFixture.GetSnapshot().Get(branch, number).Files.Single(x => x.Path == path).Content;
		}

		private async Task CloneNestedRepositoryAsync(string directory)
		{
			(int exitCode, string output) = await RunLoreAsync(TempDir, "repository", "clone", RepositoryUrl, directory, "--revision", LoreFixture.Spec(LoreFixture.MainBranch, 1));
			if (exitCode != 0)
			{
				Assert.Fail($"Unable to clone a nested repository: {output}");
			}
		}

		/// <summary>
		/// Stands in for a failing reset by deleting its targets file before it runs: lore fails on a missing targets file
		/// </summary>
		private static void BreakTargetsFile(string arguments)
		{
			Match match = Regex.Match(arguments, "^reset --targets (?:\"([^\"]+)\"|(\\S+))");
			if (match.Success)
			{
				File.Delete(match.Groups[1].Success ? match.Groups[1].Value : match.Groups[2].Value);
			}
		}

		private void SetDirtyFiles(string root, params string[] paths)
		{
			EditState(state =>
			{
				JsonArray dirty = new JsonArray();
				foreach (string path in paths)
				{
					string fullPath = Path.Join(root, path);
					dirty.Add(new JsonObject { ["ClientFile"] = fullPath, ["LocalFile"] = fullPath });
				}
				state["DirtyFiles"] = dirty;
			});
		}

		/// <summary>
		/// Edits State.json in the shape LoreMaterializer writes it. The JSON is edited here because the Operation property
		/// of the state record is not visible to these tests.
		/// </summary>
		private void EditState(Action<JsonObject> edit)
		{
			string path = Path.Join(MaterializerDir, "fixture-workspace", "State.json");
			JsonObject state = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
			edit(state);
			File.WriteAllText(path, state.ToJsonString());
		}

		/// <summary>
		/// Leaves the workspace as a sync that was killed on its way from main@5 to the preflight commit would: files
		/// written until it stopped, with the revision pointer still on main@5. The state is Dirty and
		/// records which operation was running, or no operation (null) as state from an older agent does.
		/// </summary>
		private async Task SimulateInterruptedSyncAsync(LoreMaterializer materializer, string? operation)
		{
			string root = materializer.SyncDir.FullName;
			await SyncAsync(materializer, LoreFixture.MainBranch, 5);
			WriteFile(root, "Notes/keep.txt", "an untracked file a re-clone would delete");

			// Files of the preflight commit: main.cpp and main.hpp (small files written in place) cut short, Preflight/only.txt
			// complete, Data/data.txt deleted and a stray temp file of a large file
			string mainCpp = SnapshotContent(LoreFixture.PreflightBranch, LoreFixture.PreflightRevision, "main.cpp");
			string mainHpp = SnapshotContent(LoreFixture.PreflightBranch, LoreFixture.PreflightRevision, "main.hpp");
			WriteFile(root, "main.cpp", mainCpp[..Math.Max(1, mainCpp.Length / 2)]);
			WriteFile(root, "main.hpp", mainHpp[..Math.Max(1, mainHpp.Length / 2)]);
			WriteFile(root, "Preflight/only.txt", SnapshotContent(LoreFixture.PreflightBranch, LoreFixture.PreflightRevision, "Preflight/only.txt"));
			File.Delete(Path.Join(root, "Data", "data.txt"));
			WriteFile(root, "Excluded/big.bin.~loretemp", "partial");

			EditState(state =>
			{
				state["Status"] = (int)LoreMaterializer.TransactionStatus.Dirty;
				if (operation != null)
				{
					state["Operation"] = operation;
				}
			});
		}

		/// <summary>
		/// A reset sync was the only repair: the clone directory was kept and no other walk ran. The untracked
		/// file written before the interruption survived.
		/// </summary>
		private static void AssertRepairedByResetSync(string root, List<string> issued)
		{
			Assert.AreEqual(1, issued.Count(IsResetSync));
			Assert.IsFalse(issued.Any(IsClone));
			Assert.IsFalse(issued.Any(IsFullReset));
			Assert.IsTrue(File.Exists(Path.Join(root, "Notes", "keep.txt")));
			DeleteExtras(root, ["Notes/keep.txt"]);
		}

		#endregion

		/// <summary>
		/// Syncs a job that removes untracked files when it finishes, and writes two step inputs: a tracked file it
		/// overwrote and an untracked one
		/// </summary>
		private async Task<(string Root, HashSet<FileReference> Files)> SyncWithStepInputsAsync(LoreMaterializer materializer)
		{
			string root = materializer.SyncDir.FullName;
			_workspace!.RevisionHash = await GetSignatureAsync(LoreFixture.MainBranch, 5);
			await materializer.SyncAsync(5, 0, new SyncOptions { RemoveUntracked = true }, TestContext.CancellationTokenSource.Token);
			WriteFile(root, "main.cpp", "overwritten by a step");
			WriteFile(root, "Source/A/input.txt", "untracked step input");
			return (root, [new FileReference(Path.Join(root, "main.cpp")), new FileReference(Path.Join(root, "Source", "A", "input.txt"))]);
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
		/// A job sync never walks the workspace, so a walk fails the test too.
		/// </summary>
		private async Task SyncAndAssertRevisionArgumentAsync(LoreMaterializer materializer, int number, string expectedRevision)
		{
			List<string> issued = await SyncCapturingAsync(materializer, number);

			Assert.IsTrue(issued.Any(x => IsClone(x) || IsSync(x)));
			Assert.IsTrue(issued.Where(x => IsClone(x) || IsSync(x)).All(x => x.Contains(expectedRevision, StringComparison.Ordinal)));
			Assert.IsFalse(issued.Any(IsWalk));
		}

		/// <summary>
		/// Syncs and returns the lore commands that ran. With a branch, the revision is looked up by signature;
		/// without, the workspace keeps the revision it has.
		/// </summary>
		private async Task<List<string>> SyncCapturingAsync(LoreMaterializer materializer, int number, string? branch = null)
		{
			if (branch != null)
			{
				_workspace!.RevisionHash = await GetSignatureAsync(branch, number);
			}

			int before = _commands!.Count;
			await materializer.SyncAsync(number, 0, new SyncOptions(), TestContext.CancellationTokenSource.Token);
			return [.. _commands.Skip(before)];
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

		private static bool IsSync(string arguments) => arguments.StartsWith("sync ", StringComparison.Ordinal);

		private static bool IsResetSync(string arguments) => IsSync(arguments) && arguments.Contains("--reset", StringComparison.Ordinal);

		private static bool IsPlainSync(string arguments) => IsSync(arguments) && !arguments.Contains("--reset", StringComparison.Ordinal);

		private static bool IsFullReset(string arguments) => arguments.StartsWith("reset . ", StringComparison.Ordinal);

		private static bool IsTargetedReset(string arguments) => arguments.StartsWith("reset --targets ", StringComparison.Ordinal);

		/// <summary>
		/// A command that walks the whole workspace: a reset sync or a reset of "."
		/// </summary>
		private static bool IsWalk(string arguments) => IsResetSync(arguments) || IsFullReset(arguments);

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
			materializer.OnCommand = command =>
			{
				recorded.Add(command);
				_onCommand?.Invoke(command);
			};
			commands = recorded;
			_commands = recorded;
			return materializer;
		}
	}
}
