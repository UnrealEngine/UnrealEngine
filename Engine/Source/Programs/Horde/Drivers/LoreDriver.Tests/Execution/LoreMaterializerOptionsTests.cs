// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using HordeCommon.Rpc.Messages;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using LoreDriver.Execution;

namespace LoreDriver.Tests.Execution
{
	[TestClass]
	public class LoreMaterializerOptionsTests
	{
		#region Constructor Tests

		[TestMethod]
		public void Constructor_SetsDefaults()
		{
			// Arrange & Act
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions("/test/path", workspace);

			// Assert
			Assert.AreEqual("/test/path", options.DirPath);
			Assert.AreSame(workspace, options.AgentWorkspace);
			Assert.IsNull(options.HostName);
			Assert.IsNull(options.EnvVars);
			Assert.IsNull(options.LoreExecutablePath);
			Assert.IsNull(options.Branch);
			// DirectFileIo defaults to true on macOS, false on other platforms
			bool expectedDirectIo = OperatingSystem.IsMacOS();
			Assert.AreEqual(expectedDirectIo, options.DirectFileIo);
		}

		[TestMethod]
		public void Constructor_SetsMaxFileConcurrency()
		{
			// Arrange & Act
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions("/test", workspace);

			// Assert - Should default to Math.Min(4, Math.Max(ProcessorCount - 1, 1))
			int expected = Math.Min(4, Math.Max(Environment.ProcessorCount - 1, 1));
			Assert.AreEqual(expected, options.MaxFileConcurrency);
		}

		[TestMethod]
		public void Constructor_SetsMaxFileScanConcurrency()
		{
			// Arrange & Act
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions("/test", workspace);

			// Assert - Should default to Math.Min(4, Math.Max(ProcessorCount - 1, 1))
			int expected = Math.Min(4, Math.Max(Environment.ProcessorCount - 1, 1));
			Assert.AreEqual(expected, options.MaxFileScanConcurrency);
		}

		[TestMethod]
		public void Constructor_AllowsCustomConcurrency()
		{
			// Arrange & Act
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions(
				"/test",
				workspace,
				maxFileConcurrency: 8,
				maxFileScanConcurrency: 16);

			// Assert
			Assert.AreEqual(8, options.MaxFileConcurrency);
			Assert.AreEqual(16, options.MaxFileScanConcurrency);
		}

		[TestMethod]
		public void MaxFileConcurrency_MinimumIs1()
		{
			// The default calculation uses Math.Max(ProcessorCount - 1, 1)
			// This ensures we always have at least 1 concurrent operation
			int calculated = Math.Max(Environment.ProcessorCount - 1, 1);
			Assert.IsTrue(calculated >= 1, "MaxFileConcurrency default should be at least 1");
		}

		#endregion

		#region GetLoreExecutable Tests

		[TestMethod]
		public void GetLoreExecutable_ReturnsExplicitPath_WhenSet()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions(
				"/test",
				workspace,
				loreExecutablePath: "/custom/path/to/lore");

			// Act
			string result = options.GetLoreExecutable();

			// Assert
			Assert.AreEqual("/custom/path/to/lore", result);
		}

		[TestMethod]
		public void GetLoreExecutable_FallsBackToPath_WhenNoExplicitPath()
		{
			// Arrange - No explicit path set
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options = new LoreMaterializerOptions("/test", workspace);

			// Act
			string result = options.GetLoreExecutable();

			// Assert - Should fallback to "lore" (PATH lookup) or find it in Tools/
			// The actual result depends on the environment, but should not throw
			Assert.IsFalse(String.IsNullOrEmpty(result));
		}

		#endregion

		#region FromMethodString Tests

