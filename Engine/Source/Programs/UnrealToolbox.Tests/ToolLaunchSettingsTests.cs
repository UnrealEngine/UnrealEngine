// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text.Json;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Interactivity;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Win32;
using UnrealToolbox;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolLaunchSettingsTests : IDisposable
	{
		readonly DirectoryReference _tempRoot;
		readonly FileReference _settingsFile;

		public ToolLaunchSettingsTests()
		{
			_tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ToolLaunchSettingsTests), Guid.NewGuid().ToString("N")));
			_settingsFile = FileReference.Combine(_tempRoot, "ToolLaunchSettings.json");
		}

		public void Dispose()
		{
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		void WriteSettings(string json)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			File.WriteAllText(_settingsFile.FullName, json);
		}

		sealed class ThrowingToolLaunchSettingsService : IToolLaunchSettingsService
		{
			public IReadOnlyList<string> GetAdditionalArguments(ToolId toolId) => Array.Empty<string>();

			public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
			{
				throw new IOException("settings unavailable");
			}
		}

		[Fact]
		public void AdditionalArgumentsPersistPerToolWithoutCreatingCommands()
		{
			ToolId firstTool = new ToolId("first-tool");
			ToolId secondTool = new ToolId("second-tool");
			ToolLaunchSettingsService writer = new ToolLaunchSettingsService(_settingsFile);

			writer.SetAdditionalArguments(firstTool, new[] { "--mode=user", "--label=one two" });

			ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
			Assert.Equal(new[] { "--mode=user", "--label=one two" }, reader.GetAdditionalArguments(firstTool));
			Assert.Empty(reader.GetAdditionalArguments(secondTool));
		}

		[Fact]
		public void ClearingAdditionalArgumentsRemovesPersistedToolEntry()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetAdditionalArguments(toolId, new[] { "--custom" });

			service.SetAdditionalArguments(toolId, Array.Empty<string>());

			Assert.Empty(new ToolLaunchSettingsService(_settingsFile).GetAdditionalArguments(toolId));
		}

		[Fact]
		public void FailedAdditionalArgumentsWriteKeepsLastPersistedValue()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetAdditionalArguments(toolId, new[] { "--persisted" });

			FileReference incomingFile = FileReference.Combine(_tempRoot, "ToolLaunchSettings.json.incoming");
			Directory.CreateDirectory(incomingFile.FullName);
			try
			{
				Exception exception = Assert.ThrowsAny<Exception>(() => service.SetAdditionalArguments(toolId, new[] { "--not-persisted" }));
				Assert.True(exception is IOException or UnauthorizedAccessException);

				Assert.Equal(new[] { "--persisted" }, service.GetAdditionalArguments(toolId));
				Assert.Equal(new[] { "--persisted" }, new ToolLaunchSettingsService(_settingsFile).GetAdditionalArguments(toolId));
			}
			finally
			{
				Directory.Delete(incomingFile.FullName, recursive: true);
			}
		}

		[Fact]
		public void MalformedSettingsAreNotOverwrittenBySave()
		{
			const string MalformedJson = """{"additionalArguments":{"existing-tool":["--keep"]}""";
			WriteSettings(MalformedJson);
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			Assert.Throws<JsonException>(() => service.SetAdditionalArguments(new ToolId("new-tool"), new[] { "--new" }));

			Assert.Equal(MalformedJson, File.ReadAllText(_settingsFile.FullName));
		}

		[Theory]
		[InlineData("null")]
		[InlineData("{\"additionalArguments\": null}")]
		public void GetAdditionalArgumentsTreatsNullSettingsAsEmpty(string json)
		{
			WriteSettings(json);

			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			Assert.Empty(service.GetAdditionalArguments(new ToolId("sample-tool")));
		}

		[Theory]
		[InlineData("null")]
		[InlineData("{\"additionalArguments\": null}")]
		public void SetAdditionalArgumentsRepairsNullSettings(string json)
		{
			WriteSettings(json);
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			service.SetAdditionalArguments(toolId, new[] { "--custom" });

			Assert.Equal(new[] { "--custom" }, new ToolLaunchSettingsService(_settingsFile).GetAdditionalArguments(toolId));
		}

		[Fact]
		public void PersistedNullAdditionalArgumentsAreIgnored()
		{
			WriteSettings("""{"additionalArguments":{"sample-tool":["--valid",null]}}""");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			Assert.Equal(new[] { "--valid" }, service.GetAdditionalArguments(new ToolId("sample-tool")));
		}

		[AvaloniaFact]
		public void SaveWithoutSettingsServiceKeepsEditorOpen()
		{
			AdditionalArgumentsWindow window = new AdditionalArgumentsWindow();
			window.Show();
			try
			{
				MethodInfo onSaveClick = typeof(AdditionalArgumentsWindow).GetMethod("OnSaveClick", BindingFlags.Instance | BindingFlags.NonPublic)!;

				onSaveClick.Invoke(window, new object?[] { null, new RoutedEventArgs() });

				Assert.True(window.IsVisible);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public void SaveFailureKeepsEditorOpenAndShowsError()
		{
			AdditionalArgumentsWindow window = new AdditionalArgumentsWindow(
				new ThrowingToolLaunchSettingsService(),
				new ToolId("sample-tool"),
				"Sample Tool");
			window.Show();
			try
			{
				MethodInfo onSaveClick = typeof(AdditionalArgumentsWindow).GetMethod("OnSaveClick", BindingFlags.Instance | BindingFlags.NonPublic)!;

				onSaveClick.Invoke(window, new object?[] { null, new RoutedEventArgs() });

				TextBlock errorText = Assert.IsType<TextBlock>(window.FindControl<TextBlock>("SaveErrorTextBlock"));
				Assert.True(window.IsVisible);
				Assert.True(errorText.IsVisible);
				Assert.Contains("Unable to save", errorText.Text);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public async Task AdditionalArgumentsEditorFailureIsContained()
		{
			using ToolsView view = new ToolsView();
			bool invoked = false;

			await view.RunAdditionalArgumentsEditorAsync(() =>
			{
				invoked = true;
				throw new InvalidOperationException("dialog failed");
			});

			Assert.True(invoked);
		}

		[Fact]
		public void AdditionalArgumentsAppendWithoutChangingToolDefinedCommand()
		{
			string toolDirectory = Path.Combine(_tempRoot.FullName, "InstalledTool");
			string toolDefinedWorkingDirectory = Path.Combine(_tempRoot.FullName, "ToolDefinedWorkingDirectory");
			ToolCommand command = new ToolCommand
			{
				FileName = "LauncherTool.exe",
				Arguments = new List<string> { "base argument", "--mode=tool" },
				WorkingDirectory = toolDefinedWorkingDirectory
			};

			ProcessStartInfo startInfo = command.CreateStartInfo(
				toolDirectory,
				new[] { "--mode=user", "--label=one two" });

			Assert.Equal("LauncherTool.exe", startInfo.FileName);
			Assert.Equal(toolDefinedWorkingDirectory, startInfo.WorkingDirectory);
			Assert.Equal(new[] { "base argument", "--mode=tool", "--mode=user", "--label=one two" }, startInfo.ArgumentList);
			Assert.Equal("LauncherTool.exe", command.FileName);
			Assert.Equal(toolDefinedWorkingDirectory, command.WorkingDirectory);
			Assert.Equal(new[] { "base argument", "--mode=tool" }, command.Arguments);
		}

		[Fact]
		public void NullAdditionalArgumentsCannotCreateProcessStartInfo()
		{
			ToolCommand command = new ToolCommand { FileName = "LauncherTool.exe" };

			Assert.Throws<ArgumentException>(() => command.CreateStartInfo(_tempRoot.FullName, new string[] { null! }));
		}

		[Fact]
		public void NullToolDefinedArgumentsCannotCreateProcessStartInfo()
		{
			ToolCommand command = new ToolCommand
			{
				FileName = "LauncherTool.exe",
				Arguments = new List<string> { null! }
			};

			Assert.Throws<InvalidOperationException>(() => command.CreateStartInfo(_tempRoot.FullName, Array.Empty<string>()));
		}

		[Fact]
		public void ProfileContainerCannotCreateProcessStartInfo()
		{
			ToolCommand container = new ToolCommand
			{
				Children = new List<ToolCommand>
				{
					new ToolCommand { Name = "First", FileName = "First.exe" },
					new ToolCommand { Name = "Second", FileName = "Second.exe" }
				}
			};

			Assert.Throws<InvalidOperationException>(() => container.CreateStartInfo(Path.GetTempPath(), Array.Empty<string>()));
		}

		[Fact]
		public void EmptyFileNameCannotCreateProcessStartInfo()
		{
			ToolCommand command = new ToolCommand { FileName = String.Empty };

			Assert.Throws<InvalidOperationException>(() => command.CreateStartInfo(_tempRoot.FullName, Array.Empty<string>()));
		}

		[Fact]
		public void RelativeWorkingDirectoryResolvesFromInstalledToolDirectory()
		{
			ToolCommand command = new ToolCommand
			{
				FileName = "LauncherTool.exe",
				WorkingDirectory = "Config"
			};
			string toolDirectory = Path.Combine(_tempRoot.FullName, "InstalledTool");

			ProcessStartInfo startInfo = command.CreateStartInfo(toolDirectory, Array.Empty<string>());

			Assert.Equal(Path.Combine(toolDirectory, "Config"), startInfo.WorkingDirectory);
		}

		[Fact]
		public void RelativeExecutableResolvesFromEffectiveWorkingDirectory()
		{
			string toolDirectory = Path.Combine(_tempRoot.FullName, "InstalledTool");
			string workingDirectory = Path.Combine(toolDirectory, "Config");
			string executable = Path.Combine(workingDirectory, "LauncherTool.exe");
			Directory.CreateDirectory(workingDirectory);
			File.WriteAllText(executable, String.Empty);

			ToolCommand command = new ToolCommand
			{
				FileName = "LauncherTool.exe",
				WorkingDirectory = "Config"
			};

			ProcessStartInfo startInfo = command.CreateStartInfo(toolDirectory, Array.Empty<string>());

			Assert.Equal(executable, startInfo.FileName);
			Assert.Equal(workingDirectory, startInfo.WorkingDirectory);
		}

		[Fact]
		public void ResolverUsesDeploymentThenWorkingDirectoryThenProcessUserMachinePath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			const string FileName = "ResolveOrder.exe";
			string deploymentDirectory = Path.Combine(_tempRoot.FullName, "Deployment");
			string workingDirectory = Path.Combine(_tempRoot.FullName, "Working");
			string processDirectory = Path.Combine(_tempRoot.FullName, "Process");
			string userDirectory = Path.Combine(_tempRoot.FullName, "User");
			string machineDirectory = Path.Combine(_tempRoot.FullName, "Machine");
			string[] directories = new[] { deploymentDirectory, workingDirectory, processDirectory, userDirectory, machineDirectory };
			foreach (string directory in directories)
			{
				Directory.CreateDirectory(directory);
				File.WriteAllText(Path.Combine(directory, FileName), String.Empty);
			}

			string? ReadPath(EnvironmentVariableTarget target) => target switch
			{
				EnvironmentVariableTarget.Process => processDirectory,
				EnvironmentVariableTarget.User => userDirectory,
				EnvironmentVariableTarget.Machine => machineDirectory,
				_ => null,
			};

			Assert.Equal(Path.Combine(deploymentDirectory, FileName), ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, FileName, ReadPath, (_, _, _) => null));
			File.Delete(Path.Combine(deploymentDirectory, FileName));
			Assert.Equal(Path.Combine(workingDirectory, FileName), ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, FileName, ReadPath, (_, _, _) => null));
			File.Delete(Path.Combine(workingDirectory, FileName));
			Assert.Equal(Path.Combine(processDirectory, FileName), ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, FileName, ReadPath, (_, _, _) => null));
			File.Delete(Path.Combine(processDirectory, FileName));
			Assert.Equal(Path.Combine(userDirectory, FileName), ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, FileName, ReadPath, (_, _, _) => null));
			File.Delete(Path.Combine(userDirectory, FileName));
			Assert.Equal(Path.Combine(machineDirectory, FileName), ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, FileName, ReadPath, (_, _, _) => null));
		}

		[Fact]
		public void ResolverUsesAppPathsAfterAllPathSources()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows App Paths resolution rules.");

			const string FileName = "AppPathAfter.exe";
			string appPathDirectory = Path.Combine(_tempRoot.FullName, "AppPath");
			string appPathExecutable = Path.Combine(appPathDirectory, FileName);
			string pathDirectory = Path.Combine(_tempRoot.FullName, "Path");
			string pathExecutable = Path.Combine(pathDirectory, FileName);
			Directory.CreateDirectory(appPathDirectory);
			Directory.CreateDirectory(pathDirectory);
			File.WriteAllText(appPathExecutable, String.Empty);
			File.WriteAllText(pathExecutable, String.Empty);
			List<(RegistryHive Hive, RegistryView View, string Key)> reads = new List<(RegistryHive Hive, RegistryView View, string Key)>();

			string? resolved = ToolCommand.ResolveExistingExecutable(
				_tempRoot.FullName,
				null,
				FileName,
				target => target == EnvironmentVariableTarget.Process ? pathDirectory : null,
				(hive, view, key) =>
				{
					reads.Add((hive, view, key));
					return (appPathExecutable, RegistryValueKind.String);
				});

			Assert.Equal(pathExecutable, resolved);
			Assert.Empty(reads);
			File.Delete(pathExecutable);

			resolved = ToolCommand.ResolveExistingExecutable(
				_tempRoot.FullName,
				null,
				FileName,
				target => target == EnvironmentVariableTarget.Process ? pathDirectory : null,
				(hive, view, key) =>
				{
					reads.Add((hive, view, key));
					return (appPathExecutable, RegistryValueKind.String);
				});

			Assert.Equal(appPathExecutable, resolved);
			Assert.NotEmpty(reads);
		}

		[Fact]
		public void ResolverProbesExactNameBeforeExeSuffix()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			DirectoryReference.CreateDirectory(_tempRoot);
			string executable = Path.Combine(_tempRoot.FullName, "Probe");
			File.WriteAllText(executable, String.Empty);
			File.WriteAllText($"{executable}.exe", String.Empty);

			string? resolved = ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, "Probe", _ => null, (_, _, _) => null);

			Assert.Equal(executable, resolved);
			File.Delete(executable);
			Assert.Equal($"{executable}.exe", ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, "Probe", _ => null, (_, _, _) => null));
		}

		[Fact]
		public void AppPathsUsesOnlyMachineEntries()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows App Paths resolution rules.");

			const string FileName = "AppPathOrder.exe";
			string appPathDirectory = Path.Combine(_tempRoot.FullName, "AppPathOrder");
			string executable = Path.Combine(appPathDirectory, FileName);
			Directory.CreateDirectory(appPathDirectory);
			File.WriteAllText(executable, String.Empty);
			List<(RegistryHive Hive, RegistryView View)> reads = new List<(RegistryHive Hive, RegistryView View)>();

			string? resolved = ToolCommand.ResolveExistingExecutable(
				_tempRoot.FullName,
				null,
				FileName,
				_ => null,
				(hive, view, _) =>
				{
					reads.Add((hive, view));
					return hive == RegistryHive.LocalMachine && view == RegistryView.Registry32
						? (executable, RegistryValueKind.String)
						: null;
				});

			Assert.Equal(executable, resolved);
			Assert.Equal(new[]
			{
				(RegistryHive.LocalMachine, RegistryView.Registry64),
				(RegistryHive.LocalMachine, RegistryView.Registry32),
			}, reads);
		}

		[Fact]
		public void AppPathsAcceptsRegSzAndExpandsRegExpandSzExactlyOnce()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows App Paths resolution rules.");

			const string FileName = "AppPathExpansion.exe";
			string appPathDirectory = Path.Combine(_tempRoot.FullName, "AppPathExpansion");
			string executable = Path.Combine(appPathDirectory, FileName);
			Directory.CreateDirectory(appPathDirectory);
			File.WriteAllText(executable, String.Empty);
			string environmentVariable = $"UnrealToolboxAppPath{Guid.NewGuid():N}";
			string nestedEnvironmentVariable = $"UnrealToolboxAppPathNested{Guid.NewGuid():N}";
			string? previousValue = Environment.GetEnvironmentVariable(environmentVariable, EnvironmentVariableTarget.Process);
			string? previousNestedValue = Environment.GetEnvironmentVariable(nestedEnvironmentVariable, EnvironmentVariableTarget.Process);
			try
			{
				Environment.SetEnvironmentVariable(environmentVariable, appPathDirectory, EnvironmentVariableTarget.Process);
				Environment.SetEnvironmentVariable(nestedEnvironmentVariable, $"%{environmentVariable}%", EnvironmentVariableTarget.Process);

				Assert.Equal(executable, ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => (executable, RegistryValueKind.String)));
				Assert.Equal(executable, ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => ($"\"{executable}\"", RegistryValueKind.String)));
				Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => ($"%{environmentVariable}%\\{FileName}", RegistryValueKind.String)));
				Assert.Equal(executable, ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => ($"%{environmentVariable}%\\{FileName}", RegistryValueKind.ExpandString)));
				Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => ($"%{nestedEnvironmentVariable}%\\{FileName}", RegistryValueKind.ExpandString)));
			}
			finally
			{
				Environment.SetEnvironmentVariable(environmentVariable, previousValue, EnvironmentVariableTarget.Process);
				Environment.SetEnvironmentVariable(nestedEnvironmentVariable, previousNestedValue, EnvironmentVariableTarget.Process);
			}
		}

		[Fact]
		public void AppPathsRejectsOtherKindsRelativeValuesCommandLinesAndMissingFiles()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows App Paths resolution rules.");

			const string FileName = "RejectedAppPath.exe";
			string existingDirectory = Path.Combine(_tempRoot.FullName, "Existing");
			string existingFile = Path.Combine(existingDirectory, FileName);
			Directory.CreateDirectory(existingDirectory);
			File.WriteAllText(existingFile, String.Empty);

			Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => (existingFile, RegistryValueKind.DWord)));
			Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => (FileName, RegistryValueKind.String)));
			Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => ($"\"{existingFile}\" --argument", RegistryValueKind.String)));
			Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, FileName, _ => null, (_, _, _) => (Path.Combine(_tempRoot.FullName, "Missing.exe"), RegistryValueKind.String)));
		}

		[Fact]
		public void LaunchKeepsBareNameFallbackButObservationNeverDoes()
		{
			string missingFileName = $"MissingTool{Guid.NewGuid():N}.exe";

			Assert.Equal(missingFileName, ToolCommand.ResolveExecutablePath(_tempRoot.FullName, _tempRoot.FullName, missingFileName, _ => null, (_, _, _) => null));
			Assert.Null(ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, _tempRoot.FullName, missingFileName, _ => null, (_, _, _) => null));
			int readerCalls = 0;
			Assert.Null(WindowsInstalledVersion.ReadPeFileVersion(true, _tempRoot, missingFileName, _ =>
			{
				readerCalls++;
				return "unexpected";
			}));
			Assert.Equal(0, readerCalls);
		}

		[Theory]
		[InlineData(@"\Config")]
		[InlineData("/Config")]
		public void RootedButNotFullyQualifiedWorkingDirectoryIsRejected(string workingDirectory)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path qualification rules.");

			ToolCommand command = new ToolCommand
			{
				FileName = "LauncherTool.exe",
				WorkingDirectory = workingDirectory
			};

			Assert.Throws<ArgumentException>(() => command.CreateStartInfo(_tempRoot.FullName, Array.Empty<string>()));
		}

		[Fact]
		public void EditorPreservesArgumentWhitespaceAndIgnoresBlankLines()
		{
			IReadOnlyList<string> arguments = AdditionalArgumentsWindow.ParseArguments("  --first  \r\n\r\n--label=one two\n  ");

			Assert.Equal(new[] { "  --first  ", "--label=one two" }, arguments);
		}

		[Fact]
		public void EditorRoundTripsArgumentsThatNeedEscaping()
		{
			string[] expected = { "--normal", "  --leading-and-trailing  ", String.Empty, "   ", "line1\nline2", "@json:literal" };

			string text = AdditionalArgumentsWindow.FormatArguments(expected);

			Assert.Equal(expected, AdditionalArgumentsWindow.ParseArguments(text));
		}
	}
}
