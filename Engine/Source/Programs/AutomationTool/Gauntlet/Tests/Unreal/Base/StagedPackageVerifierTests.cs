// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.Unreal.Base
{
	/// <summary>
	/// The Win64 staged package check, one scenario per staging mode: in-memory stages, and one stage on a temp folder (no build)
	/// </summary>
	[TestClass]
	public sealed class StagedPackageVerifierTests
	{
		private const string Exe = "Game/Binaries/Win64/Game.exe";
		private const string NonUFS = "Manifest_NonUFSFiles_Win64.txt";
		private const string UFS = "Manifest_UFSFiles_Win64.txt";
		private const string Paks = "Game/Content/Paks/";

		/// <summary>A pak + IoStore stage as the templates produce it (UAT stages global.utoc in the project's Content/Paks)</summary>
		private static StagedPackageSnapshot NewPakIoStoreStage()
		{
			StagedPackageSnapshot Snapshot = new StagedPackageSnapshot
			{
				StageDir = "C:/Stage/Windows",
				ManifestDir = "C:/Stage/Windows",
				PlatformName = "Win64",
				StageDirExists = true,
				ExecutablePath = Exe,
			};
			Snapshot.Manifests[NonUFS] = new List<string> { Exe };
			Snapshot.Manifests[UFS] = new List<string> { "Game/Content/Map.umap", Paks + "Game-Windows.pak" };
			Stage(Snapshot, Exe, Paks + "Game-Windows.pak", Paks + "Game-Windows.utoc", Paks + "Game-Windows.ucas", Paks + "global.utoc", Paks + "global.ucas");
			return Snapshot;
		}

		/// <summary>A stage with a missing manifest, a missing listed file, an empty pak and unpaired IoStore containers</summary>
		private static StagedPackageSnapshot NewIncompleteStage()
		{
			StagedPackageSnapshot Snapshot = NewPakIoStoreStage();
			Snapshot.Manifests.Remove(UFS);
			Snapshot.Manifests[NonUFS].Add("Game/Binaries/Win64/Missing.dll");
			Snapshot.Files[Paks + "Game-Windows.pak"] = 0;
			Snapshot.Files.Remove(Paks + "Game-Windows.ucas");
			Stage(Snapshot, Paks + "Other-Windows_s2.ucas");
			return Snapshot;
		}

		private static void Stage(StagedPackageSnapshot Snapshot, params string[] StagedPaths)
		{
			foreach (string StagedPath in StagedPaths)
			{
				Snapshot.Files[StagedPath] = 100;
			}
		}

		private static string Failures(PackageCheckResult Result) => string.Join(" | ", Result.Failures.Select(Message => Message.ToString()));

		private static void AssertPassed(StagedPackageSnapshot Snapshot)
		{
			PackageCheckResult Result = StagedPackageVerifier.Evaluate(Snapshot);
			Assert.IsTrue(Result.Passed, "Expected a pass, got: " + Failures(Result));
		}

		private static void AssertFailedWith(StagedPackageSnapshot Snapshot, params string[] Expected)
		{
			string Found = Failures(StagedPackageVerifier.Evaluate(Snapshot));
			foreach (string Part in Expected)
			{
				StringAssert.Contains(Found, Part);
			}
		}

		[TestMethod]
		public void Evaluate_PakAndIoStoreStage_Passes()
		{
			StagedPackageSnapshot Snapshot = NewPakIoStoreStage();
			// Look-alikes that must not count as game containers: the crash reporter's pak, a plugin's data pak, an extra data partition
			Stage(Snapshot, "Engine/Programs/CrashReportClient/Content/Paks/CrashReportClient.pak", "Game/Plugins/X/Data/Extra.pak", Paks + "Game-Windows_s1.ucas");

			PackageCheckResult Result = StagedPackageVerifier.Evaluate(Snapshot);

			Assert.IsTrue(Result.Passed, Failures(Result));
			Assert.IsFalse(Result.Warnings.Any());
			StringAssert.Contains(Result.Messages.Last().ToString(), "global and main game containers present");
		}

		[TestMethod]
		public void Evaluate_UnreadableManifest_Throws()
		{
			// A manifest the host can't read (locked, no access) says nothing about the package, like a folder that can't be listed
			StagedPackageSnapshot Snapshot = NewPakIoStoreStage();
			Snapshot.Manifests.Remove(UFS);
			Snapshot.UnreadableManifests[UFS] = "in use";

			Assert.AreEqual("Package output check: could not read Manifest_UFSFiles_Win64.txt in C:/Stage/Windows: in use",
				Assert.ThrowsExactly<PackageVerifierException>(() => StagedPackageVerifier.Evaluate(Snapshot)).Message);
		}

		[TestMethod]
		public void Evaluate_GlobalUtocOutsideProjectPaks_Fails()
		{
			// The game mounts global.utoc only from <Project>/Content/Paks, so one elsewhere does not count
			StagedPackageSnapshot Snapshot = NewPakIoStoreStage();
			Snapshot.Files.Remove(Paks + "global.utoc");
			Snapshot.Files.Remove(Paks + "global.ucas");
			Stage(Snapshot, "Engine/Content/Paks/global.utoc", "Engine/Content/Paks/global.ucas");

			AssertFailedWith(Snapshot, "no <Project>/Content/Paks/global.utoc");
		}

		[TestMethod]
		public void Evaluate_IncompleteOrBrokenFiles_FailsWithEachProblem()
		{
			AssertFailedWith(NewIncompleteStage(),
				"Manifest_UFSFiles_Win64.txt is missing from C:/Stage/Windows",
				"1 expected files are missing from C:/Stage/Windows. First 1: Game/Binaries/Win64/Missing.dll",
				"1 .pak or .utoc files are empty: Game/Content/Paks/Game-Windows.pak",
				"2 IoStore containers are missing their .utoc or .ucas partner: Game/Content/Paks/Game-Windows.utoc, Game/Content/Paks/Other-Windows_s2.ucas");
		}

		[TestMethod]
		public void Evaluate_StageFolderMissing_FailsWithOnlyThat()
		{
			StagedPackageSnapshot Snapshot = NewIncompleteStage();
			Snapshot.StageDirExists = false;
			Assert.AreEqual("Package output check: C:/Stage/Windows does not exist", Failures(StagedPackageVerifier.Evaluate(Snapshot)));
		}

		[TestMethod]
		public void Evaluate_NoContainerListed_NeedsTheMainContainer()
		{
			// -skippak / -PrePak / IoStore only: the UFS manifest lists no container and none of its files are loose
			StagedPackageSnapshot Packed = NewPakIoStoreStage();
			Packed.Manifests[UFS] = new List<string> { "Game/Content/Map.umap" };
			AssertPassed(Packed);
			Packed.Files.Remove(Paks + "Game-Windows.pak");
			Packed.Files.Remove(Paks + "Game-Windows.utoc");
			Packed.Files.Remove(Paks + "Game-Windows.ucas");
			AssertFailedWith(Packed, "there is no <Project>-<Platform> or pakchunk0 container");
		}

		[TestMethod]
		public void Evaluate_AllFilesLoose_FailsWhileTheMainContainerIsAlsoStaged()
		{
			// Loose: every listed file staged; a leftover main container would be mounted instead of them
			StagedPackageSnapshot Loose = NewPakIoStoreStage();
			Loose.Manifests[UFS] = new List<string> { "Game/Content/Map.umap" };
			Stage(Loose, "Game/Content/Map.umap");
			AssertFailedWith(Loose, "all staged loose, but the main game container is also staged");
			foreach (string Container in Loose.Files.Keys.Where(Name => Name.StartsWith(Paks)).ToList())
			{
				Loose.Files.Remove(Container);
			}
			AssertPassed(Loose);
		}

		[TestMethod]
		public void Evaluate_GeneratePatchStage_NeedsTheListedReleaseContainers()
		{
			StagedPackageSnapshot Snapshot = NewPakIoStoreStage();
			Snapshot.Manifests[UFS].Add(Paks + "Game-Windows_Release.utoc");
			// A cooked file with a container extension outside Content/Paks is packed, not a container
			Snapshot.Manifests[UFS].Add("Game/Content/Data/Settings.umeta");

			AssertFailedWith(Snapshot, "First 1: Game/Content/Paks/Game-Windows_Release.utoc");

			Stage(Snapshot, Paks + "Game-Windows_Release.utoc", Paks + "Game-Windows_Release.ucas");
			AssertPassed(Snapshot);
		}

		[TestMethod]
		public void ReadPackageOutput_FolderError_ThrowsVerifierException()
		{
			// A folder that changes or can't be listed while it is read shows nothing about the package
			Assert.AreEqual("Package output check: could not read C:/Stage/Windows: in use",
				Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.ReadPackageOutput<int>("C:/Stage/Windows", () => throw new IOException("in use"))).Message);
			Assert.AreEqual("Package output check: could not read C:/Stage/Windows: denied",
				Assert.ThrowsExactly<PackageVerifierException>(() => PackageVerifiers.ReadPackageOutput<int>("C:/Stage/Windows", () => throw new UnauthorizedAccessException("denied"))).Message);
		}

		[TestMethod]
		public void ReadPackageOutput_OtherError_IsNotHidden()
		{
			Assert.ThrowsExactly<InvalidOperationException>(() => PackageVerifiers.ReadPackageOutput<int>("C:/Stage/Windows", () => throw new InvalidOperationException("bug")));
		}

		[TestMethod]
		public void ReadPackageOutput_NoError_ReturnsTheValue()
		{
			Assert.AreEqual(3, PackageVerifiers.ReadPackageOutput("C:/Stage/Windows", () => 3));
		}

		[TestMethod]
		public void HostFileNameComparer_NamesDifferingOnlyInCase_AreEqualExceptOnLinux()
		{
			// Windows and Mac volumes ignore case by default; a Linux file system does not
			Assert.AreEqual(!OperatingSystem.IsLinux(), PackageVerifiers.HostFileNameComparer.Equals("Game-Windows.PAK", "Game-Windows.pak"));
			Assert.IsTrue(PackageVerifiers.HostFileNameComparer.Equals("Game-Windows.pak", "Game-Windows.pak"));
		}

		/// <summary>
		/// A -SeparateDebugInfo stage on a temp folder: the manifests and debug files are in the sibling &lt;stage folder&gt;Debug, and the
		/// listed Game.pdb is not there yet
		/// </summary>
		private sealed class SeparateDebugInfoStage : IDisposable
		{
			public readonly string Root = Path.Combine(Path.GetTempPath(), "PackageVerifierTests-" + Guid.NewGuid().ToString("N"));
			public string StageDir => Path.Combine(Root, "Windows");
			public string DebugDir => Path.Combine(Root, "WindowsDebug");

			public SeparateDebugInfoStage()
			{
				Directory.CreateDirectory(Path.Combine(StageDir, "Game", "Binaries", "Win64"));
				File.WriteAllText(Path.Combine(StageDir, "Game", "Binaries", "Win64", "Game.exe"), "exe");
				Directory.CreateDirectory(DebugDir);
				File.WriteAllText(Path.Combine(DebugDir, NonUFS), Exe + "\t2026.12.04-00.00.00\n");
				File.WriteAllText(Path.Combine(DebugDir, UFS), "Game/Content/Map.umap\t0\n");
				File.WriteAllText(Path.Combine(DebugDir, "Manifest_DebugFiles_Win64.txt"), "Game.pdb\t0\n");
				Directory.CreateDirectory(Path.Combine(StageDir, "Game", "Content"));
				File.WriteAllText(Path.Combine(StageDir, "Game", "Content", "Map.umap"), "map");
			}

			public StagedPackageSnapshot Read() => StagedPackageSnapshot.Read(StageDir, Path.Combine("Game", "Binaries", "Win64", "Game.exe"), "Win64");

			public void Dispose()
			{
				if (Directory.Exists(Root))
				{
					Directory.Delete(Root, true);
				}
			}
		}

		[TestMethod]
		public void Read_SeparateDebugInfo_ChecksTheDebugFolder()
		{
			using SeparateDebugInfoStage DebugStage = new SeparateDebugInfoStage();

			AssertFailedWith(DebugStage.Read(), "1 listed debug files are missing from " + DebugStage.DebugDir);

			File.WriteAllText(Path.Combine(DebugStage.DebugDir, "Game.pdb"), "pdb");
			AssertPassed(DebugStage.Read());
		}

		[TestMethod]
		public void Read_ManifestsInTheStageFolder_IgnoresTheDebugFolder()
		{
			using SeparateDebugInfoStage DebugStage = new SeparateDebugInfoStage();

			// Manifests in the stage folder win: a leftover debug sibling is not read
			File.WriteAllText(Path.Combine(DebugStage.StageDir, NonUFS), Exe + "\t0\n");
			File.WriteAllText(Path.Combine(DebugStage.StageDir, UFS), "Game/Content/Map.umap\t0\n");
			Assert.IsFalse(DebugStage.Read().ManifestsInDebugDir);
		}
	}
}
