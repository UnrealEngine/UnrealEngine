// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolManifestCliTests
	{
		[Fact]
		public async Task PublisherQuickStartProducesAValidRootPreservingArchive()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox publisher flow " + Guid.NewGuid().ToString("N")));
			try
			{
				string payload = Path.Combine(directory.FullName, "My Tool");
				Directory.CreateDirectory(Path.Combine(payload, "bin"));
				await File.WriteAllTextAsync(Path.Combine(payload, "bin", "Tool.exe"), "payload fixture");
				(int initExit, string initOutput, string initError) = await RunCliAsync("manifest", "init", "--out", payload,
					"--run", @"bin\Tool.exe", "--command-alias", "my-tool", "--start-menu-name", "My Tool",
					"--working-directory", ".", "--argument=--mode", "--argument", "two words");
				Assert.True(initExit == 0, initOutput + initError);
				string manifest = await File.ReadAllTextAsync(Path.Combine(payload, "Toolbox.json"));
				ToolConfig config = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(manifest, ToolManifestJson.DeserializerOptions));
				Assert.Equal("bin/Tool.exe", config.RunCommand!.FileName);
				Assert.Equal(new[] { "--mode", "two words" }, config.RunCommand.Arguments);
				Assert.Equal(".", config.RunCommand.WorkingDirectory);
				ToolLauncher launcher = Assert.Single(config.Launchers!).Value;
				Assert.Equal("main", config.Launchers!.Single().Key);
				Assert.Equal("my-tool", launcher.CommandAlias);
				Assert.Equal("My Tool", launcher.StartMenuName);
				Assert.Equal(config.RunCommand.FileName, launcher.Command.FileName);
				Assert.Equal(config.RunCommand.Arguments, launcher.Command.Arguments);
				Assert.False(config.RequiresElevation);
				Assert.Null(config.InstallCommand);
				Assert.Null(config.UpdateCommand);
				Assert.Null(config.UninstallCommand);
				Assert.Equal(0, (await RunCliAsync("manifest", "validate", payload)).ExitCode);

				string zip = Path.Combine(directory.FullName, "artifacts", "MyTool-win-x64.zip");
				(int packExit, string packOutput, string packError) = await RunCliAsync("manifest", "pack", payload, "--out", zip);
				Assert.True(packExit == 0, packOutput + packError);
				using (ZipArchive archive = ZipFile.OpenRead(zip))
				{
					Assert.NotNull(archive.GetEntry("Toolbox.json"));
					Assert.NotNull(archive.GetEntry("bin/Tool.exe"));
					Assert.DoesNotContain(archive.Entries, entry => entry.FullName.StartsWith("My Tool/", StringComparison.Ordinal));
				}
				string extracted = Path.Combine(directory.FullName, "extracted");
				ZipFile.ExtractToDirectory(zip, extracted);
				Assert.Equal(0, (await RunCliAsync("manifest", "validate", extracted)).ExitCode);
				Assert.Equal("payload fixture", await File.ReadAllTextAsync(Path.Combine(extracted, "bin", "Tool.exe")));
				Assert.Equal(manifest, await File.ReadAllTextAsync(Path.Combine(payload, "Toolbox.json")));
				Assert.Empty(Directory.GetFiles(Path.GetDirectoryName(zip)!, "*.tmp"));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("missing.exe")]
		[InlineData("../outside.exe")]
		[InlineData("/outside.exe")]
		[InlineData(@"C:\outside.exe")]
		public async Task ApplicationInitRejectsMissingOrExternalEntryPointsWithoutWriting(string executable)
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox init paths " + Guid.NewGuid().ToString("N")));
			try
			{
				await File.WriteAllTextAsync(Path.Combine(directory.FullName, "outside.exe"), "outside");
				string payload = Directory.CreateDirectory(Path.Combine(directory.FullName, "payload")).FullName;
				(int exit, string output, string error) = await RunCliAsync("manifest", "init", "--out", payload, "--run", executable);
				Assert.Equal(1, exit);
				Assert.False(String.IsNullOrWhiteSpace(output + error));
				Assert.Empty(Directory.GetFileSystemEntries(payload));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task PlainInitPreservesExistingManifestAndApplicationInitRefusesReplacement()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox init preserve " + Guid.NewGuid().ToString("N")));
			try
			{
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				await File.WriteAllTextAsync(manifest, "{\"manualInstall\":true}");
				await File.WriteAllTextAsync(Path.Combine(directory.FullName, "Tool.exe"), "fixture");
				Assert.Equal(0, (await RunCliAsync("manifest", "init", "--out", directory.FullName)).ExitCode);
				Assert.Equal(1, (await RunCliAsync("manifest", "init", "--out", directory.FullName, "--run", "Tool.exe")).ExitCode);
				Assert.Equal("{\"manualInstall\":true}", await File.ReadAllTextAsync(manifest));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task ApplicationInitRejectsInvalidRegistrationBeforeWriting()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox init alias " + Guid.NewGuid().ToString("N")));
			try
			{
				await File.WriteAllTextAsync(Path.Combine(directory.FullName, "Tool.exe"), "fixture");
				Assert.Equal(1, (await RunCliAsync("manifest", "init", "--out", directory.FullName,
					"--run", "Tool.exe", "--command-alias", "CON")).ExitCode);
				Assert.False(File.Exists(Path.Combine(directory.FullName, "Toolbox.json")));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("inside")]
		[InlineData("existing")]
		[InlineData("invalid-manifest")]
		[InlineData("missing-manifest")]
		[InlineData("pending-manifest")]
		[InlineData("wrong-extension")]
		public async Task PackFailurePreservesThePayloadAndExistingOutputs(string scenario)
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox pack failure " + Guid.NewGuid().ToString("N")));
			try
			{
				string payload = Directory.CreateDirectory(Path.Combine(directory.FullName, "payload")).FullName;
				string manifestFile = Path.Combine(payload, "Toolbox.json");
				string manifest = scenario == "invalid-manifest" ? "{\"unknownProperty\":true}" : "{}";
				if (scenario != "missing-manifest")
				{
					await File.WriteAllTextAsync(manifestFile, manifest);
				}
				if (scenario == "pending-manifest")
				{
					await File.WriteAllTextAsync(manifestFile + ".incoming", "{}");
				}
				string zip = Path.Combine(scenario == "inside" ? payload : directory.FullName,
					scenario == "wrong-extension" ? "release.exe" : "release.zip");
				if (scenario == "existing")
				{
					await File.WriteAllTextAsync(zip, "keep existing output");
				}
				(int exit, string output, string error) = await RunCliAsync("manifest", "pack", payload, "--out", zip);
				Assert.Equal(1, exit);
				Assert.False(String.IsNullOrWhiteSpace(output + error));
				if (scenario == "existing")
				{
					Assert.Equal("keep existing output", await File.ReadAllTextAsync(zip));
				}
				else
				{
					Assert.False(File.Exists(zip));
				}
				if (scenario != "missing-manifest")
				{
					Assert.Equal(manifest, await File.ReadAllTextAsync(manifestFile));
				}
				Assert.Empty(Directory.GetFiles(directory.FullName, "*.tmp", SearchOption.AllDirectories));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task PackerPreservesExistingExternalLaunchSemantics()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox pack external " + Guid.NewGuid().ToString("N")));
			try
			{
				string payload = Directory.CreateDirectory(Path.Combine(directory.FullName, "payload")).FullName;
				await File.WriteAllTextAsync(Path.Combine(payload, "Toolbox.json"),
					"""{"manualInstall":true,"runCommand":{"fileName":"ExternalTool.exe"}}""");
				Assert.Equal(0, (await RunCliAsync("manifest", "pack", payload, "--out", Path.Combine(directory.FullName, "release.zip"))).ExitCode);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("--command-alias", "my-tool")]
		[InlineData("--working-directory", ".")]
		[InlineData("--argument", "fixed")]
		public async Task LauncherOptionsRequireAnExplicitExecutable(string option, string value)
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox init options " + Guid.NewGuid().ToString("N")));
			try
			{
				Assert.Equal(1, (await RunCliAsync("manifest", "init", "--out", directory.FullName, option, value)).ExitCode);
				Assert.Empty(directory.EnumerateFileSystemInfos());
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task GeneratedCommandLineLauncherPreservesCallerDirectoryAndArgumentBoundaries()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox CLI publisher " + Guid.NewGuid().ToString("N")));
			try
			{
				string caller = Directory.CreateDirectory(Path.Combine(directory.FullName, "caller")).FullName;
				await File.WriteAllTextAsync(Path.Combine(directory.FullName, "Tool.exe"), "fixture");
				Assert.Equal(0, (await RunCliAsync("manifest", "init", "--out", directory.FullName,
					"--run", "Tool.exe", "--command-alias", "my-cli", "--argument=--fixed")).ExitCode);
				ToolConfig config = Assert.IsType<ToolConfig>(JsonSerializer.Deserialize<ToolConfig>(
					await File.ReadAllTextAsync(Path.Combine(directory.FullName, "Toolbox.json")), ToolManifestJson.DeserializerOptions));
				ToolLaunchResolution resolution = new ToolLaunchResolution("my-tool", "main", "deployment", directory.FullName, config.Launchers!["main"]);
				System.Diagnostics.ProcessStartInfo command = resolution.CreateStartInfo(caller, new[] { "two words", "" });
				Assert.Equal(caller, command.WorkingDirectory);
				Assert.Equal(Path.Combine(directory.FullName, "Tool.exe"), command.FileName);
				Assert.Equal(new[] { "--fixed", "two words", "" }, command.ArgumentList);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task FailedArchiveWriteDoesNotPublishAPartialOutput()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox pack interrupted " + Guid.NewGuid().ToString("N")));
			try
			{
				string payload = Directory.CreateDirectory(Path.Combine(directory.FullName, "payload")).FullName;
				await File.WriteAllTextAsync(Path.Combine(payload, "Toolbox.json"), "{}");
				string lockedFile = Path.Combine(payload, "locked.bin");
				await File.WriteAllTextAsync(lockedFile, "fixture");
				string zip = Path.Combine(directory.FullName, "release.zip");
				using (FileStream locked = new FileStream(lockedFile, FileMode.Open, FileAccess.ReadWrite, FileShare.None))
				{
					Assert.Equal(1, (await RunCliAsync("manifest", "pack", payload, "--out", zip)).ExitCode);
				}
				Assert.False(File.Exists(zip));
				Assert.Empty(Directory.GetFiles(directory.FullName, "*.tmp"));
				Assert.Equal("fixture", await File.ReadAllTextAsync(lockedFile));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task PackerRejectsLinkedDirectoriesWithoutReadingTheirContents()
		{
			DirectoryInfo directory = Directory.CreateDirectory(Path.Combine(TestDirectories.GetTempPath(), "Toolbox pack links " + Guid.NewGuid().ToString("N")));
			string link = Path.Combine(directory.FullName, "payload", "linked");
			bool created = false;
			try
			{
				string payload = Directory.CreateDirectory(Path.Combine(directory.FullName, "payload")).FullName;
				string target = Directory.CreateDirectory(Path.Combine(directory.FullName, "outside")).FullName;
				await File.WriteAllTextAsync(Path.Combine(target, "keep.txt"), "outside payload");
				await File.WriteAllTextAsync(Path.Combine(payload, "Toolbox.json"), "{}");
				try
				{
					Directory.CreateSymbolicLink(link, target);
					created = true;
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
				{
				}
				Assert.SkipUnless(created, "The current user cannot create directory symbolic links.");
				string zip = Path.Combine(directory.FullName, "release.zip");
				(int exit, string output, string error) = await RunCliAsync("manifest", "pack", payload, "--out", zip);
				Assert.Equal(1, exit);
				Assert.Contains("link", output + error, StringComparison.OrdinalIgnoreCase);
				Assert.False(File.Exists(zip));
				Assert.Equal("outside payload", await File.ReadAllTextAsync(Path.Combine(target, "keep.txt")));
			}
			finally
			{
				if (created)
				{
					Directory.Delete(link);
				}
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("init")]
		[InlineData("pack")]
		public async Task PublisherCommandsProvideHelpWithoutWriting(string command)
		{
			(int exit, string output, string error) = await RunCliAsync("manifest", command, "--help");
			Assert.Equal(0, exit);
			Assert.Contains("manifest init", output);
			Assert.Contains("--run", output);
			Assert.Contains("manifest pack", output);
			Assert.Empty(error);
		}
	}
}
