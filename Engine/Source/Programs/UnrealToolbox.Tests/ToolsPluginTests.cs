// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public partial class ToolsPluginTests
	{
		[AvaloniaTheory]
		[InlineData("WS1_Dev-Main")]
		[InlineData("ws1_dev-main")]
		public void WorkspaceLabelCollisionsAppendProjectNamesOnlyForDisplayedChoices(string secondWorkspaceName)
		{
			ToolLaunchProfile engine = CreateProfile(0, workspace: true, projectPath: "EngineTest/EngineTest.uproject");
			ToolLaunchProfile sampleGame = CreateProfile(0, workspace: true, projectPath: "SampleGame/SampleGame.uproject");
			ToolLaunchProfile unique = CreateProfile(2, workspace: true, projectPath: "OtherProject/OtherProject.uproject");
			ToolLaunchProfile ordinary = CreateProfile(3) with { Name = "Manual profile" };
			ToolLaunchProfile undisplayed = CreateProfile(2, workspace: true, projectPath: "Hidden/Hidden.uproject");
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { engine, sampleGame, unique, ordinary } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot
				{
					Contexts = new[]
					{
						CreateContext(sampleGame, secondWorkspaceName),
						CreateContext(undisplayed, "Other workspace"),
						CreateContext(engine, "WS1_Dev-Main"),
						CreateContext(unique, "Other workspace"),
					},
				},
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.NotNull(toolMenu.Menu);
			Assert.Equal(new[] { "WS1_Dev-Main (EngineTest)", $"{secondWorkspaceName} (SampleGame)", "Other workspace", "Manual profile" }.Select(ToolsPlugin.EscapeMenuLabel),
				toolMenu.Menu.Items.Cast<NativeMenuItem>().Select(action => action.Header));
			Assert.IsAssignableFrom<IRelayCommand>(GetProfileItem(menu).Command).Execute(null);
			Assert.Equal(engine.Id, item.LaunchedProfileId);
			Assert.IsAssignableFrom<IRelayCommand>(GetProfileItem(menu, 1).Command).Execute(null);
			Assert.Equal(sampleGame.Id, item.LaunchedProfileId);
			Assert.Equal("Workspace 1", engine.Name);
			Assert.Equal("Workspace 1", sampleGame.Name);
		}

		[Theory]
		[InlineData("user.name_host_Project+Main", "user.name__host__Project+Main")]
		[InlineData("Main", "Main")]
		[InlineData("__", "____")]
		public void MenuLabelsKeepLiteralUnderscores(string label, string escaped)
		{
			Assert.Equal(escaped, ToolsPlugin.EscapeMenuLabel(label));
		}

		// Avalonia removes access key markers from every native menu title, including on macOS, with this internal method.
		[Theory]
		[InlineData("user.name_host_Project+Main")]
		[InlineData("Main")]
		[InlineData("__")]
		public void MenuLabelsDisplayLiteralUnderscoresAfterAvaloniaStripsAccessKeys(string label)
		{
			MethodInfo? removeAccessKeyMarker = typeof(Avalonia.Controls.Primitives.AccessText).GetMethod("RemoveAccessKeyMarker", BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic, new[] { typeof(string) });
			Assert.True(removeAccessKeyMarker != null, "Avalonia no longer has AccessText.RemoveAccessKeyMarker; check how macOS menu titles show underscores before changing EscapeMenuLabel.");

			Assert.Equal(label, removeAccessKeyMarker.Invoke(null, new object[] { ToolsPlugin.EscapeMenuLabel(label) }));
		}

		[AvaloniaFact]
		public void WorkspaceLabelCollisionWithOrdinaryProfileQualifiesOnlyWorkspaceChoice()
		{
			ToolLaunchProfile workspaceProfile = CreateProfile(0, workspace: true, projectPath: "EngineTest/EngineTest.uproject");
			ToolLaunchProfile ordinary = CreateProfile(1) with { Name = "Shared label" };
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { workspaceProfile, ordinary } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot { Contexts = new[] { CreateContext(workspaceProfile, "Shared label") } },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal("Shared label (EngineTest)", GetProfileItem(menu).Header);
			Assert.Equal(ordinary.Name, GetProfileItem(menu, 1).Header);
		}

		[AvaloniaFact]
		public void WorkspaceProjectQualifierDisappearsWhenCollisionIsRemoved()
		{
			ToolLaunchProfile engine = CreateProfile(0, workspace: true, projectPath: "EngineTest/EngineTest.uproject");
			ToolLaunchProfile sampleGame = CreateProfile(0, workspace: true, projectPath: "SampleGame/SampleGame.uproject");
			ToolLaunchProfile ordinary = CreateProfile(1) with { Name = "Manual profile" };
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { engine, sampleGame, ordinary } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot { Contexts = new[] { CreateContext(engine, "Main"), CreateContext(sampleGame, "Main") } },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			Assert.Equal("Main (SampleGame)", GetProfileItem(menu, 1).Header);

			item.Profiles = new[] { sampleGame, ordinary };
			menu.Items.Clear();
			plugin.PopulateContextMenu(menu);

			Assert.Equal("Main", GetProfileItem(menu).Header);
			Assert.Equal(ordinary.Name, GetProfileItem(menu, 1).Header);
		}

		[AvaloniaFact]
		public void WorkspaceProfileMenuUsesCachedWorkspaceNamesWithoutChangingLaunchIdentity()
		{
			ToolLaunchProfile first = CreateProfile(0, workspace: true) with { Name = "Project A - formatted profile text - //Stream/A" };
			ToolLaunchProfile second = CreateProfile(1, workspace: true) with { Name = "Project B - different profile text - //Stream/B" };
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { first, second } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot
				{
					Contexts = new[] { CreateContext(second, "Workspace-B"), CreateContext(first, "Workspace-A") },
					IsComplete = false,
				},
			};
			int directLaunchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance, (_, _) => directLaunchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal("Workspace-A", GetProfileItem(menu).Header);
			Assert.Equal("Workspace-B", GetProfileItem(menu, 1).Header);
			Assert.IsAssignableFrom<IRelayCommand>(GetProfileItem(menu, 1).Command).Execute(null);
			Assert.Equal(second.Id, item.LaunchedProfileId);
			Assert.Equal("Project A - formatted profile text - //Stream/A", first.Name);
			Assert.Equal("Project B - different profile text - //Stream/B", second.Name);
			Assert.Equal(0, item.OperationValidationCalls);
			Assert.Equal(0, directLaunchCalls);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void WorkspaceProfileMenuFallsBackToFullNameWithoutUsableCachedName(bool matchingContext)
		{
			ToolLaunchProfile workspaceProfile = CreateProfile(0, workspace: true) with { Name = "Full workspace profile name" };
			ToolLaunchProfile ordinaryProfile = CreateProfile(1) with { Name = "Ordinary profile - keep this name" };
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { workspaceProfile, ordinaryProfile } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot
				{
					Contexts = matchingContext
						? new[] { CreateContext(workspaceProfile, " ") }
						: new[] { CreateContext(CreateProfile(2, workspace: true), "Unrelated workspace") },
				},
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(workspaceProfile.Name, GetProfileItem(menu).Header);
			Assert.Equal(ordinaryProfile.Name, GetProfileItem(menu, 1).Header);
		}

		[AvaloniaFact]
		public void WorkspaceProfileMenuReadsRefreshedCachedNameOnRebuild()
		{
			ToolLaunchProfile workspaceProfile = CreateProfile(0, workspace: true);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { workspaceProfile, CreateProfile(1) } };
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot { Contexts = new[] { CreateContext(workspaceProfile, "Original workspace") } },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			Assert.Equal("Original workspace", GetProfileItem(menu).Header);

			catalog.WorkspaceSnapshot = new ProjectContextSnapshot { Contexts = new[] { CreateContext(workspaceProfile, "Renamed workspace") } };
			menu.Items.Clear();
			plugin.PopulateContextMenu(menu);

			Assert.Equal("Renamed workspace", GetProfileItem(menu).Header);
			Assert.Equal("Workspace 1", workspaceProfile.Name);
		}

		[AvaloniaFact]
		public void UnavailableSavedWorkspaceChoiceUsesCachedWorkspaceName()
		{
			ToolLaunchProfile profile = CreateProfile(0, workspace: true);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { profile },
				SavedProfileUnavailable = true,
			};
			FakeCatalog catalog = new FakeCatalog(item)
			{
				WorkspaceSnapshot = new ProjectContextSnapshot { Contexts = new[] { CreateContext(profile, "Available workspace") } },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), catalog, NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Null(toolMenu.Command);
			Assert.Equal("Available workspace", GetProfileItem(menu).Header);
			Assert.Null(item.LaunchedProfileId);
		}

		static ProjectContext CreateContext(ToolLaunchProfile profile, string workspaceName)
		{
			ProjectContextId contextId = Assert.IsType<ProjectContextId>(profile.Id.ProjectContextId);
			SourceWorkspace workspace = new SourceWorkspace
			{
				Id = contextId.WorkspaceId,
				DisplayName = workspaceName,
				RootDirectory = Path.GetTempPath(),
				Properties = new Dictionary<string, string>(),
			};
			return new ProjectContext
			{
				Id = contextId,
				Workspace = workspace,
				ProjectFile = Path.Combine(workspace.RootDirectory, contextId.ProjectPath.Replace('/', Path.DirectorySeparatorChar)),
				Availability = ProjectContextAvailability.Available,
				Properties = new Dictionary<string, string>(),
			};
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void SingleProfileLaunchesFromToolNameWithoutSubmenu(bool workspace, bool savedSelection)
		{
			ToolLaunchProfile profile = CreateProfile(0, workspace);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Name = "Launch Tool",
				Profiles = new[] { profile },
				SelectedProfile = savedSelection ? profile : null,
			};
			int directLaunchCalls = 0;
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => directLaunchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem action = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(item.Name, action.Header);
			Assert.Null(action.Menu);
			Assert.True(action.IsEnabled);
			Assert.IsAssignableFrom<IRelayCommand>(action.Command).Execute(null);
			Assert.Equal(profile.Id, item.LaunchedProfileId);
			Assert.Equal(savedSelection ? profile : null, item.SelectedProfile);
			Assert.Equal(0, directLaunchCalls);
			Assert.Equal(0, host.ShownWindows);
		}

		[AvaloniaFact]
		public void UnavailableSavedProfileStillRequiresExplicitNamedChoice()
		{
			ToolLaunchProfile profile = CreateProfile(0, workspace: true);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { profile },
				SavedProfileUnavailable = true,
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Null(toolMenu.Command);
			NativeMenuItem action = GetProfileItem(menu);
			Assert.Equal(profile.Name, action.Header);
			Assert.Null(item.LaunchedProfileId);
			Assert.IsAssignableFrom<IRelayCommand>(action.Command).Execute(null);
			Assert.Equal(profile.Id, item.LaunchedProfileId);
			Assert.True(item.SavedProfileUnavailable);
		}

		[AvaloniaFact]
		public void PopulateContextMenuProjectsCachedToolAndWorkspaceProfilesWithoutPopupConfiguration()
		{
			FakeProfileCatalogItem tool = new FakeProfileCatalogItem
			{
				Name = "Profile Tool",
				Profiles = new[] { CreateProfile(0), CreateProfile(1) },
			};
			FakeProfileCatalogItem workspaceTool = new FakeProfileCatalogItem
			{
				Name = "Workspace Tool",
				Profiles = new[] { CreateProfile(0, workspace: true) },
			};
			int directLaunchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(tool, workspaceTool), NullLogger<ToolsPlugin>.Instance, (_, _) => directLaunchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(3, menu.Items.Count);
			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(tool.Name, toolMenu.Header);
			Assert.NotNull(toolMenu.Menu);
			Assert.Equal(new[] { "Profile 1", "Profile 2" }, toolMenu.Menu.Items.Cast<NativeMenuItem>().Select(item => item.Header));
			NativeMenuItem workspaceMenu = Assert.IsType<NativeMenuItem>(menu.Items[2]);
			Assert.Equal(workspaceTool.Name, workspaceMenu.Header);
			Assert.Null(workspaceMenu.Menu);
			Assert.NotNull(workspaceMenu.Command);
			Assert.Equal(1, tool.GetProfilesCalls);
			Assert.Equal(1, workspaceTool.GetProfilesCalls);
			Assert.Equal(0, tool.OperationValidationCalls);
			Assert.Equal(0, workspaceTool.OperationValidationCalls);
			Assert.Null(tool.LastRunProfileId);
			Assert.Null(workspaceTool.LastRunProfileId);
			Assert.Equal(0, directLaunchCalls);
		}

		// A mixed tool lists plain and workspace launches in order, and each entry starts exactly its own launch
		[AvaloniaFact]
		public void PopulateContextMenuListsMixedPlainAndWorkspaceProfilesInOrder()
		{
			ToolLaunchProfile plain = CreateProfile(0);
			ToolLaunchProfile workspace = CreateProfile(1, workspace: true);
			ToolLaunchProfile safeMode = CreateProfile(2);
			FakeProfileCatalogItem tool = new FakeProfileCatalogItem
			{
				Name = "Mixed Tool",
				Profiles = new[] { plain, workspace, safeMode },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(tool), NullLogger<ToolsPlugin>.Instance, (_, _) => { });
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.NotNull(toolMenu.Menu);
			NativeMenuItem[] entries = toolMenu.Menu.Items.Cast<NativeMenuItem>().ToArray();
			Assert.Equal(new[] { "Profile 1", "Workspace 2", "Profile 3" }, entries.Select(entry => entry.Header));
			Assert.IsAssignableFrom<IRelayCommand>(entries[1].Command).Execute(null);
			Assert.Equal(workspace.Id, tool.LaunchedProfileId);
			Assert.IsAssignableFrom<IRelayCommand>(entries[2].Command).Execute(null);
			Assert.Equal(safeMode.Id, tool.LaunchedProfileId);
		}

		[AvaloniaFact]
		public void PopulateContextMenuPreservesCustomActionsAlongsideProfiles()
		{
			FakeProfileCatalogItem item = new FakeProfileCatalogItem(new ToolMenuItem
			{
				Label = "Custom Action",
				Command = new ToolCommand { FileName = "custom.exe" },
			})
			{
				Profiles = new[] { CreateProfile(0) },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(3, menu.Items.Count);
			NativeMenuItem customItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal("Custom Action", customItem.Header);
			Assert.NotNull(customItem.Command);
			NativeMenuItem profileMenu = Assert.IsType<NativeMenuItem>(menu.Items[2]);
			Assert.Equal(item.Name, profileMenu.Header);
			Assert.Null(profileMenu.Menu);
			Assert.NotNull(profileMenu.Command);
		}

		[AvaloniaFact]
		public void PopulateContextMenuOmitsUnavailableAndEmptyProfileTools()
		{
			FakeProfileCatalogItem empty = new FakeProfileCatalogItem();
			FakeProfileCatalogItem missingDirectory = new FakeProfileCatalogItem(includeDirectory: false)
			{
				Profiles = new[] { CreateProfile(0) },
			};
			FakeProfileCatalogItem uninstalled = new FakeProfileCatalogItem
			{
				Current = null,
				Profiles = new[] { CreateProfile(0) },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(empty, missingDirectory, uninstalled), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Single(menu.Items);
			Assert.Equal(1, empty.GetProfilesCalls);
			Assert.Equal(0, missingDirectory.GetProfilesCalls);
			Assert.Equal(0, uninstalled.GetProfilesCalls);
		}

		[AvaloniaFact]
		public void PopulateContextMenuDoesNotExposeUnsupportedUnrealGameSyncProfiles()
		{
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UGS"),
				Profiles = new[] { CreateProfile(0) },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Single(menu.Items);
			Assert.Equal(0, item.GetProfilesCalls);
		}

		[AvaloniaTheory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public void ProfileActionsAreDisabledOnlyWhileDeploymentIsActive(bool failed, bool multipleProfiles)
		{
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = multipleProfiles ? new[] { CreateProfile(0), CreateProfile(1) } : new[] { CreateProfile(0) },
				Pending = new PendingToolDeploymentInfo(failed, "Installing", null),
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			NativeMenuItem action = multipleProfiles ? GetProfileItem(menu) : Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(failed, action.IsEnabled);
		}

		[AvaloniaFact]
		public void ProfileActionLaunchesExactProfileWithoutChangingSavedSelectionOrLaunchingRawCommand()
		{
			ToolLaunchProfile first = CreateProfile(0);
			ToolLaunchProfile second = CreateProfile(1, workspace: true);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { first, second },
				SelectedProfile = first,
			};
			int directLaunchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => directLaunchCalls++);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);

			Assert.IsAssignableFrom<IRelayCommand>(GetProfileItem(menu, 1).Command).Execute(null);

			Assert.Equal(second.Id, item.LastRunProfileId);
			Assert.Equal(second.Id, item.LaunchedProfileId);
			Assert.Same(first, item.SelectedProfile);
			Assert.Equal(0, directLaunchCalls);
		}

		[AvaloniaFact]
		public void StaleProfileActionUsesCatalogRevalidationWithoutFallingBack()
		{
			ToolLaunchProfile original = CreateProfile(0);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { original },
			};
			int directLaunchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => directLaunchCalls++);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			NativeMenuItem profileItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Null(profileItem.Menu);
			item.Profiles = new[] { CreateProfile(1) };

			Assert.IsAssignableFrom<IRelayCommand>(profileItem.Command).Execute(null);

			Assert.Equal(original.Id, item.LastRunProfileId);
			Assert.Null(item.LaunchedProfileId);
			Assert.Equal(0, directLaunchCalls);
		}

		[AvaloniaTheory]
		[InlineData("The bundled terminal helper is missing. Repair or update Toolbox.")]
		[InlineData(null)]
		public void RejectedProfileLaunchShowsReasonWithoutRetrying(string? failureReason)
		{
			ToolLaunchProfile profile = CreateProfile(0);
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { profile }, RunProfileError = failureReason };
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			item.Profiles = Array.Empty<ToolLaunchProfile>();

			Assert.IsAssignableFrom<IRelayCommand>(Assert.IsType<NativeMenuItem>(menu.Items[1]).Command).Execute(null);

			Assert.Equal(1, item.RunProfileCalls);
			Assert.Null(item.LaunchedProfileId);
			Assert.Equal(1, host.ShownWindows);
			Assert.Contains(item.Name, host.WindowTitle);
			string? message = Assert.IsType<TextBlock>(host.WindowContent).Text;
			if (failureReason != null)
			{
				Assert.Equal(failureReason, message);
			}
			else
			{
				Assert.Contains("Open Tools", message);
			}
		}

		[AvaloniaFact]
		public void ProfileNoticePresentationFailureDoesNotRetryLaunch()
		{
			FakeProfileCatalogItem item = new FakeProfileCatalogItem { Profiles = new[] { CreateProfile(0) } };
			InvalidOperationException failure = new InvalidOperationException("Window unavailable.");
			NullToolboxPluginHost host = new NullToolboxPluginHost { WindowException = failure };
			CapturingLogger<ToolsPlugin> logger = new CapturingLogger<ToolsPlugin>();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(item), logger);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);
			item.Profiles = Array.Empty<ToolLaunchProfile>();

			Assert.IsAssignableFrom<IRelayCommand>(Assert.IsType<NativeMenuItem>(menu.Items[1]).Command).Execute(null);

			Assert.Equal(1, item.RunProfileCalls);
			Assert.Equal(1, host.ShownWindows);
			Assert.Same(failure, Assert.Single(logger.Exceptions));
			Assert.Null(item.LaunchedProfileId);
		}

		[AvaloniaFact]
		public void ProfileLaunchFailureDoesNotEscapeTrayCommand()
		{
			InvalidOperationException failure = new InvalidOperationException("Profile validation failed.");
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { CreateProfile(0) },
				RunProfileException = failure,
			};
			CapturingLogger<ToolsPlugin> logger = new CapturingLogger<ToolsPlugin>();
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(item), logger);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);

			NativeMenuItem action = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.IsAssignableFrom<IRelayCommand>(action.Command).Execute(null);

			Assert.Same(failure, Assert.Single(logger.Exceptions));
			Assert.Null(item.LaunchedProfileId);
			Assert.Equal(1, host.ShownWindows);
			Assert.Contains(item.Name, host.WindowTitle);
			Assert.NotEmpty(Assert.IsType<TextBlock>(host.WindowContent).Text!);
		}

		[AvaloniaFact]
		public void RebuildingTrayUsesLatestCachedProfilesAndRemovesEmptySubmenus()
		{
			FakeProfileCatalogItem item = new FakeProfileCatalogItem
			{
				Profiles = new[] { CreateProfile(0) },
			};
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();
			plugin.PopulateContextMenu(menu);

			Assert.Null(Assert.IsType<NativeMenuItem>(menu.Items[1]).Menu);

			item.Profiles = new[] { CreateProfile(0, workspace: true), CreateProfile(1, workspace: true) };
			menu.Items.Clear();
			plugin.PopulateContextMenu(menu);

			Assert.Equal("Workspace 1", GetProfileItem(menu).Header);
			Assert.Equal("Workspace 2", GetProfileItem(menu, 1).Header);

			ToolLaunchProfile remaining = CreateProfile(1, workspace: true);
			item.Profiles = new[] { remaining };
			menu.Items.Clear();
			plugin.PopulateContextMenu(menu);

			NativeMenuItem action = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(item.Name, action.Header);
			Assert.Null(action.Menu);
			Assert.IsAssignableFrom<IRelayCommand>(action.Command).Execute(null);
			Assert.Equal(remaining.Id, item.LaunchedProfileId);

			item.Profiles = Array.Empty<ToolLaunchProfile>();
			menu.Items.Clear();
			plugin.PopulateContextMenu(menu);

			Assert.Single(menu.Items);
			Assert.Equal(4, item.GetProfilesCalls);
		}

		static NativeMenuItem GetProfileItem(NativeMenu menu, int index = 0)
		{
			NativeMenuItem toolMenu = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.NotNull(toolMenu.Menu);
			return Assert.IsType<NativeMenuItem>(toolMenu.Menu.Items[index]);
		}

		static ToolLaunchProfile CreateProfile(int index, bool workspace = false, string projectPath = "Game/Game.uproject")
		{
			return new ToolLaunchProfile
			{
				Id = new ToolLaunchProfileId
				{
					DeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					ToolDefinedIndex = workspace ? null : index,
					ProjectContextId = workspace ? new ProjectContextId
					{
						WorkspaceId = new SourceWorkspaceId { ProviderId = "test", WorkspaceKey = $"workspace-{index}" },
						ProjectPath = projectPath,
					} : null,
				},
				Name = workspace ? $"Workspace {index + 1}" : $"Profile {index + 1}",
				Command = new ToolCommand { FileName = "profile.exe" },
			};
		}

		[AvaloniaFact]
		public void PopulateContextMenuProjectsRecursiveToolMenusAndSeparators()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Tool Actions",
				Command = new ToolCommand { FileName = "ignored-because-children-exist.exe" },
				Children = new List<ToolMenuItem>
				{
					new ToolMenuItem
					{
						Label = "Missing Command",
						Command = new ToolCommand { FileName = "definitely-missing-toolbox-popup-command.exe" },
					},
					new ToolMenuItem { Label = "---" },
					new ToolMenuItem
					{
						Label = "More",
						Children = new List<ToolMenuItem>
						{
							new ToolMenuItem { Label = "Nested", Command = new ToolCommand { FileName = "nested-command.exe" } },
						},
					},
				},
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu);
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), new ProcessRunner(), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem root = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal("Tool Actions", root.Header);
			Assert.Null(root.Command);
			Assert.NotNull(root.Menu);
			Assert.Equal(3, root.Menu.Items.Count);
			Assert.IsType<NativeMenuItem>(root.Menu.Items[0]);
			Assert.IsType<NativeMenuItemSeparator>(root.Menu.Items[1]);
			NativeMenuItem nestedItem = Assert.IsType<NativeMenuItem>(root.Menu.Items[2]);
			Assert.NotNull(nestedItem.Menu);
			Assert.Single(nestedItem.Menu.Items);
			Assert.Equal(0, item.OperationValidationCalls);
		}

		[AvaloniaFact]
		public void PopulateContextMenuSkipsCurrentDeploymentWithoutDirectory()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unavailable tool actions",
				Command = new ToolCommand { FileName = "tool.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu, includeDirectory: false);
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);

			Assert.Single(menu.Items);
		}

		[AvaloniaFact]
		public async Task PopupCommandUsesProcessRunnerWithResolvedLaunch()
		{
			DirectoryInfo deployment = Directory.CreateTempSubdirectory("UnrealToolbox-ToolsPlugin-");
			try
			{
				string workingDirectory = Directory.CreateDirectory(Path.Combine(deployment.FullName, "work")).FullName;
				string executable = Path.Combine(workingDirectory, "popup-command.exe");
				File.WriteAllText(executable, String.Empty);
				ToolMenuItem popupMenu = new ToolMenuItem
				{
					Label = "Run command",
					Command = new ToolCommand
					{
						FileName = "popup-command.exe",
						WorkingDirectory = "work",
						Arguments = new List<string> { "--mode", "two words" },
					},
				};
				FakeCatalogItem item = new FakeCatalogItem(popupMenu, new DirectoryReference(deployment.FullName));
				RecordingProcessRunner runner = new RecordingProcessRunner();
				ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), runner, NullLogger<ToolsPlugin>.Instance);
				NativeMenu menu = new NativeMenu();

				plugin.PopulateContextMenu(menu);
				Assert.Equal(2, menu.Items.Count);
				NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
				IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
				command.Execute(null);
				await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

				DetachedLaunch launch = Assert.IsType<DetachedLaunch>(runner.Launch);
				Assert.Equal(executable, launch.Executable);
				Assert.Equal(new[] { "--mode", "two words" }, launch.Arguments);
				Assert.Equal(workingDirectory, launch.WorkingDirectory?.FullName);
				Assert.Equal(1, item.OperationValidationCalls);
			}
			finally
			{
				deployment.Delete(recursive: true);
			}
		}

		[AvaloniaFact]
		public async Task PopupCommandRevalidatesDeploymentBeforeExecution()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unsafe command",
				Command = new ToolCommand { FileName = "popup.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu);
			int launchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => launchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);
			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			Assert.Equal(0, item.OperationValidationCalls);
			item.OperationAllowed = false;
			IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
			command.Execute(null);
			await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

			Assert.Equal(0, launchCalls);
			Assert.Equal(1, item.OperationValidationCalls);
		}

		[AvaloniaFact]
		public async Task PopupCommandRevalidationFailureDoesNotEscapeAsyncCommand()
		{
			ToolMenuItem popupMenu = new ToolMenuItem
			{
				Label = "Unsafe command",
				Command = new ToolCommand { FileName = "popup.exe" },
			};
			FakeCatalogItem item = new FakeCatalogItem(popupMenu)
			{
				OperationValidationException = new InvalidOperationException("validation failed"),
			};
			int launchCalls = 0;
			ToolsPlugin plugin = new ToolsPlugin(new NullToolboxPluginHost(), new FakeCatalog(item), NullLogger<ToolsPlugin>.Instance, (_, _) => launchCalls++);
			NativeMenu menu = new NativeMenu();

			plugin.PopulateContextMenu(menu);
			Assert.Equal(2, menu.Items.Count);
			NativeMenuItem commandItem = Assert.IsType<NativeMenuItem>(menu.Items[1]);
			IAsyncRelayCommand command = Assert.IsAssignableFrom<IAsyncRelayCommand>(commandItem.Command);
			command.Execute(null);
			await Assert.IsAssignableFrom<Task>(command.ExecutionTask);

			Assert.Equal(0, launchCalls);
			Assert.Equal(1, item.OperationValidationCalls);
		}

		// UGS may have just removed its own copy when it sends the user here, so the link resolves after a refresh.
		[AvaloniaFact]
		public async Task ToolLinkOpensTheToolFromTheExpectedSourceAfterRefreshing()
		{
			FakeCatalogItem hordeTool = new FakeCatalogItem(null) { Source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com") };
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog() { ItemsAfterRefresh = new[] { hordeTool } }, NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri("unreal-toolbox://tools/popup-tool?source=Horde"));

			Assert.Same(hordeTool, host.OpenedTool);
			Assert.Equal(0, host.ShownWindows);
		}

		// The refresh can take seconds, and a click that shows nothing for that long looks broken and gets repeated.
		[AvaloniaFact]
		public async Task ToolLinkShowsToolsBeforeWaitingForTheRefresh()
		{
			FakeCatalogItem hordeTool = new FakeCatalogItem(null) { Source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com") };
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolboxPage? pageWhileRefreshing = null;
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog() { ItemsAfterRefresh = new[] { hordeTool }, Refreshing = () => pageWhileRefreshing = host.OpenedPage }, NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri("unreal-toolbox://tools/popup-tool?source=Horde"));

			Assert.Equal(ToolboxPage.Tools, pageWhileRefreshing);
			Assert.Same(hordeTool, host.OpenedTool);
		}

		// A tool with the right ID from the wrong source is a lookalike, so the user is told instead of shown it.
		[AvaloniaTheory]
		[InlineData("unreal-toolbox://tools/popup-tool?source=Horde", "not available from Horde")]
		[InlineData("unreal-toolbox://tools/popup-tool?source=External&detail=Studio%20tools", "not available from Studio tools")]
		[InlineData("unreal-toolbox://tools/popup-tool?source=Horde&install=true", "not valid")]
		public async Task ToolLinkNeverOpensALookalikeOrMalformedLink(string url, string expectedMessage)
		{
			FakeCatalogItem gitHubTool = new FakeCatalogItem(null) { Source = new ToolSourceInfo(ToolSourceKind.GitHub, "Horde") };
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(gitHubTool), NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri(url));

			Assert.Null(host.OpenedTool);
			Assert.Equal(1, host.ShownWindows);
			Assert.Contains(expectedMessage, Assert.IsType<TextBlock>(host.WindowContent).Text, StringComparison.Ordinal);
		}

		// A source that could not be refreshed may still offer the tool, so the user is told to retry rather than that it is missing.
		[AvaloniaTheory]
		[InlineData(ToolCatalogRefreshResult.Failed, "could not refresh")]
		[InlineData(ToolCatalogRefreshResult.AuthenticationRequired, "could not refresh")]
		[InlineData(ToolCatalogRefreshResult.Success, "not available from Horde")]
		public async Task ToolLinkMessageDependsOnWhetherTheRefreshWorked(ToolCatalogRefreshResult refresh, string expectedMessage)
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog() { RefreshResult = refresh }, NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri("unreal-toolbox://tools/popup-tool?source=Horde"));

			Assert.Null(host.OpenedTool);
			Assert.Contains(expectedMessage, Assert.IsType<TextBlock>(host.WindowContent).Text, StringComparison.Ordinal);
		}

		[AvaloniaTheory]
		[InlineData(ToolCatalogRefreshResult.Failed)]
		[InlineData(ToolCatalogRefreshResult.AuthenticationRequired)]
		public async Task ToolLinkOffersRetryWhenAnExternalSourceCannotBeRefreshed(ToolCatalogRefreshResult refresh)
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog() { RefreshResult = refresh }, NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri("unreal-toolbox://tools/popup-tool?source=External&detail=Studio%20tools"));

			Assert.Equal(ToolboxPage.Tools, host.OpenedPage);
			Assert.Null(host.OpenedTool);
			Assert.Equal(1, host.ShownWindows);
			string message = Assert.IsType<TextBlock>(host.WindowContent).Text!;
			Assert.Contains("could not refresh", message, StringComparison.Ordinal);
			Assert.Contains("Try the link again in a moment.", message, StringComparison.Ordinal);
			Assert.DoesNotContain("Configured Marketplaces", message, StringComparison.Ordinal);
		}

		// The source detail comes from the link itself, so a huge one must not fill the message window.
		[AvaloniaFact]
		public async Task ToolLinkMessageShortensALongSourceDetail()
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(), NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri($"unreal-toolbox://tools/popup-tool?source=External&detail={new string('a', 2000)}"));

			string message = Assert.IsType<TextBlock>(host.WindowContent).Text!;
			Assert.Contains("...", message, StringComparison.Ordinal);
			Assert.True(message.Length < 300, message);
		}

		// An unexpected failure still has to answer the click, or it looks as if nothing happened.
		[AvaloniaFact]
		public async Task ToolLinkFailureTellsTheUser()
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog() { RefreshException = new InvalidOperationException("Refresh failed.") }, NullLogger<ToolsPlugin>.Instance);

			await plugin.OpenToolLinkAsync(new Uri("unreal-toolbox://tools/popup-tool?source=Horde"));

			Assert.Contains("could not open this link", Assert.IsType<TextBlock>(host.WindowContent).Text, StringComparison.Ordinal);
		}

		// Claiming a malformed Toolbox link keeps it from falling through to another plugin's handler.
		[AvaloniaFact]
		public void ToolboxSchemeLinksAreClaimedAndOthersAreLeftForOtherPlugins()
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			ToolsPlugin plugin = new ToolsPlugin(host, new FakeCatalog(), NullLogger<ToolsPlugin>.Instance);

			Assert.Equal(new[] { ToolDeepLink.UrlScheme }, plugin.UrlProtocols);
			Assert.False(plugin.HandleUrl(new Uri("unreal-onboard://launch/travel-package/catalog/byId/popup-tool")));
			Assert.False(plugin.HandleUrl(new Uri("horde-artifact://popup-tool")));
			Assert.Equal(0, host.ShownWindows);
			Assert.True(plugin.HandleUrl(new Uri("unreal-toolbox://tools/popup-tool/extra?source=Horde")));
			Assert.Equal(1, host.ShownWindows);
		}

		class FakeCatalogItem : IToolCatalogItem
		{
			public FakeCatalogItem(ToolMenuItem? popupMenu, bool includeDirectory = true)
				: this(popupMenu, includeDirectory ? new DirectoryReference(Path.GetTempPath()) : null)
			{
			}

			public FakeCatalogItem(ToolMenuItem? popupMenu, DirectoryReference? directory)
			{
				Current = new CurrentToolDeploymentInfo(
					new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
					"1.0",
					directory,
					new ToolConfig { PopupMenu = popupMenu });
			}

			public ToolId Id { get; } = new ToolId("popup-tool");
			public string Name { get; init; } = "Popup Tool";
			public string Description { get; } = "Popup test tool";
			public ToolDeploymentInfo? Latest => null;
			public bool IsInstallReady => false;
			public CurrentToolDeploymentInfo? Current { get; set; }
			public PendingToolDeploymentInfo? Pending { get; set; }
			public ToolSourceInfo? Source { get; set; }
			public IReadOnlyList<string> DependencyNames { get; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned => false;
			public int PinOrder => 0;
			public bool OperationAllowed { get; set; } = true;
			public Exception? OperationValidationException { get; set; }
			public int OperationValidationCalls { get; private set; }

#pragma warning disable CS0067
			public event Action? OnItemChanged;
#pragma warning restore CS0067

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
			public bool TryGetOperationDeployment(out CurrentToolDeploymentInfo? deployment)
			{
				OperationValidationCalls++;
				if (OperationValidationException != null)
				{
					throw OperationValidationException;
				}
				deployment = OperationAllowed && Current?.Dir != null ? Current : null;
				return deployment != null;
			}
		}

		sealed class FakeProfileCatalogItem : FakeCatalogItem, IToolProfileCatalogItem
		{
			public FakeProfileCatalogItem(ToolMenuItem? popupMenu = null, bool includeDirectory = true)
				: base(popupMenu, includeDirectory)
			{
			}

			public IReadOnlyList<ToolLaunchProfile> Profiles { get; set; } = Array.Empty<ToolLaunchProfile>();
			public int GetProfilesCalls { get; private set; }
			public bool CanRun => SelectedProfile != null || (!HasSavedProfileSelection && Profiles.Count == 1);
			public bool HasSavedProfileSelection => SelectedProfile != null || SavedProfileUnavailable;
			public bool SavedProfileUnavailable { get; set; }
			public ToolLaunchProfile? SelectedProfile { get; set; }
			public ToolLaunchProfileId? LastRunProfileId { get; private set; }
			public ToolLaunchProfileId? LaunchedProfileId { get; private set; }
			public Exception? RunProfileException { get; set; }
			public string? RunProfileError { get; set; }
			public int RunProfileCalls { get; private set; }

			public bool RunProfile(ToolLaunchProfileId profileId, out string? error)
			{
				error = RunProfileError;
				return RunProfile(profileId);
			}

			public void SelectProfile(ToolLaunchProfileId profileId)
				=> throw new InvalidOperationException("Tray actions must not change the saved profile selection.");

			public IReadOnlyList<ToolLaunchProfile> GetProfiles()
			{
				GetProfilesCalls++;
				return Profiles;
			}

			public bool RunProfile(ToolLaunchProfileId profileId)
			{
				RunProfileCalls++;
				LastRunProfileId = profileId;
				if (RunProfileException != null)
				{
					throw RunProfileException;
				}
				if (Pending is { Failed: false } || !Profiles.Any(profile => profile.Id == profileId))
				{
					return false;
				}
				LaunchedProfileId = profileId;
				return true;
			}
		}

		sealed class FakeCatalog : IToolCatalog, IWorkspaceProfileLoading
		{
			public FakeCatalog(params IToolCatalogItem[] items)
			{
				Items = items;
			}

			public IReadOnlyList<IToolCatalogItem> Items { get; private set; }
			public IReadOnlyList<IToolCatalogItem>? ItemsAfterRefresh { get; init; }
			public Action? Refreshing { get; init; }
			public ToolCatalogRefreshResult RefreshResult { get; init; } = ToolCatalogRefreshResult.Success;
			public Exception? RefreshException { get; init; }
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public bool AutoUpdate { get; set; }
			public bool IsLoadingWorkspaceProfiles => false;
			public bool HasStaleWorkspaceProfiles => false;
			public DateTimeOffset? WorkspaceProfileLoadingStartedAt => null;
			public ProjectContextSnapshot WorkspaceSnapshot { get; set; } = ProjectContextSnapshot.Empty;
			public Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken)
				=> throw new InvalidOperationException("Tray projection must use cached workspace data without starting discovery.");

#pragma warning disable CS0067
			public event Action? OnItemsChanged;
			public event Action? OnWorkspaceProfileLoadingChanged;
#pragma warning restore CS0067

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				Refreshing?.Invoke();
				if (RefreshException != null)
				{
					throw RefreshException;
				}
				Items = ItemsAfterRefresh ?? Items;
				return Task.FromResult(RefreshResult);
			}

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
		}

		sealed class RecordingProcessRunner : IProcessRunner
		{
			public ILaunchBlock? Launch { get; private set; }

			public void Start(ILaunchBlock launch) => Launch = launch;

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public int ShownWindows { get; private set; }
			public Control? WindowContent { get; private set; }
			public string? WindowTitle { get; private set; }
			public Exception? WindowException { get; init; }
			public IToolCatalogItem? OpenedTool { get; private set; }
			public ToolboxPage? OpenedPage { get; private set; }

			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) => OpenedPage = page;
			public void OpenToolsForUgs() { }
			public void OpenTool(IToolCatalogItem item) => OpenedTool = item;
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Control content, string title)
			{
				ShownWindows++;
				if (WindowException != null)
				{
					throw WindowException;
				}
				WindowContent = content;
				WindowTitle = title;
				return new NullToolboxWindow();
			}
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		sealed class NullToolboxWindow : IToolboxWindow
		{
			public void Activate() { }
			public void Close() { }
#pragma warning disable CS0067
			public event Action? Closed;
#pragma warning restore CS0067
		}
	}
}
