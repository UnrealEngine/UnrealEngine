// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class TerminalCatalogTests
	{
		sealed class RecordingRunner : IProcessRunner
		{
			public readonly List<DetachedLaunch> Launches = new List<DetachedLaunch>();
			public bool Fail { get; set; }
			public void Start(ILaunchBlock launch)
			{
				if (Fail)
				{
					throw new ProcessStartException("Test host failure.");
				}
				Launches.Add(Assert.IsType<DetachedLaunch>(launch));
			}
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task CatalogRoutesBothEntryPointsThroughRunnerAndRejectsStaleProfiles(bool annotated, bool fixedDirectory)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal adapter.");
			string root = Path.Combine(Path.GetTempPath(), "TerminalCatalogTests", Guid.NewGuid().ToString("N"));
			string helper = Path.Combine(AppContext.BaseDirectory, "cli", "UnrealToolbox.Cli.exe");
			bool createdHelper = false;
			try
			{
				Directory.CreateDirectory(root);
				Directory.CreateDirectory(Path.GetDirectoryName(helper)!);
				if (!File.Exists(helper))
				{
					// A fake runner never executes this fixture. Do not overwrite a real test payload.
					using FileStream file = new FileStream(helper, FileMode.CreateNew);
					createdHelper = true;
				}
				string savedDirectory = Path.Combine(root, "saved");
				string selectedDirectory = Path.Combine(root, "selected");
				Directory.CreateDirectory(savedDirectory);
				Directory.CreateDirectory(selectedDirectory);
				ToolConfig config = new ToolConfig { RunCommand = new ToolCommand { FileName = "native.exe", WorkingDirectory = fixedDirectory ? "." : null, LaunchHelper = annotated ? "terminal" : null, Arguments = new List<string> { "fixed" } } };
				File.WriteAllText(Path.Combine(root, "Toolbox.json"), JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
				File.WriteAllBytes(Path.Combine(root, "native.exe"), Array.Empty<byte>());
				RecordingRunner runner = new RecordingRunner();
				NullToolboxTelemetry telemetry = new NullToolboxTelemetry("terminal-test");
				ToolLaunchSettingsService settings = new ToolLaunchSettingsService(new FileReference(Path.Combine(root, "LaunchSettings.json")));
				ToolCatalog catalog;
				SynchronizationContext? previous = SynchronizationContext.Current;
				try
				{
					// Only construction needs a null context. Restore it before any asynchronous disposal.
					SynchronizationContext.SetSynchronizationContext(null);
					catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance,
						telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), settings, null, null,
						new FileReference(Path.Combine(root, "Tools.json")), new DirectoryReference(Path.Combine(root, "Tools")), processRunner: runner);
				}
				finally
				{
					SynchronizationContext.SetSynchronizationContext(previous);
				}
				await using (catalog)
				{
					catalog.InjectLocalTools(new[] { new DirectoryReference(root) });
					catalog.UpdateMainThread();
					IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
					ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
					settings.SetAdditionalArguments(item.Id, new[] { "", "literal & value" });
					settings.SetTerminalWorkingDirectory(item.Id, profile, item.GetProfiles(), savedDirectory);
					Assert.True(annotated ? item.RunProfile(profile.Id) : item.RunProfileInTerminal(profile.Id, selectedDirectory).Accepted);
					DetachedLaunch host = Assert.Single(runner.Launches);
					TerminalLaunchCommand request = TerminalLaunchCommand.Parse(host.Arguments.Skip(1).ToArray());
					Assert.Equal(new[] { "fixed", "", "literal & value" }, request.Arguments);
					Assert.Equal(fixedDirectory ? root : annotated ? savedDirectory : selectedDirectory, request.WorkingDirectory);
					Assert.Equal(savedDirectory, settings.GetTerminalWorkingDirectory(item.Id, profile, item.GetProfiles()));
					ToolLaunchProfileId stale = profile.Id with { DeploymentId = ToolDeploymentId.Parse("000000000000000000000002") };
					Assert.False(item.RunProfileInTerminal(stale, root).Accepted);
					Assert.False(item.RunProfile(stale, out string? staleError));
					Assert.NotEmpty(staleError!);
					Assert.Single(runner.Launches);
					runner.Fail = true;
					TerminalLaunchResult failure = item.RunProfileInTerminal(profile.Id, root);
					Assert.False(failure.Accepted);
					Assert.Contains("helper could not start", failure.Error);
					if (annotated)
					{
						runner.Fail = false;
						settings.SetTerminalWorkingDirectory(item.Id, profile, item.GetProfiles(), Path.Combine(root, "missing"));
						// A missing remembered folder must not silently launch elsewhere. A fixed manifest folder still wins.
						Assert.Equal(fixedDirectory, item.RunProfile(profile.Id, out string? directoryError));
						if (!fixedDirectory)
						{
							Assert.Contains("existing, fully qualified folder", directoryError);
						}
						Assert.Equal(fixedDirectory ? 2 : 1, runner.Launches.Count);
					}
				}
			}
			finally
			{
				if (createdHelper)
				{
					File.Delete(helper);
				}
				if (Directory.Exists(root))
				{
					Directory.Delete(root, true);
				}
			}
		}
	}
}
