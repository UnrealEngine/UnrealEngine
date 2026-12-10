// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		const string MsiexecCommandRefusal = ToolCatalog.MsiexecCommandRefusalMessage;
		const string ProductCode = "{00000000-0000-0000-0000-000000000000}";

		// Records every process a test starts, awaited or detached, in order.
		sealed class LaunchRecordingProcessRunner : IProcessRunner
		{
			public ConcurrentQueue<(string Executable, IReadOnlyList<string> Arguments)> Launches { get; } = new ConcurrentQueue<(string, IReadOnlyList<string>)>();

			public void Start(ILaunchBlock launch)
			{
				if (launch is DetachedLaunch detached)
				{
					Launches.Enqueue((detached.Executable, detached.Arguments));
				}
			}

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				if (launch is CapturedLaunch captured)
				{
					Launches.Enqueue((captured.Executable, captured.Arguments));
				}
				return new CompletedProcessHandle();
			}
		}

		static ToolCommand Msiexec(params string[] arguments)
			=> new ToolCommand { FileName = "msiexec", Arguments = arguments.ToList() };

		[Theory]
		[InlineData("msiexec", true)]
		[InlineData("MSIEXEC.EXE", true)]
		[InlineData(@"C:\Windows\System32\msiexec.exe", true)]
		[InlineData(@"%SystemRoot%\System32\MsiExec.exe", true)]
		[InlineData("$(ToolDir)/bin/msiexec.exe", true)]
		[InlineData("msiexec.exe. ", true)]
		[InlineData(@"""C:\Windows\System32\msiexec.exe""", true)]
		[InlineData(@" ""C:\Program Files\Windows Installer\msiexec"" ", true)]
		[InlineData("'msiexec.exe'", true)]
		[InlineData("msiexecutor.exe", false)]
		[InlineData(@"""tools\setup.exe""", false)]
		[InlineData("", false)]
		[InlineData(null, false)]
		public void WindowsInstallerIsRecognizedByFileNameIncludingQuotedPaths(string? path, bool expected)
			=> Assert.Equal(expected, ToolCommand.IsWindowsInstallerExecutable(path));

		// Outside MCP, msiexec runs only to uninstall a product by its braced product code, with quiet, restart and logging options and a few
		// properties. Everything else is refused, including repair or install by product code, which can read from the product's source list,
		// any quote, and whitespace anywhere but the log file path, because msiexec parses the command line again after .NET quotes it.
		[Theory]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qn", false)]
		[InlineData("/X{00000000-0000-0000-0000-000000000000}", false)]
		[InlineData("-uninstall|{00000000-0000-0000-0000-000000000000}|/norestart", false)]
		[InlineData("/l*v|C:\\Logs\\remove tool.log|/x|{00000000-0000-0000-0000-000000000000}|/quiet|/qb-|REBOOT=ReallySuppress|MSIRESTARTMANAGERCONTROL=Disable", false)]
		[InlineData("/log|remove.log|/passive|/x|{00000000-0000-0000-0000-000000000000}|/forcerestart", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qn+|/qb+!", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qb!", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qb-!", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|ALLUSERS=1|REMOVE=ALL|REBOOTPROMPT=S|MSIDISABLERMRESTART=1|MSIRMSHUTDOWN=2", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|reboot=ReallySuppress", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REMOVE=Feature1,Feature_2,Help.Files", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REMOVE=", false)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REMOVE=/iC:\\p.bin", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REBOOT=Really-Suppress", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REMOVE=$(ToolDir)", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|ALLUSERS=C:\\x", true)]
		[InlineData("/x|\"{00000000-0000-0000-0000-000000000000}\"|/qn+", true)]
		[InlineData("/x {00000000-0000-0000-0000-000000000000} /qn", true)]
		[InlineData("/x| {00000000-0000-0000-0000-000000000000}", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|A=\" /i \"\\\\?\\C:\\t\\p.bin", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REBOOT=Really Suppress", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REBOOT=\"R\"", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REBOOT", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|SOURCELIST=C:\\Source", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|FILEADDLOCAL=Tool.exe", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|COMPADDSOURCE=All", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/l*v|C:\\Logs\\a\"b.log", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qn!", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/qb!+", true)]
		[InlineData("/uninstall|00000000-0000-0000-0000-000000000000|/norestart", true)]
		[InlineData("/x|remove.bin", true)]
		[InlineData("/XC:\\Tools\\remove.bin", true)]
		[InlineData("/IC:\\Tools\\setup.bin", true)]
		[InlineData("/i|{00000000-0000-0000-0000-000000000000}", true)]
		[InlineData("/fa|{00000000-0000-0000-0000-000000000000}", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/x|{11111111-1111-1111-1111-111111111111}", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|TRANSFORMS=custom.bin", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|PATCH=fix.bin", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|REINSTALL=ALL", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/l*v|remove.msi", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/l*v", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/a", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|extra", true)]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|NOTE=x.mst", true)]
		[InlineData("/i|package.msi", true)]
		[InlineData("-package|setup.bin", true)]
		[InlineData("/a|admin.bin", true)]
		[InlineData("/p|fix.bin", true)]
		[InlineData("/update|fix1.bin;fix2.bin", true)]
		[InlineData("/jm|advertise.bin", true)]
		[InlineData("/fvomus|{00000000-0000-0000-0000-000000000000}", true)]
		[InlineData("/uninstall", true)]
		[InlineData("/", true)]
		[InlineData("/qn", true)]
		[InlineData("", true)]
		public void MsiexecPackageFormsAreRecognized(string arguments, bool runsPackage)
		{
			string[] argumentList = arguments.Length == 0 ? Array.Empty<string>() : arguments.Split('|');
			Assert.Equal(runsPackage, ToolCommand.RunsWindowsInstallerPackage("msiexec.exe", argumentList));
			Assert.Equal(runsPackage, ToolCommand.RunsWindowsInstallerPackage(@"""C:\Windows\System32\msiexec.exe""", argumentList));
			Assert.False(ToolCommand.RunsWindowsInstallerPackage("setup.exe", argumentList));
		}

		// The rule names the first argument that breaks it, and a refusal outside MCP writes that argument and the executable name to the local log.
		[Theory]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|/i|setup.bin", "/i")]
		[InlineData("/x|{00000000-0000-0000-0000-000000000000}|SOURCELIST=C:\\Source", "SOURCELIST=C:\\Source")]
		[InlineData("/x|remove.bin", "remove.bin")]
		[InlineData("/l*v|a\"b.log|/x|{00000000-0000-0000-0000-000000000000}", "a\"b.log")]
		[InlineData("/qn", null)]
		public void RefusalsReportTheArgumentThatBrokeTheRule(string arguments, string? disallowed)
		{
			string[] argumentList = arguments.Split('|');
			Assert.False(ToolCommand.IsProductCodeUninstall(argumentList, out string? reported));
			Assert.Equal(disallowed, reported);

			LevelCapturingLogger logger = new LevelCapturingLogger();
			Assert.Throws<ToolCatalog.MsiexecCommandException>(() => ToolCatalog.ThrowIfCommandRunsMsiexec("msiexec", @"C:\Windows\System32\msiexec.exe", argumentList, requestedByMcp: false, logger: logger));
			(LogLevel level, string message, _) = Assert.Single(logger.Entries);
			Assert.Equal(LogLevel.Warning, level);
			Assert.Contains("msiexec.exe", message, StringComparison.Ordinal);
			Assert.Contains(disallowed ?? "no /x or /uninstall argument", message, StringComparison.Ordinal);
		}

		// Authors see the rule when they validate a manifest, for every kind of command. It is a warning, so tools already installed with such a command
		// still load and their other commands still launch. Product-code forms are not warned about.
		[Fact]
		public void ManifestValidationWarnsAboutMsiexecPackageCommandsOfEveryKind()
		{
			ToolConfig config = new ToolConfig
			{
				InstallCommand = Msiexec("/i", "package.msi"),
				UpdateCommand = new ToolCommand { FileName = "update.exe" },
				UninstallCommand = new ToolCommand { FileName = @"C:\Windows\System32\msiexec.exe", Arguments = new() { "/x", ProductCode, "/qn" } },
				PostInstallCommand = new ToolCommand { FileName = "configure.exe" },
				RunCommand = new ToolCommand { Children = new() { new ToolCommand { Name = "Run", FileName = "tool.exe" }, new ToolCommand { Name = "Patch", FileName = "msiexec", Arguments = new() { "/p", "fix.msp" } } } },
				PopupMenu = new ToolMenuItem { Children = new() { new ToolMenuItem { Label = "Remove", Command = Msiexec("/x", ProductCode) }, new ToolMenuItem { Label = "Repair", Command = Msiexec("/fa", "package.msi") } } },
				Launchers = new Dictionary<string, ToolLauncher> { ["admin"] = new ToolLauncher { Command = Msiexec("/a", "package.msi") } },
			};

			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, null);

			Assert.Equal(new[] { "installCommand.fileName", "runCommand[1].fileName", "popupMenu.children[1].command.fileName", "launchers.admin.command.fileName" },
				result.Issues.Where(issue => issue.Severity == ToolManifestValidationSeverity.Warning && issue.Message.Contains("msiexec", StringComparison.Ordinal)).Select(issue => issue.Path).ToArray());
			Assert.DoesNotContain(result.Issues, issue => issue.Severity == ToolManifestValidationSeverity.Error && issue.Message.Contains("msiexec", StringComparison.Ordinal));
		}

		// A tool-owned descriptor is validated through the same path, so its owner commands are warned about too.
		[Fact]
		public void OwnerDescriptorValidationWarnsAboutMsiexecPackageCommands()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerCommandDescriptor("owner-msiexec-validation");
			descriptor.InstallCommand = Msiexec("/i", "owner.msi");
			descriptor.UninstallCommand = Msiexec("/x", ProductCode);

			ToolManifestValidationResult result = ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor);

			Assert.Equal(new[] { "installCommand.fileName" },
				result.Issues.Where(issue => issue.Severity == ToolManifestValidationSeverity.Warning && issue.Message.Contains("msiexec", StringComparison.Ordinal)).Select(issue => issue.Path).ToArray());
		}

		// Every origin, including the Toolbox UI: an MSI must use the installer declaration, which Toolbox verifies. The install fails before anything starts.
		[Fact]
		public async Task InstallWithAnMsiexecPackageCommandIsRefusedBeforeAnythingStarts()
		{
			ToolId toolId = new ToolId("msiexec-install-command");
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", source: s_verifiedArchiveSource, latest: MakeMarketplaceDeployment("000000000000000000000330", "1.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"msiexec","arguments":["/i","package.msi"]}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.False(item.Pending?.ShowLogLink);
			Assert.StartsWith(MsiexecCommandRefusal, item.Pending?.Message, StringComparison.Ordinal);
		}

		// Removing a product by its code runs no downloaded package, so updates and removal from the Toolbox UI and automatic updates still run it.
		[Theory]
		[InlineData("update")]
		[InlineData("automatic")]
		[InlineData("remove")]
		public async Task ProductCodeUninstallStillRunsOutsideMcp(string origin)
		{
			ToolId toolId = new ToolId("msiexec-product-code");
			ToolDeploymentId latestId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000331"));
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = origin == "automatic";
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode, "/qn") });
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: MakeMarketplaceDeployment(latestId.ToString(), "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			if (origin == "update")
			{
				item.Install();
			}
			else if (origin == "remove")
			{
				item.Uninstall();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			(string Executable, IReadOnlyList<string> Arguments)[] launches = processRunner.Launches.ToArray();
			Assert.True(ToolCommand.IsWindowsInstallerExecutable(launches[0].Executable));
			Assert.Equal(new[] { "/x", ProductCode, "/qn" }, launches[0].Arguments);
			if (origin == "remove")
			{
				Assert.Single(launches);
				Assert.Null(item.Current);
			}
			else
			{
				Assert.Equal("install.exe", Path.GetFileName(launches[1].Executable));
				Assert.Equal(latestId, item.Current?.Id);
			}
			Assert.Null(item.Pending);
		}

		// Removal given a package path rather than a product code runs that package, so the update stops before the current version's uninstall runs,
		// and the user is offered removal without that command.
		[Fact]
		public async Task UpdateRemovingAVersionWithAnMsiexecPackageUninstallCommandStartsNothing()
		{
			ToolId toolId = new ToolId("msiexec-uninstall-command");
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", "package.msi") });
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000331", "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			// Derived from the recorded command, so the way out is offered before the attempt and after it.
			Assert.True(item.CanRemoveWithoutUninstallCommand);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.Equal(current.Id, item.Current?.Id);
			// The refusal names the argument and the way out, because a new release cannot change the installed version's uninstall command.
			Assert.Equal(ToolCatalog.GetMsiexecUninstallRefusalMessage("package.msi", Array.Empty<string>()), item.Pending?.Message);
			Assert.True(item.CanRemoveWithoutUninstallCommand);
		}

		// Every command is checked where it launches, by its declared name, the path it resolves to and its expanded arguments.
		// Every origin refuses a package form. MCP refuses every msiexec form.
		[Theory]
		[InlineData("msiexec", "/i|$(ToolDir)/package.msi", false, MsiexecCommandRefusal)]
		[InlineData(@"""C:\Windows\System32\msiexec.exe""", "/i|package.msi", false, MsiexecCommandRefusal)]
		[InlineData("msiexec", "/x|" + ProductCode, true, ToolCatalog.McpInstallerRefusedException.RefusalMessage)]
		[InlineData("msiexec", "", true, ToolCatalog.McpInstallerRefusedException.RefusalMessage)]
		[InlineData("msiexec", "/x|" + ProductCode, false, null)]
		[InlineData("setup.exe", "/i|package.msi", true, null)]
		public async Task MsiexecIsCheckedWhereTheCommandLaunches(string fileName, string arguments, bool requestedByMcp, string? refusal)
		{
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			ApplyAndFlush(catalog, MakeTool(new ToolId("msiexec-launch-check"), "Launch check", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			DirectoryReference packageDir = DirectoryReference.Combine(_tempRoot, "MsiexecPackage");
			DirectoryReference.CreateDirectory(packageDir);
			MethodInfo runCommand = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			ToolCommand command = new ToolCommand { FileName = fileName, Arguments = arguments.Length == 0 ? null : arguments.Split('|').ToList() };

			Task<int> run = Assert.IsAssignableFrom<Task<int>>(runCommand.Invoke(catalog, new object?[] { item, command, packageDir.FullName, false, true, requestedByMcp ? CreateMcpOperationContext() : null, CancellationToken.None }));

			if (refusal == null)
			{
				Assert.Equal(0, await run);
				Assert.NotNull(processRunner.AwaitableLaunch);
				return;
			}
			Exception exception = await Assert.ThrowsAnyAsync<Exception>(() => run);
			Assert.StartsWith(refusal, exception.Message, StringComparison.Ordinal);
			Assert.True(ToolCatalog.IsExpectedRefusal(exception));
			Assert.Equal(requestedByMcp ? ToolboxTelemetryErrorKind.McpInstallerRefused : ToolboxTelemetryErrorKind.InvalidManifest, ToolCatalog.ClassifyErrorKind(exception));
			Assert.Equal(exception.Message, ToolCatalog.GetDeploymentFailureMessage("Launch check", exception));
			Assert.Null(processRunner.AwaitableLaunch);
		}

		// Through MCP, Toolbox refuses before anything starts when a release or the installed version would start msiexec in any form.
		[Theory]
		[InlineData("install")]
		[InlineData("uninstall")]
		public async Task McpRefusesProductCodeMsiexecCommandsUpFront(string request)
		{
			ToolId toolId = new ToolId("msiexec-mcp-product-code");
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo? current = request == "uninstall" ? MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode) }) : null;
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000332", "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), $$$"""{"installCommand":{"fileName":"install.exe"},"uninstallCommand":{"fileName":"msiexec","arguments":["/x","{{{ProductCode}}}"]}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(request == "uninstall", item.RunsWindowsInstallerOrElevates);

			if (request == "install")
			{
				item.InstallFromMcp();
			}
			else
			{
				item.UninstallFromMcp();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Empty(processRunner.Launches);
			Assert.Equal(current?.Id, item.Current?.Id);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);
			Assert.True(item.RunsWindowsInstallerOrElevates);
			Assert.False(item.CanRemoveWithoutUninstallCommand);
		}

		// A refused release is remembered in memory, so automatic updates do not download and refuse it again on every refresh. A new release is tried.
		[Fact]
		public async Task AutomaticUpdatesDoNotRetryARefusedRelease()
		{
			ToolId toolId = new ToolId("msiexec-automatic-refusal");
			int extractions = 0;
			MarketplaceToolDeployment Release(string id) => MakeMarketplaceDeployment(id, "2.0", directory =>
			{
				Interlocked.Increment(ref extractions);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"msiexec","arguments":["/i","package.msi"]}}""");
			});
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig());
			MarketplaceToolDeployment refused = Release("000000000000000000000333");
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: refused));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			object firstAttempt = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(firstAttempt);
			catalog.UpdateMainThread();
			Assert.Equal(1, extractions);
			Assert.StartsWith(MsiexecCommandRefusal, item.Pending?.Message, StringComparison.Ordinal);

			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: refused));
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: refused));

			Assert.Same(firstAttempt, GetDeploymentTask(catalog, toolId));
			Assert.Equal(1, extractions);
			// The refused command belongs to the new release, not the installed version, so there is nothing to remove without it.
			Assert.False(item.CanRemoveWithoutUninstallCommand);

			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current, latest: Release("000000000000000000000334")));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));

			Assert.Equal(2, extractions);
			Assert.Null(processRunner.AwaitableLaunch);
			Assert.Equal(current.Id, item.Current?.Id);
		}

		// Launching follows the same rule as lifecycle commands: Run, Run in Terminal and a local tool refuse a package form from any origin,
		// and an MCP launch refuses every msiexec form. The refusal message replaces the generic launch failure.
		[Theory]
		[InlineData("run", "/i|package.msi", MsiexecCommandRefusal)]
		[InlineData("terminal", "/p|fix.msp", MsiexecCommandRefusal)]
		[InlineData("mcp", "/x|" + ProductCode, ToolCatalog.McpInstallerRefusedException.RefusalMessage)]
		public async Task ProfileLaunchesRefuseMsiexec(string path, string arguments, string refusal)
		{
			ToolId toolId = new ToolId("msiexec-launch");
			CapturingTelemetry telemetry = new CapturingTelemetry("msiexec-launch");
			await using ToolCatalog catalog = CreateCatalog(telemetry);
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig { RunCommand = Msiexec(arguments.Split('|')) });
			ApplyAndFlush(catalog, MakeTool(toolId, "Msiexec Tool", current: current));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());

			string? error;
			bool accepted;
			if (path == "terminal")
			{
				TerminalLaunchResult result = item.RunProfileInTerminal(profile.Id, _tempRoot.FullName);
				(accepted, error) = (result.Accepted, result.Error);
			}
			else
			{
				accepted = path == "mcp" ? item.RunProfileFromMcp(profile.Id, out error) : item.RunProfile(profile.Id, out error);
			}

			Assert.False(accepted);
			Assert.StartsWith(refusal, error, StringComparison.Ordinal);
			ToolboxTelemetryEvent launch = Assert.Single(telemetry.Events, telemetryEvent => telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolLaunchHandoffCompleted);
			Assert.Equal(true, launch.Properties["refused"]);
		}

		// The launch context path covers managed, local and owner applications. Local tools start without the launch broker, so the check runs first.
		// A local tool's launcher is its user's own, so its refusal tells them to run the installer themselves rather than ask a maintainer.
		[Theory]
		[InlineData("local-msiexec", false, "/i|package.msi", ToolCatalog.MsiexecLauncherRefusalMessage)]
		[InlineData("local-msiexec", true, "/x|" + ProductCode, ToolCatalog.McpInstallerRefusedException.RefusalMessage)]
		[InlineData("owner-msiexec", false, "/fa|package.msi", MsiexecCommandRefusal)]
		[InlineData("owner-msiexec", true, "/x|" + ProductCode, ToolCatalog.McpInstallerRefusedException.RefusalMessage)]
		[InlineData("owner-msiexec", false, "/x|" + ProductCode, null)]
		public async Task LaunchContextCommandsRefuseMsiexec(string toolId, bool requestedByMcp, string arguments, string? refusal)
		{
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			CurrentToolDeploymentInfo current = MakeCurrent();
			string ownerExecutable = Path.Combine(current.Dir!.FullName, "msiexec.exe");
			ToolLaunchContext context = toolId.StartsWith("local-", StringComparison.Ordinal)
				? ToolLaunchContext.FromDeployment(new ToolId(toolId), current)
				: new ToolLaunchContext(new ToolId(toolId), new ToolLaunchProfileId(), current.Dir, new ToolConfig(), ownerExecutable);
			ToolCommand command = new ToolCommand { FileName = context.ExternalExecutablePath ?? "msiexec", Arguments = arguments.Split('|').ToList() };
			MethodInfo launch = typeof(ToolCatalog).GetMethod("LaunchContextCommand", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Exception? exception = Record.Exception(() => launch.Invoke(catalog, new object[] { context, command, Array.Empty<string>(), requestedByMcp }));

			if (refusal == null)
			{
				Assert.Null(exception);
				Assert.Equal(ownerExecutable, Assert.Single(processRunner.Launches).Executable);
				return;
			}
			Assert.StartsWith(refusal, Assert.IsType<TargetInvocationException>(exception).InnerException!.Message, StringComparison.Ordinal);
			Assert.Empty(processRunner.Launches);
		}

		// Tray actions for managed tools start their command directly, so both tray launch paths apply the rule.
		[Fact]
		public void TrayActionsRefuseMsiexecPackages()
		{
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			ToolCommand command = Msiexec("/i", "package.msi");
			foreach ((string name, object?[] arguments) in new[] { ("LaunchCommand", new object?[] { processRunner, command, _tempRoot.FullName, null }), ("LaunchCommandDirectly", new object?[] { command, _tempRoot.FullName, null }) })
			{
				MethodInfo launch = typeof(ToolsPlugin).GetMethod(name, BindingFlags.Static | BindingFlags.NonPublic)!;
				TargetInvocationException exception = Assert.Throws<TargetInvocationException>(() => launch.Invoke(null, arguments));
				Assert.StartsWith(MsiexecCommandRefusal, exception.InnerException!.Message, StringComparison.Ordinal);
			}
			Assert.Empty(processRunner.Launches);
		}

		// Stable launchers start through the command-line helper, which applies the same package rule to the final arguments, including raw ones.
		// Raw arguments reach msiexec unquoted, so a space in a raw log path would let msiexec read a property the rule refuses.
		[Theory]
		[InlineData("/i|package.msi", "", true)]
		[InlineData("", "/i|package.msi", true)]
		[InlineData("/x|" + ProductCode, "", false)]
		[InlineData("/x|" + ProductCode, "", false, "")]
		[InlineData("/x|" + ProductCode + "|/qn", "", false, "")]
		[InlineData("/x|" + ProductCode + "|/log", "", true, "remove.log SOURCELIST=C:\\Source")]
		[InlineData("/x|" + ProductCode + "|/log", "", false, "remove.log")]
		public void StableLaunchersRefuseMsiexecPackages(string fixedArguments, string callerArguments, bool refused, string? rawArguments = null)
		{
			Assert.SkipWhen(rawArguments != null && !refused && !OperatingSystem.IsWindows(), "Raw arguments require Windows.");
			DirectoryReference directory = DirectoryReference.Combine(_tempRoot, "MsiexecLauncher");
			DirectoryReference.CreateDirectory(directory);
			ToolLaunchResolution resolution = new ToolLaunchResolution("msiexec-launcher", "admin", "000000000000000000000335", directory.FullName,
				new ToolLauncher { Command = new ToolCommand { FileName = "msiexec", Arguments = fixedArguments.Length == 0 ? null : fixedArguments.Split('|').ToList() } });
			string[] caller = callerArguments.Length == 0 ? Array.Empty<string>() : callerArguments.Split('|');

			Exception? exception = Record.Exception(() => resolution.CreateStartInfo(directory.FullName, caller, rawArguments));

			if (refused)
			{
				Assert.StartsWith("This launcher starts Windows Installer (msiexec) for more than removing a product by its product code", Assert.IsType<InvalidDataException>(exception).Message, StringComparison.Ordinal);
			}
			else
			{
				Assert.Null(exception);
			}
		}

		// The terminal helper starts the executable a command resolves to, so that path is checked as well as the declared name.
		[Fact]
		public void TerminalHelperChecksTheResolvedExecutable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Run in terminal is available only on Windows.");
			DirectoryReference deployment = DirectoryReference.Combine(_tempRoot, "TerminalMsiexec");
			DirectoryReference.CreateDirectory(deployment);
			FileReference.WriteAllText(FileReference.Combine(deployment, "msiexec.exe"), String.Empty);

			Assert.StartsWith(MsiexecCommandRefusal, Assert.ThrowsAny<Exception>(() => ToolCatalog.CreateTerminalLaunch(new ToolCommand { FileName = "msiexec.exe", Arguments = new() { "/i", "package.msi" } },
				deployment.FullName, deployment.FullName, Array.Empty<string>(), AppContext.BaseDirectory)).Message, StringComparison.Ordinal);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, Assert.ThrowsAny<Exception>(() => ToolCatalog.CreateTerminalLaunch(new ToolCommand { FileName = "msiexec.exe", Arguments = new() { "/x", ProductCode } },
				deployment.FullName, deployment.FullName, Array.Empty<string>(), AppContext.BaseDirectory, requestedByMcp: true)).Message);
		}

		// Tool-owned descriptors declare commands too. Toolbox refuses an owner command that runs a package instead of starting it, and says why.
		[Fact]
		public async Task OwnerCommandThatRunsAnMsiexecPackageIsNotStarted()
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			ToolOwnedToolDescriptor descriptor = CreateOwnerCommandDescriptor("owner-msiexec-command");
			descriptor.InstallCommand = Msiexec("/i", "owner.msi");
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => throw new FileNotFoundException(), runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			catalog.UpdateMainThread();

			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Equal(ExternalToolOperationStatus.Failed, item.ToolOwned?.Operation?.Status);
			Assert.StartsWith(MsiexecCommandRefusal, item.ToolOwned?.Operation?.Message, StringComparison.Ordinal);
		}

		static readonly ToolSourceInfo s_persistedHordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");

		// A tool installed before the msiexec rule, whose recorded uninstall command removes it by package path. A new release cannot change that command.
		(ToolId ToolId, DirectoryReference DeploymentDirectory) WritePackageUninstallInstallation(string id)
		{
			ToolId toolId = new ToolId(id);
			string managedRoot = Path.Combine(_tempRoot.FullName, "PackageUninstallRoot");
			DirectoryReference.CreateDirectory(_tempRoot);
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(managedRoot, toolId, out string? error), error);
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000350"));
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			File.WriteAllText(Path.Combine(deploymentDirectory.FullName, "Toolbox.json"), """{"uninstallCommand":{"fileName":"msiexec","arguments":["/x","$(ToolDir)\\Tool.msi","/qn"]}}""");
			WriteState(new PersistedToolState(toolId, deploymentId, ManagedToolsRoot: managedRoot));
			return (toolId, deploymentDirectory);
		}

		ToolCatalog CreateRemovalCatalog(IProcessRunner processRunner, ToolProcessIdProbe? toolProcessIdProbe = null, Action? requestCleanup = null, IToolboxTelemetry? telemetrySink = null)
		{
			IToolboxTelemetry telemetry = telemetrySink ?? new NullToolboxTelemetry("test-session");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, requestCleanup: requestCleanup, isWindows: () => true,
				toolProcessIdProbe: toolProcessIdProbe ?? (_ => null), processRunner: processRunner);
		}

		static MarketplaceTool PackageUninstallTool(ToolId toolId, string? deploymentId = null, string manifest = """{"installCommand":{"fileName":"install.exe"}}""")
			=> MakeTool(toolId, "Package Tool", source: s_persistedHordeSource, latest: deploymentId == null ? null : MakeMarketplaceDeployment(deploymentId, "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), manifest)));

		static void SetWorkerStateProperty(ToolCatalog catalog, ToolId toolId, string property, object? value)
		{
			object item = GetCatalogItemObject(catalog, toolId);
			FieldInfo stateField = item.GetType().GetField("_state", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
			object state = stateField.GetValue(item)!;
			object copy = state.GetType().GetMethod("<Clone>$")!.Invoke(state, null)!;
			state.GetType().GetProperty(property)!.SetValue(copy, value);
			stateField.SetValue(item, copy);
		}

		// While the installed version's own uninstall command is refused, removing or updating fails with a message that names the way out, and the
		// user can remove the tool without that command. The normal removal runs, skipping only the command: nothing starts, the record goes,
		// cleanup deletes the deployment folder, and the uninstall event says the command was skipped.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task RemovalWithoutTheRefusedUninstallCommandStartsNothingAndDeletesTheTool(bool refusedByUpdate)
		{
			(ToolId toolId, DirectoryReference deploymentDirectory) = WritePackageUninstallInstallation("package-uninstall-removal");
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			int cleanups = 0;
			CapturingTelemetry telemetry = new CapturingTelemetry("package-uninstall-removal");
			await using ToolCatalog catalog = CreateRemovalCatalog(processRunner, requestCleanup: () => Interlocked.Increment(ref cleanups), telemetrySink: telemetry);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, PackageUninstallTool(toolId, refusedByUpdate ? "000000000000000000000351" : null));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(deploymentDirectory, current.Dir);
			// Derived from the recorded command with the runner's rule, so it is offered before an attempt too.
			Assert.True(item.CanRemoveWithoutUninstallCommand);

			if (refusedByUpdate)
			{
				item.Install();
			}
			else
			{
				item.Uninstall();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			string refusedArgument = deploymentDirectory.FullName + "\\Tool.msi";
			Assert.Equal(ToolCatalog.GetMsiexecUninstallRefusalMessage(refusedArgument, Array.Empty<string>()), item.Pending?.Message);
			Assert.Contains("Remove without running its uninstall command", item.Pending?.Message, StringComparison.Ordinal);
			Assert.Contains("Windows Settings > Apps", item.Pending?.Message, StringComparison.Ordinal);
			Assert.Same(current, item.Current);
			Assert.True(item.CanRemoveWithoutUninstallCommand);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);
			Assert.True(card.ShowRemoveWithoutUninstallCommand);
			Assert.Contains("without running that command", card.RemoveWithoutUninstallCommandPrompt, StringComparison.Ordinal);
			Assert.Contains(ToolCommand.DescribeWindowsInstallerRefusal(refusedArgument), card.RemoveWithoutUninstallCommandPrompt, StringComparison.Ordinal);
			Assert.Contains("Windows Settings > Apps", card.RemoveWithoutUninstallCommandPrompt, StringComparison.Ordinal);

			await card.RemoveWithoutUninstallCommandAsync(current);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(item.Current);
			Assert.Null(item.Pending);
			Assert.False(item.CanRemoveWithoutUninstallCommand);
			Assert.Empty(processRunner.Launches);
			Assert.True(Volatile.Read(ref cleanups) > 0);
			ToolboxTelemetryEvent[] removals = telemetry.Events.Where(telemetryEvent => telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted).ToArray();
			ToolboxTelemetryEvent skipped = Assert.Single(removals, removal => Equals(removal.Properties["success"], true));
			Assert.Equal(true, ToolboxTelemetryRedactor.RedactEvent(skipped).Properties[ToolboxTelemetrySchema.UninstallCommandSkippedProperty]);
			Assert.DoesNotContain(removals, removal => !Equals(removal.Properties["success"], true) && removal.Properties.ContainsKey(ToolboxTelemetrySchema.UninstallCommandSkippedProperty));
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				JsonElement savedItem = saved.RootElement.GetProperty("items")[0];
				Assert.True(!savedItem.TryGetProperty("current", out JsonElement savedCurrent) || savedCurrent.ValueKind == JsonValueKind.Null);
			}
			Assert.True(catalog.CleanupOnce());
			Assert.False(DirectoryReference.Exists(deploymentDirectory));
		}

		// The action is refused for MCP, while a process runs from the deployment folder, for a changed deployment, while another tool depends on it,
		// and for tools that have their own removal. Nothing is removed and nothing starts.
		[Theory]
		[InlineData("mcp")]
		[InlineData("process")]
		[InlineData("changed")]
		[InlineData("dependent")]
		[InlineData("ugs")]
		[InlineData("owned-msi")]
		[InlineData("manifest-msi")]
		[InlineData("legacy-msi")]
		public async Task RemovalWithoutTheUninstallCommandIsRefusedWhenItIsNotSafe(string guard)
		{
			(ToolId toolId, DirectoryReference deploymentDirectory) = WritePackageUninstallInstallation("package-uninstall-guard");
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			int? runningProcess = null;
			string? probedDirectory = null;
			await using ToolCatalog catalog = CreateRemovalCatalog(processRunner, directory =>
			{
				probedDirectory = directory;
				return runningProcess;
			});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, PackageUninstallTool(toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.True(item.CanRemoveWithoutUninstallCommand);
			object deploymentTask = GetDeploymentTask(catalog, toolId);

			switch (guard)
			{
				case "process":
					runningProcess = 4321;
					break;
				case "dependent":
					ApplyAndFlush(catalog, PackageUninstallTool(toolId), MakeTool(new ToolId("package-uninstall-dependent"), "Dependent", current: MakeCurrent(), deps: new[] { toolId }));
					break;
				case "ugs":
					SetWorkerStateProperty(catalog, toolId, "MarketplaceSource", new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UGS"));
					break;
				case "owned-msi":
					SetWorkerStateProperty(catalog, toolId, "CurrentMsiRequiresToolbox", true);
					break;
				case "manifest-msi":
					SetWorkerStateProperty(catalog, toolId, "IsManifestMsi", true);
					break;
				case "legacy-msi":
					SetWorkerStateProperty(catalog, toolId, "MsiProductId", ManifestProductCode);
					SetWorkerStateProperty(catalog, toolId, "CurrentMsiProductCode", null);
					break;
			}
			Exception exception = await Assert.ThrowsAnyAsync<Exception>(() => guard == "mcp"
				? InvokeCatalogAsync(catalog, "RemoveWithoutUninstallCommandAsync", GetCatalogItemObject(catalog, toolId), current, true)
				: item.RemoveWithoutUninstallCommandAsync(guard == "changed" ? current with { } : current));
			catalog.UpdateMainThread();

			Assert.Equal(guard switch
			{
				"mcp" => nameof(InvalidOperationException),
				"process" => "ToolProcessRunningException",
				"dependent" => "ToolRequiredByException",
				_ => "InstallationChangedException",
			}, exception.GetType().Name);
			using (ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog))
			{
				string message = card.GetRecoveryFailureMessage(exception);
				Assert.Contains(guard switch
				{
					"process" => "Close it, then try again",
					"dependent" => "required by Dependent",
					"mcp" => "Refresh the tool list",
					_ => "The installation changed. Refresh and try again.",
				}, message, StringComparison.Ordinal);
			}
			if (guard == "process")
			{
				Assert.Equal(deploymentDirectory.FullName, probedDirectory);
			}
			if (guard is "dependent" or "ugs" or "owned-msi" or "manifest-msi" or "legacy-msi")
			{
				Assert.False(item.CanRemoveWithoutUninstallCommand);
			}
			Assert.Same(deploymentTask, GetDeploymentTask(catalog, toolId));
			Assert.Same(current, item.Current);
			Assert.True(DirectoryReference.Exists(deploymentDirectory));
			Assert.Empty(processRunner.Launches);
		}

		// The offer follows the installed version's recorded command, so a catalog change keeps it and a restart restores it without saved state.
		// An update that replaces the version without removing it first, which a maintainer can publish, withdraws it with the old command.
		[Fact]
		public async Task TheRemovalOfferFollowsTheInstalledVersionAcrossRestartsAndCatalogChanges()
		{
			(ToolId toolId, _) = WritePackageUninstallInstallation("package-uninstall-withdrawn");
			const string InPlaceUpdate = """{"updateCommand":{"fileName":"update.exe"}}""";
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			await using (ToolCatalog catalog = CreateRemovalCatalog(processRunner))
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, PackageUninstallTool(toolId, "000000000000000000000352", InPlaceUpdate));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Uninstall();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.StartsWith("Toolbox can't remove or update this tool because its uninstall command uses ", item.Pending?.Message, StringComparison.Ordinal);
				Assert.True(item.CanRemoveWithoutUninstallCommand);
			}

			await using ToolCatalog restarted = CreateRemovalCatalog(processRunner);
			restarted.AutoUpdate = false;
			IToolCatalogItem reloaded = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.True(reloaded.CanRemoveWithoutUninstallCommand);
			ApplyAndFlush(restarted, PackageUninstallTool(toolId, "000000000000000000000353", InPlaceUpdate));
			Assert.True(reloaded.CanRemoveWithoutUninstallCommand);

			reloaded.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, toolId));
			restarted.UpdateMainThread();

			Assert.Equal(new ToolDeploymentId(BinaryId.Parse("000000000000000000000353")), reloaded.Current?.Id);
			Assert.False(reloaded.CanRemoveWithoutUninstallCommand);
			Assert.Equal("update.exe", Path.GetFileName(Assert.Single(processRunner.Launches).Executable));

			// A dialog confirmed after the offer was withdrawn reports that the installation changed instead of doing nothing.
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(reloaded, restarted);
			Exception withdrawn = await Assert.ThrowsAnyAsync<Exception>(() => card.RemoveWithoutUninstallCommandAsync(reloaded.Current!));
			Assert.Equal("The installation changed. Refresh and try again.", card.GetRecoveryFailureMessage(withdrawn));
		}

		// A missing MSI hash reaches Sentry once per tool and session. A report that names no tool cannot be matched to earlier ones, so it is always sent.
		[Fact]
		public async Task MissingMsiHashReportsWithoutAToolAreNotDropped()
		{
			using SentryTestScope sentry = new SentryTestScope();
			await using ToolCatalog catalog = CreateCatalog(new NullToolboxTelemetry("test-session"), sentry.Sentry);
			Type exceptionType = typeof(ToolCatalog).GetNestedType("MsiPackageHashUnavailableException", BindingFlags.NonPublic)!;
			MethodInfo capture = typeof(ToolCatalog).GetMethod("CaptureOperationFailure", BindingFlags.Instance | BindingFlags.NonPublic)!;
			void Capture(ToolId? toolId) => capture.Invoke(catalog, new object?[] { Activator.CreateInstance(exceptionType, "No hash.")!, "tool.install", toolId });

			Capture(null);
			Capture(null);
			Capture(new ToolId("missing-hash-tool"));
			Capture(new ToolId("missing-hash-tool"));
			await sentry.FlushAsync();

			Assert.Equal(3, sentry.Transport.Events.Count);
		}

		// Automatic updates retry on every refresh while a tool is open. Sentry gets one report per tool and session, so it still shows which tools block updates.
		// A tool in use and a missing MSI hash are different signals, so one does not hide the other for the same tool.
		[Fact]
		public async Task ToolInUseReportsOncePerToolAndSession()
		{
			using SentryTestScope sentry = new SentryTestScope();
			await using ToolCatalog catalog = CreateCatalog(new NullToolboxTelemetry("test-session"), sentry.Sentry);
			MethodInfo capture = typeof(ToolCatalog).GetMethod("CaptureOperationFailure", BindingFlags.Instance | BindingFlags.NonPublic)!;
			Exception Create(string name, params object[] arguments) => (Exception)Activator.CreateInstance(typeof(ToolCatalog).GetNestedType(name, BindingFlags.NonPublic)!, arguments)!;
			void Capture(Exception exception, string toolId) => capture.Invoke(catalog, new object?[] { exception, "tool.update", new ToolId(toolId) });

			Capture(Create("ToolInUseException"), "open-tool");
			Capture(Create("ToolInUseException"), "open-tool");
			Capture(Create("ToolInUseException"), "other-open-tool");
			Capture(Create("MsiPackageHashUnavailableException", "No hash."), "open-tool");
			await sentry.FlushAsync();

			Assert.Equal(3, sentry.Transport.Events.Count);
		}

		// The offer is derived by name with no file system access, and the confirmed removal repeats that name check before skipping the command.
		// A refusal by declared name holds whatever the executable resolves to, so a resolver that cannot run never vetoes the action: here every
		// resolution throws, yet nothing resolves, nothing starts, and the removal succeeds.
		[Fact]
		public async Task TheOfferAndTheConfirmedRemovalNeverResolveTheExecutable()
		{
			(ToolId toolId, DirectoryReference deploymentDirectory) = WritePackageUninstallInstallation("package-uninstall-no-resolution");
			int resolutions = 0;
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			CapturingTelemetry telemetry = new CapturingTelemetry("package-uninstall-no-resolution");
			IToolboxTelemetry sink = telemetry;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, sink, new ToolboxTelemetryEventBuilder(sink.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, isWindows: () => true, toolProcessIdProbe: _ => null, processRunner: processRunner,
				executablePathResolver: (_, _, _) =>
				{
					Interlocked.Increment(ref resolutions);
					throw new IOException("A PATH entry is unreachable.");
				});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, PackageUninstallTool(toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);

			Assert.True(item.CanRemoveWithoutUninstallCommand);
			Assert.True(card.ShowRemoveWithoutUninstallCommand);
			Assert.Contains("Tool.msi", item.RefusedUninstallArgument, StringComparison.Ordinal);

			await card.RemoveWithoutUninstallCommandAsync(current);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref resolutions));
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
			Assert.Empty(processRunner.Launches);
			Assert.True(catalog.CleanupOnce());
			Assert.False(DirectoryReference.Exists(deploymentDirectory));
			ToolboxTelemetryEvent removal = Assert.Single(telemetry.Events, telemetryEvent => telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
			Assert.Equal(true, removal.Properties["success"]);
			Assert.Equal(true, removal.Properties[ToolboxTelemetrySchema.UninstallCommandSkippedProperty]);
		}

		// A confirmed removal that fails after it was queued, here because a tool process started from the folder, keeps the installation and is not
		// reported as skipping the command.
		[Fact]
		public async Task AFailedRemovalIsNotReportedAsSkippingTheCommand()
		{
			(ToolId toolId, DirectoryReference deploymentDirectory) = WritePackageUninstallInstallation("package-uninstall-failed-skip");
			int probes = 0;
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			CapturingTelemetry telemetry = new CapturingTelemetry("package-uninstall-failed-skip");
			// The action's own probe finds nothing. The removal's probe, made just before anything is removed, finds the tool running.
			await using ToolCatalog catalog = CreateRemovalCatalog(processRunner, _ => Interlocked.Increment(ref probes) == 1 ? null : 4321, telemetrySink: telemetry);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, PackageUninstallTool(toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);

			await item.RemoveWithoutUninstallCommandAsync(current);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.True(Volatile.Read(ref probes) > 1);
			Assert.Same(current, item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.True(DirectoryReference.Exists(deploymentDirectory));
			Assert.Empty(processRunner.Launches);
			ToolboxTelemetryEvent removal = Assert.Single(telemetry.Events, telemetryEvent => telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
			Assert.Equal(false, removal.Properties["success"]);
			Assert.False(removal.Properties.ContainsKey(ToolboxTelemetrySchema.UninstallCommandSkippedProperty));
		}

		// The named argument comes from a manifest and reaches dialogs, the local log and MCP clients, so control characters are replaced and a long
		// argument is cut, in the removal refusal and in the manifest warning alike.
		[Fact]
		public async Task TheNamedArgumentIsCleanedAndBounded()
		{
			string longArgument = "KEEPDATA=" + new string('A', 120);
			Assert.Equal($"uses '{longArgument[..80]}\u2026', which Toolbox doesn't allow with msiexec", ToolCommand.DescribeWindowsInstallerRefusal(longArgument));
			Assert.Equal("uses 'KEEP  DATA =1', which Toolbox doesn't allow with msiexec", ToolCommand.DescribeWindowsInstallerRefusal("KEEP\r\nDATA\t=1"));

			// Format characters (a bidirectional override, a zero-width space) and line or paragraph separators are replaced too, so the argument cannot
			// reorder or split the text.
			Assert.Equal("uses 'KEEP DATA = 1 ', which Toolbox doesn't allow with msiexec", ToolCommand.DescribeWindowsInstallerRefusal("KEEP\u202EDATA\u2028=\u20291\u200B"));

			// The cut never splits a surrogate pair: a character that would straddle the limit is left out whole, and the result still serializes.
			string emojiArgument = "KEEPDATA=" + new string('A', 70) + "\U0001F600" + "BBBB";
			string emojiDescription = ToolCommand.DescribeWindowsInstallerRefusal(emojiArgument);
			Assert.Equal($"uses '{emojiArgument[..79]}\u2026', which Toolbox doesn't allow with msiexec", emojiDescription);
			Assert.DoesNotContain(emojiDescription, character => Char.IsSurrogate(character));
			Assert.Equal(emojiDescription, JsonSerializer.Deserialize<string>(JsonSerializer.Serialize(emojiDescription)));
			string shortEmojiArgument = "KEEPDATA=\U0001F600";
			Assert.Equal($"uses '{shortEmojiArgument}', which Toolbox doesn't allow with msiexec", ToolCommand.DescribeWindowsInstallerRefusal(shortEmojiArgument));

			// The local log line names the cleaned argument as well.
			LevelCapturingLogger logger = new LevelCapturingLogger();
			Assert.Throws<ToolCatalog.MsiexecCommandException>(() => ToolCatalog.ThrowIfCommandRunsMsiexec("msiexec", null, new[] { "/x", ProductCode, "KEEP\r\nDATA\t=1" }, requestedByMcp: false, logger: logger));
			(_, string logMessage, _) = Assert.Single(logger.Entries);
			Assert.Contains("KEEP  DATA =1", logMessage, StringComparison.Ordinal);
			Assert.DoesNotContain(logMessage, character => Char.IsControl(character));

			foreach (string argument in new[] { longArgument, "KEEP\r\nDATA\t=1" })
			{
				string expected = ToolCommand.DescribeWindowsInstallerRefusal(argument);
				ToolManifestValidationResult validation = ToolManifestValidator.Validate(new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode, argument) }, null);
				ToolManifestValidationIssue warning = Assert.Single(validation.Issues, issue => issue.Path == "uninstallCommand.fileName");
				Assert.Contains(expected, warning.Message, StringComparison.Ordinal);
				Assert.DoesNotContain(warning.Message, character => Char.IsControl(character));
			}

			await using ToolCatalog catalog = CreateCatalog(new RecordingProcessRunner());
			catalog.AutoUpdate = false;
			ToolId toolId = new ToolId("msiexec-control-characters");
			ApplyAndFlush(catalog, MakeTool(toolId, "Control Tool", current: MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode, "KEEP\r\nDATA\t=1") })));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Contains("uses 'KEEP  DATA =1', which Toolbox doesn't allow with msiexec", item.Pending?.Message, StringComparison.Ordinal);
			Assert.DoesNotContain(item.Pending!.Message!, character => Char.IsControl(character));
		}

		// Only an offer depends on the name-only check, so anything unexpected while expanding the command withholds it.
		[Fact]
		public void TheNameOnlyCheckWithholdsTheOfferWhenTheCommandCannotBeRead()
		{
			CurrentToolDeploymentInfo refused = MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", "{00000000-0000-0000-0000-000000000000}", "KEEPDATA=1") });
			CurrentToolDeploymentInfo unreadable = MakeCurrent("1.0", new ToolConfig { UninstallCommand = new ToolCommand { FileName = "msiexec", Arguments = new List<string> { "/x", null! } } });

			Assert.True(ToolCatalog.IsUninstallCommandRefusedByName(refused, out string? disallowed));
			Assert.Equal("KEEPDATA=1", disallowed);
			Assert.False(ToolCatalog.IsUninstallCommandRefusedByName(unreadable, out disallowed));
			Assert.Null(disallowed);
			Assert.False(ToolCatalog.IsUninstallCommandRefusedByName(MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode) }), out _));
		}

		// The user sees which argument broke the rule: in the removal refusal, the confirmation and the manifest warning. It can name a user path,
		// so it stays out of telemetry and Sentry.
		[Fact]
		public async Task TheArgumentThatBrokeTheRuleIsNamedForTheUserButNotForTelemetry()
		{
			ToolManifestValidationResult validation = ToolManifestValidator.Validate(new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode, "KEEPDATA=1") }, null);
			Assert.Contains(validation.Issues, issue => issue.Path == "uninstallCommand.fileName" && issue.Message.Contains("uses 'KEEPDATA=1', which Toolbox doesn't allow with msiexec", StringComparison.Ordinal));

			using SentryTestScope sentry = new SentryTestScope();
			CapturingTelemetry telemetry = new CapturingTelemetry("keepdata");
			await using ToolCatalog catalog = CreateCatalog(telemetry, sentry.Sentry);
			catalog.AutoUpdate = false;
			ToolId toolId = new ToolId("msiexec-keepdata");
			ApplyAndFlush(catalog, MakeTool(toolId, "Keep Data Tool", current: MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", ProductCode, "KEEPDATA=1") })));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);
			Assert.Contains("uses 'KEEPDATA=1', which Toolbox doesn't allow with msiexec", card.RemoveWithoutUninstallCommandPrompt, StringComparison.Ordinal);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Contains("its uninstall command uses 'KEEPDATA=1', which Toolbox doesn't allow with msiexec", item.Pending?.Message, StringComparison.Ordinal);
			Assert.DoesNotContain(telemetry.Events.SelectMany(telemetryEvent => telemetryEvent.Properties.Values), value => value?.ToString()?.Contains("KEEPDATA", StringComparison.Ordinal) == true);
			await sentry.FlushAsync();
			Assert.Empty(sentry.Transport.Events);
			Assert.DoesNotContain(sentry.Transport.Transactions, transaction => transaction.ToString().Contains("KEEPDATA", StringComparison.Ordinal));
		}

		// The offer appears only where Remove itself would. A tool others require cannot be removed, so its refusal names them instead of the offer.
		// While actions are disabled, the dialog's action does nothing, as the other actions do.
		[Fact]
		public async Task TheOfferFollowsRemoveAndDependentsAreNamedInTheRefusal()
		{
			ToolId toolId = new ToolId("msiexec-offer-edges");
			await using ToolCatalog catalog = CreateCatalog(new RecordingProcessRunner());
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", "package.msi") });
			MarketplaceTool tool = MakeTool(toolId, "Edge Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000354", "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"}}""")));
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.CanRemoveWithoutUninstallCommand);

			// Remove is not shown while a lifecycle error stands, so neither is the offer.
			MethodInfo setLifecycleError = typeof(ToolCatalog).GetMethod("SetLifecycleError", BindingFlags.Instance | BindingFlags.NonPublic)!;
			setLifecycleError.Invoke(catalog, new[] { GetCatalogItemObject(catalog, toolId), "The managed tools folder is unavailable." });
			catalog.UpdateMainThread();
			using (ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog))
			{
				Assert.False(card.ShowRemove);
				Assert.False(card.ShowRemoveWithoutUninstallCommand);
				Assert.False(item.CanRemoveWithoutUninstallCommand);
			}
			MethodInfo clearLifecycleError = typeof(ToolCatalog).GetMethod("ClearLifecycleError", BindingFlags.Instance | BindingFlags.NonPublic)!;
			clearLifecycleError.Invoke(catalog, new[] { GetCatalogItemObject(catalog, toolId), "The managed tools folder is unavailable." });

			ApplyAndFlush(catalog, tool, MakeTool(new ToolId("msiexec-offer-dependent"), "Dependent", current: MakeCurrent(), deps: new[] { toolId }));
			Assert.False(item.CanRemoveWithoutUninstallCommand);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			// The wording fits an update as well as a removal: it names the dependents and when the way out applies.
			Assert.Contains("It is required by Dependent. Remove those tools before using Remove without running its uninstall command.", item.Pending?.Message, StringComparison.Ordinal);
			Assert.DoesNotContain("To remove the tool, choose Remove without", item.Pending?.Message, StringComparison.Ordinal);

			ToolId disabledId = new ToolId("msiexec-offer-disabled");
			ApplyAndFlush(catalog, MakeTool(disabledId, "Disabled Tool", current: MakeCurrent("1.0", new ToolConfig { UninstallCommand = Msiexec("/x", "package.msi") }),
				source: new ToolSourceInfo(ToolSourceKind.External, "External")));
			IToolCatalogItem disabled = Assert.Single(((IToolCatalog)catalog).Items, candidate => candidate.Id == disabledId);
			using ToolsWindowItemViewModel disabledCard = new ToolsWindowItemViewModel(disabled, catalog);
			Assert.False(disabledCard.AreActionsEnabled);
			await disabledCard.RemoveWithoutUninstallCommandAsync(disabled.Current!);
			Assert.Null(GetDeploymentTaskOrNull(catalog, disabledId));
			Assert.NotNull(disabled.Current);
		}

		// The install-time check expands $(ToolDir) to the deployment folder the command will run from, as the runner does.
		[Fact]
		public async Task TheInstallTimeCheckSeesExpandedArguments()
		{
			ToolId toolId = new ToolId("msiexec-expanded-precheck");
			const string DeploymentId = "000000000000000000000355";
			LevelCapturingLogger logger = new LevelCapturingLogger();
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams((_, _, _) => throw new InvalidOperationException("Nothing may run."),
				(FileReference _, out string code) => throw new InvalidOperationException(), _ => false, () => true, () => TestSystemMsiExecPath,
				processRunner: processRunner, logger: logger);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Expanded Tool", source: s_verifiedArchiveSource, latest: MakeMarketplaceDeployment(DeploymentId, "1.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"msiexec","arguments":["/x","$(ToolDir)"]}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.StartsWith(MsiexecCommandRefusal, item.Pending?.Message, StringComparison.Ordinal);
			(_, string message, _) = Assert.Single(logger.Entries, entry => entry.Level == LogLevel.Warning && entry.Message.StartsWith("Refused to start", StringComparison.Ordinal));
			Assert.Contains(Path.Combine(toolId.ToString(), DeploymentId), message, StringComparison.Ordinal);
			Assert.DoesNotContain("$(ToolDir)", message, StringComparison.Ordinal);
		}

		// An update without an update command removes the current version before it runs the install command. A name that App Paths maps to msiexec
		// passes a check by name, so the install-time check also uses the resolved path. Otherwise the current version is gone when the runner refuses.
		[Fact]
		public async Task TheInstallTimeCheckRefusesANameThatResolvesToMsiexecBeforeTheCurrentVersionIsRemoved()
		{
			ToolId toolId = new ToolId("msiexec-resolved-precheck");
			LaunchRecordingProcessRunner processRunner = new LaunchRecordingProcessRunner();
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, toolProcessIdProbe: _ => null, processRunner: processRunner,
				executablePathResolver: (_, _, fileName) => fileName == "setup-alias" ? TestSystemMsiExecPath : fileName);
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent("1.0", new ToolConfig { UninstallCommand = new ToolCommand { FileName = "uninstall.exe" } });
			ApplyAndFlush(catalog, MakeTool(toolId, "Alias Tool", current: current, latest: MakeMarketplaceDeployment("000000000000000000000356", "2.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"setup-alias","arguments":["/i","package.msi"]}}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Empty(processRunner.Launches);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.StartsWith(MsiexecCommandRefusal, item.Pending?.Message, StringComparison.Ordinal);
		}
	}
}
