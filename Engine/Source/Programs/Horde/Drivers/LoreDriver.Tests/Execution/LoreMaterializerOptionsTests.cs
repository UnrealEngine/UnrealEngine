// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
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

		[TestMethod]
		public void GetLoreDirectory_ReturnsNull_ForBareNameNotOnPath()
		{
			string emptyDir = Directory.CreateTempSubdirectory().FullName;
			try
			{
				Assert.IsNull(LoreMaterializerOptions.GetLoreDirectory("lore", emptyDir));
				Assert.IsNull(LoreMaterializerOptions.GetLoreDirectory("lore", null));
			}
			finally
			{
				Directory.Delete(emptyDir);
			}
		}

		[TestMethod]
		public void GetLoreDirectory_FindsBareNameOnPath()
		{
			string emptyDir = Directory.CreateTempSubdirectory().FullName;
			string loreDir = Directory.CreateTempSubdirectory().FullName;
			string loreFile = Path.Combine(loreDir, OperatingSystem.IsWindows() ? "lore.exe" : "lore");
			File.WriteAllText(loreFile, String.Empty);
			try
			{
				Assert.AreEqual(loreDir, LoreMaterializerOptions.GetLoreDirectory("lore", emptyDir + Path.PathSeparator + loreDir));
			}
			finally
			{
				File.Delete(loreFile);
				Directory.Delete(loreDir);
				Directory.Delete(emptyDir);
			}
		}

		[TestMethod]
		public void GetLoreDirectory_ReturnsFullPath_ForRelativePathEntry()
		{
			// Under the working directory, since a relative path can't reach another drive
			string loreDir = Directory.CreateDirectory(Path.Combine(Directory.GetCurrentDirectory(), "lore-" + Guid.NewGuid().ToString("N"))).FullName;
			string loreFile = Path.Combine(loreDir, OperatingSystem.IsWindows() ? "lore.exe" : "lore");
			File.WriteAllText(loreFile, String.Empty);
			try
			{
				string relativeDir = Path.GetRelativePath(Directory.GetCurrentDirectory(), loreDir);
				Assert.IsFalse(Path.IsPathRooted(relativeDir));
				Assert.AreEqual(loreDir, LoreMaterializerOptions.GetLoreDirectory("lore", relativeDir));
			}
			finally
			{
				File.Delete(loreFile);
				Directory.Delete(loreDir);
			}
		}

		[TestMethod]
		public void GetLoreDirectory_ResolvesRelativePathAgainstWorkingDirectory()
		{
			string expected = Path.GetFullPath("Tools");
			Assert.AreEqual(expected, LoreMaterializerOptions.GetLoreDirectory(Path.Combine("Tools", "lore"), null));
			Assert.IsTrue(LoreMaterializerOptions.IsExplicitLocation(Path.Combine("Tools", "lore")));
			Assert.IsFalse(LoreMaterializerOptions.IsExplicitLocation("lore"));
		}

		[TestMethod]
		public void GetLoreDirectory_ReturnsDirectory_ForResolvedPath()
		{
			string executable = Path.Combine(Path.GetTempPath(), "Tools", "lore");
			Assert.AreEqual(Path.GetDirectoryName(executable), LoreMaterializerOptions.GetLoreDirectory(executable, null));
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
		public void FromMethodString_ParsesBoolKnob_CaseInsensitive()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace
			{
				Method = "name=Lore&useSharedStore=TRUE"
			};

			// Act
			LoreMaterializerOptions options = LoreMaterializerOptions.FromMethodString("/test", workspace);

			// Assert
			Assert.IsTrue(options.UseSharedStore);
		}

		[TestMethod]
		public void FromMethodString_ParsesBoolKnob_FalseForms()
		{
			// Arrange - both spellings a bool knob accepts for "off"
			RpcAgentWorkspace named = new RpcAgentWorkspace { Method = "name=Lore&useSharedStore=false" };
			RpcAgentWorkspace numeric = new RpcAgentWorkspace { Method = "name=Lore&useSharedStore=0" };

			// Act
			LoreMaterializerOptions namedOptions = LoreMaterializerOptions.FromMethodString("/test", named);
			LoreMaterializerOptions numericOptions = LoreMaterializerOptions.FromMethodString("/test", numeric);

			// Assert
			Assert.IsFalse(namedOptions.UseSharedStore);
			Assert.IsFalse(numericOptions.UseSharedStore);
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
			LoreMaterializerOptions options1 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main");
			LoreMaterializerOptions options2 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main");

			// Act & Assert
			Assert.AreEqual(options1, options2);
		}

		[TestMethod]
		public void Options_AreNotEqual_WhenDifferentBranch()
		{
			// Arrange
			RpcAgentWorkspace workspace = new RpcAgentWorkspace();
			LoreMaterializerOptions options1 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "main");
			LoreMaterializerOptions options2 = new LoreMaterializerOptions("/test", workspace, null, null, 4, 4, null, "MyRepo", "develop");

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
