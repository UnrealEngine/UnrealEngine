// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolProcessSnapshotTests
	{
		[DllImport("kernel32.dll", EntryPoint = "CreateHardLinkW", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		internal static extern bool CreateHardLink(string alias, string original, IntPtr security);

		[DllImport("/usr/lib/libSystem.B.dylib", EntryPoint = "link", SetLastError = true)]
		static extern int CreateMacHardLink([MarshalAs(UnmanagedType.LPUTF8Str)] string original, [MarshalAs(UnmanagedType.LPUTF8Str)] string alias);

		static string Executable(string directory = "configured") => Path.GetFullPath(Path.Combine(Path.GetTempPath(), "ToolRuntime", directory, "Tool"));

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void LaunchContextsCompareRuntimeFilesByTheirPhysicalIdentity(bool scriptRuntime)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-runtime-context-");
			try
			{
				string runtime = Path.Combine(directory.FullName, "node.exe");
				string alias = Path.Combine(directory.FullName, "NODE.EXE");
				string script = Path.Combine(directory.FullName, "cli.js");
				File.WriteAllText(runtime, "fixture");
				bool sameFile = File.Exists(alias);
				if (!sameFile)
				{
					File.WriteAllText(alias, "different runtime");
				}
				ToolLaunchContext original = new ToolLaunchContext(new ToolId("node-test"), new ToolLaunchProfileId(), new DirectoryReference(directory.FullName), new ToolConfig())
				{
					RuntimeExecutablePaths = scriptRuntime ? Array.Empty<string>() : new[] { runtime },
					RuntimeScriptPaths = scriptRuntime ? new Dictionary<string, string> { { script, runtime } } : new Dictionary<string, string>(),
				};
				ToolLaunchContext changed = original with
				{
					RuntimeExecutablePaths = scriptRuntime ? Array.Empty<string>() : new[] { alias },
					RuntimeScriptPaths = scriptRuntime ? new Dictionary<string, string> { { script, alias } } : new Dictionary<string, string>(),
				};
				Assert.Equal(sameFile, original.MatchesApplication(changed));
				File.Delete(alias);
				Assert.False(original.MatchesApplication(changed));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void LaunchContextsCompareScriptFilesByTheirPhysicalIdentity()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-script-context-");
			try
			{
				string script = Path.Combine(directory.FullName, "cli.js");
				string alias = Path.Combine(directory.FullName, "CLI.JS");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				File.WriteAllText(script, "fixture");
				bool sameFile = File.Exists(alias);
				if (!sameFile)
				{
					File.WriteAllText(alias, "different script");
				}
				ToolLaunchContext original = new ToolLaunchContext(new ToolId("node-test"), new ToolLaunchProfileId(), new DirectoryReference(directory.FullName), new ToolConfig())
				{
					RuntimeScriptPaths = new Dictionary<string, string> { { script, runtime } },
				};
				ToolLaunchContext changed = original with { RuntimeScriptPaths = new Dictionary<string, string> { { alias, runtime } } };
				Assert.Equal(sameFile, original.MatchesApplication(changed));
				File.Delete(alias);
				Assert.False(original.MatchesApplication(changed));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void LaunchContextsKeepDistinctWrappersWhenAnotherContextContainsPhysicalAliases()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-script-context-");
			try
			{
				string script = Path.Combine(directory.FullName, "cli.js");
				string alias = Path.Combine(directory.FullName, "CLI.JS");
				string other = Path.Combine(directory.FullName, "other.js");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				File.WriteAllText(script, "fixture");
				File.WriteAllText(other, "different wrapper");
				if (!File.Exists(alias))
				{
					bool created = false;
					try
					{
						File.CreateSymbolicLink(alias, script);
						created = true;
					}
					catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
					{
					}
					Assert.SkipUnless(created, "The current user cannot create the physical-alias fixture on this filesystem.");
				}
				ToolLaunchContext original = new ToolLaunchContext(new ToolId("node-test"), new ToolLaunchProfileId(), new DirectoryReference(directory.FullName), new ToolConfig())
				{
					RuntimeScriptPaths = new Dictionary<string, string> { { script, runtime }, { alias, runtime } },
				};
				ToolLaunchContext changed = original with { RuntimeScriptPaths = new Dictionary<string, string> { { script, runtime }, { other, runtime } } };
				Assert.False(original.MatchesApplication(changed));
				Assert.False(changed.MatchesApplication(original));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void CanonicalFileIdentityKeepsCaseDistinctExecutablesSeparate()
		{
			string upper = Executable("same-location");
			string lower = Path.Combine(Path.GetDirectoryName(upper)!, "tool");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { upper, lower },
				new[] { new ToolProcessSnapshot.ProcessInfo("tool", lower) }, true, path => path);
			Assert.Equal(2, statuses.Count);
			Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[upper]);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[lower]);
		}

		[Fact]
		public void CanonicalFileIdentityRecognizesCaseAliasesForTheSameFile()
		{
			string upper = Executable("same-location");
			string lower = Path.Combine(Path.GetDirectoryName(upper)!, "tool");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { upper },
				new[] { new ToolProcessSnapshot.ProcessInfo("tool", lower) }, true, _ => upper);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[upper]);
		}

		[Theory]
		[InlineData("selected", false, ToolRuntimeStatus.Running)]
		[InlineData("versioned", false, ToolRuntimeStatus.Running)]
		[InlineData("lts-selected", false, ToolRuntimeStatus.Running)]
		[InlineData("lts-unrelated", false, ToolRuntimeStatus.NotRunning)]
		[InlineData("selected", true, ToolRuntimeStatus.Running)]
		[InlineData("unrelated", false, ToolRuntimeStatus.NotRunning)]
		[InlineData("unrelated", true, ToolRuntimeStatus.NotRunning)]
		[InlineData("argument", false, ToolRuntimeStatus.NotRunning)]
		[InlineData("repl", false, ToolRuntimeStatus.NotRunning)]
		[InlineData("unreadable", false, ToolRuntimeStatus.Unknown)]
		[InlineData("relative", false, ToolRuntimeStatus.Unknown)]
		[InlineData("options", false, ToolRuntimeStatus.Running)]
		public void NodeAttributionUsesTheEntrypointAndRetainsUncertainLaunches(string scenario, bool otherRuntime, ToolRuntimeStatus expected)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-match-");
			try
			{
				string selected = Path.Combine(directory.FullName, "selected cli.js");
				string unrelated = Path.Combine(directory.FullName, "other cli.js");
				File.WriteAllText(selected, "fixture");
				File.WriteAllText(unrelated, "fixture");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				string runningRuntime = scenario == "versioned" ? Path.Combine(directory.FullName, "node20.exe")
					: scenario.StartsWith("lts-", StringComparison.Ordinal) ? Path.Combine(directory.FullName, "node-lts")
					: otherRuntime ? Path.Combine(directory.FullName, "other", "node.exe") : runtime;
				string? commandLine = scenario switch
				{
					"selected" or "lts-selected" => $"\"{runningRuntime}\" \"{selected}\"",
					"versioned" => $"\"{runningRuntime}\" \"{selected}\"",
					"unrelated" or "lts-unrelated" => $"\"{runningRuntime}\" \"{unrelated}\"",
					"argument" => $"\"{runningRuntime}\" \"{unrelated}\" \"{selected}\"",
					"repl" => $"\"{runningRuntime}\"",
					"relative" => $"\"{runningRuntime}\" \"selected cli.js\"",
					"options" => $"\"{runningRuntime}\" --require \"{unrelated}\" \"{selected}\"",
					_ => null,
				};
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { selected, unrelated },
					new[] { new ToolProcessSnapshot.ProcessInfo(Path.GetFileNameWithoutExtension(runningRuntime), runningRuntime, CommandLine: commandLine) }, !scenario.StartsWith("lts-", StringComparison.Ordinal) && OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, runtime }, { unrelated, runtime } });
				Assert.Equal(expected, statuses[selected]);
				if (scenario is "selected" or "lts-selected")
				{
					Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[unrelated]);
				}
			}
			finally
			{
				Directory.Delete(directory.FullName, true);
			}
		}

		[Fact]
		public void NodeEntrypointSymlinksRetainTheSelectedApplicationIdentity()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-link-");
			try
			{
				string selected = Path.Combine(directory.FullName, "main.js");
				string alias = Path.Combine(directory.FullName, "other name.js");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				File.WriteAllText(selected, "fixture");
				bool created = false;
				try
				{
					File.CreateSymbolicLink(alias, selected);
					created = true;
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
				{
				}
				Assert.SkipUnless(created, "The current user cannot create symbolic links.");
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { selected },
					new[] { new ToolProcessSnapshot.ProcessInfo("node", runtime, CommandLine: $"\"{runtime}\" \"{alias}\"") }, OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, runtime } });
				Assert.Equal(ToolRuntimeStatus.Running, statuses[selected]);
			}
			finally
			{
				Directory.Delete(directory.FullName, true);
			}
		}

		[Fact]
		public void NodeEntrypointHardLinksRetainTheSelectedApplicationIdentity()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses Windows or macOS file identities.");
			bool isWindows = OperatingSystem.IsWindows();
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-hard-link-");
			try
			{
				string selected = Path.Combine(directory.FullName, "main.js");
				string alias = Path.Combine(directory.FullName, "other name.js");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				File.WriteAllText(selected, "fixture");
				bool created = isWindows ? CreateHardLink(alias, selected, IntPtr.Zero) : CreateMacHardLink(selected, alias) == 0;
				int error = created ? 0 : Marshal.GetLastWin32Error();
				Assert.SkipWhen(!created && (isWindows ? error is 1 or 50 : error is 45 or 78), "The current filesystem does not support hard links.");
				Assert.True(created, "The hard-link fixture failed with native error " + error);
				ToolProcessSnapshot.ProcessInfo process = new ToolProcessSnapshot.ProcessInfo("node", runtime, Arguments: new[] { runtime, alias });
				IReadOnlyDictionary<string, string> scripts = new Dictionary<string, string> { { selected, runtime } };
				ToolLaunchContext original = new ToolLaunchContext(new ToolId("node-test"), new ToolLaunchProfileId(), new DirectoryReference(directory.FullName), new ToolConfig())
				{
					RuntimeScriptPaths = scripts,
				};
				ToolLaunchContext changed = original with { RuntimeScriptPaths = new Dictionary<string, string> { { alias, runtime } } };
				Assert.Equal(ToolRuntimeStatus.Running, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, isWindows, scripts)[selected]);
				Assert.True(original.MatchesApplication(changed));
				Assert.True(changed.MatchesApplication(original));
				Assert.True(original.MatchesApplication(changed, compareRuntimePaths: false));
				Assert.True(changed.MatchesApplication(original, compareRuntimePaths: false));
				File.Delete(alias);
				File.WriteAllText(alias, "fixture");
				Assert.Equal(ToolRuntimeStatus.NotRunning, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, isWindows, scripts)[selected]);
				Assert.False(original.MatchesApplication(changed));
				Assert.False(changed.MatchesApplication(original));
				if (isWindows)
				{
					using FileStream locked = new FileStream(selected, FileMode.Open, FileAccess.Read, FileShare.None);
					Assert.Equal(ToolRuntimeStatus.Unknown, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, true, scripts)[selected]);
				}
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void EntrypointCasingFollowsTheFileSystemsIdentity()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-case-");
			try
			{
				string selected = Path.Combine(directory.FullName, "selected cli.js");
				string alias = Path.Combine(directory.FullName, "SELECTED CLI.JS");
				File.WriteAllText(selected, "fixture");
				bool sameFile = File.Exists(alias);
				if (!sameFile)
				{
					File.WriteAllText(alias, "a different application");
				}
				string runtime = Path.Combine(directory.FullName, "node");
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { selected },
					new[] { new ToolProcessSnapshot.ProcessInfo("node", runtime, Arguments: new[] { runtime, alias }) }, OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, runtime } });
				Assert.Equal(sameFile ? ToolRuntimeStatus.Running : ToolRuntimeStatus.NotRunning, statuses[selected]);
			}
			finally
			{
				Directory.Delete(directory.FullName, true);
			}
		}

		[Theory]
		[InlineData("selected", ToolRuntimeStatus.Running)]
		[InlineData("unreadable", ToolRuntimeStatus.Unknown)]
		[InlineData("unsupported", ToolRuntimeStatus.Unknown)]
		[InlineData("foreign", ToolRuntimeStatus.NotRunning)]
		public void RuntimeHardLinksAreIdentifiedBeforeReadingTheirArguments(string arguments, ToolRuntimeStatus expected)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses Windows or macOS file identities.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-runtime-hard-link-");
			try
			{
				string selected = Path.Combine(directory.FullName, "cli.js");
				string foreign = Path.Combine(directory.FullName, "foreign.js");
				string runtime = Path.Combine(directory.FullName, "node");
				string alias = Path.Combine(directory.FullName, "custom-runtime");
				File.WriteAllText(selected, "fixture");
				File.WriteAllText(foreign, "fixture");
				File.WriteAllText(runtime, "fixture without version metadata");
				bool created = OperatingSystem.IsWindows() ? CreateHardLink(alias, runtime, IntPtr.Zero) : CreateMacHardLink(runtime, alias) == 0;
				int error = created ? 0 : Marshal.GetLastWin32Error();
				Assert.SkipWhen(!created && (OperatingSystem.IsWindows() ? error is 1 or 50 : error is 45 or 78), "The current filesystem does not support hard links.");
				Assert.True(created, "The runtime hard-link fixture failed with native error " + error);
				IReadOnlyList<string>? processArguments = arguments == "unreadable" ? null
					: new[] { alias, arguments == "unsupported" ? "--unknown-runtime-option" : arguments == "foreign" ? foreign : selected };
				ToolProcessSnapshot.ProcessInfo process = new ToolProcessSnapshot.ProcessInfo("custom-runtime", alias,
					Arguments: processArguments, NodeOptions: String.Empty);
				IReadOnlyDictionary<string, string> scripts = new Dictionary<string, string> { { selected, runtime } };
				Assert.Equal(expected, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, OperatingSystem.IsWindows(), scripts)[selected]);

				File.Delete(alias);
				File.WriteAllText(alias, "fixture without version metadata");
				Assert.NotEqual(ToolRuntimeStatus.Running,
					ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, OperatingSystem.IsWindows(), scripts)[selected]);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void UnavailableScriptDoesNotAbortOtherRuntimeMatches()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses Windows or macOS path resolution.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-unavailable-script-");
			try
			{
				string unavailable = Path.Combine(directory.FullName, "missing.js");
				string selected = Path.Combine(directory.FullName, "cli.js");
				string foreign = Path.Combine(directory.FullName, "foreign.js");
				string runtime = Path.Combine(directory.FullName, "node");
				string unclassified = Path.Combine(directory.FullName, "unavailable-host");
				File.WriteAllText(selected, "fixture");
				File.WriteAllText(foreign, "fixture");
				File.WriteAllText(runtime, "fixture");
				ToolProcessSnapshot.ProcessInfo[] processes =
				{
					new ToolProcessSnapshot.ProcessInfo("unavailable-host", unclassified, Arguments: new[] { unclassified, foreign }, NodeOptions: String.Empty),
					new ToolProcessSnapshot.ProcessInfo("node", runtime, Arguments: new[] { runtime, selected }, NodeOptions: String.Empty),
				};
				IReadOnlyDictionary<string, string> scripts = new Dictionary<string, string> { { unavailable, runtime }, { selected, runtime } };
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(scripts.Keys.ToArray(), processes, OperatingSystem.IsWindows(), scripts);
				Assert.Equal(ToolRuntimeStatus.Unknown, statuses[unavailable]);
				Assert.Equal(ToolRuntimeStatus.Running, statuses[selected]);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(true, ToolRuntimeStatus.Unknown)]
		[InlineData(false, ToolRuntimeStatus.NotRunning)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "extension-search", true)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "extension-search", false)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "extensionless", true)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "extensionless", false)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "directory", true)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "directory", false)]
		[InlineData(false, ToolRuntimeStatus.NotRunning, "directory", true)]
		[InlineData(true, ToolRuntimeStatus.Unknown, "file", false, "--jitless")]
		[InlineData(false, ToolRuntimeStatus.NotRunning, "file", false, "--jitless")]
		public void MissingRuntimeMetadataKeepsOnlyMatchingScriptsUncertain(bool selectedMain, ToolRuntimeStatus expected, string mainKind = "file", bool knownDirectory = false, string? option = null)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses Windows or macOS image inspection.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-opaque-runtime-");
			try
			{
				string selected = mainKind == "directory" ? Path.Combine(Directory.CreateDirectory(Path.Combine(directory.FullName, "package")).FullName, "index.js")
					: Path.Combine(directory.FullName, mainKind == "extensionless" ? "cli" : "cli.js");
				string foreign = Path.Combine(directory.FullName, "foreign.js");
				string runtime = Path.Combine(directory.FullName, "node");
				string opaque = Path.Combine(directory.FullName, "custom-runtime");
				File.WriteAllText(selected, "fixture");
				File.WriteAllText(foreign, "fixture");
				File.WriteAllText(runtime, "fixture without version metadata");
				File.Copy(runtime, opaque);
				Assert.Null(TerminalLaunchCommand.ReadNodeRuntimeImage(opaque));
				Assert.False(TerminalLaunchCommand.IsNodeRuntimeImage(opaque));
				string main = !selectedMain ? foreign : mainKind is "extension-search" or "extensionless" ? "./cli" : mainKind == "directory" ? "./package" : selected;
				ToolProcessSnapshot.ProcessInfo process = new ToolProcessSnapshot.ProcessInfo("custom-runtime", opaque,
					Arguments: option == null ? new[] { opaque, main } : new[] { opaque, option, main }, NodeOptions: String.Empty, InitialWorkingDirectory: knownDirectory ? directory.FullName : null);
				IReadOnlyDictionary<string, string> scripts = new Dictionary<string, string> { { selected, runtime } };
				Assert.Equal(expected, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process }, OperatingSystem.IsWindows(), scripts)[selected]);
				if (OperatingSystem.IsWindows())
				{
					string nonNode = Path.Combine(Environment.SystemDirectory, "cmd.exe");
					Assert.False(TerminalLaunchCommand.ReadNodeRuntimeImage(nonNode));
					Assert.Equal(ToolRuntimeStatus.NotRunning, ToolProcessSnapshot.MatchRuntime(new[] { selected },
						new[] { process with { Name = "cmd", ExecutablePath = nonNode, Arguments = new[] { nonNode, selected } } }, true, scripts)[selected]);
				}
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void MacProcessArgumentsPreserveLiteralValuesAndExcludeEnvironment()
		{
			string[] expected = { "/opt/node", "/package/雪 'quoted' cli.js", "", "literal\\\"argument" };
			using MemoryStream data = new MemoryStream();
			using (BinaryWriter writer = new BinaryWriter(data, Encoding.UTF8, leaveOpen: true))
			{
				writer.Write(expected.Length);
				writer.Write(Encoding.UTF8.GetBytes("/opt/node\0\0\0"));
				foreach (string argument in expected)
				{
					writer.Write(Encoding.UTF8.GetBytes(argument + '\0'));
				}
				writer.Write(Encoding.UTF8.GetBytes("UNRELATED=value\0"));
			}
			Assert.Equal(expected, ToolProcessSnapshot.ParseMacProcessArguments(data.ToArray()));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void DeclaredRuntimeAndHardLinkCannotOverrideANonNodeImage(bool hardLink)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses native image and file identity queries.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-non-node-runtime-");
			try
			{
				string selected = Path.Combine(directory.FullName, "selected.js");
				string runtime = Path.Combine(directory.FullName, OperatingSystem.IsWindows() ? "node.exe" : "node");
				File.WriteAllText(selected, String.Empty);
				File.Copy(OperatingSystem.IsWindows() ? Path.Combine(Environment.SystemDirectory, "findstr.exe") : "/bin/cat", runtime);
				string running = runtime;
				if (hardLink)
				{
					running = Path.Combine(directory.FullName, "foreign-runtime");
					Assert.True(OperatingSystem.IsWindows() ? CreateHardLink(running, runtime, IntPtr.Zero) : CreateMacHardLink(runtime, running) == 0);
				}
				Assert.False(TerminalLaunchCommand.ReadNodeRuntimeImage(running));
				ToolProcessSnapshot.ProcessInfo process = new ToolProcessSnapshot.ProcessInfo(Path.GetFileNameWithoutExtension(running), running, Arguments: new[] { running, selected });
				Assert.Equal(ToolRuntimeStatus.NotRunning, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { process },
					OperatingSystem.IsWindows(), new Dictionary<string, string> { { selected, runtime } })[selected]);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void NodeEntrypointsPreserveLiteralPercentNamesAndExplicitFileUris(bool useFileUri)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-path-");
			try
			{
				string selected = Path.Combine(Directory.CreateDirectory(Path.Combine(directory.FullName, "literal%20name")).FullName, "cli.js");
				string unrelated = Path.Combine(Directory.CreateDirectory(Path.Combine(directory.FullName, "literal name")).FullName, "cli.js");
				File.WriteAllText(selected, String.Empty);
				File.WriteAllText(unrelated, String.Empty);
				string runtime = Path.Combine(directory.FullName, "node");
				string entrypoint = useFileUri ? new Uri(selected).AbsoluteUri : selected;
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { selected, unrelated },
					new[] { new ToolProcessSnapshot.ProcessInfo("node", runtime, Arguments: new[] { runtime, entrypoint }) }, OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, runtime }, { unrelated, runtime } });
				Assert.Equal(ToolRuntimeStatus.Running, statuses[selected]);
				Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[unrelated]);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("main-file", false)]
		[InlineData("index", false)]
		[InlineData("main-extensionless", false)]
		[InlineData("main-directory", false)]
		[InlineData("main-missing", false)]
		[InlineData("main-file", true)]
		[InlineData("script-extensionless", false)]
		[InlineData("file-before-directory", false)]
		[InlineData("nested-main-outer-index", false)]
		[InlineData("nested-main-bin-index", false)]
		[InlineData("main-file", false, true)]
		[InlineData("main-file", true, true)]
		[InlineData("script-extensionless", false, true)]
		[InlineData("main-directory", false, true)]
		[InlineData("main-file", false, true, true)]
		public async Task NativeNodeLaunchesIdentifyTheSelectedCliAsync(string packageMode, bool renamedRuntime, bool relativeMain = false, bool changeDirectory = false)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses the Windows or macOS process readers.");
			string? node = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TEST_NODE");
			Assert.SkipUnless(node != null && File.Exists(node), "Set UNREAL_TOOLBOX_TEST_NODE to a verified Node executable.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-directory-");
			Process? process = null;
			try
			{
				string? main = packageMode switch { "main-file" => "selected.js", "main-extensionless" => "selected", "main-directory" or "nested-main-outer-index" or "nested-main-bin-index" => "bin", "main-missing" => "missing", _ => null };
				string script = packageMode == "main-directory"
					? Path.Combine(Directory.CreateDirectory(Path.Combine(directory.FullName, "bin")).FullName, "index.js")
					: Path.Combine(directory.FullName, packageMode.StartsWith("main", StringComparison.Ordinal) && packageMode != "main-missing" ? "selected.js" : "index.js");
				string unrelated = Path.Combine(directory.FullName, "unrelated.js");
				string marker = Path.Combine(directory.FullName, "ready");
				File.WriteAllText(Path.Combine(directory.FullName, "package.json"), JsonSerializer.Serialize(new { main }));
				string argument = renamedRuntime ? script : directory.FullName;
				if (packageMode.StartsWith("nested-main", StringComparison.Ordinal))
				{
					string bin = Directory.CreateDirectory(Path.Combine(directory.FullName, "bin")).FullName;
					File.WriteAllText(Path.Combine(bin, "package.json"), """{"main":"cli.js"}""");
					File.WriteAllText(Path.Combine(bin, "cli.js"), "throw new Error('Node must not use the nested package main');");
					if (packageMode == "nested-main-bin-index")
					{
						script = Path.Combine(bin, "index.js");
					}
				}
				else if (packageMode == "script-extensionless")
				{
					script = Path.Combine(directory.FullName, "selected.js");
					argument = Path.Combine(directory.FullName, "selected");
				}
				else if (packageMode == "file-before-directory")
				{
					argument = Directory.CreateDirectory(Path.Combine(directory.FullName, "bin")).FullName;
					File.WriteAllText(Path.Combine(argument, "index.js"), "throw new Error('Node must select bin.js before the directory');");
					script = argument + ".js";
				}
				File.WriteAllText(unrelated, String.Empty);
				string changedDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "changed-directory")).FullName;
				File.WriteAllText(Path.Combine(changedDirectory, "package.json"), JsonSerializer.Serialize(new { main = Path.GetFileName(script) }));
				File.WriteAllText(Path.Combine(changedDirectory, Path.GetFileName(script)), "different physical entrypoint");
				File.WriteAllText(script, "const fs=require('node:fs');" + (changeDirectory ? "process.chdir(" + JsonSerializer.Serialize(changedDirectory) + ");" : String.Empty)
					+ "fs.writeFileSync(" + JsonSerializer.Serialize(marker)
					+ ", 'ready');setInterval(()=>{},1000);");
				string runtime = node!;
				if (renamedRuntime)
				{
					runtime = Path.Combine(directory.FullName, OperatingSystem.IsWindows() ? "custom-runtime.exe" : "node-lts");
					File.Copy(node!, runtime);
				}
				if (relativeMain)
				{
					argument = Path.GetRelativePath(directory.FullName, argument);
				}
				ProcessStartInfo start = new ProcessStartInfo(runtime) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, WorkingDirectory = directory.FullName };
				start.Environment["NODE_OPTIONS"] = String.Empty;
				start.ArgumentList.Add(argument);
				process = Process.Start(start) ?? throw new InvalidOperationException("The isolated Node directory did not start.");
				process.StandardInput.Close();
				Stopwatch elapsed = Stopwatch.StartNew();
				while (!File.Exists(marker) && elapsed.Elapsed < TimeSpan.FromSeconds(10))
				{
					Assert.False(process.HasExited, "The directory entrypoint must remain running.");
					await Task.Delay(20, TestContext.Current.CancellationToken);
				}
				Assert.True(File.Exists(marker), "The Node directory entrypoint did not become ready.");
				ToolProcessSnapshot.ProcessInfo observed = Assert.Single(new ToolProcessSnapshot().Observe(true, TestContext.Current.CancellationToken), candidate => candidate.Id == process.Id);
				Assert.Equal(changeDirectory ? changedDirectory : directory.FullName, Path.TrimEndingDirectorySeparator(Assert.IsType<string>(ToolProcessSnapshot.ReadProcessWorkingDirectory(observed))));
				if (changeDirectory)
				{
					Assert.Equal(ToolRuntimeStatus.Unknown, ToolProcessSnapshot.MatchRuntime(new[] { script }, new[] { observed },
						OperatingSystem.IsWindows(), new Dictionary<string, string> { { script, node } })[script]);
				}
				// This fixture owns Process.Start and therefore knows the initial directory.
				observed = observed with { InitialWorkingDirectory = directory.FullName };
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { script, unrelated }, new[] { observed },
					OperatingSystem.IsWindows(), new Dictionary<string, string> { { script, node }, { unrelated, node } });
				Assert.Equal(ToolRuntimeStatus.Running, statuses[script]);
				Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[unrelated]);
			}
			finally
			{
				if (process != null)
				{
					if (!process.HasExited)
					{
						process.Kill(entireProcessTree: true);
						await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
					}
					process.Dispose();
				}
				// Windows can briefly retain the just-exited process's working-directory handle.
				for (int attempt = 0; ; attempt++)
				{
					try
					{
						directory.Delete(recursive: true);
						break;
					}
					catch (IOException) when (attempt < 5)
					{
						await Task.Delay(100);
					}
				}
			}
		}

		[Fact]
		public void OversizedNodeDirectoryMetadataLeavesRuntimeStatusUnconfirmed()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-metadata-");
			try
			{
				string script = Path.Combine(directory.FullName, "index.js");
				File.WriteAllText(script, String.Empty);
				File.WriteAllText(Path.Combine(directory.FullName, "package.json"), new string(' ', 1024 * 1024) + "{}");
				ToolProcessSnapshot.ProcessInfo process = new ToolProcessSnapshot.ProcessInfo("node", null,
					Arguments: new[] { "node", directory.FullName });
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { script }, new[] { process },
					OperatingSystem.IsWindows(), new Dictionary<string, string> { { script, "node" } });
				Assert.Equal(ToolRuntimeStatus.Unknown, statuses[script]);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(0, "/opt/node\0\0/opt/node\0")]
		[InlineData(-1, "/opt/node\0\0/opt/node\0")]
		[InlineData(2, "/opt/node\0\0/opt/node\0truncated")]
		[InlineData(1, "missing terminator")]
		public void IncompleteMacProcessArgumentsRemainUnknown(int count, string payload)
		{
			using MemoryStream data = new MemoryStream();
			using (BinaryWriter writer = new BinaryWriter(data, Encoding.UTF8, leaveOpen: true))
			{
				writer.Write(count);
				writer.Write(Encoding.UTF8.GetBytes(payload));
			}
			Assert.Null(ToolProcessSnapshot.ParseMacProcessArguments(data.ToArray()));
			Assert.Null(ToolProcessSnapshot.ParseMacProcessArguments(new byte[3]));
		}

		[Theory]
		[InlineData("node", "node")]
		[InlineData("node20", "node")]
		[InlineData("node32", "node")]
		[InlineData("custom-node", "custom-node")]
		public async Task NativeRuntimeArgumentReadersRespectTheDeclaredImage(string runtimeName, string configuredRuntimeName)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses the Windows or macOS process argument reader.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-native-");
			List<Process> fixtures = new List<Process>();
			try
			{
				// A renamed native image exercises both pointer sizes without pretending its version metadata identifies Node.
				string node = Path.Combine(directory.FullName, runtimeName + (OperatingSystem.IsWindows() ? ".exe" : String.Empty));
				string configuredNode = Path.Combine(directory.FullName, configuredRuntimeName + (OperatingSystem.IsWindows() ? ".exe" : String.Empty));
				Environment.SpecialFolder systemFolder = runtimeName == "node32" ? Environment.SpecialFolder.SystemX86 : Environment.SpecialFolder.System;
				File.Copy(OperatingSystem.IsWindows() ? Path.Combine(Environment.GetFolderPath(systemFolder), "findstr.exe") : "/bin/cat", node);
				if (!OperatingSystem.IsWindows())
				{
					File.SetUnixFileMode(node, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
				}
				string selected = Path.Combine(directory.FullName, "selected cli.js");
				string otherCli = Path.Combine(directory.FullName, "inactive cli.js");
				string unrelated = Path.Combine(directory.FullName, "unrelated server.js");
				foreach (string script in new[] { selected, otherCli, unrelated })
				{
					File.WriteAllText(script, String.Empty);
				}
				foreach (string script in new[] { selected, unrelated })
				{
					// The stand-in treats the script path as a search string and stays alive while its input is open.
					ProcessStartInfo start = new ProcessStartInfo(node) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, WorkingDirectory = directory.FullName };
					start.Environment["NODE_OPTIONS"] = String.Empty;
					start.ArgumentList.Add(script);
					if (OperatingSystem.IsMacOS())
					{
						start.ArgumentList.Add("-");
					}
					fixtures.Add(Process.Start(start) ?? throw new InvalidOperationException("The isolated Node fixture did not start."));
				}
				ToolProcessSnapshot.ProcessInfo[] observed = new ToolProcessSnapshot().Observe(true, CancellationToken.None)
					.Where(process => fixtures.Any(fixture => fixture.Id == process.Id)).ToArray();
				Assert.Equal(2, observed.Length);
				string expectedDirectory = OperatingSystem.IsMacOS() ? ToolProcessSnapshot.ResolveExecutablePath(directory.FullName) : directory.FullName;
				Assert.All(observed, process => Assert.Equal(expectedDirectory, Path.TrimEndingDirectorySeparator(Assert.IsType<string>(ToolProcessSnapshot.ReadProcessWorkingDirectory(process)))));
				Assert.Equal(selected, ToolProcessSnapshot.ReadProcessArguments(observed.Single(process => process.Id == fixtures[0].Id))?[1]);
				Assert.Equal(unrelated, ToolProcessSnapshot.ReadProcessArguments(observed.Single(process => process.Id == fixtures[1].Id))?[1]);
				Dictionary<string, string> runtimes = new Dictionary<string, string> { { selected, configuredNode }, { otherCli, configuredNode } };
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(runtimes.Keys, observed, OperatingSystem.IsWindows(), runtimes);
				Assert.False(TerminalLaunchCommand.ReadNodeRuntimeImage(node));
				Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[selected]);
				Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[otherCli]);
				statuses = ToolProcessSnapshot.MatchRuntime(runtimes.Keys, observed.Where(process => process.Id == fixtures[1].Id).ToArray(), OperatingSystem.IsWindows(), runtimes);
				Assert.All(statuses.Values, status => Assert.Equal(ToolRuntimeStatus.NotRunning, status));
			}
			finally
			{
				foreach (Process fixture in fixtures)
				{
					if (!fixture.HasExited)
					{
						fixture.Kill();
						await fixture.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
					}
					fixture.Dispose();
				}
				try
				{
					Directory.Delete(directory.FullName, true);
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
				{
					// Windows can keep the image of an ended process locked for a moment. A leftover temp folder is not a test result.
				}
			}
		}

		[Theory]
		[InlineData("required", ToolRuntimeStatus.Running)]
		[InlineData("required-inline", ToolRuntimeStatus.Running)]
		[InlineData("short-required", ToolRuntimeStatus.Running)]
		[InlineData("imported", ToolRuntimeStatus.Running)]
		[InlineData("loader", ToolRuntimeStatus.Running)]
		[InlineData("loader-inline", ToolRuntimeStatus.Running)]
		[InlineData("experimental-loader", ToolRuntimeStatus.Running)]
		[InlineData("experimental-loader-inline", ToolRuntimeStatus.Running)]
		[InlineData("unrelated", ToolRuntimeStatus.NotRunning)]
		[InlineData("no-preload", ToolRuntimeStatus.NotRunning)]
		[InlineData("relative", ToolRuntimeStatus.Unknown)]
		[InlineData("unavailable", ToolRuntimeStatus.Unknown)]
		[InlineData("unterminated", ToolRuntimeStatus.Unknown)]
		public void NodePreloadAttributionRetainsUncertainSettings(string scenario, ToolRuntimeStatus expected)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-options-");
			try
			{
				string selected = Path.Combine(directory.FullName, "selected cli.js");
				string unrelated = Path.Combine(directory.FullName, "unrelated.js");
				string runtime = Path.Combine(directory.FullName, "node.exe");
				File.WriteAllText(selected, "fixture");
				File.WriteAllText(unrelated, "fixture");
				string escaped = selected.Replace("\\", "\\\\", StringComparison.Ordinal);
				string? options = scenario switch
				{
					"required" => "--require \"" + escaped + "\"",
					"required-inline" => "--require=\"" + escaped + "\"",
					"short-required" => "-r\"" + escaped + "\"",
					"imported" => "--import=\"" + new Uri(selected).AbsoluteUri + "\"",
					"loader" => "--loader \"" + new Uri(selected).AbsoluteUri + "\"",
					"loader-inline" => "--loader=\"" + new Uri(selected).AbsoluteUri + "\"",
					"experimental-loader" => "--experimental-loader \"" + new Uri(selected).AbsoluteUri + "\"",
					"experimental-loader-inline" => "--experimental-loader=\"" + new Uri(selected).AbsoluteUri + "\"",
					"unrelated" => "--require \"" + unrelated.Replace("\\", "\\\\", StringComparison.Ordinal) + "\"",
					"no-preload" => "--trace-warnings",
					"relative" => "--require selected.js",
					"unterminated" => "--require \"" + escaped,
					_ => null,
				};
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { selected, unrelated },
					new[] { new ToolProcessSnapshot.ProcessInfo("node", runtime, Arguments: new[] { runtime }, NodeOptions: options) }, OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, runtime }, { unrelated, runtime } });
				Assert.Equal(expected, statuses[selected]);
				if (expected == ToolRuntimeStatus.Running)
				{
					Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[unrelated]);
				}
			}
			finally
			{
				Directory.Delete(directory.FullName, true);
			}
		}

		[Fact]
		public void MacProcessArgumentsRetainNodePreloadSettingsWithoutAScriptArgument()
		{
			using MemoryStream stream = new MemoryStream();
			using (BinaryWriter writer = new BinaryWriter(stream, Encoding.UTF8, leaveOpen: true))
			{
				writer.Write(1);
				writer.Write(Encoding.UTF8.GetBytes("/opt/node\0\0/opt/node\0NODE_OPTIONS=--require \"/selected cli.js\"\0\0"));
			}
			string[] arguments = Assert.IsType<string[]>(ToolProcessSnapshot.ParseMacProcessArguments(stream.ToArray(), out string? options));
			Assert.Equal(new[] { "/opt/node" }, arguments);
			Assert.Equal("--require \"/selected cli.js\"", options);
		}

		[Theory]
		[InlineData("--require")]
		[InlineData("--import")]
		[InlineData("--loader")]
		[InlineData("--experimental-loader")]
		[InlineData(null)]
		public async Task NativeNodeLaunchOptionsRetainOnlyTheApplicationsTheyLoad(string? option)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses the Windows or macOS process readers.");
			string? node = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TEST_NODE");
			Assert.SkipUnless(node != null && File.Exists(node), "Set UNREAL_TOOLBOX_TEST_NODE to a verified Node executable.");
			if (option == "--import")
			{
				ProcessStartInfo helpInfo = new ProcessStartInfo(node!) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
				helpInfo.ArgumentList.Add("--help");
				using Process help = Process.Start(helpInfo) ?? throw new InvalidOperationException("The Node capability check did not start.");
				Task<string> supportedOptions = help.StandardOutput.ReadToEndAsync(TestContext.Current.CancellationToken);
				Task<string> helpErrors = help.StandardError.ReadToEndAsync(TestContext.Current.CancellationToken);
				await help.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.True(help.ExitCode == 0, await helpErrors);
				Assert.SkipUnless((await supportedOptions).Contains("--import", StringComparison.Ordinal), "The configured Node executable does not support --import.");
			}
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-preload-");
			Process? process = null;
			try
			{
				string script = Path.Combine(directory.FullName, "selected cli 雪.cjs");
				string marker = Path.Combine(directory.FullName, "loaded.json");
				string pending = marker + ".tmp";
				File.WriteAllText(script, "const fs=require('node:fs');fs.writeFileSync(" + JsonSerializer.Serialize(pending)
					+ ",JSON.stringify(process.argv));fs.renameSync(" + JsonSerializer.Serialize(pending) + "," + JsonSerializer.Serialize(marker) + ");setInterval(()=>{},1000);");
				ProcessStartInfo start = new ProcessStartInfo(node!) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true };
				string specifier = option is "--import" or "--loader" or "--experimental-loader" ? new Uri(script).AbsoluteUri : script.Replace("\\", "\\\\", StringComparison.Ordinal);
				start.Environment["NODE_OPTIONS"] = option == null ? String.Empty : option + " \"" + specifier + "\"";
				if (option is "--loader" or "--experimental-loader")
				{
					start.ArgumentList.Add("--eval");
					start.ArgumentList.Add("setInterval(()=>{},1000)");
				}
				process = Process.Start(start) ?? throw new InvalidOperationException("The isolated Node preload did not start.");
				if (option != null)
				{
					process.StandardInput.Close();
					Stopwatch elapsed = Stopwatch.StartNew();
					while ((!File.Exists(marker) || new FileInfo(marker).Length == 0) && elapsed.Elapsed < TimeSpan.FromSeconds(10))
					{
						Assert.False(process.HasExited, "The selected preload must remain running.");
						await Task.Delay(20, TestContext.Current.CancellationToken);
					}
					Assert.True(File.Exists(marker), "The selected preload did not become ready.");
					using JsonDocument observedArguments = JsonDocument.Parse(await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken));
					Assert.Equal(1, observedArguments.RootElement.GetArrayLength());
				}
				ToolProcessSnapshot.ProcessInfo observed = Assert.Single(new ToolProcessSnapshot().Observe(true, TestContext.Current.CancellationToken)
					.Where(candidate => candidate.Id == process.Id));
				IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.MatchRuntime(new[] { script }, new[] { observed },
					OperatingSystem.IsWindows(), new Dictionary<string, string> { { script, node } });
				Assert.Equal(option == null ? ToolRuntimeStatus.NotRunning : ToolRuntimeStatus.Running, statuses[script]);
			}
			finally
			{
				if (process != null)
				{
					if (!process.HasExited)
					{
						process.Kill(entireProcessTree: true);
						await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
					}
					process.Dispose();
				}
				Directory.Delete(directory.FullName, true);
			}
		}

		[Theory]
		[InlineData("-pe", true, ToolRuntimeStatus.Running)]
		[InlineData("-pe", false, ToolRuntimeStatus.Unknown)]
		[InlineData("--eval", true, ToolRuntimeStatus.Running)]
		[InlineData("--print", true, ToolRuntimeStatus.Running)]
		[InlineData("eval-load", true, ToolRuntimeStatus.Unknown)]
		[InlineData("eval-load", false, ToolRuntimeStatus.Unknown)]
		[InlineData("print-empty", true, ToolRuntimeStatus.NotRunning)]
		[InlineData("--check", true, ToolRuntimeStatus.NotRunning)]
		[InlineData("--experimental-default-config-file", true, ToolRuntimeStatus.Running)]
		public async Task NativeNodeEvalAndPrintKeepOnlyExecutedApplicationsAttributed(string mode, bool selectedPreload, ToolRuntimeStatus expected)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), "Uses native Node process readers.");
			string? node = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TEST_NODE");
			Assert.SkipUnless(node != null && File.Exists(node), "Set UNREAL_TOOLBOX_TEST_NODE to a verified Node executable.");
			if (mode == "--experimental-default-config-file")
			{
				ProcessStartInfo helpInfo = new ProcessStartInfo(node!) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
				helpInfo.ArgumentList.Add("--help");
				using Process help = Process.Start(helpInfo) ?? throw new InvalidOperationException("The Node capability check did not start.");
				Task<string> options = help.StandardOutput.ReadToEndAsync(TestContext.Current.CancellationToken);
				Task<string> errors = help.StandardError.ReadToEndAsync(TestContext.Current.CancellationToken);
				await help.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.True(help.ExitCode == 0, await errors);
				Assert.SkipUnless((await options).Contains(mode, StringComparison.Ordinal), "The configured Node executable does not support the default-config flag.");
			}
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-node-eval-");
			Process? process = null;
			try
			{
				string selected = Path.Combine(directory.FullName, "selected.cjs");
				string foreign = Path.Combine(directory.FullName, "foreign.cjs");
				string marker = Path.Combine(directory.FullName, "ready");
				string script = "require('node:fs').writeFileSync(" + JsonSerializer.Serialize(marker) + ",'ready');setInterval(()=>{},1000);";
				File.WriteAllText(selected, script);
				File.WriteAllText(foreign, script);
				File.WriteAllText(Path.Combine(directory.FullName, "node.config.json"), "{}");
				string loaded = selectedPreload ? selected : foreign;
				string[] arguments = mode switch
				{
					"eval-load" => new[] { "--eval", "require(" + JsonSerializer.Serialize(loaded) + ")" },
					"-pe" or "--eval" => new[] { mode, "0", "--require", loaded },
					"--print" => new[] { mode, "--trace-warnings", "--require", loaded },
					"print-empty" => new[] { "--print", String.Empty, "--require", loaded },
					_ => new[] { mode, loaded },
				};
				ProcessStartInfo start = new ProcessStartInfo(node!) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, WorkingDirectory = directory.FullName };
				start.Environment["NODE_OPTIONS"] = String.Empty;
				foreach (string argument in arguments)
				{
					start.ArgumentList.Add(argument);
				}
				process = Process.Start(start) ?? throw new InvalidOperationException("The Node option fixture did not start.");
				process.StandardInput.Close();
				ToolProcessSnapshot.ProcessInfo observed;
				if (mode is "print-empty" or "--check")
				{
					await process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(10));
					Assert.Equal(0, process.ExitCode);
					Assert.False(File.Exists(marker), "Node must not execute this main or the options after an empty positional argument.");
					observed = new ToolProcessSnapshot.ProcessInfo("node", node, Arguments: new[] { node! }.Concat(arguments).ToArray());
				}
				else
				{
					Stopwatch elapsed = Stopwatch.StartNew();
					while (!File.Exists(marker) && elapsed.Elapsed < TimeSpan.FromSeconds(10))
					{
						Assert.False(process.HasExited, "The loaded application must remain running.");
						await Task.Delay(20, TestContext.Current.CancellationToken);
					}
					Assert.True(File.Exists(marker), "Node did not execute the selected fixture.");
					observed = Assert.Single(new ToolProcessSnapshot().Observe(true, TestContext.Current.CancellationToken), candidate => candidate.Id == process.Id);
				}
				Assert.Equal(expected, ToolProcessSnapshot.MatchRuntime(new[] { selected }, new[] { observed }, OperatingSystem.IsWindows(),
					new Dictionary<string, string> { { selected, node! } })[selected]);
			}
			finally
			{
				if (process != null)
				{
					if (!process.HasExited)
					{
						process.Kill(entireProcessTree: true);
						await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
					}
					process.Dispose();
				}
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void SameNameAtAnotherPathDoesNotCountAsTheApplication()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("other")) }, false);
			Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[expected]);
		}

		[Fact]
		public void ExactExecutableCountsEvenWhenTheProcessNameChanges()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("renamed", expected) }, false);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Theory]
		[InlineData(true, ToolRuntimeStatus.Running)]
		[InlineData(false, ToolRuntimeStatus.NotRunning)]
		public void ExecutablePathComparisonUsesCanonicalFilesystemIdentity(bool isWindows, ToolRuntimeStatus expectedStatus)
		{
			string expected = Executable("configured");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("CONFIGURED")) }, isWindows, path => isWindows ? path.ToLowerInvariant() : path);
			Assert.Equal(expectedStatus, statuses[expected]);
		}

		[Theory]
		[InlineData("Tool", ToolRuntimeStatus.Unknown)]
		[InlineData("Other", ToolRuntimeStatus.NotRunning)]
		[InlineData(null, ToolRuntimeStatus.Unknown)]
		public void InspectionFailuresAffectOnlyPossibleMatches(string? name, ToolRuntimeStatus expectedStatus)
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo(name, null) }, false);
			Assert.Equal(expectedStatus, statuses[expected]);
		}

		[Fact]
		public void ConfirmedProcessRemainsRunningWhenAnotherInstanceCannotBeInspected()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected }, new[]
			{
				new ToolProcessSnapshot.ProcessInfo("Tool", expected),
				new ToolProcessSnapshot.ProcessInfo("Tool", null),
				new ToolProcessSnapshot.ProcessInfo(null, null),
			}, false);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Fact]
		public void ParentDirectoryJunctionIdentifiesTheRunningApplication()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses an NTFS junction, which needs no symbolic link privilege.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-process-junction-");
			string physicalDirectory = Path.Combine(directory.FullName, "physical");
			string junction = Path.Combine(directory.FullName, "registered");
			try
			{
				Directory.CreateDirectory(physicalDirectory);
				string physicalExecutable = Path.Combine(physicalDirectory, "ChatGPT.exe");
				File.WriteAllText(physicalExecutable, "fixture");
				ProcessStartInfo startInfo = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "cmd.exe"))
				{
					ArgumentList = { "/d", "/c", "mklink", "/J", junction, physicalDirectory },
					UseShellExecute = false,
					CreateNoWindow = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
				};
				using Process mklink = Process.Start(startInfo) ?? throw new InvalidOperationException("The junction helper did not start.");
				Assert.True(mklink.WaitForExit(10000), "The junction helper did not exit.");
				Assert.True(mklink.ExitCode == 0, mklink.StandardError.ReadToEnd());
				string registeredExecutable = Path.Combine(junction, "ChatGPT.exe");
				Assert.True(File.Exists(registeredExecutable));
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", physicalExecutable) });
				Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { registeredExecutable }, CancellationToken.None)[registeredExecutable]);
			}
			finally
			{
				if (Directory.Exists(junction))
				{
					Directory.Delete(junction);
				}
				directory.Delete(true);
			}
		}

		[Fact]
		public void SeparateSameNameFilesDoNotCountAsTheApplication()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-process-separate-");
			try
			{
				string configuredDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "configured")).FullName;
				string otherDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "other")).FullName;
				string expected = Path.Combine(configuredDirectory, "ChatGPT.exe");
				string other = Path.Combine(otherDirectory, "ChatGPT.exe");
				File.WriteAllText(expected, "fixture");
				File.WriteAllText(other, "fixture");
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", other) });
				Assert.Equal(ToolRuntimeStatus.NotRunning, snapshot.Read(new[] { expected }, CancellationToken.None)[expected]);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public void ExactMatchesStayRunningAndUnrelatedProcessesAreNotResolved()
		{
			string expected = Executable();
			IReadOnlyDictionary<string, ToolRuntimeStatus> exact = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("renamed", expected) }, true,
				_ => throw new InvalidOperationException("The configured executable identity is unavailable."));
			Assert.Equal(ToolRuntimeStatus.Running, exact[expected]);
			IReadOnlyDictionary<string, ToolRuntimeStatus> unrelated = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Path.Combine(Path.GetDirectoryName(expected)!, "Other")) }, true,
				path => path == expected ? path : throw new InvalidOperationException("An unrelated executable needs no final path lookup."));
			Assert.Equal(ToolRuntimeStatus.NotRunning, unrelated[expected]);
		}

		[Fact]
		public void EachRelevantPathIsResolvedOncePerMatch()
		{
			string expected = Executable();
			string other = Executable("other");
			string physical = Executable("physical");
			Dictionary<string, int> calls = new Dictionary<string, int>(ToolProcessSnapshot.PathComparer);
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected, other },
				Enumerable.Repeat(new ToolProcessSnapshot.ProcessInfo("Tool", physical), 20), true, path =>
				{
					calls[path] = calls.GetValueOrDefault(path) + 1;
					return path == expected ? physical : path;
				});
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
			Assert.Equal(ToolRuntimeStatus.NotRunning, statuses[other]);
			Assert.Equal(3, calls.Count);
			Assert.All(calls.Values, count => Assert.Equal(1, count));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void RelevantFinalPathFailureRemainsUnknown(bool configuredPathFails)
		{
			string expected = Executable();
			string processPath = Executable("physical");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", processPath) }, true, path =>
				{
					if (path == (configuredPathFails ? expected : processPath))
					{
						throw new IOException("The relevant executable is unavailable.");
					}
					return path;
				});
			Assert.Equal(ToolRuntimeStatus.Unknown, statuses[expected]);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void FinalPathFailureCannotOverrideAnExactRunningProcess(bool failureFirst)
		{
			string expected = Executable();
			ToolProcessSnapshot.ProcessInfo exact = new ToolProcessSnapshot.ProcessInfo("Tool", expected);
			ToolProcessSnapshot.ProcessInfo other = new ToolProcessSnapshot.ProcessInfo("Tool", Executable("unavailable"));
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { expected },
				failureFirst ? new[] { other, exact } : new[] { exact, other }, true,
				_ => throw new UnauthorizedAccessException("The candidate cannot be inspected."));
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
		}

		[Fact]
		public void ExactAndAliasedTargetsBothIdentifyTheSameRunningProcess()
		{
			string expected = Executable();
			string physical = Executable("physical");
			IReadOnlyDictionary<string, ToolRuntimeStatus> statuses = ToolProcessSnapshot.Match(new[] { physical, expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", physical) }, true, _ => physical);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[expected]);
			Assert.Equal(ToolRuntimeStatus.Running, statuses[physical]);
		}

		[Fact]
		public void FinalPathResolutionDoesNotSwallowCancellation()
		{
			string expected = Executable();
			Assert.Throws<OperationCanceledException>(() => ToolProcessSnapshot.Match(new[] { expected },
				new[] { new ToolProcessSnapshot.ProcessInfo("Tool", Executable("physical")) }, true,
				_ => throw new OperationCanceledException()));
		}

		[Fact]
		public void PassiveReadersShareOneSnapshotAndSafetyChecksRefreshIt()
		{
			int reads = 0;
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ =>
			{
				Interlocked.Increment(ref reads);
				return Array.Empty<ToolProcessSnapshot.ProcessInfo>();
			});
			Parallel.For(0, 20, _ => snapshot.Observe(false, CancellationToken.None));
			Assert.Equal(1, reads);
			snapshot.Observe(true, CancellationToken.None);
			Assert.Equal(2, reads);
		}

		[Fact]
		public void EnumerationFailureReportsUnknownAndCancellationIsHonoredForCachedReads()
		{
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => throw new Win32Exception(5));
			string expected = Executable();
			Assert.Equal(ToolRuntimeStatus.Unknown, snapshot.Read(new[] { expected }, CancellationToken.None)[expected]);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			Assert.Throws<OperationCanceledException>(() => snapshot.Observe(false, cancellation.Token));
		}

		[Theory]
		[InlineData("Tool.exe.old")]
		[InlineData("Tool.old.exe")]
		public async Task RenamedRunningExecutableRetainsItsLaunchIdentityForStatusAndClose(string renamedName)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Native Windows executable replacement contract.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-renamed-image-");
			try
			{
				string executable = Path.Combine(directory.FullName, "Tool.exe");
				File.Copy(Path.Combine(Environment.SystemDirectory, "findstr.exe"), executable);
				using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
				File.Move(executable, Path.Combine(directory.FullName, renamedName));
				File.Copy(Path.Combine(Environment.SystemDirectory, "where.exe"), executable);
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot();
				ToolProcessSnapshot.ProcessInfo observed = Assert.Single(snapshot.Observe(true, TestContext.Current.CancellationToken), process => process.Id == child.Process.Id);
				Assert.Equal(child.Identity.Id, observed.Id);
				Assert.Equal(child.Identity.StartedUtc, observed.StartedUtc);
				Assert.Equal(executable, observed.ExecutablePath);
				Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { executable }, TestContext.Current.CancellationToken)[executable]);
				using ToolCloseProcesses closing = new ToolCloseProcesses(new[] { observed });
				ToolCloseResult result = await closing.CloseAsync(_ =>
				{
					child.Process.StandardInput.Close();
					return Task.CompletedTask;
				}, (_, _) => throw new InvalidOperationException("The renamed fixture must close gracefully."), _ => Task.FromResult(true),
					Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5), cancellationToken: TestContext.Current.CancellationToken);
				Assert.True(result.Closed, result.Error);
				Assert.True(child.Process.HasExited);
				IReadOnlyList<ToolProcessSnapshot.ProcessInfo> after = snapshot.Observe(true, TestContext.Current.CancellationToken);
				Assert.Contains(after, process => process.Id == Environment.ProcessId);
				Assert.DoesNotContain(after, process => process.Id == child.Process.Id);
				Assert.Equal(ToolRuntimeStatus.NotRunning, ToolProcessSnapshot.Match(new[] { executable },
					after.Where(process => process.Id == child.Process.Id).ToArray(), true, TestContext.Current.CancellationToken)[executable]);
			}
			finally
			{
				Directory.Delete(directory.FullName, true);
			}
		}

		[Fact]
		public async Task NativeSnapshotExcludesExitedProcessesWhileCloseRetainsTheirHandles()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses closing = new ToolCloseProcesses(new[] { child.Identity });
			child.Process.StandardInput.Close();
			await child.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(child.Process.HasExited);
			IReadOnlyList<ToolProcessSnapshot.ProcessInfo> observed = new ToolProcessSnapshot().Observe(true, TestContext.Current.CancellationToken);
			Assert.Contains(observed, process => process.Id == Environment.ProcessId);
			Assert.DoesNotContain(observed, process => process.Id == child.Process.Id);
		}

		[Fact]
		public void NativeSnapshotFindsTheCurrentProcessWithoutALaunchRecord()
		{
			string executable = Assert.IsType<string>(Environment.ProcessPath);
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot();
			Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { executable }, CancellationToken.None)[executable]);
		}
	}
}
