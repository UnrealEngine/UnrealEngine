// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the tab-delimited output parsers in <see cref="UnrealGameSyncInterop"/>.
	/// These are the wire contracts with the <c>ugs</c> CLI: a regression here silently
	/// breaks dependency discovery and update detection, so the parsers are pinned to a
	/// readable, comprehensive case table.
	///
	/// Both parsers are <c>internal static</c> on <see cref="UnrealGameSyncInterop"/>;
	/// access is granted via [InternalsVisibleTo("UnrealToolbox.Tests")] in
	/// UnrealToolbox/AssemblyInfo.cs.
	/// </summary>
	public class UnrealGameSyncInteropTests
	{
		static readonly Guid s_guid1 = new Guid("11111111-1111-1111-1111-111111111111");
		static readonly Guid s_guid2 = new Guid("22222222-2222-2222-2222-222222222222");
		static readonly Guid s_guid3 = new Guid("33333333-3333-3333-3333-333333333333");

		public class ExecutableResolutionTests
		{
			[Theory]
			[InlineData(true)]
			[InlineData(false)]
			public void InstalledWindowsCliIsDiscoveredWithoutInheritedPathAndAfterInstallation(bool isWindows)
			{
				string localAppData = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(ExecutableResolutionTests), Guid.NewGuid().ToString("N"));
				string installDir = Path.Combine(localAppData, "UnrealGameSync", "Latest");
				Directory.CreateDirectory(installDir);
				try
				{
					// UGS bundles may include an extensionless non-Windows binary. It must not mask ugs.exe.
					File.WriteAllText(Path.Combine(installDir, "ugs"), "non-Windows executable fixture");
					Assert.Equal(isWindows ? "ugs.exe" : "ugs", UnrealGameSyncInterop.ResolveDefaultUgsExe(isWindows, localAppData));

					string installedExe = Path.Combine(installDir, "ugs.exe");
					File.WriteAllText(installedExe, "Windows executable fixture");

					// Resolve on each use so an installation is discovered without restarting Toolbox or changing PATH.
					Assert.Equal(isWindows ? installedExe : "ugs", UnrealGameSyncInterop.ResolveDefaultUgsExe(isWindows, localAppData));
				}
				finally
				{
					Directory.Delete(localAppData, recursive: true);
				}
			}

			[Theory]
			[InlineData("custom-ugs")]
			[InlineData("ugs.exe")]
			public void ExplicitExecutableChoiceIsNeverReplacedByInstalledCli(string executable)
			{
				UnrealGameSyncInterop interop = new UnrealGameSyncInterop(NullLogger<UnrealGameSyncInterop>.Instance) { UgsExe = executable };

				Assert.Equal(executable, interop.UgsExe);
			}

			[Theory]
			[InlineData("list")]
			[InlineData("updates")]
			[InlineData("install")]
			public async Task MissingExplicitExecutableFailsClearlyWithoutUsingAnotherInstallation(string operation)
			{
				string executable = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", Guid.NewGuid().ToString("N"), "missing-ugs.exe");
				UnrealGameSyncInterop interop = new UnrealGameSyncInterop(NullLogger<UnrealGameSyncInterop>.Instance) { UgsExe = executable };

				Task command = operation switch
				{
					"list" => interop.ListToolsAsync(CancellationToken.None),
					"updates" => interop.ListToolsAndUpdatesAsync(CancellationToken.None),
					"install" => interop.InstallToolAsync(s_guid1, CancellationToken.None),
					_ => throw new ArgumentOutOfRangeException(nameof(operation)),
				};
				FileNotFoundException exception = await Assert.ThrowsAsync<FileNotFoundException>(() => command);

				Assert.Equal(executable, exception.FileName);
				Assert.Contains("Install UnrealGameSync or restore", exception.Message);
				Assert.IsType<System.ComponentModel.Win32Exception>(exception.InnerException);
			}
		}

		public class DiscoveryCommandTests
		{
			sealed class FakeInterop : UnrealGameSyncInterop
			{
				public List<string> Commands { get; } = new List<string>();
				public int ExitCode { get; set; }
				public string Output { get; set; } = String.Empty;
				public string ErrorOutput { get; set; } = String.Empty;
				public bool Hang { get; set; }
				public TimeSpan CommandTimeout { get; set; } = Timeout.InfiniteTimeSpan;
				public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				internal override TimeSpan DiscoveryTimeout => CommandTimeout;

				public FakeInterop() : base(NullLogger<UnrealGameSyncInterop>.Instance)
				{
					UgsExe = "custom-ugs";
				}

				internal override async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
				{
					Commands.Add(arguments);
					Started.TrySetResult();
					if (Hang)
					{
						await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
					}
					return (ExitCode, Output, ErrorOutput);
				}
			}

			[Theory]
			[InlineData("False", true)]
			[InlineData("True", false)]
			[InlineData("unknown", false)]
			public async Task RemovalVerificationRequiresExplicitDisabledInventory(string enabled, bool success)
			{
				FakeInterop interop = new FakeInterop { Output = $"{s_guid1}\tTool\t{enabled}\tDescription" };
				if (success)
				{
					await interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None);
				}
				else
				{
					await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
				}
				Assert.Equal("tools -List", Assert.Single(interop.Commands));
			}

			// Descriptions are free text, so an inventory row that happens to end like a command result is not a failure report
			[Fact]
			public async Task InventoryRowTextIsNotReadAsAFailureReport()
			{
				FakeInterop interop = new FakeInterop { Output = $"{s_guid1}\tTool\tFalse\tPrints its last step > Exit code 5" };

				await interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None);
			}

			[Fact]
			public async Task EmptyOrDuplicateRemovalInventoryCannotProveSuccess()
			{
				FakeInterop interop = new FakeInterop();
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
				interop.Output = $"{s_guid1}\tTool\tFalse\tDescription\n{s_guid1}\tTool\tFalse\tDescription";
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
			}

			[Theory]
			[InlineData("11111111-1111-1111-1111-111111111111\tTool\tFalse")]
			[InlineData("22222222-2222-2222-2222-222222222222\tOther tool\tFalse\tDescription")]
			[InlineData("11111111-1111-1111-1111-111111111111\tTool\tFalse\tDescription\n11111111-1111-1111-1111-111111111111")]
			public async Task MissingMalformedOrPartiallyDuplicatedTargetRowsCannotConfirmRemoval(string output)
			{
				FakeInterop interop = new FakeInterop { Output = output };
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
			}

			[Fact]
			public async Task NonzeroVerificationExitCannotBeOverriddenByADisabledRow()
			{
				FakeInterop interop = new FakeInterop { ExitCode = 1, Output = $"{s_guid1}\tTool\tFalse\tDescription" };
				UnrealGameSyncCommandException exception = await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
				Assert.Contains("exit code 1", exception.Message);
			}

			[Fact]
			public void RemovalDiagnosticBoundsAndRedactionArePreserved()
			{
				string longFailure = "Exception while removing tool abc: " + new string('x', 2000);
				string bounded = Assert.IsType<string>(UnrealGameSyncInterop.GetReportedCommandFailure(longFailure));
				Assert.EndsWith(" [truncated]", bounded);
				Assert.True(bounded.Length < longFailure.Length);
				string redacted = Assert.IsType<string>(UnrealGameSyncInterop.GetReportedCommandFailure("Exception while removing tool abc: password=secret-value"));
				Assert.DoesNotContain("secret-value", redacted);
				Assert.Contains("omitted", redacted);
			}

			[Fact]
			public async Task RemovalVerificationBackendFailureTimeoutAndCancellationStayFailures()
			{
				// A valid disabled row, so only the reported failure can fail the verification
				FakeInterop interop = new FakeInterop { Output = $"Error while polling Perforce for available tools: unavailable\n{s_guid1}\tTool\tFalse\tDescription" };
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
				interop.Output = $"{s_guid1}\tTool\tFalse\tDescription";
				interop.ErrorOutput = "Unable to read previous tools list: invalid cache";
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None));
				interop.ErrorOutput = String.Empty;
				interop.Hang = true;
				interop.CommandTimeout = TimeSpan.FromMilliseconds(25);
				// Fail rather than hang the run if the command timeout ever stops working
				await Assert.ThrowsAsync<UnrealGameSyncCommandException>(() => interop.VerifyToolUninstalledAsync(s_guid1, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30)));
				using CancellationTokenSource cancelled = new CancellationTokenSource();
				cancelled.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => interop.VerifyToolUninstalledAsync(s_guid1, cancelled.Token));
			}

			// ugs tools -Uninstall also updates every other tool, so another tool's failure must not fail this removal
			[Theory]
			[InlineData("Exception while removing tool 11111111-1111-1111-1111-111111111111: Unable to create process", true)]
			[InlineData("Exception while removing tool 22222222-2222-2222-2222-222222222222: Unable to create process", false)]
			[InlineData("Exception while updating tool: The process cannot access the file", false)]
			[InlineData("ExampleTool> Exit code 1)", true)]
			[InlineData("OtherTool> Exit code 1)", false)]
			[InlineData("Unable to delete directory C:\\Tools\\ExampleTool\\Current", true)]
			[InlineData("Unable to delete directory C:\\Tools\\OtherTool\\Prev-0000000000000001", false)]
			[InlineData("Unable to print //depot/Tools/OtherTool/OtherTool.zip@1", false)]
			[InlineData("Error while polling Perforce for available tools: unavailable", true)]
			[InlineData("Could not uninstall tool '11111111-1111-1111-1111-111111111111'", true)]
			public void UninstallFailuresCountOnlyForThisToolOrUgsItself(string output, bool failed)
			{
				Assert.Equal(failed, UnrealGameSyncInterop.GetReportedUninstallFailure(output, new Guid("11111111-1111-1111-1111-111111111111"), "ExampleTool") != null);
			}

			// A tool named like a folder in the UGS tools path must not claim every other tool's folder warnings
			[Theory]
			[InlineData("UnrealGameSync")]
			[InlineData("Tools")]
			public void ToolNamedLikeTheToolsPathDoesNotClaimOtherToolsFolders(string toolName)
			{
				string otherToolWarning = "Unable to delete directory C:\\Users\\me\\AppData\\Local\\UnrealGameSync\\Tools\\OtherTool\\Prev-0000000000000001";
				Assert.Null(UnrealGameSyncInterop.GetReportedUninstallFailure(otherToolWarning, new Guid("11111111-1111-1111-1111-111111111111"), toolName));
			}

			[Theory]
			[InlineData("Exception while removing tool abc: Unable to create process", true)]
			[InlineData("Unable to delete directory C:\\Tools\\Current", true)]
			[InlineData("Tool> Exit code 7)", true)]
			[InlineData("Tool> Exit code 0)", false)]
			[InlineData("Tool> Exception while removing tool is part of this description", false)]
			public void ReportedCommandErrorsAreNotMistakenForSuccessfulOrNestedOutput(string output, bool failed)
			{
				Assert.Equal(failed, UnrealGameSyncInterop.GetReportedCommandFailure(output) != null);
			}

			static Task DiscoverAsync(UnrealGameSyncInterop interop, bool checkUpdates, CancellationToken cancellationToken)
				=> checkUpdates ? interop.ListToolsAndUpdatesAsync(cancellationToken) : interop.ListToolsAsync(cancellationToken);

			[Theory]
			[InlineData(false)]
			[InlineData(true)]
			public async Task CombinedDiscoveryFetchesOnceWithoutTreatingInventoryAsUpdates(bool includesDependencies)
			{
				string dependencies = includesDependencies ? "\tDependency" : String.Empty;
				FakeInterop interop = new FakeInterop
				{
					Output = "Available Tools:\nId\tName\tEnabled\tDescription\n"
						+ $"{s_guid1}\tCurrentTool\tTrue\tAlready current{dependencies}\n"
						+ $"{s_guid2}\tOlderTool\tTrue\tNeeds update{dependencies}\n"
						+ $"{s_guid3}\tAvailableTool\tFalse\tNot installed{dependencies}\n"
						+ $"{s_guid2}\tOlderTool\tUpdate available\n"
						+ $"{s_guid3}\tAvailableTool\tNot installed\n",
				};

				(List<ParsedToolInfo> tools, List<ParsedToolUpdateInfo> updates) = await interop.ListToolsAndUpdatesAsync(CancellationToken.None);

				Assert.Equal("tools -List -CheckAvailableUpdates", Assert.Single(interop.Commands));
				Assert.Equal(3, tools.Count);
				Assert.Equal(includesDependencies ? new[] { "Dependency" } : Array.Empty<string>(), tools[0].DependencyNames);
				Assert.Equal(2, updates.Count);
				Assert.DoesNotContain(updates, update => update.ToolGuid == s_guid1);
				Assert.False(updates.Single(update => update.ToolGuid == s_guid2).IsNewInstall);
				Assert.True(updates.Single(update => update.ToolGuid == s_guid3).IsNewInstall);
			}

			[Theory]
			[InlineData(false, "Perforce", false)]
			[InlineData(false, "Horde", false)]
			[InlineData(true, "Perforce", false)]
			[InlineData(true, "Horde", false)]
			[InlineData(false, "Perforce", true)]
			[InlineData(true, "Horde", true)]
			public async Task ZeroExitBackendFailureRetainsReasonWithoutInventory(bool checkUpdates, string backend, bool onStderr)
			{
				string diagnostic = $"Error while polling {backend} for available tools: connection refused by server";
				string inventory = $"Available Tools:\n{s_guid1}\tPrivateInventory\tTrue\tInternal description\n";
				FakeInterop interop = new FakeInterop
				{
					Output = onStderr ? inventory : "Retrieving tools information, please wait.\n  " + diagnostic + "\r\n" + inventory,
					ErrorOutput = onStderr ? diagnostic : String.Empty,
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => DiscoverAsync(interop, checkUpdates, CancellationToken.None));

				Assert.Contains(diagnostic, exception.Message);
				Assert.Contains(checkUpdates ? "custom-ugs tools -List -CheckAvailableUpdates" : "custom-ugs tools -List", exception.Message);
				Assert.Contains("exit code 0", exception.Message);
				Assert.DoesNotContain("PrivateInventory", exception.Message);
				Assert.DoesNotContain("Retrieving", exception.Message);
			}

			[Theory]
			[InlineData(false)]
			[InlineData(true)]
			public async Task NonzeroExitRetainsStderrReasonAndExitCode(bool checkUpdates)
			{
				FakeInterop interop = new FakeInterop
				{
					ExitCode = 7,
					Output = $"Available Tools:\n{s_guid1}\tPrivateInventory\tTrue\tInternal description",
					ErrorOutput = "\r\n  Unable to connect to server\r\nFull configuration should not be included",
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => DiscoverAsync(interop, checkUpdates, CancellationToken.None));

				Assert.Contains("Unable to connect to server", exception.Message);
				Assert.Contains("exit code 7", exception.Message);
				Assert.Contains(checkUpdates ? "custom-ugs tools -List -CheckAvailableUpdates" : "custom-ugs tools -List", exception.Message);
				Assert.DoesNotContain("PrivateInventory", exception.Message);
				Assert.DoesNotContain("Full configuration", exception.Message);
			}

			[Theory]
			[InlineData("generic")]
			[InlineData("exception")]
			[InlineData("fatal")]
			[InlineData("unhandled")]
			[InlineData("perforce")]
			[InlineData("settings")]
			public async Task NonzeroExitFindsStdoutErrorAfterProgressAndInventory(string scenario)
			{
				// Keep sample diagnostics out of test names so CI does not classify passing cases as errors.
				string diagnostic = scenario switch
				{
					"generic" => "ERROR: connection refused",
					"exception" => "Exception: connection refused",
					"fatal" => "Fatal: connection refused",
					"unhandled" => "Unhandled exception: connection refused",
					"perforce" => "Perforce client error: connection refused",
					"settings" => "Could not retrieve user settings.",
					_ => throw new ArgumentOutOfRangeException(nameof(scenario)),
				};
				FakeInterop interop = new FakeInterop
				{
					ExitCode = 3,
					Output = $"Retrieving tools information, please wait.\n{s_guid1}\tPrivateInventory\tTrue\tInternal description\n{diagnostic}",
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => interop.ListToolsAsync(CancellationToken.None));

				Assert.Contains(diagnostic, exception.Message);
				Assert.Contains("exit code 3", exception.Message);
				Assert.DoesNotContain("PrivateInventory", exception.Message);
				Assert.DoesNotContain("Retrieving", exception.Message);
			}

			[Fact]
			public async Task NonzeroExitDoesNotUseInventoryAsFailureDiagnostic()
			{
				FakeInterop interop = new FakeInterop
				{
					ExitCode = 2,
					Output = $"Available Tools:\n{s_guid1}\tPrivateInventory\tTrue\tError: description is not a diagnostic",
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => interop.ListToolsAsync(CancellationToken.None));

				Assert.Contains("exit code 2", exception.Message);
				Assert.Contains("No error diagnostic was reported.", exception.Message);
				Assert.DoesNotContain("PrivateInventory", exception.Message);
			}

			[Theory]
			[InlineData(false)]
			[InlineData(true)]
			public async Task FailureDiagnosticsAreBounded(bool backendFailure)
			{
				string diagnostic = "Error while polling Horde for available tools: " + new string('x', 8192) + "discarded-tail";
				FakeInterop interop = new FakeInterop
				{
					ExitCode = backendFailure ? 0 : 1,
					Output = backendFailure ? diagnostic : String.Empty,
					ErrorOutput = backendFailure ? String.Empty : "Error: " + new string('x', 8192) + "discarded-tail",
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => interop.ListToolsAsync(CancellationToken.None));

				Assert.Contains("[truncated]", exception.Message);
				Assert.True(exception.Message.Length < 1200);
				Assert.DoesNotContain("discarded-tail", exception.Message);
			}

			[Theory]
			[InlineData("Authorization: Bearer secret-value", true)]
			[InlineData("password=secret-value", true)]
			[InlineData("access_token=secret-value", true)]
			[InlineData("refresh-token=secret-value", true)]
			[InlineData("Authorization: Bearer secret-value", false)]
			[InlineData("password=secret-value", false)]
			[InlineData("access_token=secret-value", false)]
			[InlineData("refresh-token=secret-value", false)]
			[InlineData("P4PASSWD=secret-value", true)]
			[InlineData("P4TICKET=secret-value", false)]
			[InlineData("password 'secret-value' was rejected", true)]
			[InlineData("\"password\": \"secret-value\"", false)]
			[InlineData("Bearer secret-value", false)]
			public async Task ObviousCredentialLinesAreExplicitlyOmitted(string sensitiveDetail, bool backendFailure)
			{
				FakeInterop interop = new FakeInterop
				{
					ExitCode = backendFailure ? 0 : 1,
					Output = backendFailure ? "Error while polling Horde for available tools: " + sensitiveDetail : String.Empty,
					ErrorOutput = backendFailure ? String.Empty : sensitiveDetail,
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => interop.ListToolsAsync(CancellationToken.None));

				Assert.Contains("Diagnostic omitted", exception.Message);
				Assert.DoesNotContain("secret-value", exception.Message);
			}

			[Theory]
			[InlineData("Perforce password (P4PASSWD) invalid or unset.", true)]
			[InlineData("Perforce password (P4PASSWD) invalid or unset.", false)]
			[InlineData("Authorization failed: login required.", true)]
			[InlineData("Access token expired.", false)]
			public async Task OrdinaryAuthenticationErrorsRetainTheirReason(string diagnostic, bool backendFailure)
			{
				FakeInterop interop = new FakeInterop
				{
					ExitCode = backendFailure ? 0 : 1,
					Output = backendFailure ? "Error while polling Perforce for available tools: " + diagnostic : String.Empty,
					ErrorOutput = backendFailure ? String.Empty : diagnostic,
				};

				InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => interop.ListToolsAsync(CancellationToken.None));

				Assert.Contains(diagnostic, exception.Message);
				Assert.DoesNotContain("Diagnostic omitted", exception.Message);
			}

			[Fact]
			public async Task SuccessfulDiscoveryParsesOnlyStdoutAndIgnoresOrdinaryStderr()
			{
				FakeInterop interop = new FakeInterop
				{
					Output = $"{s_guid1}\tRealTool\tTrue\tError while polling Horde for available tools: help text",
					ErrorOutput = $"Warning: optional diagnostics\n{s_guid2}\tNotATool\tTrue\tNot inventory",
				};

				Assert.Equal("RealTool", Assert.Single(await interop.ListToolsAsync(CancellationToken.None)).Name);

				interop.Output = $"{s_guid1}\tRealTool\tUpdate available";
				Assert.Equal("RealTool", Assert.Single((await interop.ListToolsAndUpdatesAsync(CancellationToken.None)).Updates).Name);
			}

			[Theory]
			[InlineData(false)]
			[InlineData(true)]
			public async Task CallerCancellationIsNotReportedAsDiscoveryTimeout(bool checkUpdates)
			{
				FakeInterop interop = new FakeInterop { Hang = true };
				using CancellationTokenSource cancellationSource = new CancellationTokenSource();
				Task discovery = DiscoverAsync(interop, checkUpdates, cancellationSource.Token);
				await interop.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));

				cancellationSource.Cancel();

				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => discovery.WaitAsync(TimeSpan.FromSeconds(5)));
			}

			[Theory]
			[InlineData(false)]
			[InlineData(true)]
			public async Task DiscoveryDeadlineIsReportedAsTimeout(bool checkUpdates)
			{
				FakeInterop interop = new FakeInterop { Hang = true, CommandTimeout = TimeSpan.FromMilliseconds(25) };

				TimeoutException exception = await Assert.ThrowsAsync<TimeoutException>(() => DiscoverAsync(interop, checkUpdates, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));

				Assert.Contains(checkUpdates ? "tools -List -CheckAvailableUpdates" : "tools -List", exception.Message);
				Assert.Contains("did not finish within", exception.Message);
				Assert.Single(interop.Commands);
			}

			[Fact]
			public async Task ProcessDrainsStderrBeforeChildCanFinishWritingStdout()
			{
				Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses an isolated Windows PowerShell child instead of UGS.");
				UnrealGameSyncInterop interop = new UnrealGameSyncInterop(NullLogger<UnrealGameSyncInterop>.Instance)
				{
					UgsExe = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"),
				};
				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(15));
				// More stderr than a pipe buffer can hold would deadlock a sequential reader.
				string arguments = "-NoProfile -NonInteractive -Command \"[Console]::Error.Write(('x' * 262144)); [Console]::Out.Write('stdout-only'); exit 7\"";

				(int exitCode, string output, string errorOutput) = await interop.RunCommandAsync(arguments, timeoutSource.Token);

				Assert.Equal(7, exitCode);
				Assert.Equal("stdout-only", output);
				Assert.Equal(new string('x', 262144), errorOutput);
			}
		}

		public class ParseToolsListOutputTests
		{
			[Fact]
			public void EmptyOutputReturnsEmpty()
			{
				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(String.Empty);

				Assert.Empty(result);
			}

			[Fact]
			public void HeaderAndSeparatorRowsAreSkipped()
			{
				// First column on header rows is non-Guid text, so Guid.TryParse fails -> skipped.
				string output = "  Id\tName\tEnabled\tDescription\n"
					+ "  ----\t----\t-------\t-----------\n";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Empty(result);
			}

			[Fact]
			public void FourColumnRowLegacyFormatParsesWithEmptyDependencies()
			{
				// Pre-CL-A CLI output has only 4 columns; parser must remain backward-compatible
				// so a Toolbox running against an older UGS CLI doesn't crash.
				string output = $"  {s_guid1}\tMyTool\tTrue\tA useful tool";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(s_guid1, info.ToolGuid);
				Assert.Equal("MyTool", info.Name);
				Assert.Equal("A useful tool", info.Description);
				Assert.True(info.Enabled);
				Assert.Empty(info.DependencyNames);
			}

			[Fact]
			public void FiveColumnRowNewFormatParsesDependencies()
			{
				string output = $"  {s_guid1}\tMyTool\tFalse\tSome desc\tOtherTool";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(new[] { "OtherTool" }, info.DependencyNames);
				Assert.False(info.Enabled);
			}

			[Fact]
			public void FiveColumnRowMultipleCommaSeparatedDependenciesAllParsed()
			{
				string output = $"  {s_guid1}\tMyTool\tTrue\tdesc\tDepA, DepB";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(2, info.DependencyNames.Count);
				Assert.Contains("DepA", info.DependencyNames);
				Assert.Contains("DepB", info.DependencyNames);
			}

			[Fact]
			public void FiveColumnRowEmptyDepsColumnIsHandled()
			{
				string output = $"  {s_guid1}\tMyTool\tTrue\tdesc\t";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Empty(Assert.Single(result).DependencyNames);
			}

			[Fact]
			public void FiveColumnRowWhitespaceInDepsColumnIsTreatedAsEmpty()
			{
				string output = $"  {s_guid1}\tMyTool\tTrue\tdesc\t   ";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Empty(Assert.Single(result).DependencyNames);
			}

			[Fact]
			public void FiveColumnRowTrailingCommaSkipsEmptyDep()
			{
				// Trailing-comma in the deps column should not produce a blank dep entry.
				string output = $"  {s_guid1}\tMyTool\tTrue\tdesc\tDepA,";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(new[] { "DepA" }, info.DependencyNames);
			}

			[Fact]
			public void DescriptionContainingPipePreservesColumns()
			{
				// '|' inside a Description must not shift the Dependencies column. Tab-delimited
				// wire format makes this safe; '|' is just a literal character inside one field.
				string output = $"  {s_guid1}\tMyTool\tTrue\tFoo | bar\tRealDep";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(s_guid1, info.ToolGuid);
				Assert.Equal("MyTool", info.Name);
				Assert.Equal("Foo | bar", info.Description);
				Assert.Equal(new[] { "RealDep" }, info.DependencyNames);
			}

			[Fact]
			public void TooFewColumnsRowIsSkipped()
			{
				// First line has only 3 columns (no description); should be skipped while the
				// well-formed second line is still parsed. Guards against single-bad-row aborting
				// the whole batch.
				string output = $"  {s_guid1}\tMyTool\tTrue\n"
					+ $"  {s_guid2}\tOtherTool\tFalse\tdesc";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ParsedToolInfo info = Assert.Single(result);
				Assert.Equal(s_guid2, info.ToolGuid);
			}

			[Fact]
			public void MalformedGuidInIdColumnRowSkipped()
			{
				string output = "  not-a-guid\tMyTool\tTrue\tdesc";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Empty(result);
			}

			[Fact]
			public void EmptyNameRowSkipped()
			{
				// Empty name => StringId.Sanitize yields empty => no ToolId => row skipped.
				string output = $"  {s_guid1}\t      \tTrue\tdesc";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Empty(result);
			}

			[Fact]
			public void EnabledColumnIsCaseInsensitive()
			{
				string output = $"  {s_guid1}\tA\ttrue\tdesc\n"
					+ $"  {s_guid2}\tB\tTRUE\tdesc\n"
					+ $"  {s_guid3}\tC\tFalse\tdesc";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Equal(3, result.Count);
				Assert.True(result.Single(t => t.ToolGuid == s_guid1).Enabled);
				Assert.True(result.Single(t => t.ToolGuid == s_guid2).Enabled);
				Assert.False(result.Single(t => t.ToolGuid == s_guid3).Enabled);
			}

			[Fact]
			public void RealisticOutputBlockHeaderAndDataMixParsesOnlyData()
			{
				// Approximates what the CLI actually emits: a heading line, blank line, header
				// row, separator row, then data rows. The parser should skip everything except
				// the well-formed Guid-prefixed rows.
				string output = "Available Tools:\n"
					+ "\n"
					+ "  Id\tName\tEnabled\tDescription\tDependencies\n"
					+ "  ----\t----\t-------\t-----------\t------------\n"
					+ $"  {s_guid1}\tA\tTrue\tFirst\tB\n"
					+ $"  {s_guid2}\tB\tTrue\tSecond\t\n";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				Assert.Equal(2, result.Count);
				Assert.Contains(result, t => t.ToolGuid == s_guid1 && t.DependencyNames.SequenceEqual(new[] { "B" }));
				Assert.Contains(result, t => t.ToolGuid == s_guid2 && t.DependencyNames.Count == 0);
			}

			// Older UGS builds print five columns. They must keep parsing, and never imply a migration.
			[Theory]
			[InlineData("\tDep")]
			[InlineData("\tDep\t")]
			[InlineData("\tDep\t\tHorde\tsome detail")]
			public void RowsWithoutAToolboxIdDeclareNoReplacement(string tail)
			{
				ParsedToolInfo info = Assert.Single(UnrealGameSyncInterop.ParseToolsListOutput($"  {s_guid1}\tOldTool\tTrue\tDesc{tail}"));

				Assert.Null(info.ToolboxMapping);
				Assert.Null(info.ToolboxMappingError);
				Assert.Equal(new[] { "Dep" }, info.DependencyNames);
			}

			// Columns after the source detail are ignored, so a UGS build that prints more still parses.
			[Fact]
			public void ToolboxColumnsDeclareTheExactReplacement()
			{
				string output = $"  {s_guid1}\tSampleTool\tTrue\tDesc\t\tsample-tool\thorde\t\tfuture column\n"
					+ $"  {s_guid2}\tDemoTool\tFalse\tDesc\t\tdemo-tool\tGitHub\tExample Marketplace (example-org/example-marketplace)\t";

				List<ParsedToolInfo> result = UnrealGameSyncInterop.ParseToolsListOutput(output);

				ToolMigrationEntry horde = Assert.IsType<ToolMigrationEntry>(result[0].ToolboxMapping);
				Assert.Equal(new ToolId("sampletool"), horde.UgsToolId);
				Assert.Equal(new ToolId("sample-tool"), horde.TargetToolId);
				Assert.Equal(ToolSourceKind.Horde, horde.TargetSourceKind);
				Assert.Null(horde.TargetSourceDetail);
				Assert.Equal("SampleTool", horde.DisplayName);

				ToolMigrationEntry gitHub = Assert.IsType<ToolMigrationEntry>(result[1].ToolboxMapping);
				Assert.Equal(ToolSourceKind.GitHub, gitHub.TargetSourceKind);
				Assert.Equal("Example Marketplace (example-org/example-marketplace)", gitHub.TargetSourceDetail);
				Assert.False(result[1].Enabled);
			}

			// A malformed declaration must not activate a migration or resolve to a different source.
			// Same cases as UnrealGameSyncShared.Tests ToolboxMappingTests.DeclarationsToolboxRejectsAreIgnoredWithAReason, so UGS never blocks a tool Toolbox cannot migrate.
			[Theory]
			[InlineData("new-tool\tPerforce\t\t")]
			[InlineData("new-tool\t0\t\t")]
			[InlineData("new-tool\tHorde,GitHub\t\t")]
			[InlineData("new-tool\tHorde,GitHub\tStudio tools\t")]
			[InlineData("new-tool\tHorde, Horde\t\t")]
			[InlineData("new-tool\t1\tStudio tools\t")]
			[InlineData("new-tool\tUnrealGameSync\t\t")]
			[InlineData("new-tool\t\t\t")]
			[InlineData("new-tool\tGitHub\t\t")]
			[InlineData("new-tool\tExternal\t \t")]
			[InlineData("new-tool\tGitHub\tStudio\u0007tools\t")]
			[InlineData("oldtool\tHorde\t\t")]
			[InlineData("Not A Valid Id!\tHorde\t\t")]
			public void InvalidToolboxDeclarationsAreRejectedWithAReason(string columns)
			{
				ParsedToolInfo info = Assert.Single(UnrealGameSyncInterop.ParseToolsListOutput($"  {s_guid1}\tOldTool\tTrue\tDesc\t\t{columns}"));

				Assert.Null(info.ToolboxMapping);
				Assert.False(String.IsNullOrWhiteSpace(info.ToolboxMappingError));
				Assert.True(info.Enabled);
			}
		}

		public class ParseCheckUpdatesOutputTests
		{
			[Fact]
			public void EmptyOutputReturnsEmpty()
			{
				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(String.Empty);

				Assert.Empty(result);
			}

			// Status text -> IsNewInstall classification table. Only the exact (case-insensitive)
			// "Not installed" string maps to IsNewInstall=true; any other text -- including future
			// status values the CLI might emit ("Pinned", "Pending", etc.) -- defaults to false.
			[Theory]
			[InlineData("Not installed",        true)]
			[InlineData("not installed",        true)]   // case-insensitive
			[InlineData("NOT INSTALLED",        true)]   // case-insensitive
			[InlineData("Update available",     false)]
			[InlineData("Some unknown status",  false)]  // defensive: unknown -> not new install
			[InlineData("",                     false)]  // empty status field -> not new install
			public void StatusTextClassifiedAsIsNewInstall(string statusText, bool expectedIsNewInstall)
			{
				string output = $"  {s_guid1}\tMyTool\t{statusText}";

				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(output);

				ParsedToolUpdateInfo info = Assert.Single(result);
				Assert.Equal(s_guid1, info.ToolGuid);
				Assert.Equal("MyTool", info.Name);
				Assert.Equal(expectedIsNewInstall, info.IsNewInstall);
			}

			[Fact]
			public void TooFewColumnsRowSkipped()
			{
				string output = $"  {s_guid1}\tMyTool"; // only 2 columns; needs >=3

				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(output);

				Assert.Empty(result);
			}

			[Fact]
			public void MalformedGuidInIdColumnRowSkipped()
			{
				string output = "  not-a-guid\tMyTool\tNot installed";

				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(output);

				Assert.Empty(result);
			}

			[Fact]
			public void HeaderRowsAreSkippedDataRowParsed()
			{
				string output = "  Id\tName\tStatus\n"
					+ $"  {s_guid1}\tMyTool\tNot installed";

				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(output);

				Assert.Single(result);
			}

			[Fact]
			public void MixedNewInstallAndUpdateClassifiedSeparately()
			{
				string output = $"  {s_guid1}\tA\tNot installed\n"
					+ $"  {s_guid2}\tB\tUpdate available";

				List<ParsedToolUpdateInfo> result = UnrealGameSyncInterop.ParseCheckUpdatesOutput(output);

				Assert.Equal(2, result.Count);
				Assert.True(result.Single(r => r.ToolGuid == s_guid1).IsNewInstall);
				Assert.False(result.Single(r => r.ToolGuid == s_guid2).IsNewInstall);
			}
		}
	}
}