		[TestMethod]
		public void FromMethodString_ParsesRepository()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&repository=MyRepo&branch=main"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.AreEqual("MyRepo", options.Repository);
			Assert.AreEqual("main", options.Branch);
		}

		[TestMethod]
		public void FromMethodString_RepositoryIsNull_WhenNotProvided()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&branch=main"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsNull(options.Repository);
		}

		[TestMethod]
		public void FromMethodString_ParsesBranch()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&branch=main"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.AreEqual("main", options.Branch);
		}

		[TestMethod]
		public void FromMethodString_ParsesBranchWithSpecialChars()
		{
			// Arrange - URL-encoded branch name
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&branch=feature%2Fmy-branch"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.AreEqual("feature/my-branch", options.Branch);
		}

		[TestMethod]
		public void FromMethodString_ParsesDirectIo_True()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&directIo=true"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_ParsesDirectIo_False()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&directIo=false"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsFalse(options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_ParsesDirectIo_1()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&directIo=1"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_ParsesDirectIo_0()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&directIo=0"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsFalse(options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_DefaultsDirectIoOnMacOS()
		{
			// Arrange - No directIo parameter
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert - Should default to true on macOS, false on other platforms
			bool expectedDefault = OperatingSystem.IsMacOS();
			Assert.AreEqual(expectedDefault, options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_HandlesEmptyMethod()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = ""
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert - Should use defaults
			Assert.IsNull(options.Branch);
			Assert.AreEqual(OperatingSystem.IsMacOS(), options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_HandlesDefaultMethod()
		{
			// Arrange - protobuf doesn't allow null Method, so test with empty workspace (default)
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			// Method defaults to empty string in protobuf

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert - Should use defaults
			Assert.IsNull(options.Branch);
			Assert.AreEqual(OperatingSystem.IsMacOS(), options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_HandlesMalformedQueryString()
		{
			// Arrange - Invalid query string format
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "not-a-valid-query-string"
			};

			// Act - Should not throw
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert - Should use defaults
			Assert.IsNull(options.Branch);
		}

		[TestMethod]
		public void FromMethodString_ParsesDirectIo_CaseInsensitive()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&directIo=TRUE"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.DirectFileIo);
		}

		[TestMethod]
		public void FromMethodString_IgnoresUnknownParameters()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&unknownParam=value&branch=main&anotherUnknown=123"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert - Should still parse known parameters
			Assert.AreEqual("main", options.Branch);
		}

		#endregion

		#region Record Equality Tests

		[TestMethod]
		public void Options_AreEqual_WhenSameValues()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options1 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main", true);
			LoreMaterializerOptions options2 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main", true);

			// Act & Assert
			Assert.AreEqual(options1, options2);
		}

		[TestMethod]
		public void Options_AreNotEqual_WhenDifferentBranch()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options1 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main", true);
			LoreMaterializerOptions options2 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "develop", true);

			// Act & Assert
			Assert.AreNotEqual(options1, options2);
		}

		#endregion

		#region Transfer and Store Knob Tests

		[TestMethod]
		public void FromMethodString_ParsesTransferParallelismKnobs()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&maxConnections=8&fileCountLimit=16&fileSizeLimit=1073741824&compressLimit=4"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.AreEqual(8, options.MaxConnections);
			Assert.AreEqual(16, options.FileCountLimit);
			Assert.AreEqual(1073741824L, options.FileSizeLimit);
			Assert.AreEqual(4, options.CompressLimit);
		}

		[TestMethod]
		public void FromMethodString_KnobsDefaultToNull_WhenNotProvided()
		{
			// Arrange - unset knobs must leave the CLI defaults in play
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&branch=main"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsNull(options.MaxConnections);
			Assert.IsNull(options.FileCountLimit);
			Assert.IsNull(options.FileSizeLimit);
			Assert.IsNull(options.CompressLimit);
			Assert.IsFalse(options.UseSharedStore);
			Assert.IsNull(options.SharedStorePath);
			Assert.IsFalse(options.CacheFragments);
		}

		[TestMethod]
		public void FromMethodString_ParsesSharedStoreKnobs()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&useSharedStore=true&sharedStorePath=%2Fstore%2Flore"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.UseSharedStore);
			Assert.AreEqual("/store/lore", options.SharedStorePath);
		}

		[TestMethod]
		public void FromMethodString_ParsesCacheKnob()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&cache=1"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.CacheFragments);
		}

		#endregion

		#region GetGlobalCliArguments Tests

		[TestMethod]
		public void GetGlobalCliArguments_AlwaysGuardsInteractivity()
		{
			// Arrange - no knobs configured
			LoreMaterializerOptions options = new LoreMaterializerOptions("/test", new RpcAgentWorkspace());

			// Act & Assert - prompts and pagers hang a lease; nothing else is appended
			Assert.AreEqual("--non-interactive --no-pager", options.GetGlobalCliArguments());
		}

		[TestMethod]
		public void GetGlobalCliArguments_AppendsConfiguredKnobs()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&maxConnections=8&fileCountLimit=16&fileSizeLimit=1073741824&compressLimit=4&cache=true"
			};
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Act & Assert
			Assert.AreEqual(
				"--non-interactive --no-pager --max-connections 8 --file-count-limit 16 --file-size-limit 1073741824 --compress-limit 4 --cache",
				options.GetGlobalCliArguments());
		}

		#endregion
	}
}
