// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		const string RepairPackageCode = "BBBBBBBB-BBBB-4BBB-8BBB-BBBBBBBBBBBB";
		const string OtherRepairPackageCode = "CCCCCCCC-CCCC-4CCC-8CCC-CCCCCCCCCCCC";

		ToolCatalog CreateRepairCatalog(MsiCommandRunner runner, Func<string?>? packageCode = null,
			Func<MsiProductInstance, string?>? installedPackageCode = null, CatalogStateWriter? writer = null,
			MsiProductResolver? resolver = null, Func<string>? productVersion = null, ToolProcessIdProbe? toolProcessIdProbe = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("repair-tests");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, stateWriter: writer, msiCommandRunner: runner,
				msiPackageIdentityReader: (FileReference _, out MsiPackageIdentityInfo? identity) =>
				{
					identity = new MsiPackageIdentityInfo(ManifestProductCode, null, productVersion == null ? "1.0.0" : productVersion(), packageCode == null ? RepairPackageCode : packageCode());
					return true;
				},
				msiProductResolver: resolver ?? ((_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.Installed,
					new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))),
				msiProductPackageCodeReader: installedPackageCode ?? (_ => RepairPackageCode),
				isWindows: () => true, msiExecutablePath: () => TestSystemMsiExecPath, toolProcessIdProbe: toolProcessIdProbe ?? (_ => null));
		}

		async Task<IToolCatalogItem> InstallRepairFixtureAsync(ToolCatalog catalog, string marketplaceVersion = "1.0.0", bool windowsMsiProductVersion = false, bool requiresElevation = false)
		{
			ToolId id = new ToolId("repair-fixture");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(version: marketplaceVersion, extract: directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, requiresElevation: requiresElevation, windowsMsiProductVersion: windowsMsiProductVersion));
			ApplyAndFlush(catalog, MakeTool(id, "Repair Fixture", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "repair-test.example")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
			return item;
		}

		[Fact]
		public async Task MsiRepairRejectsRunningToolBeforeIntentAndAllowsRetryAfterExit()
		{
			int? processId = null;
			string? probedDirectory = null;
			int repairs = 0;
			bool repairIntentWritten = false;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					repairs++;
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, writer: (file, data, _) =>
			{
				using JsonDocument saved = JsonDocument.Parse(data);
				repairIntentWritten |= saved.RootElement.GetProperty("items").EnumerateArray().Any(savedItem =>
					savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent)
					&& intent.GetProperty("operation").GetInt32() == (int)MsiLifecycleOperation.Repair);
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			}, toolProcessIdProbe: directory =>
			{
				probedDirectory = directory;
				return processId;
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			CurrentToolDeploymentInfo before = item.Current!;
			processId = 4242;
			probedDirectory = null;

			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(before.Dir!.FullName, probedDirectory);
			Assert.Equal(0, repairs);
			Assert.False(repairIntentWritten);
			Assert.Same(before, item.Current);
			Assert.NotNull(item.Pending);
			Assert.True(item.Pending.Failed);
			Assert.Contains("PID 4242", item.Pending.Message, StringComparison.Ordinal);
			Assert.True(item.CanRepair);
			Assert.Null(item.LifecycleError);

			processId = null;
			probedDirectory = null;
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(before.Dir.FullName, probedDirectory);
			Assert.Equal(1, repairs);
			Assert.True(repairIntentWritten);
			Assert.Same(before, item.Current);
			Assert.Null(item.Pending);
			Assert.True(item.CanRepair);
		}

		// Another user who can change the managed tools folder could swap the retained package before msiexec repairs from it as administrator.
		[Fact]
		public async Task ElevatedMsiRepairRefusesSharedManagedToolsFolderAndAllowsRetryAfterFix()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory access control.");

			int repairs = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					repairs++;
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog, requiresElevation: true);
			TestDirectories.SetPrivateAccess(_toolsDir.FullName, OtherAccountChangeEntry);

			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(0, repairs);
			Assert.NotNull(item.Pending);
			Assert.True(item.Pending.Failed);
			Assert.Contains(ManagedToolStorage.SharedRootError, item.Pending.Message, StringComparison.Ordinal);
			Assert.Null(item.LifecycleError);

			TestDirectories.SetPrivateAccess(_toolsDir.FullName);
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(1, repairs);
			Assert.Null(item.Pending);
		}

		[Theory]
		[InlineData(false, "2026.09-preview", "1.0.0", true)]
		[InlineData(false, "2026.09-preview", "1.0", true)]
		[InlineData(true, "1.0.0", "1.0.0", true)]
		[InlineData(true, "1.0.0", "2.0.0", false)]
		[InlineData(true, "1.0.0", "1.0.0.1", false)]
		public async Task MsiRepairHonorsManifestVersionAuthority(bool windowsMsiProductVersion, string marketplaceVersion, string repairProductVersion, bool repairAllowed)
		{
			string productVersion = windowsMsiProductVersion ? marketplaceVersion : repairProductVersion;
			int repairs = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					repairs++;
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, productVersion: () => productVersion);
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog, marketplaceVersion, windowsMsiProductVersion);
			CurrentToolDeploymentInfo before = item.Current!;
			productVersion = repairProductVersion;

			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Same(before, item.Current);
			Assert.Equal(repairAllowed ? 1 : 0, repairs);
			if (repairAllowed)
			{
				Assert.Null(item.Pending);
			}
			else
			{
				Assert.NotNull(item.Pending);
				Assert.True(item.Pending.Failed);
				Assert.Contains("retained MSI identity", item.Pending.Message, StringComparison.Ordinal);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task HiddenMsiServicingSuppressesPromptsInsteadOfHidingThem(bool hidden)
		{
			bool installed = false;
			int calls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				calls++;
				Assert.Equal(hidden, start.ArgumentList.Contains("/qn"));
				Assert.Contains("/norestart", start.ArgumentList);
				installed = start.ArgumentList[0] != "/x";
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, resolver: (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null));
			ToolId id = new ToolId("hidden-msi");
			ApplyAndFlush(catalog, MakeTool(id, "Hidden MSI", source: new ToolSourceInfo(ToolSourceKind.Horde, "hidden-msi.example"),
				latest: MakeMarketplaceDeployment(version: "1.0.0", extract: directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, hidden: hidden))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.NotNull(item.Current);
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Null(item.Pending);
			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.Equal(3, calls);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MsiRepairUsesCurrentExactPackageWithoutInstalledHelperOrNewRelease(bool newerRelease)
		{
			int repairs = 0;
			string? expectedPackage = null;
			MsiCommandRunner runner = (_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					repairs++;
					Assert.Equal(TestSystemMsiExecPath, start.FileName);
					Assert.Equal(new[] { "/favums", expectedPackage, "/norestart" }, start.ArgumentList);
					using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
					JsonElement intent = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("msiLifecycleIntent");
					Assert.Equal((int)MsiLifecycleOperation.Repair, intent.GetProperty("operation").GetInt32());
					Assert.Equal(RepairPackageCode, intent.GetProperty("expectedPackageCode").GetString());
					Assert.False(intent.TryGetProperty("installHandoff", out _));
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateRepairCatalog(runner);
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			CurrentToolDeploymentInfo before = item.Current!;
			expectedPackage = Path.Combine(before.Dir!.FullName, "package.msi");
			Assert.False(File.Exists(Path.Combine(before.Dir.FullName, "Tool.exe")));
			bool extractedLatest = false;
			if (newerRelease)
			{
				ApplyAndFlush(catalog, MakeTool(item.Id, "Repair Fixture", source: new ToolSourceInfo(ToolSourceKind.Horde, "repair-test.example"), latest: MakeMarketplaceDeployment("000000000000000000000998", "2.0.0", _ =>
				{
					extractedLatest = true;
					throw new InvalidOperationException("Repair must not extract a newer release.");
				})));
			}
			ToolSourceInfo source = Assert.IsType<ToolSourceInfo>(item.Source);
			using ToolsWindowItemViewModel model = new ToolsWindowItemViewModel(item, catalog);
			Assert.Equal(newerRelease, model.ShowUpdate);
			Assert.True(model.ShowRepair);
			model.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.True(repairs == 1, item.Pending?.Message);
			Assert.False(extractedLatest);
			Assert.Same(before, item.Current);
			Assert.Equal(source, item.Source);
			Assert.Null(item.Pending);
			using JsonDocument final = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.False(Assert.Single(final.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
		}

		[Theory]
		[InlineData("package-replaced")]
		[InlineData("package-unknown")]
		[InlineData("registration-replaced")]
		[InlineData("registration-unknown")]
		[InlineData("package-missing")]
		[InlineData("ownership-missing")]
		public async Task MsiRepairRejectsUnverifiedCurrentPackageWithoutFetchingLatest(string scenario)
		{
			bool installed = false;
			int calls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				calls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, packageCode: () => installed && scenario == "package-replaced" ? OtherRepairPackageCode
				: installed && scenario == "package-unknown" ? null : RepairPackageCode,
				installedPackageCode: _ => scenario == "registration-replaced" ? OtherRepairPackageCode
					: scenario == "registration-unknown" ? null : RepairPackageCode);
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			installed = true;
			CurrentToolDeploymentInfo before = item.Current!;
			if (scenario == "package-missing")
			{
				File.Delete(Path.Combine(before.Dir!.FullName, "package.msi"));
			}
			if (scenario == "ownership-missing")
			{
				foreach (string marker in Directory.GetFiles(Directory.GetParent(before.Dir!.FullName)!.FullName))
				{
					File.Delete(marker);
				}
			}
			bool latestExtracted = false;
			MarketplaceToolDeployment newer = MakeMarketplaceDeployment("000000000000000000000999", "2.0.0", _ =>
			{
				latestExtracted = true;
				throw new InvalidOperationException("Repair must never extract Latest.");
			});
			ApplyAndFlush(catalog, MakeTool(item.Id, "Repair Fixture", source: new ToolSourceInfo(ToolSourceKind.Horde, "repair-test.example"), latest: newer));
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.Equal(before.Id, item.Current?.Id);
			Assert.Equal(before.Version, item.Current?.Version);
			Assert.False(latestExtracted);
			Assert.True(item.Pending?.Failed);
		}

		[Theory]
		[InlineData(0, true, true, false)]
		[InlineData(1603, true, true, false)]
		[InlineData(1602, true, true, false)]
		[InlineData(1618, true, true, false)]
		[InlineData(3010, true, true, true)]
		[InlineData(1641, true, true, true)]
		[InlineData(0, false, true, true)]
		[InlineData(0, true, false, true)]
		public async Task MsiRepairRequiresTerminalResultAndUnchangedRegistration(int exitCode, bool terminal, bool registered, bool blocked)
		{
			bool repairRan = false;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] != "/favums")
				{
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				}
				repairRan = true;
				return Task.FromResult(new MsiProcessResult(true, terminal, exitCode == 1602, exitCode, null));
			}, installedPackageCode: _ => repairRan && !registered ? OtherRepairPackageCode : RepairPackageCode);
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			CurrentToolDeploymentInfo before = item.Current!;
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(before.Id, item.Current?.Id);
			Assert.Equal(!blocked, item.CanRepair);
			Assert.Equal(exitCode == 0 && !blocked, item.Pending == null);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Equal(blocked, Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task MsiRepairPersistenceFailureAllowsSavingWithoutRerunningRepair()
		{
			bool repairRan = false;
			bool failSave = true;
			int repairs = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					repairRan = true;
					repairs++;
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, writer: (file, data, _) =>
			{
				if (repairRan && failSave)
				{
					throw new IOException("Synthetic save failure.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.True(item.CanRetrySaving);
			Assert.False(item.CanRepair);
			failSave = false;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(1, repairs);
			Assert.Null(item.Pending);
			Assert.True(item.CanRepair);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		[InlineData(true, true)]
		[InlineData(false, true)]
		public async Task MsiRepairRequiresExplicitNativeRepairForHandoff(bool helperPresent, bool nativeRepair = false)
		{
			int calls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				calls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			string manifest = Path.Combine(item.Current!.Dir!.FullName, "Toolbox.json");
			File.WriteAllText(manifest, File.ReadAllText(manifest).Replace("\"type\":\"msi\"", "\"type\":\"msi\",\"installHandoff\":\"handoff.exe\"", StringComparison.Ordinal));
			if (helperPresent)
			{
				File.WriteAllBytes(Path.Combine(item.Current.Dir.FullName, "handoff.exe"), Array.Empty<byte>());
			}
			if (nativeRepair)
			{
				File.WriteAllText(manifest, File.ReadAllText(manifest).Replace("\"type\":\"msi\"", "\"type\":\"msi\",\"nativeRepair\":true", StringComparison.Ordinal));
			}
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(helperPresent && nativeRepair ? 2 : 1, calls);
			if (helperPresent && nativeRepair)
			{
				Assert.Null(item.Pending);
			}
			else
			{
				Assert.True(item.Pending?.Failed);
				Assert.Contains("handoff", item.Pending?.Message, StringComparison.OrdinalIgnoreCase);
			}
			await using ToolCatalog restarted = CreateRepairCatalog((_, _, _) => throw new InvalidOperationException("No native execution during recovery."));
			restarted.UpdateMainThread();
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			if (helperPresent)
			{
				Assert.Equal(nativeRepair, restored.CanRepair);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MsiRepairInterruptedIntentDoesNotBecomeSuccessFromRegistrationOnRestart(bool usePreNativeSnapshot)
		{
			byte[]? preNativeSnapshot = null;
			await using (ToolCatalog catalog = CreateRepairCatalog((_, start, _) =>
			{
				bool repair = start.ArgumentList[0] == "/favums";
				if (repair)
				{
					preNativeSnapshot = FileReference.ReadAllBytes(_configFile);
				}
				return Task.FromResult(new MsiProcessResult(true, !repair, false, 0, null));
			}))
			{
				IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
				item.Repair();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			}
			if (usePreNativeSnapshot)
			{
				// Model abrupt process loss immediately after the durable intent, with no terminal-result handling.
				FileReference.WriteAllBytes(_configFile, Assert.IsType<byte[]>(preNativeSnapshot));
			}
			await using ToolCatalog restarted = CreateRepairCatalog((_, _, _) => throw new InvalidOperationException("No native execution during recovery."));
			restarted.UpdateMainThread();
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.False(restored.CanRepair);
			Assert.NotNull(restored.LifecycleError);
			Assert.Equal("1.0.0", restored.Current?.Version);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Equal((int)MsiLifecycleOperation.Repair, Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray())
				.GetProperty("msiLifecycleIntent").GetProperty("operation").GetInt32());
		}

		[Fact]
		public async Task MsiRepairWaitsForGlobalGateAndIgnoresDuplicateRequests()
		{
			int calls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				Interlocked.Increment(ref calls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			SemaphoreSlim gate = (SemaphoreSlim)typeof(ToolCatalog).GetField("_msiSemaphore", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.GetValue(catalog)!;
			await gate.WaitAsync();
			object queued;
			try
			{
				item.Repair();
				queued = GetDeploymentTask(catalog, item.Id);
				item.Repair();
				Assert.Same(queued, GetDeploymentTask(catalog, item.Id));
				Assert.Equal(1, Volatile.Read(ref calls));
				Assert.False(GetDeploymentTaskIsCompleted(queued));
			}
			finally
			{
				gate.Release();
			}
			await WaitForDeploymentTaskAsync(queued);
			Assert.Equal(2, calls);
		}

		[Fact]
		public async Task MsiRepairDoesNotStartWhenIntentCannotBeSaved()
		{
			int calls = 0;
			bool installed = false;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				calls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, writer: (file, data, _) =>
			{
				if (installed)
				{
					throw new IOException("Synthetic intent save failure.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			installed = true;
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.True(item.Pending?.Failed);
			Assert.True(item.CanRepair);
		}

		[Theory]
		[InlineData(RepairPackageCode, 30, 0)]
		[InlineData("not-a-guid", 30, 0)]
		[InlineData(RepairPackageCode, 3, 0)]
		[InlineData(RepairPackageCode, 30, 234)]
		public void MsiRepairPackageCodeReadsSummaryRevisionAndClosesHandle(string value, uint type, uint statusCode)
		{
			int closes = 0;
			string? actual = MsiPackageIdentity.ReadPackageCode(new FileReference(Path.Combine(_tempRoot.FullName, "fake.msi")), () => true,
				(uint database, string _, uint update, out uint handle) =>
				{
					Assert.Equal(0U, database);
					Assert.Equal(0U, update);
					handle = 7;
					return 0;
				},
				(uint handle, uint property, out uint dataType, out int number, out System.Runtime.InteropServices.ComTypes.FILETIME time, StringBuilder text, ref uint length) =>
				{
					Assert.Equal(7U, handle);
					Assert.Equal(9U, property);
					dataType = type;
					number = 0;
					time = default;
					text.Append(value);
					return statusCode;
				}, _ => { closes++; return 0; });
			Assert.Equal(type == 30 && statusCode == 0 && value == RepairPackageCode ? RepairPackageCode : null, actual);
			Assert.Equal(1, closes);
		}

		[Fact]
		public void MsiRepairInstalledPackageCodeUsesExactInstanceAndNativeProperty()
		{
			MsiProductInstance instance = new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserUnmanaged, "S-1-5-21-123");
			string? code = MsiProductRegistration.ReadPackageCode(instance, () => true,
				(string product, string? sid, MsiInstallContext context, string property, StringBuilder text, ref uint length) =>
				{
					Assert.Equal("{" + ManifestProductCode + "}", product);
					Assert.Equal(instance.UserSid, sid);
					Assert.Equal(instance.Context, context);
					Assert.Equal("PackageCode", property);
					if (length == 0)
					{
						length = 38;
						return 234;
					}
					text.Append("{" + RepairPackageCode.ToLowerInvariant() + "}");
					return 0;
				});
			Assert.Equal(RepairPackageCode, code);
		}

		// Repair runs the retained package long after the download, sometimes as administrator, so the hash must survive a restart.
		[Fact]
		public async Task MsiRepairAfterRestartRefusesRetainedPackageChangedSinceDownload()
		{
			ToolId toolId = new ToolId("launchit-retained-msi");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000303"));
			string packagePath = Path.Combine(_toolsDir.FullName, toolId.ToString(), deploymentId.ToString(), "LaunchIt.msi");
			int repairs = 0;
			MsiCommandRunner runner = (_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					Interlocked.Increment(ref repairs);
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};

			await using (ToolCatalog catalog = CreateRepairCatalog(runner))
			{
				MarketplaceToolDeployment deployment = MakeHashedMsiDeployment(deploymentId.Id.ToString(), directory =>
					WriteManifestMsi(directory, "Toolbox.json", "LaunchIt.msi", ManifestProductCode, manualInstall: true));
				ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource));
				IToolCatalogItem installed = Assert.Single(((IToolCatalog)catalog).Items);
				installed.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.NotNull(installed.Current);
			}
			using (JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(Convert.ToHexString(SHA256.HashData(Array.Empty<byte>())), savedItem.GetProperty("currentMsiPackageSha256").GetString());
			}

			File.WriteAllText(packagePath, "changed");
			await using ToolCatalog restarted = CreateRepairCatalog(runner);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, toolId));
			restarted.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref repairs));
			Assert.NotNull(item.Pending);
			Assert.True(item.Pending.Failed);
			Assert.Contains("changed after Toolbox downloaded it", item.Pending.Message, StringComparison.Ordinal);

			File.WriteAllBytes(packagePath, Array.Empty<byte>());
			item.Repair();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, toolId));
			restarted.UpdateMainThread();

			Assert.Equal(1, Volatile.Read(ref repairs));
			Assert.Null(item.Pending);
		}
	}
}
