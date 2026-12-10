// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class TerminalLaunchTests : IDisposable
	{
		readonly string _root = Path.Combine(Path.GetTempPath(), "TerminalLaunchTests", Guid.NewGuid().ToString("N"));
		readonly string _workspace;

		public TerminalLaunchTests()
		{
			_workspace = Path.Combine(_root, "workspace with spaces");
			Directory.CreateDirectory(_workspace);
			Directory.CreateDirectory(Path.Combine(_root, "cli"));
			File.WriteAllBytes(Path.Combine(_root, "cli", "UnrealToolbox.Cli.exe"), Array.Empty<byte>());
			File.WriteAllBytes(Path.Combine(_root, "native.exe"), Array.Empty<byte>());
		}

		public void Dispose() => Directory.Delete(_root, true);

		[Fact]
		public void MacNativeNpmLaunchKeepsAnEqualsSignInTheExecutableSeparateFromEnvironmentAssignments()
		{
			string executable = "/selected=package/codex";
			DetachedLaunch launch = ToolCatalog.CreateMacTerminalLaunch(executable, "/workspace", new[] { "literal argument" }, "/selected=package");
			string command = launch.Arguments.Last();
			Assert.Contains("'CODEX_MANAGED_PACKAGE_ROOT=/selected=package'", command, StringComparison.Ordinal);
			Assert.Contains("'/bin/sh' '-c' 'exec \"$@\"' '--' '/selected=package/codex' 'literal argument'", command, StringComparison.Ordinal);
		}

		[Fact]
		public void TerminalHandoffUsesExistingResolutionAndLiteralFixedThenSavedArguments()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { FileName = "native.exe", Arguments = new List<string> { "fixed value", "--" } };
			DetachedLaunch host = ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, new[] { "", "&|", "trailing\\" }, _root);
			TerminalLaunchCommand child = TerminalLaunchCommand.Parse(host.Arguments.Skip(1).ToArray());
			Assert.Equal(Path.Combine(_root, "native.exe"), child.Executable);
			Assert.Equal(_workspace, child.WorkingDirectory);
			Assert.Equal(new[] { "fixed value", "--", "", "&|", "trailing\\" }, child.Arguments);
			Assert.Equal(_root, host.WorkingDirectory!.FullName);
			Assert.Equal(Path.Combine(_root, "cli", "UnrealToolbox.Cli.exe"), host.Executable);
			Assert.Null(command.LaunchHelper);
			Assert.Equal(new[] { "fixed value", "--" }, command.Arguments);
		}

		[Fact]
		public void UnsuitableGeneratedTitlesKeepTheNativeLaunchUsable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { FileName = "native.exe", Arguments = new List<string> { "fixed value" } };
			foreach (string title in new[] { new string('x', 257), "Tool\nCLI", "Tool\0CLI", " \t " })
			{
				DetachedLaunch host = ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, new[] { "saved value" }, _root, title: title);
				TerminalLaunchCommand child = TerminalLaunchCommand.Parse(host.Arguments.Skip(1).ToArray());
				Assert.Null(child.Title);
				Assert.Equal(Path.Combine(_root, "native.exe"), child.Executable);
				Assert.Equal(_workspace, child.WorkingDirectory);
				Assert.Equal(new[] { "fixed value", "saved value" }, child.Arguments);
			}
		}

		[Theory]
		[InlineData(1)]
		[InlineData(256)]
		public void ValidGeneratedTitlesReachTheTerminalHelper(int length)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			string title = new string('x', length);
			DetachedLaunch host = ToolCatalog.CreateTerminalLaunch(new ToolCommand { FileName = "native.exe" }, _root, _workspace, Array.Empty<string>(), _root, title: title);
			TerminalLaunchCommand child = TerminalLaunchCommand.Parse(host.Arguments.Skip(1).ToArray());
			Assert.Equal(title, child.Title);
		}

		[Fact]
		public void ExtensionlessManifestCommandResolvesBeforeTerminalSuffixValidation()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { FileName = "native" };
			Assert.True(TerminalLaunchViewModel.SupportsTerminal(command));
			DetachedLaunch host = ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, Array.Empty<string>(), _root);
			TerminalLaunchCommand child = TerminalLaunchCommand.Parse(host.Arguments.Skip(1).ToArray());
			Assert.Equal(Path.Combine(_root, "native.exe"), child.Executable);
		}

		[Fact]
		public void FixedManifestDirectoryWinsWithoutChangingLegacyRelativeMeaning()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { WorkingDirectory = "workspace with spaces" };
			Assert.Equal(_workspace, ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, _root));
			command.WorkingDirectory = null;
			Assert.Equal(_workspace, ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, _workspace));
			Assert.Equal(Path.GetFullPath(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile)), ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, null));
		}

		[Fact]
		public void InvalidExplicitDirectoryAndMissingExecutableDoNotFallBack()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { FileName = "missing-" + Guid.NewGuid().ToString("N") + ".exe" };
			Assert.Throws<FileNotFoundException>(() => ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, Array.Empty<string>(), _root));
			Assert.Throws<ArgumentException>(() => ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, ""));
			Assert.Throws<ArgumentException>(() => ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, Path.Combine(_root, "missing")));
			command.WorkingDirectory = "missing";
			Assert.Throws<ArgumentException>(() => ToolCatalog.ResolveTerminalWorkingDirectory(command, _root, _workspace));
		}

		[Fact]
		public void ScriptRejectionIsSpecificToTheTerminalAdapter()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			File.WriteAllText(Path.Combine(_root, "ushell.bat"), "@echo off");
			ToolCommand command = new ToolCommand { FileName = "ushell.bat" };
			Assert.Throws<ArgumentException>(() => ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, Array.Empty<string>(), _root));
			Assert.Equal(Path.Combine(_root, "ushell.bat"), command.CreateStartInfo(_root, Array.Empty<string>()).FileName);
		}

		[Fact]
		public void MissingHelperAndMalformedArgvNeverBecomeAcceptedHandoffs()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			ToolCommand command = new ToolCommand { FileName = "native.exe" };
			Assert.Throws<FileNotFoundException>(() => ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, Array.Empty<string>(), _workspace));
			Assert.Throws<ArgumentException>(() => ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, new[] { "bad\0value" }, _root));
			DetachedLaunch invalidHost = ToolCatalog.CreateTerminalLaunch(command, _root, _workspace, Array.Empty<string>(), _root);
			Assert.Throws<ProcessStartException>(() => new ProcessRunner().Start(invalidHost));
		}
	}
}
