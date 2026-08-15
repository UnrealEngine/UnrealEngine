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
		public void BareExecutableResolvesFromProcessPath()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows executable resolution rules.");

			string executableName = $"ToolCommandPathTest{Guid.NewGuid():N}";
			string executableDirectory = Path.Combine(_tempRoot.FullName, "Path");
			string executable = Path.Combine(executableDirectory, $"{executableName}.exe");
			Directory.CreateDirectory(executableDirectory);
			File.WriteAllText(executable, String.Empty);

			string? originalPath = Environment.GetEnvironmentVariable("PATH", EnvironmentVariableTarget.Process);
			string updatedPath = String.IsNullOrEmpty(originalPath)
				? executableDirectory
				: $"{originalPath}{Path.PathSeparator}{executableDirectory}";
			try
			{
				Environment.SetEnvironmentVariable("PATH", updatedPath, EnvironmentVariableTarget.Process);

				string resolvedPath = ToolCommand.ResolveExecutablePath(_tempRoot.FullName, _tempRoot.FullName, executableName);

				Assert.Equal(executable, resolvedPath);
			}
			finally
			{
				Environment.SetEnvironmentVariable("PATH", originalPath, EnvironmentVariableTarget.Process);
			}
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
