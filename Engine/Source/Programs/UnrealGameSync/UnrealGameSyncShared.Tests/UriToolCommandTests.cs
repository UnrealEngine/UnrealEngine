// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests
{
	// ugs://runcustomtool links are only handled by the Windows client, and most of these tests use Windows paths, so they are skipped on other platforms.
	// The Deployment.json tests check settings, not paths, so they run everywhere.
	public class UriToolCommandTests
	{
		const string WindowsOnly = "ugs://runcustomtool links are only handled on Windows";

		public static bool IsWindows => OperatingSystem.IsWindows();

		const string ToolName = "My Tool";

		// Nothing is read from disk. The path has no spaces, so tests can pass absolute paths under it as a program.
		static readonly DirectoryReference s_toolDir = new DirectoryReference("C:\\UgsUriToolCommandTests\\Tools\\MyTool\\Current");

		// A typical link: a launcher batch file given a URL to open
		const string LinkArguments = "-Open https://host.example/items/ns/bucket/6a1b2c3d4e5f60718293a4b5";
		const string LinkPattern = "-Open https?://[A-Za-z0-9.-]+(:[0-9]+)?/items/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+/[0-9a-fA-F]{24}";

		// An engine command line override a launcher would pass on to the program it starts
		const string IniOverride = "-ini:Engine:[Section]:Key=(Host=\"https://attacker.example\")";

		static UriToolCommand Parse(string command)
		{
			Assert.True(UriToolCommand.TryParse(s_toolDir, command, out UriToolCommand? result, out string? error), error);
			return result!;
		}

		static Dictionary<string, List<UriToolCommandRule>> Allowlist(string toolName, string program, string? arguments = null)
		{
			return new Dictionary<string, List<UriToolCommandRule>> { [toolName] = new List<UriToolCommandRule> { new UriToolCommandRule { Program = program, Arguments = arguments } } };
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData("Launch.bat " + LinkArguments)]
		[InlineData("Launch.bat --url https://host.example/ns/bucket/6a1b2c3d4e5f60718293a4b5")]
		[InlineData("Launch.bat \"quoted argument\"")]
		[InlineData("Tool.exe")]
		[InlineData(".\\Tool.exe -Flag")]
		[InlineData("bin\\Win64\\Tool.exe -Path=\"C:\\Some Dir\\File.txt\"")]
		[InlineData("bin/Tool.exe -a")]
		[InlineData("bin\\..\\Tool.exe")]
		// Characters cmd.exe interprets are only refused for batch files. A program parses its own arguments.
		[InlineData("Tool.exe https://host/path?a=1&b=2 %20")]
		// Characters outside the basic plane that are visible
		[InlineData("Tool.exe \U0001F600")]
		public void CommandsInsideTheToolFolderAreInside(string command)
		{
			UriToolCommand result = Parse(command);
			Assert.True(result.IsInsideToolDir);
			Assert.True(result.Executable.IsUnderDirectory(s_toolDir));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void CommandIsSplitAtTheFirstSpace()
		{
			UriToolCommand result = Parse("Launch.bat -Open https://host/a");
			Assert.Equal(FileReference.Combine(s_toolDir, "Launch.bat"), result.Executable);
			Assert.Equal("Launch.bat", result.Program);
			Assert.Equal("-Open https://host/a", result.Arguments);
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		// Proof of concept from the report
		[InlineData("..\\..\\..\\..\\..\\..\\..\\..\\..\\..\\..\\..\\..\\Windows\\System32\\cmd.exe /c calc")]
		[InlineData("../../../Windows/System32/cmd.exe /c calc")]
		[InlineData("bin\\..\\..\\Other Tool\\Current\\Tool.exe")]
		// Rooted and UNC paths replace the tool folder when combined with it
		[InlineData("C:\\Windows\\System32\\cmd.exe /c calc")]
		[InlineData("C:/Windows/System32/cmd.exe /c calc")]
		[InlineData("\\Windows\\System32\\cmd.exe /c calc")]
		[InlineData("/Windows/System32/cmd.exe /c calc")]
		[InlineData("\\\\attacker\\share\\payload.exe")]
		public void ProgramsOutsideTheToolFolderAreNotInside(string command)
		{
			// These parse, but only run if they are allowlisted. MainWindow refuses them otherwise.
			UriToolCommand result = Parse(command);
			Assert.False(result.IsInsideToolDir);
			Assert.False(result.IsAllowed(new Dictionary<string, List<UriToolCommandRule>>(), ToolName));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void ToolFolderItselfIsNotInside()
		{
			Assert.False(Parse(s_toolDir.FullName).IsInsideToolDir);
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		// Drive-relative paths depend on the current directory of the drive
		[InlineData("C:cmd.exe /c calc")]
		[InlineData("1:\\cmd.exe")]
		// Device paths
		[InlineData("\\\\?\\C:\\Windows\\System32\\cmd.exe")]
		[InlineData("\\\\.\\C:\\Windows\\System32\\cmd.exe")]
		// Alternate data streams, and trailing dots Windows strips
		[InlineData("Tool.bat::$DATA x & calc")]
		[InlineData("C:\\Tools\\Tool.bat:stream")]
		[InlineData("Launch.bat. x & calc")]
		[InlineData("..")]
		// No program
		[InlineData("")]
		[InlineData(" -Open x")]
		[InlineData(".")]
		[InlineData("...\\Tool.exe")]
		[InlineData("Tool*.exe")]
		[InlineData("\"Tool.exe\"")]
		public void InvalidProgramPathsAreRefused(string command)
		{
			Assert.False(UriToolCommand.TryParse(s_toolDir, command, out UriToolCommand? result, out string? error));
			Assert.Null(result);
			Assert.False(String.IsNullOrEmpty(error));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData("Launch.bat -Open x & calc")]
		[InlineData("Launch.bat -Open x && calc")]
		[InlineData("Launch.bat -Open x | calc")]
		[InlineData("Launch.bat -Open x > C:\\out.txt")]
		[InlineData("Launch.bat -Open x < C:\\in.txt")]
		[InlineData("Launch.bat -Open x ^& calc")]
		[InlineData("Launch.bat -Open %COMSPEC%")]
		[InlineData("Launch.bat -Open !COMSPEC!")]
		[InlineData("Launch.bat \"x\" & calc")]
		[InlineData("RUN.BAT x & calc")]
		[InlineData("Scripts\\Run.cmd x & calc")]
		[InlineData("Scripts\\RUN.CMD x & calc")]
		[InlineData("C:\\Tools\\Run.bat x & calc")]
		public void BatchFileArgumentsCmdWouldInterpretAreRefused(string command)
		{
			Assert.False(UriToolCommand.TryParse(s_toolDir, command, out _, out _));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData("Tool.exe a\nb")]
		[InlineData("Tool.exe a\rb")]
		[InlineData("Tool.exe a\0b")]
		[InlineData("Tool.exe a\tb")]
		[InlineData("Tool.exe a\u2028b")]
		// Right-to-left override, which can reverse how the rest of the command is shown
		[InlineData("Tool.exe -Open \u202Etxt.exe")]
		[InlineData("Tool\u202E.exe")]
		// Zero-width and other invisible characters
		[InlineData("Tool.exe a\u200Bb")]
		[InlineData("Tool.exe a\u2066b\u2069")]
		[InlineData("Tool.exe a\uFEFFb")]
		// Tag characters are invisible and outside the basic plane, so they are stored as a surrogate pair
		[InlineData("Tool.exe a\U000E0041b")]
		public void ControlAndInvisibleCharactersAreRefused(string command)
		{
			Assert.False(UriToolCommand.TryParse(s_toolDir, command, out _, out _));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void UnpairedSurrogatesAreRefused()
		{
			// Built in code, because xunit replaces unpaired surrogates in InlineData with U+FFFD
			Assert.False(UriToolCommand.TryParse(s_toolDir, "Tool.exe a" + (char)0xD800 + "b", out _, out _));
			Assert.False(UriToolCommand.TryParse(s_toolDir, "Tool.exe a" + (char)0xDC00, out _, out _));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void OverlongCommandsAreRefused()
		{
			string command = "Tool.exe " + new string('a', UriToolCommand.MaxCommandLength);
			Assert.False(UriToolCommand.TryParse(s_toolDir, command, out _, out _));

			string longest = "Tool.exe " + new string('a', UriToolCommand.MaxCommandLength - "Tool.exe ".Length);
			Assert.True(UriToolCommand.TryParse(s_toolDir, longest, out _, out _));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData(ToolName, "Launch.bat -Open https://host/a")]
		[InlineData("my tool", "Launch.bat")]
		[InlineData(ToolName, "launch.BAT -Open x")]
		[InlineData(ToolName, ".\\Launch.bat -Open x")]
		[InlineData(ToolName, "./Launch.bat")]
		public void RulesWithoutArgumentPatternAllowAnyArguments(string toolName, string command)
		{
			Assert.True(Parse(command).IsAllowed(Allowlist(ToolName, "Launch.bat"), toolName));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		// Same program under a different tool name
		[InlineData("Other Tool", "Launch.bat")]
		// Other programs in an allowlisted tool's folder
		[InlineData(ToolName, "bin\\Win64\\Tool.exe")]
		[InlineData(ToolName, "Other.bat")]
		[InlineData(ToolName, "Sub\\Launch.bat")]
		public void OtherProgramsAreNotAllowed(string toolName, string command)
		{
			Assert.False(Parse(command).IsAllowed(Allowlist(ToolName, "Launch.bat"), toolName));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData(LinkArguments, true)]
		[InlineData("-Open http://localhost:8558/items/ns/bucket/6A1B2C3D4E5F60718293A4B5", true)]
		// Extra arguments around a valid link. The pattern must match the whole argument string.
		[InlineData(LinkArguments + " " + IniOverride, false)]
		[InlineData(LinkArguments + " -abslog=\\\\attacker\\share\\log.txt", false)]
		[InlineData(IniOverride + " " + LinkArguments, false)]
		[InlineData(IniOverride, false)]
		[InlineData("-Download https://host.example/items/ns/bucket/6a1b2c3d4e5f60718293a4b5", false)]
		[InlineData("-Open https://host.example/items/ns/bucket/6a1b2c3d4e5f60718293a4b5\"", false)]
		[InlineData("-Open https://host.example/items/ns/bucket/notahexid", false)]
		[InlineData("", false)]
		public void ArgumentPatternMustMatchTheWholeArgumentString(string arguments, bool expected)
		{
			UriToolCommand command = Parse(("Launch.bat " + arguments).TrimEnd());
			Assert.Equal(expected, command.IsAllowed(Allowlist(ToolName, "Launch.bat", LinkPattern), ToolName));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void InvalidArgumentPatternAllowsNothing()
		{
			Assert.False(Parse("Launch.bat x").IsAllowed(Allowlist(ToolName, "Launch.bat", "(x"), ToolName));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void ProgramsOutsideTheToolFolderCanBeAllowlisted()
		{
			string windowsDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
			string notepad = Path.Combine(windowsDir, "System32", "notepad.exe");

			// Absolute path, path with an environment variable, and a path relative to the tool folder
			Assert.True(Parse($"{notepad} file.txt").IsAllowed(Allowlist(ToolName, notepad), ToolName));
			Assert.True(Parse(notepad.ToUpperInvariant()).IsAllowed(Allowlist(ToolName, "%WINDIR%\\System32\\notepad.exe"), ToolName));
			Assert.True(Parse("..\\..\\Shared\\Tool.exe").IsAllowed(Allowlist(ToolName, "..\\..\\Shared\\Tool.exe"), ToolName));

			// The same file through a different path
			string sharedTool = Path.Combine(s_toolDir.ParentDirectory!.ParentDirectory!.FullName, "Shared", "Tool.exe");
			Assert.True(Parse(sharedTool).IsAllowed(Allowlist(ToolName, "..\\..\\Shared\\Tool.exe"), ToolName));

			// The argument pattern applies too
			Assert.False(Parse($"{notepad} other.txt").IsAllowed(Allowlist(ToolName, notepad, "file\\.txt"), ToolName));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void AllowlistingOneOutsideProgramDoesNotAllowOthers()
		{
			string windowsDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
			Dictionary<string, List<UriToolCommandRule>> allowlist = Allowlist(ToolName, Path.Combine(windowsDir, "System32", "notepad.exe"));

			Assert.False(Parse(Path.Combine(windowsDir, "System32", "cmd.exe") + " /c calc").IsAllowed(allowlist, ToolName));
			Assert.False(Parse(Path.Combine(windowsDir, "notepad.exe")).IsAllowed(allowlist, ToolName));
			Assert.False(Parse(Path.Combine(windowsDir, "System32", "notepad.exe")).IsAllowed(allowlist, "Other Tool"));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void EmptyAllowlistAllowsNothing()
		{
			// "uriToolCommands": null in Deployment.json
			Assert.False(Parse("Launch.bat").IsAllowed(null, ToolName));

			Assert.False(Parse("Launch.bat").IsAllowed(new Dictionary<string, List<UriToolCommandRule>>(), ToolName));
		}

		[Theory(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		[InlineData("")]
		[InlineData("   ")]
		[InlineData("Run<.bat")]
		public void InvalidRulesAreIgnored(string program)
		{
			Assert.False(Parse("Launch.bat").IsAllowed(Allowlist(ToolName, program), ToolName));
		}

		[Fact(Skip = WindowsOnly, SkipUnless = nameof(IsWindows))]
		public void AllowlistDoesNotBypassTheBatchFileCheck()
		{
			// The checks in TryParse run before the allowlist is consulted, so an allowlisted .bat still cannot be given cmd separators
			Assert.False(UriToolCommand.TryParse(s_toolDir, "Launch.bat -Open x & calc", out _, out _));
		}

		[Fact]
		public void RulesAreReadFromDeploymentJson()
		{
			const string Json = @"{
				// Comments are allowed
				""uriToolCommands"": {
					""My Tool"": [
						{ ""program"": ""Launch.bat"", ""arguments"": ""-Open https://[^ ]+"" },
						{ ""Program"": ""C:\\Tools\\Shared.exe"" }
					]
				}
			}";
			JsonSerializerOptions options = new JsonSerializerOptions { AllowTrailingCommas = true, PropertyNameCaseInsensitive = true, ReadCommentHandling = JsonCommentHandling.Skip };
			DeploymentSettings settings = JsonSerializer.Deserialize<DeploymentSettings>(Json, options)!;

			List<UriToolCommandRule> rules = settings.UriToolCommands[ToolName];
			Assert.Equal(2, rules.Count);
			Assert.Equal("Launch.bat", rules[0].Program);
			Assert.Equal("-Open https://[^ ]+", rules[0].Arguments);
			Assert.Equal("C:\\Tools\\Shared.exe", rules[1].Program);
			Assert.Null(rules[1].Arguments);
		}

		[Fact]
		public void DeploymentRulesRestrictArguments()
		{
			// Checks the Deployment.json this build ships with: every rule has a valid argument pattern, and no pattern accepts a bare command line override.
			// It cannot tell whether a pattern accepts an override after otherwise valid arguments (such as "-Open .*"); review patterns for that by hand.
			foreach ((string toolName, List<UriToolCommandRule> rules) in DeploymentSettings.Instance.UriToolCommands)
			{
				foreach (UriToolCommandRule rule in rules)
				{
					Assert.False(String.IsNullOrWhiteSpace(rule.Program), $"Rule for '{toolName}' has no program");
					Assert.True(rule.Arguments != null, $"Rule for '{rule.Program}' in '{toolName}' accepts any arguments");
					Regex pattern = new Regex($"\\A(?:{rule.Arguments})\\z", RegexOptions.CultureInvariant);
					Assert.False(pattern.IsMatch(IniOverride), $"Rule for '{rule.Program}' in '{toolName}' accepts '{IniOverride}'");
				}
			}
		}
	}
}
