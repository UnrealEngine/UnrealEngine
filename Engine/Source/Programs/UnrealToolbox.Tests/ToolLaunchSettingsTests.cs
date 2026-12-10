// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	[Collection(AvaloniaDispatcherCollection.Name)]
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

			public ToolLaunchProfileSelection? GetSelectedProfile(ToolId toolId) => null;

			public void SetSelectedProfile(ToolId toolId, ToolLaunchProfileSelection selection)
			{
				throw new IOException("settings unavailable");
			}

			public void SetAdditionalArguments(ToolId toolId, IReadOnlyList<string> arguments)
			{
				throw new IOException("settings unavailable");
			}
		}

		static ToolLaunchProfile CreateToolProfile(int index = 0, string deployment = "000000000000000000000001", ToolCommand? command = null)
		{
			return new ToolLaunchProfile
			{
				Id = new ToolLaunchProfileId { DeploymentId = ToolDeploymentId.Parse(deployment), ToolDefinedIndex = index },
				Name = command?.Name ?? $"Profile {index + 1}",
				Command = command ?? new ToolCommand { FileName = "Launcher.exe" }
			};
		}

		static ToolLaunchProfile CreateExternalProfile(ToolCommand command, string revision = "first", int index = 0, ToolSourceInfo? source = null)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(revision: revision);
			descriptor.RunCommand = command;
			ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor, source ?? ToolboxToolMarketplace.BuiltInSource);
			return new ToolLaunchProfile
			{
				Id = new ToolLaunchProfileId { ExternalIdentity = integration.ProfileIdentity, ToolDefinedIndex = index, CommandKey = ToolLaunchProfileSelection.GetCommandKey(command) },
				Name = "External profile",
				Command = command,
			};
		}

		[Fact]
		public void ExternalSelectionRoundTripsAndRetainsUniqueUnchangedCommandAcrossMetadataRefresh()
		{
			ToolId id = new ToolId("external-selection");
			ToolCommand command = new ToolCommand { FileName = @"%LOCALAPPDATA%\Owner\Owner.exe", Arguments = new List<string> { "chosen" } };
			ToolLaunchProfile original = CreateExternalProfile(command);
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(_settingsFile);
			settings.SetSelectedProfile(id, ToolLaunchProfileSelection.FromProfile(original));
			ToolLaunchProfile refreshed = CreateExternalProfile(command, "refreshed");
			ToolLaunchProfileSelection saved = new ToolLaunchSettingsService(_settingsFile).GetSelectedProfile(id)!;
			Assert.Equal(refreshed, saved.Resolve(new[] { refreshed }));
			ToolLaunchProfile changed = CreateExternalProfile(new ToolCommand { FileName = command.FileName, Arguments = new List<string> { "changed" } }, "changed");
			Assert.Null(saved.Resolve(new[] { changed }));
			ToolLaunchProfile conflictingSource = CreateExternalProfile(command, source: new ToolSourceInfo(ToolSourceKind.External, "Another owner"));
			Assert.Null(saved.Resolve(new[] { conflictingSource }));
		}

		[Fact]
		public void AmbiguousExternalSelectionUsesIndexOnlyWithinTheSelectedValidationSnapshot()
		{
			ToolCommand command = new ToolCommand { FileName = @"%LOCALAPPDATA%\Owner\Owner.exe" };
			ToolLaunchProfile first = CreateExternalProfile(command, index: 0);
			ToolLaunchProfile chosen = CreateExternalProfile(command, index: 1);
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(chosen);
			Assert.Equal(chosen, selection.Resolve(new[] { first, chosen }));
			ToolLaunchProfile refreshedFirst = CreateExternalProfile(command, "refreshed", index: 0);
			ToolLaunchProfile refreshedSecond = CreateExternalProfile(command, "refreshed", index: 1);
			Assert.Null(selection.Resolve(new[] { refreshedFirst, refreshedSecond }));
		}

		static ToolLaunchProfile CreateWorkspaceProfile(string workspace = "first-workspace", string deployment = "000000000000000000000001")
		{
			return new ToolLaunchProfile
			{
				Id = new ToolLaunchProfileId
				{
					DeploymentId = ToolDeploymentId.Parse(deployment),
					ProjectContextId = new ProjectContextId
					{
						WorkspaceId = new SourceWorkspaceId { ProviderId = "perforce", WorkspaceKey = workspace },
						ProjectPath = "Game/Game.uproject"
					}
				},
				Name = "Game",
				Command = new ToolCommand { Name = "Game", FileName = "WorkspaceTool.exe", Arguments = new List<string> { workspace } }
			};
		}

		[Fact]
		public void TerminalWorkingDirectoriesRoundTripSeparatelyPerToolAndProfile()
		{
			ToolId firstTool = new ToolId("first-tool");
			ToolId secondTool = new ToolId("second-tool");
			ToolLaunchProfile first = CreateToolProfile();
			ToolLaunchProfile second = CreateToolProfile(index: 1, command: new ToolCommand { FileName = "Other.exe" });
			ToolLaunchProfile[] profiles = new[] { first, second };
			string firstDirectory = Path.Combine(_tempRoot.FullName, "first");
			string secondDirectory = Path.Combine(_tempRoot.FullName, "second");
			ToolLaunchSettingsService writer = new ToolLaunchSettingsService(_settingsFile);
			writer.SetTerminalWorkingDirectory(firstTool, first, profiles, firstDirectory);
			writer.SetTerminalWorkingDirectory(firstTool, second, profiles, secondDirectory);
			writer.SetTerminalWorkingDirectory(secondTool, first, profiles, secondDirectory);

			ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
			Assert.Equal(firstDirectory, reader.GetTerminalWorkingDirectory(firstTool, first, profiles));
			Assert.Equal(secondDirectory, reader.GetTerminalWorkingDirectory(firstTool, second, profiles));
			Assert.Equal(secondDirectory, reader.GetTerminalWorkingDirectory(secondTool, first, profiles));
			Assert.Null(reader.GetTerminalWorkingDirectory(secondTool, second, profiles));
			Assert.Null(reader.GetSelectedProfile(firstTool));
		}

		[Fact]
		public void TerminalWorkingDirectoryUpdatesPreserveArgumentsSelectionAndUnavailableProfiles()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile first = CreateToolProfile();
			ToolLaunchProfile second = CreateWorkspaceProfile();
			ToolLaunchProfile[] profiles = new[] { first, second };
			string firstDirectory = Path.Combine(_tempRoot.FullName, "first");
			string secondDirectory = Path.Combine(_tempRoot.FullName, "second");
			ToolLaunchSettingsService firstWriter = new ToolLaunchSettingsService(_settingsFile);
			ToolLaunchSettingsService secondWriter = new ToolLaunchSettingsService(_settingsFile);
			firstWriter.SetTerminalWorkingDirectory(toolId, first, profiles, firstDirectory);
			secondWriter.SetAdditionalArguments(toolId, new[] { "--custom" });
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(second);
			secondWriter.SetSelectedProfile(toolId, selection);
			firstWriter.SetTerminalWorkingDirectory(toolId, second, new[] { second }, secondDirectory);

			ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
			Assert.Equal(firstDirectory, reader.GetTerminalWorkingDirectory(toolId, first, profiles));
			Assert.Equal(secondDirectory, reader.GetTerminalWorkingDirectory(toolId, second, profiles));
			Assert.Equal(new[] { "--custom" }, reader.GetAdditionalArguments(toolId));
			Assert.Equal(selection, reader.GetSelectedProfile(toolId));
		}

		[Fact]
		public void TerminalWorkingDirectoryUsesStableIdentityWithoutCrossingAmbiguousCommands()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile first = CreateToolProfile();
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetTerminalWorkingDirectory(toolId, first, new[] { first }, _tempRoot.FullName);
			ToolLaunchProfile updated = CreateToolProfile(index: 1, deployment: "000000000000000000000002");
			Assert.Equal(_tempRoot.FullName, service.GetTerminalWorkingDirectory(toolId, updated, new[] { updated }));

			ToolLaunchProfile duplicate = CreateToolProfile(index: 1);
			Assert.Null(service.GetTerminalWorkingDirectory(toolId, duplicate, new[] { first, duplicate }));
			ToolLaunchProfile changed = CreateToolProfile(command: new ToolCommand { FileName = "Changed.exe" });
			Assert.Null(service.GetTerminalWorkingDirectory(toolId, changed, new[] { changed }));
			ToolLaunchProfile anotherUpdated = CreateToolProfile(deployment: "000000000000000000000002");
			Assert.Null(service.GetTerminalWorkingDirectory(toolId, updated, new[] { updated, anotherUpdated }));
		}

		[Theory]
		[InlineData("null")]
		[InlineData("{}")]
		[InlineData("{\"additionalArguments\":null,\"selectedProfiles\":null,\"terminalWorkingDirectories\":null}")]
		[InlineData("{\"terminalWorkingDirectories\":{\"sample-tool\":null}}")]
		public void TerminalWorkingDirectorySupportsLegacyAndNullSettings(string json)
		{
			WriteSettings(json);
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile profile = CreateToolProfile();
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			Assert.Null(service.GetTerminalWorkingDirectory(toolId, profile, new[] { profile }));
			service.SetTerminalWorkingDirectory(toolId, profile, new[] { profile }, _tempRoot.FullName);
			Assert.Equal(_tempRoot.FullName, new ToolLaunchSettingsService(_settingsFile).GetTerminalWorkingDirectory(toolId, profile, new[] { profile }));
		}

		[Fact]
		public void TerminalWorkingDirectoryDoesNotOverwriteCorruptSettings()
		{
			const string MalformedJson = "{\"additionalArguments\":";
			WriteSettings(MalformedJson);
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile profile = CreateToolProfile();
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			Assert.Throws<JsonException>(() => service.GetTerminalWorkingDirectory(toolId, profile, new[] { profile }));
			Assert.Throws<JsonException>(() => service.SetTerminalWorkingDirectory(toolId, profile, new[] { profile }, _tempRoot.FullName));
			Assert.Equal(MalformedJson, File.ReadAllText(_settingsFile.FullName));
		}

		[Theory]
		[InlineData("")]
		[InlineData("relative-folder")]
		public void TerminalWorkingDirectoryRejectsNonAbsolutePreferencesWithoutReplacingSavedValue(string directory)
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile profile = CreateToolProfile();
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetTerminalWorkingDirectory(toolId, profile, new[] { profile }, _tempRoot.FullName);
			Assert.Throws<ArgumentException>(() => service.SetTerminalWorkingDirectory(toolId, profile, new[] { profile }, directory));
			Assert.Equal(_tempRoot.FullName, service.GetTerminalWorkingDirectory(toolId, profile, new[] { profile }));
		}

		[Fact]
		public void SelectedProfilesRoundTripIndependentlyPerTool()
		{
			ToolId firstTool = new ToolId("first-tool");
			ToolId secondTool = new ToolId("second-tool");
			ToolLaunchProfileSelection firstSelection = ToolLaunchProfileSelection.FromProfile(CreateToolProfile());
			ToolLaunchProfileSelection secondSelection = ToolLaunchProfileSelection.FromProfile(CreateWorkspaceProfile());
			ToolLaunchSettingsService writer = new ToolLaunchSettingsService(_settingsFile);

			writer.SetSelectedProfile(firstTool, firstSelection);
			writer.SetSelectedProfile(secondTool, secondSelection);

			ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
			Assert.Equal(firstSelection, reader.GetSelectedProfile(firstTool));
			Assert.Equal(secondSelection, reader.GetSelectedProfile(secondTool));
			Assert.Null(reader.GetSelectedProfile(new ToolId("unselected-tool")));
		}

		[Fact]
		public void UpdatingArgumentsAndSelectionPreservesBothSettingsAcrossServiceInstances()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(CreateToolProfile());
			ToolLaunchSettingsService argumentsWriter = new ToolLaunchSettingsService(_settingsFile);
			ToolLaunchSettingsService selectionWriter = new ToolLaunchSettingsService(_settingsFile);

			argumentsWriter.SetAdditionalArguments(toolId, new[] { "--custom" });
			selectionWriter.SetSelectedProfile(toolId, selection);
			Assert.Equal(new[] { "--custom" }, argumentsWriter.GetAdditionalArguments(toolId));
			argumentsWriter.SetAdditionalArguments(toolId, new[] { "--changed" });
			Assert.Equal(selection, selectionWriter.GetSelectedProfile(toolId));
			argumentsWriter.SetAdditionalArguments(toolId, Array.Empty<string>());

			ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
			Assert.Empty(reader.GetAdditionalArguments(toolId));
			Assert.Equal(selection, reader.GetSelectedProfile(toolId));
		}

		[Fact]
		public void FailedSelectionWriteKeepsLastPersistedSelectionAndArguments()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfileSelection persisted = ToolLaunchProfileSelection.FromProfile(CreateToolProfile());
			ToolLaunchProfileSelection replacement = ToolLaunchProfileSelection.FromProfile(CreateWorkspaceProfile());
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetAdditionalArguments(toolId, new[] { "--persisted" });
			service.SetSelectedProfile(toolId, persisted);
			FileReference incomingFile = FileReference.Combine(_tempRoot, "ToolLaunchSettings.json.incoming");
			Directory.CreateDirectory(incomingFile.FullName);
			try
			{
				Exception exception = Assert.ThrowsAny<Exception>(() => service.SetSelectedProfile(toolId, replacement));
				Assert.True(exception is IOException or UnauthorizedAccessException);
				Assert.Equal(persisted, service.GetSelectedProfile(toolId));
				ToolLaunchSettingsService reader = new ToolLaunchSettingsService(_settingsFile);
				Assert.Equal(persisted, reader.GetSelectedProfile(toolId));
				Assert.Equal(new[] { "--persisted" }, reader.GetAdditionalArguments(toolId));
			}
			finally
			{
				Directory.Delete(incomingFile.FullName, recursive: true);
			}
		}

		[Fact]
		public void MalformedSettingsAreNotOverwrittenBySelectionSave()
		{
			const string MalformedJson = """{"selectedProfiles":{"existing-tool":{}}""";
			WriteSettings(MalformedJson);
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			Assert.Throws<JsonException>(() => service.SetSelectedProfile(new ToolId("new-tool"), ToolLaunchProfileSelection.FromProfile(CreateToolProfile())));

			Assert.Equal(MalformedJson, File.ReadAllText(_settingsFile.FullName));
		}

		[Theory]
		[InlineData("null")]
		[InlineData("{}")]
		[InlineData("{\"additionalArguments\":null,\"selectedProfiles\":null}")]
		public void NullAndLegacySettingsHaveNoPreferenceAndAcceptSelection(string json)
		{
			WriteSettings(json);
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(CreateToolProfile());
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			Assert.Null(service.GetSelectedProfile(toolId));
			service.SetSelectedProfile(toolId, selection);

			Assert.Equal(selection, new ToolLaunchSettingsService(_settingsFile).GetSelectedProfile(toolId));
		}

		[Theory]
		[InlineData("{\"selectedProfiles\":")]
		[InlineData("{\"selectedProfiles\":{\"sample-tool\":{\"projectContextId\":{\"workspaceId\":{\"providerId\":\"perforce\",\"workspaceKey\":\"workspace\"},\"projectPath\":null}}}}")]
		public void UnreadableSelectionDataBlocksImplicitLaunchWithoutOverwritingSettings(string json)
		{
			WriteSettings(json);
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			ToolLaunchProfileSelection selection = Assert.IsType<ToolLaunchProfileSelection>(service.GetSelectedProfile(toolId));

			Assert.Null(selection.Resolve(new[] { CreateToolProfile() }));
			Assert.ThrowsAny<Exception>(() => service.SetSelectedProfile(toolId, ToolLaunchProfileSelection.FromProfile(CreateToolProfile())));
			Assert.Equal(json, File.ReadAllText(_settingsFile.FullName));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void SelectionReadFailureBlocksImplicitLaunchAndRecoversWhenSettingsBecomeReadable(bool loadBeforeFailure)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfileSelection persisted = ToolLaunchProfileSelection.FromProfile(CreateWorkspaceProfile());
			new ToolLaunchSettingsService(_settingsFile).SetSelectedProfile(toolId, persisted);
			ToolLaunchSettingsService? service = loadBeforeFailure ? new ToolLaunchSettingsService(_settingsFile) : null;
			using (FileStream lockedFile = new FileStream(_settingsFile.FullName, FileMode.Open, FileAccess.Read, FileShare.None))
			{
				service ??= new ToolLaunchSettingsService(_settingsFile);
				ToolLaunchProfileSelection selection = Assert.IsType<ToolLaunchProfileSelection>(service.GetSelectedProfile(toolId));

				Assert.Null(selection.Resolve(new[] { CreateToolProfile() }));
				Assert.IsType<ToolLaunchProfileSelection>(service.GetSelectedProfile(new ToolId("unknown-tool")));
				Assert.Throws<IOException>(() => service.SetSelectedProfile(toolId, ToolLaunchProfileSelection.FromProfile(CreateToolProfile())));
			}

			Assert.Equal(persisted, service.GetSelectedProfile(toolId));
			Assert.Null(service.GetSelectedProfile(new ToolId("unknown-tool")));
		}

		[Fact]
		public void ExplicitNullPreferenceBlocksImplicitLaunchAndRemainsDistinctFromMissingPreference()
		{
			WriteSettings("""{"selectedProfiles":{"sample-tool":null}}""");
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);

			ToolLaunchProfileSelection selection = Assert.IsType<ToolLaunchProfileSelection>(service.GetSelectedProfile(toolId));

			Assert.Null(selection.Resolve(new[] { CreateToolProfile() }));
			Assert.Null(service.GetSelectedProfile(new ToolId("unknown-tool")));
			service.SetAdditionalArguments(toolId, new[] { "--custom" });
			using (JsonDocument document = JsonDocument.Parse(File.ReadAllText(_settingsFile.FullName)))
			{
				Assert.Equal(JsonValueKind.Null, document.RootElement.GetProperty("selectedProfiles").GetProperty("sample-tool").ValueKind);
			}
			ToolLaunchProfileSelection replacement = ToolLaunchProfileSelection.FromProfile(CreateToolProfile());
			service.SetSelectedProfile(toolId, replacement);
			Assert.Equal(replacement, new ToolLaunchSettingsService(_settingsFile).GetSelectedProfile(toolId));
		}

		[Fact]
		public void WorkspaceSelectionSurvivesDeploymentChangesWithoutSavingResolvedCommand()
		{
			ToolLaunchProfile original = CreateWorkspaceProfile();
			ToolLaunchProfile updated = CreateWorkspaceProfile(deployment: "000000000000000000000002");
			updated.Command.WorkingDirectory = "DifferentDirectory";
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(original);

			Assert.Equal(original.Id.ProjectContextId, selection.ProjectContextId);
			Assert.Null(selection.CommandKey);
			Assert.Null(selection.DeploymentId);
			Assert.Null(selection.ToolDefinedIndex);
			Assert.Same(updated, selection.Resolve(new[] { updated }));
		}

		[Fact]
		public void WorkspaceSelectionDistinguishesSameNameContextsAndRejectsMissingOrAmbiguousContexts()
		{
			ToolLaunchProfile first = CreateWorkspaceProfile();
			ToolLaunchProfile second = CreateWorkspaceProfile("second-workspace");
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(second);

			Assert.Equal(first.Name, second.Name);
			Assert.Same(second, selection.Resolve(new[] { first, second }));
			Assert.Null(selection.Resolve(new[] { first }));
			Assert.Null(selection.Resolve(new[] { second, second }));
		}

		[Fact]
		public void ExactCommandSelectionSurvivesDeploymentAndOrderChangesIncludingSyntheticNames()
		{
			ToolLaunchProfile original = CreateToolProfile();
			ToolLaunchProfile reordered = CreateToolProfile(index: 1, deployment: "000000000000000000000002");
			ToolLaunchProfile other = CreateToolProfile(command: new ToolCommand { FileName = "Other.exe" });
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(original);

			Assert.NotEqual(original.Name, reordered.Name);
			Assert.Same(reordered, selection.Resolve(new[] { other, reordered }));
			Assert.Null(selection.Resolve(new[] { other }));
			Assert.Null(selection.Resolve(Array.Empty<ToolLaunchProfile>()));
		}

		[Theory]
		[InlineData("name")]
		[InlineData("fileName")]
		[InlineData("arguments")]
		[InlineData("argumentOrder")]
		[InlineData("workingDirectory")]
		public void ChangedDeclaredCommandRequiresReselectionEvenWhenIndexIsUnchanged(string changedField)
		{
			ToolCommand original = new ToolCommand { Name = "Launch", FileName = "Launcher.exe", Arguments = new List<string> { "first", "second" }, WorkingDirectory = "Config" };
			ToolCommand changed = new ToolCommand { Name = original.Name, FileName = original.FileName, Arguments = new List<string>(original.Arguments), WorkingDirectory = original.WorkingDirectory };
			switch (changedField)
			{
				case "name":
					changed.Name = "Renamed";
					break;
				case "fileName":
					changed.FileName = "Other.exe";
					break;
				case "arguments":
					changed.Arguments.Add("third");
					break;
				case "argumentOrder":
					changed.Arguments.Reverse();
					break;
				case "workingDirectory":
					changed.WorkingDirectory = "Other";
					break;
			}
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(CreateToolProfile(command: original));

			Assert.Null(selection.Resolve(new[] { CreateToolProfile(command: changed) }));
			Assert.Null(selection.Resolve(new[] { CreateToolProfile(deployment: "000000000000000000000002", command: changed) }));
		}

		[Fact]
		public void DuplicateCommandsUseIndexOnlyWithinSelectedDeployment()
		{
			ToolLaunchProfile first = CreateToolProfile();
			ToolLaunchProfile second = CreateToolProfile(index: 1);
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(second);

			Assert.Same(second, selection.Resolve(new[] { first, second }));
			Assert.Null(selection.Resolve(new[] { second, second }));
			Assert.Null(selection.Resolve(new[]
			{
				CreateToolProfile(deployment: "000000000000000000000002"),
				CreateToolProfile(index: 1, deployment: "000000000000000000000002")
			}));
		}

		[Fact]
		public void MalformedAndInconsistentSelectionsNeverResolveToAvailableProfiles()
		{
			ToolLaunchProfile tool = CreateToolProfile();
			ToolLaunchProfile workspace = CreateWorkspaceProfile();
			ToolLaunchProfileSelection validTool = ToolLaunchProfileSelection.FromProfile(tool);
			ToolLaunchProfileSelection validWorkspace = ToolLaunchProfileSelection.FromProfile(workspace);
			ToolLaunchProfileSelection[] invalidSelections =
			{
				new ToolLaunchProfileSelection(),
				validTool with { CommandKey = "invalid" },
				validTool with { DeploymentId = null },
				validTool with { DeploymentId = "invalid" },
				validTool with { ToolDefinedIndex = -1 },
				validTool with { ToolDefinedIndex = null },
				validTool with { ProjectContextId = workspace.Id.ProjectContextId },
				validWorkspace with { DeploymentId = tool.Id.DeploymentId.ToString() },
				validWorkspace with { ToolDefinedIndex = 0 }
			};
			foreach (ToolLaunchProfileSelection selection in invalidSelections)
			{
				Assert.Null(selection.Resolve(new[] { tool, workspace }));
			}
		}

		[Fact]
		public void UnresolvedPreferenceIsRetainedUntilItsProfileReturns()
		{
			ToolId toolId = new ToolId("sample-tool");
			ToolLaunchProfile profile = CreateWorkspaceProfile();
			ToolLaunchProfileSelection selection = ToolLaunchProfileSelection.FromProfile(profile);
			ToolLaunchSettingsService service = new ToolLaunchSettingsService(_settingsFile);
			service.SetSelectedProfile(toolId, selection);

			ToolLaunchProfileSelection saved = Assert.IsType<ToolLaunchProfileSelection>(service.GetSelectedProfile(toolId));
			Assert.Null(saved.Resolve(new[] { CreateWorkspaceProfile("other-workspace") }));
			service.SetAdditionalArguments(toolId, new[] { "--custom" });

			ToolLaunchProfileSelection reloaded = Assert.IsType<ToolLaunchProfileSelection>(new ToolLaunchSettingsService(_settingsFile).GetSelectedProfile(toolId));
			Assert.Equal(selection, reloaded);
			Assert.Same(profile, reloaded.Resolve(new[] { profile }));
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

		[Theory]
		[InlineData("deployment")]
		[InlineData("working")]
		[InlineData("path")]
		[InlineData("absolute")]
		public void ResolverPrefersPlatformExecutableAndRetainsExtensionlessFallback(string location)
		{
			string executableDirectory = Path.Combine(_tempRoot.FullName, location);
			Directory.CreateDirectory(executableDirectory);
			string executable = Path.Combine(executableDirectory, "ugs");
			File.WriteAllText(executable, String.Empty);
			File.WriteAllText($"{executable}.exe", String.Empty);

			string deploymentDirectory = location == "deployment" ? executableDirectory : _tempRoot.FullName;
			string? workingDirectory = location == "working" ? executableDirectory : null;
			string fileName = location == "absolute" ? executable : "ugs";
			string? ReadPath(EnvironmentVariableTarget target) => location == "path" && target == EnvironmentVariableTarget.Process ? executableDirectory : null;

			// UGS ships both binaries together. Windows must not select the extensionless Linux binary.
			string expected = OperatingSystem.IsWindows() ? $"{executable}.exe" : executable;
			Assert.Equal(expected, ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, fileName, ReadPath, (_, _, _) => null));

			File.Delete($"{executable}.exe");
			Assert.Equal(executable, ToolCommand.ResolveExistingExecutable(deploymentDirectory, workingDirectory, fileName, ReadPath, (_, _, _) => null));
		}

		[Theory]
		[InlineData("ugs.exe")]
		[InlineData("ugs.cmd")]
		public void ResolverPreservesExplicitFileExtension(string fileName)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			string executable = Path.Combine(_tempRoot.FullName, fileName);
			File.WriteAllText(executable, String.Empty);
			File.WriteAllText($"{executable}.exe", String.Empty);

			Assert.Equal(executable, ToolCommand.ResolveExistingExecutable(_tempRoot.FullName, null, fileName, _ => null, (_, _, _) => null));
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
