// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealGameSync;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// A tool definition that names an Unreal Toolbox replacement must stop UGS from installing new copies, without
	/// removing or freezing copies users already have, and must send users to the exact Toolbox tool instead.
	/// </summary>
	public class ToolboxMappingTests
	{
		const string ExampleToolId = "BB58DECA-A8A7-498D-9BF7-97E44FA1B8F9";

		static ToolInfo Make(Guid id, bool mapped = false, params Guid[] deps)
		{
			ToolInfo info = new ToolInfo(id, $"Tool-{id:N}", "desc", "rev");
			info.DependsOnToolIds = new HashSet<Guid>(deps);
			info.Toolbox = mapped ? ToolboxMapping.Parse(info.Name, $"toolbox-{id:N}", "Horde", null, out _) : null;
			return info;
		}

		static ToolInfo Named(string name, string toolboxToolId)
		{
			ToolInfo info = new ToolInfo(Guid.NewGuid(), name, "desc", "rev");
			info.Toolbox = ToolboxMapping.Parse(name, toolboxToolId, "Horde", null, out _);
			return info;
		}

		static ToolInfo? ParseDefinition(string toolName, string toolboxToolId, string? source, string? detail)
		{
			List<string> lines = new List<string> { "[Settings]", $"Id={ExampleToolId}", $"Name={toolName}", $"ToolboxToolId={toolboxToolId}" };
			if (source != null)
			{
				lines.Add($"ToolboxSource={source}");
			}
			if (detail != null)
			{
				lines.Add($"ToolboxSourceDetail={detail}");
			}
			return ToolUpdateMonitor.ParseToolInfo(lines.ToArray(), toolName, "rev");
		}

		// Toolbox links and -List output carry these values, so they are normalized the way Toolbox reads them.
		[Fact]
		public void ToolboxKeysInTheSettingsSectionDeclareTheReplacement()
		{
			ToolInfo? tool = ToolUpdateMonitor.ParseToolInfo(new[]
			{
				"[Settings]",
				$"Id={ExampleToolId}",
				"Name=ExampleTool",
				"ToolboxToolId= Example-Tool ",
				"ToolboxSource=github",
				"ToolboxSourceDetail=Studio tools (studio/toolbox-marketplace)",
			}, "ExampleTool", "rev");

			Assert.NotNull(tool?.Toolbox);
			Assert.Equal("example-tool", tool.Toolbox.ToolId);
			Assert.Equal("GitHub", tool.Toolbox.Source);
			Assert.Equal("Studio tools (studio/toolbox-marketplace)", tool.Toolbox.SourceDetail);
			Assert.Null(tool.ToolboxMappingError);
		}

		// Keys outside [Settings] are dropped by the config parser, so a misplaced declaration must not half-apply.
		[Theory]
		[InlineData("[Settings]|Id=" + ExampleToolId)]
		[InlineData("[Settings]|Id=" + ExampleToolId + "|ToolboxToolId=|ToolboxSource=Horde")]
		[InlineData("ToolboxToolId=example-tool|ToolboxSource=Horde|[Settings]|Id=" + ExampleToolId)]
		public void DefinitionsWithoutAToolboxToolIdStayUgsTools(string lines)
		{
			ToolInfo? tool = ToolUpdateMonitor.ParseToolInfo(lines.Split('|'), "ExampleTool", "rev");

			Assert.NotNull(tool);
			Assert.Null(tool.Toolbox);
			Assert.Null(tool.ToolboxMappingError);
		}

		// A declaration Toolbox rejects must not block installs here, or the tool could be installed from neither app.
		// Same cases as UnrealToolbox.Tests UnrealGameSyncInteropTests.InvalidToolboxDeclarationsAreRejectedWithAReason.
		[Theory]
		[InlineData("OldTool", "new-tool", "Perforce", null)]
		[InlineData("OldTool", "new-tool", "0", null)]
		[InlineData("OldTool", "new-tool", "Horde,GitHub", null)]
		[InlineData("OldTool", "new-tool", "Horde,GitHub", "Studio tools")]
		[InlineData("OldTool", "new-tool", "Horde, Horde", null)]
		[InlineData("OldTool", "new-tool", "1", "Studio tools")]
		[InlineData("OldTool", "new-tool", "UnrealGameSync", null)]
		[InlineData("OldTool", "new-tool", null, null)]
		[InlineData("OldTool", "new-tool", "GitHub", null)]
		[InlineData("OldTool", "new-tool", "External", " ")]
		[InlineData("OldTool", "new-tool", "GitHub", "Studio\u0007tools")]
		[InlineData("OldTool", "oldtool", "Horde", null)]
		[InlineData("OldTool", "Not A Valid Id!", "Horde", null)]
		[InlineData("!!!", "new-tool", "Horde", null)]
		public void DeclarationsToolboxRejectsAreIgnoredWithAReason(string toolName, string toolboxToolId, string? source, string? detail)
		{
			ToolInfo? tool = ParseDefinition(toolName, toolboxToolId, source, detail);

			Assert.NotNull(tool);
			Assert.Null(tool.Toolbox);
			Assert.False(String.IsNullOrWhiteSpace(tool.ToolboxMappingError));
			Assert.Empty(ToolUpdateMonitor.FindToolboxBlockedTools(new List<ToolInfo> { tool }, new HashSet<Guid>()));
		}

		// Toolbox disables every tool in an overlapping set, so UGS must not block any of them either.
		[Fact]
		public void OverlappingDeclarationsAreIgnoredForEveryToolInvolved()
		{
			ToolInfo sharedTargetA = Named("ToolA", "shared-target");
			ToolInfo sharedTargetB = Named("ToolB", "shared-target");
			ToolInfo targetsAnotherUgsTool = Named("ToolC", "toold");
			ToolInfo targetedUgsTool = Named("ToolD", "toold-replacement");
			ToolInfo independent = Named("ToolE", "toole-replacement");
			List<ToolInfo> tools = new List<ToolInfo> { sharedTargetA, sharedTargetB, targetsAnotherUgsTool, targetedUgsTool, independent };

			Assert.Equal(new HashSet<Guid> { independent.Id }, ToolUpdateMonitor.FindUsableToolboxMappings(tools));
			Assert.Equal(new[] { independent.Id }, ToolUpdateMonitor.FindToolboxBlockedTools(tools, new HashSet<Guid>()).Keys);
		}

		// tools.json stores installed tools, so an installed tool whose definition gains a mapping must still load.
		[Fact]
		public void InstalledToolWithAMappingSurvivesTheToolsFile()
		{
			ToolInfo? tool = ParseDefinition("ExampleTool", "example-tool", "External", "Studio tools");
			JsonSerializerOptions writeOptions = new JsonSerializerOptions { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull, PropertyNamingPolicy = JsonNamingPolicy.CamelCase };

			ToolInfo? read = JsonSerializer.Deserialize<ToolInfo>(JsonSerializer.SerializeToUtf8Bytes(tool, writeOptions), new JsonSerializerOptions { PropertyNameCaseInsensitive = true });

			Assert.Equal("example-tool", read?.Toolbox?.ToolId);
			Assert.Equal("External", read?.Toolbox?.Source);
			Assert.Equal("Studio tools", read?.Toolbox?.SourceDetail);
		}

		// Upgrading from the legacy per-tool config must keep a tool installed, or a mapped one would be blocked and orphaned.
		[Fact]
		public async Task LegacyInstalledMappedToolKeepsUpdatingAfterUpgrade()
		{
			DirectoryReference dataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), nameof(ToolboxMappingTests), Guid.NewGuid().ToString("N")));
			try
			{
				ToolInfo mapped = new ToolInfo(Guid.NewGuid(), "ExampleTool", "desc", "//depot/Tools/ExampleTool/ExampleTool.zip@200") { Toolbox = new ToolboxMapping("example-tool", "Horde", null) };
				FileReference legacyConfig = FileReference.Combine(dataDir, "Tools", "ExampleTool", "ExampleTool.ini");
				DirectoryReference.CreateDirectory(legacyConfig.Directory);
				FileReference.WriteAllLines(legacyConfig, new[] { "[Settings]", "Change=100" });
				using ToolUpdateMonitor monitor = CreateMonitor(dataDir);

				await monitor.ReadLegacyConfigAsync(new List<ToolInfo> { mapped }, CancellationToken.None);

				ToolInfo installed = Assert.Single(monitor.GetEnabledTools());
				Dictionary<Guid, ToolInfo> blocked = ToolUpdateMonitor.FindToolboxBlockedTools(new List<ToolInfo> { mapped }, new HashSet<Guid> { installed.Id });
				Assert.Empty(blocked);
				Assert.True(ToolUpdateMonitor.NeedsInstallOrUpdate(mapped, installed, blocked));
			}
			finally
			{
				DirectoryReference.Delete(dataDir, true);
			}
		}

		// An update drops the tool's record before swapping folders, so a failure there must not leave a mapped tool looking
		// uninstalled, which would block it instead of retrying.
		[Fact]
		public async Task FailedUpdateOfAnInstalledMappedToolIsRetried()
		{
			DirectoryReference dataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), nameof(ToolboxMappingTests), Guid.NewGuid().ToString("N")));
			try
			{
				using ToolUpdateMonitor monitor = CreateMonitor(dataDir);
				Guid id = Guid.NewGuid();
				ToolboxMapping toolbox = new ToolboxMapping("example-tool", "Horde", null);
				ToolInfo installed = new ToolInfo(id, "ExampleTool", "desc", "//depot/Tools/ExampleTool/ExampleTool.zip@100") { Toolbox = toolbox };
				ToolInfo latest = new ToolInfo(id, "ExampleTool", "desc", "//depot/Tools/ExampleTool/ExampleTool.zip@200") { Toolbox = toolbox };
				await monitor.SetToolRevisionAsync(installed.Name, installed, CancellationToken.None);

				await monitor.SetToolRevisionAsync(installed.Name, null, CancellationToken.None);
				await monitor.RestoreToolRecordAsync(installed);

				Dictionary<Guid, ToolInfo> blocked = ToolUpdateMonitor.FindToolboxBlockedTools(new List<ToolInfo> { latest }, monitor.GetEnabledTools().Select(x => x.Id).ToHashSet());
				Assert.Empty(blocked);
				Assert.True(ToolUpdateMonitor.NeedsInstallOrUpdate(latest, Assert.Single(monitor.GetEnabledTools()), blocked));

				// The retry has no Current folder to move aside, so it records the new revision over the restored one
				await monitor.SetToolRevisionAsync(latest.Name, latest, CancellationToken.None);
				Assert.Equal(latest.Revision, Assert.Single(monitor.GetEnabledTools()).Revision);

				// A failure after the record was already replaced must not roll it back
				await monitor.RestoreToolRecordAsync(installed);
				Assert.Equal(latest.Revision, Assert.Single(monitor.GetEnabledTools()).Revision);
			}
			finally
			{
				DirectoryReference.Delete(dataDir, true);
			}
		}

		static ToolUpdateMonitor CreateMonitor(DirectoryReference dataDir)
		{
			ServiceProvider services = new ServiceCollection().AddSingleton<IAsyncDisposer>(new AsyncDisposer(NullLogger<AsyncDisposer>.Instance)).BuildServiceProvider();
			return new ToolUpdateMonitor(new PerforceSettings("localhost:1666", "user"), dataDir, UserSettings.Create(dataDir, NullLogger.Instance), NullLogger.Instance, services);
		}

		// Toolbox parses these links strictly, so the source detail must survive percent-encoding exactly.
		[Fact]
		public void ToolboxLinkNamesTheToolAndItsExactSource()
		{
			Assert.Equal("unreal-toolbox://tools/example-tool?source=Horde", new ToolboxMapping("example-tool", "Horde", null).GetUrl().AbsoluteUri);
			Assert.Equal("unreal-toolbox://tools/example-tool?source=External&detail=Example%20Marketplace%20%28example-org%2Fexample-marketplace%29",
				new ToolboxMapping("example-tool", "External", "Example Marketplace (example-org/example-marketplace)").GetUrl().AbsoluteUri);
		}

		[Fact]
		public void MappedToolsAndTheirDependentsAreBlockedUntilInstalled()
		{
			Guid mapped = Guid.NewGuid();
			Guid mappedInstalled = Guid.NewGuid();
			Guid parent = Guid.NewGuid();
			Guid grandparent = Guid.NewGuid();
			Guid parentOfInstalled = Guid.NewGuid();
			Guid unmapped = Guid.NewGuid();
			Guid installedParent = Guid.NewGuid();
			Guid cycleA = Guid.NewGuid();
			Guid cycleB = Guid.NewGuid();
			List<ToolInfo> tools = new List<ToolInfo>
			{
				Make(mapped, mapped: true),
				Make(mappedInstalled, mapped: true),
				Make(parent, false, mapped),
				Make(grandparent, false, parent),
				Make(parentOfInstalled, false, mappedInstalled),
				Make(unmapped),
				Make(installedParent, false, mapped),
				Make(cycleA, false, cycleB),
				Make(cycleB, false, cycleA),
			};

			Dictionary<Guid, ToolInfo> blocked = ToolUpdateMonitor.FindToolboxBlockedTools(tools, new HashSet<Guid> { mappedInstalled, installedParent });

			Assert.Equal(new HashSet<Guid> { mapped, parent, grandparent }, new HashSet<Guid>(blocked.Keys));
			Assert.All(blocked.Values, blocker => Assert.Equal(mapped, blocker.Id));
		}

		// A blocked selection is never installed, so nothing it depends on should be installed for it either.
		[Fact]
		public void BlockedSelectionsDoNotPullInTheirDependencies()
		{
			ToolInfo mapped = Make(Guid.NewGuid(), mapped: true);
			ToolInfo onlyForBlocked = Make(Guid.NewGuid());
			ToolInfo sharedDependency = Make(Guid.NewGuid());
			ToolInfo blocked = Make(Guid.NewGuid(), false, mapped.Id, onlyForBlocked.Id);
			ToolInfo installed = Make(Guid.NewGuid(), false, mapped.Id, sharedDependency.Id);
			List<ToolInfo> tools = new List<ToolInfo> { mapped, onlyForBlocked, sharedDependency, blocked, installed };
			Dictionary<Guid, ToolInfo> blockedTools = ToolUpdateMonitor.FindToolboxBlockedTools(tools, new HashSet<Guid> { installed.Id, sharedDependency.Id });

			HashSet<Guid> enabled = ToolUpdateMonitor.FindEnabledToolsExceptToolboxBlocked(new HashSet<Guid> { blocked.Id, installed.Id }, tools, blockedTools);

			Assert.Equal(new HashSet<Guid> { installed.Id, mapped.Id, sharedDependency.Id }, enabled);
			Assert.False(ToolUpdateMonitor.NeedsInstallOrUpdate(mapped, null, blockedTools));
		}

		// Every poll sees the same selection, so a blocked tool is reported once rather than on every poll.
		[Fact]
		public void EachBlockedToolIsReportedOnce()
		{
			ToolInfo mapped = Make(Guid.NewGuid(), mapped: true);
			ToolInfo dependent = Make(Guid.NewGuid(), false, mapped.Id);
			ToolInfo unmapped = Make(Guid.NewGuid());
			List<ToolInfo> tools = new List<ToolInfo> { mapped, dependent, unmapped };
			Dictionary<Guid, ToolInfo> blockedTools = ToolUpdateMonitor.FindToolboxBlockedTools(tools, new HashSet<Guid>());
			HashSet<Guid> wanted = new HashSet<Guid> { mapped.Id, dependent.Id, unmapped.Id };
			ConcurrentDictionary<string, bool> reported = new ConcurrentDictionary<string, bool>();

			List<(ToolInfo Tool, ToolInfo ToolboxTool)> first = ToolUpdateMonitor.TakeUnreportedToolboxBlockedTools(wanted, tools, blockedTools, reported);

			Assert.Equal(new HashSet<Guid> { mapped.Id, dependent.Id }, first.Select(entry => entry.Tool.Id).ToHashSet());
			Assert.All(first, entry => Assert.Equal(mapped.Id, entry.ToolboxTool.Id));
			Assert.Empty(ToolUpdateMonitor.TakeUnreportedToolboxBlockedTools(wanted, tools, blockedTools, reported));

			// A different Toolbox tool behind the block is news, so it is reported again
			ToolInfo otherMapped = Make(Guid.NewGuid(), mapped: true);
			Dictionary<Guid, ToolInfo> blockedByOther = new Dictionary<Guid, ToolInfo> { [dependent.Id] = otherMapped };
			(ToolInfo Tool, ToolInfo ToolboxTool) again = Assert.Single(ToolUpdateMonitor.TakeUnreportedToolboxBlockedTools(wanted, tools, blockedByOther, reported));
			Assert.Equal((dependent.Id, otherMapped.Id), (again.Tool.Id, again.ToolboxTool.Id));
		}

		// Blocking new enabling must never become removal: a mapping arriving must not uninstall or freeze installed copies.
		[Fact]
		public void InstalledCopiesKeepUpdatingButNewInstallsAreBlocked()
		{
			ToolInfo mapped = Make(Guid.NewGuid(), mapped: true);
			ToolInfo unmapped = Make(Guid.NewGuid());
			ToolInfo installedOldRevision = new ToolInfo(mapped.Id, mapped.Name, mapped.Description, "old-rev");

			Dictionary<Guid, ToolInfo> blockedWhenNotInstalled = ToolUpdateMonitor.FindToolboxBlockedTools(new List<ToolInfo> { mapped, unmapped }, new HashSet<Guid>());
			Dictionary<Guid, ToolInfo> blockedWhenInstalled = ToolUpdateMonitor.FindToolboxBlockedTools(new List<ToolInfo> { mapped, unmapped }, new HashSet<Guid> { mapped.Id });

			Assert.False(ToolUpdateMonitor.NeedsInstallOrUpdate(mapped, null, blockedWhenNotInstalled));
			Assert.True(ToolUpdateMonitor.NeedsInstallOrUpdate(unmapped, null, blockedWhenNotInstalled));
			Assert.True(ToolUpdateMonitor.NeedsInstallOrUpdate(mapped, installedOldRevision, blockedWhenInstalled));
			Assert.False(ToolUpdateMonitor.NeedsInstallOrUpdate(mapped, mapped, blockedWhenInstalled));
		}
	}
}
