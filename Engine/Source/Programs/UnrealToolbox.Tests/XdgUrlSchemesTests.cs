// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class XdgUrlSchemesTests
	{
		[Theory]
		[InlineData("/opt/UnrealToolbox/UnrealToolbox", "/opt/UnrealToolbox/UnrealToolbox")]
		[InlineData("DOTNET_ROOT=/usr/share/dotnet", "DOTNET_ROOT=/usr/share/dotnet")]
		[InlineData("/home/user/Epic Games/UnrealToolbox", "\"/home/user/Epic Games/UnrealToolbox\"")]
		[InlineData("/tmp/100%/UnrealToolbox", "/tmp/100%%/UnrealToolbox")]
		[InlineData("/tmp/a$b/UnrealToolbox", "\"/tmp/a\\\\$b/UnrealToolbox\"")]
		[InlineData("/tmp/a\"b/UnrealToolbox", "\"/tmp/a\\\\\"b/UnrealToolbox\"")]
		[InlineData("/tmp/a\\b/UnrealToolbox", "\"/tmp/a\\\\\\\\b/UnrealToolbox\"")]
		[InlineData("", "\"\"")]
		public void ExecArgumentsAreQuotedForDesktopEntries(string argument, string expected)
		{
			Assert.Equal(expected, XdgUrlSchemes.QuoteExecArgument(argument));
		}

		[Fact]
		public void ExecArgumentsCannotContainControlCharacters()
		{
			Assert.Throws<ArgumentException>(() => XdgUrlSchemes.QuoteExecArgument("/tmp/a\nb"));
		}

		[Fact]
		public void DesktopEntryHandlesTheSchemeAndPassesTheUrlAfterTheOptionsMarker()
		{
			string entry = XdgUrlSchemes.CreateDesktopEntry("unreal-toolbox", new[] { "env", "DOTNET_ROOT=/opt/dotnet", "/opt/Unreal Toolbox/UnrealToolbox" });

			string[] lines = entry.Split('\n', StringSplitOptions.RemoveEmptyEntries);
			Assert.Equal("[Desktop Entry]", lines[0]);
			Assert.Contains("Type=Application", lines);
			Assert.Contains("Exec=env DOTNET_ROOT=/opt/dotnet \"/opt/Unreal Toolbox/UnrealToolbox\" -quiet -- %u", lines);
			Assert.Contains("MimeType=x-scheme-handler/unreal-toolbox;", lines);
			Assert.Contains("NoDisplay=true", lines);
		}

		[Fact]
		public void UrlPassedByTheLauncherIsTheLaunchUrl()
		{
			// The launcher replaces %u with the URL as one argument.
			string url = "unreal-toolbox://tool/example\" -DataDir=/tmp/other";

			(string[] options, string? launchUrl) = Program.SplitLaunchArguments(new[] { "-quiet", Program.EndOfOptions, url });

			Assert.Equal(new[] { "-quiet" }, options);
			Assert.Equal(url, launchUrl);
		}

		[Fact]
		public void DesktopFileIsNamedForTheScheme()
		{
			Assert.Equal("com.epicgames.UnrealToolbox.unreal-toolbox.desktop", XdgUrlSchemes.GetDesktopFileName("unreal-toolbox"));
		}

		[Theory]
		[InlineData(true, null)]
		[InlineData(true, "/opt/dotnet")]
		[InlineData(false, null)]
		[InlineData(false, "/opt/dotnet")]
		public void LaunchCommandStartsThisBuildTheWayItWasStarted(bool runningAppHost, string? dotNetRoot)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Xdg-");
			try
			{
				string assembly = Path.Combine(directory.FullName, "UnrealToolbox.dll");
				string appHost = Path.Combine(directory.FullName, "UnrealToolbox");
				File.WriteAllText(assembly, "");
				File.WriteAllText(appHost, "");

				IReadOnlyList<string> command = XdgUrlSchemes.GetLaunchCommand(assembly, runningAppHost ? appHost : "/home/user/.dotnet/dotnet", dotNetRoot, dataDirOverride: null);

				// The dotnet host knows where its runtime is, so DOTNET_ROOT is only passed to the apphost. The apphost is not used
				// for "dotnet UnrealToolbox.dll", since the runtime that host found may not be one the apphost can find.
				string[] expected = !runningAppHost ? new[] { "/home/user/.dotnet/dotnet", assembly }
					: dotNetRoot == null ? new[] { appHost }
					: new[] { "env", $"DOTNET_ROOT={dotNetRoot}", appHost };
				Assert.Equal(expected, command);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData(true, null, true)]
		[InlineData(true, "/opt/dotnet", true)]
		[InlineData(true, null, false)]
		[InlineData(false, null, true)]
		[InlineData(false, "/opt/dotnet", true)]
		public void InstalledCopyStartsTheWayThisBuildWasStarted(bool runningAppHost, string? dotNetRoot, bool installedHasAppHost)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Xdg-");
			try
			{
				string current = Path.Combine(directory.FullName, "Latest", "UnrealToolbox.dll");
				string installed = Path.Combine(directory.FullName, "Installed", "UnrealToolbox.dll");
				string installedAppHost = Path.Combine(directory.FullName, "Installed", "UnrealToolbox");
				Directory.CreateDirectory(Path.GetDirectoryName(installed)!);
				File.WriteAllText(installed, "");
				if (installedHasAppHost)
				{
					File.WriteAllText(installedAppHost, "");
				}

				IReadOnlyList<string> command = XdgUrlSchemes.GetLaunchCommandFor(installed, current,
					runningAppHost ? Path.ChangeExtension(current, null) : "/home/user/.dotnet/dotnet", dotNetRoot);

				// A custom dotnet host keeps starting the installed copy, since its apphost may not find the runtime that host found.
				// An installed copy without an apphost starts the way the self-updater starts it.
				string[] expected = !runningAppHost ? new[] { "/home/user/.dotnet/dotnet", installed }
					: !installedHasAppHost ? new[] { "dotnet", installed }
					: dotNetRoot == null ? new[] { installedAppHost }
					: new[] { "env", $"DOTNET_ROOT={dotNetRoot}", installedAppHost };
				Assert.Equal(expected, command);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void HandlerUsesTheRunningInstancesDataDirectory()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Xdg-");
			try
			{
				string assembly = Path.Combine(directory.FullName, "UnrealToolbox.dll");
				string appHost = Path.Combine(directory.FullName, "UnrealToolbox");
				File.WriteAllText(assembly, "");
				File.WriteAllText(appHost, "");
				string dataDir = "/home/user/Epic Games/Toolbox Test";

				IReadOnlyList<string> command = XdgUrlSchemes.GetLaunchCommand(assembly, appHost, dotNetRoot: null, dataDir);
				string entry = XdgUrlSchemes.CreateDesktopEntry("unreal-toolbox", command);

				Assert.Equal(new[] { appHost, $"-DataDir={dataDir}" }, command);
				// The temporary apphost path needs quoting on Windows, where it contains backslashes.
				Assert.Contains($"Exec={XdgUrlSchemes.QuoteExecArgument(appHost)} \"-DataDir={dataDir}\" -quiet -- %u", entry.Split('\n'));

				// The launcher passes the quoted -DataDir as one option, before the URL.
				(string[] options, string? launchUrl) = Program.SplitLaunchArguments(new[] { $"-DataDir={dataDir}", "-quiet", Program.EndOfOptions, "unreal-toolbox://tools/example" });
				Assert.Equal(new[] { $"-DataDir={dataDir}", "-quiet" }, options);
				Assert.Equal("unreal-toolbox://tools/example", launchUrl);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}
	}
}
