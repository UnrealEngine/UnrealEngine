// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using AutomationScripts.Oplog;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.Oplog
{
	/// <summary>
	/// Tests for -ChunkAssignmentOpName: which key the chunk assignment op is written under, which steps of the run feed
	/// packaging, and when a build refuses a named op.
	/// </summary>
	[TestClass]
	public sealed class ChunkAssignmentOpNameTests
	{
		[TestMethod]
		[DataRow(null)]
		[DataRow("")]
		[DataRow("ChunkAssignment")]
		public void ResolveKey_DefaultNames_GiveThePackagingKey(string? opName)
		{
			Assert.AreEqual("ChunkAssignment", ProjectParams.ResolveChunkAssignmentOpKey(opName));
		}

		[TestMethod]
		[DataRow("Simulated", "ChunkAssignment.Simulated")]
		[DataRow("Pre_Edit_2", "ChunkAssignment.Pre_Edit_2")]
		[DataRow("EndCook", "ChunkAssignment.EndCook")]
		[DataRow("chunkassignment", "ChunkAssignment.chunkassignment")]
		public void ResolveKey_Name_IsPrefixed(string opName, string expectedKey)
		{
			Assert.AreEqual(expectedKey, ProjectParams.ResolveChunkAssignmentOpKey(opName));
		}

		[TestMethod]
		[DataRow("a.b")]
		[DataRow("a b")]
		[DataRow("a-b")]
		[DataRow("a/b")]
		[DataRow("..")]
		[DataRow("Sim\u00e9")]
		[DataRow("CON")]
		[DataRow("nul")]
		[DataRow("Com1")]
		[DataRow("LPT9")]
		public void ResolveKey_InvalidName_Throws(string opName)
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ResolveChunkAssignmentOpKey(opName));
		}

		[TestMethod]
		public void RunSteps_DefaultKey_RunsEveryPackagingStep()
		{
			ChunkAssignmentRunSteps steps = ChunkAssignmentRunSteps.For(ProjectParams.DefaultChunkAssignmentOpKey);

			Assert.IsTrue(steps.IsDefaultOp);
			Assert.IsTrue(steps.GiveAssignerWriter);
			Assert.IsTrue(steps.WriteVersePaths);
			Assert.IsTrue(steps.RunCommandlet);
			Assert.IsTrue(steps.RunLocResChunker);
		}

		[TestMethod]
		public void RunSteps_NamedKey_SkipsEveryPackagingStep()
		{
			ChunkAssignmentRunSteps steps = ChunkAssignmentRunSteps.For(ProjectParams.ResolveChunkAssignmentOpKey("Simulated"));

			Assert.IsFalse(steps.IsDefaultOp);
			Assert.IsFalse(steps.GiveAssignerWriter);
			Assert.IsFalse(steps.WriteVersePaths);
			Assert.IsFalse(steps.RunCommandlet);
			Assert.IsFalse(steps.RunLocResChunker);
		}

		[TestMethod]
		public void Validate_NamedOpWithoutStop_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: false));
		}

		[TestMethod]
		public void Validate_NamedOpWithStop_Passes()
		{
			ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true);
		}

		[TestMethod]
		public void Validate_NamedOpPreStaged_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true, PreStaged: true));
		}

		[TestMethod]
		public void Validate_NamedOpOnSeveralPlatforms_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true, StagedPlatformCount: 2));
		}

		[TestMethod]
		public void Validate_NamedOpOnNoPlatform_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true, StagedPlatformCount: 0));
		}

		[TestMethod]
		[DataRow("-CookOnTheFly")]
		[DataRow("-SkipPak")]
		[DataRow("-SkipIoStore")]
		public void Validate_NamedOpWithoutPackageStore_Throws(string packageStoreSkipFlag)
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true, PackageStoreSkipFlag: packageStoreSkipFlag));
		}

		[TestMethod]
		public void Validate_NamedOpWithoutStageOrPak_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("Simulated", StopAfterChunkAssignment: true, RunsStageStep: false));
		}

		[TestMethod]
		public void Validate_DefaultOpPreStagedOnSeveralPlatforms_Passes()
		{
			ProjectParams.ValidateChunkAssignmentOpName("ChunkAssignment", StopAfterChunkAssignment: false, PreStaged: true, StagedPlatformCount: 3);
		}

		[TestMethod]
		public void Validate_DefaultOpOnNoPlatformWithSkipPak_Passes()
		{
			ProjectParams.ValidateChunkAssignmentOpName("ChunkAssignment", StopAfterChunkAssignment: false, StagedPlatformCount: 0, PackageStoreSkipFlag: "-SkipPak");
		}

		[TestMethod]
		[DataRow(null)]
		[DataRow("")]
		[DataRow("ChunkAssignment")]
		public void Validate_DefaultOpWithoutStop_Passes(string? opName)
		{
			ProjectParams.ValidateChunkAssignmentOpName(opName, StopAfterChunkAssignment: false);
		}

		[TestMethod]
		[DataRow("..")]
		[DataRow("a/b")]
		[DataRow("a\\b")]
		[DataRow("C:")]
		[DataRow("")]
		public void NamedRunOutputDir_PlatformThatIsNotOneDirectoryName_Throws(string cookPlatform)
		{
			DirectoryReference projectDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "ChunkAssignmentOpNameTests", "Project"));
			Assert.ThrowsExactly<AutomationException>(() => OplogChunkAssigner.GetNamedRunOutputDir(projectDir, cookPlatform, "Simulated"));
		}

		[TestMethod]
		public void NamedRunOutputDir_IsOutsideTheCookOutput()
		{
			DirectoryReference projectDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "ChunkAssignmentOpNameTests", "Project"));
			DirectoryReference outputDir = OplogChunkAssigner.GetNamedRunOutputDir(projectDir, "WindowsClient", "Simulated");

			Assert.AreEqual(DirectoryReference.Combine(projectDir, "Saved", "ChunkAssignment", "WindowsClient", "Simulated"), outputDir);
			Assert.IsFalse(outputDir.IsUnderDirectory(DirectoryReference.Combine(projectDir, "Saved", "Cooked")));
		}

		[TestMethod]
		public void Validate_InvalidNameWithStop_Throws()
		{
			Assert.ThrowsExactly<AutomationException>(() => ProjectParams.ValidateChunkAssignmentOpName("a.b", StopAfterChunkAssignment: true));
		}
	}
}
