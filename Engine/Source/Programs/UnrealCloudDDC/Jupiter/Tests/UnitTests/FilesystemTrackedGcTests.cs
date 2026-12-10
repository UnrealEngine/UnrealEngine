// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Serilog.Core;
using Serilog.Events;
using Serilog.Extensions.Logging;
using Serilog.Formatting.Json;
using Fixture = Jupiter.Tests.Unit.FilesystemUsageTests.Fixture;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class FilesystemTrackedGcTests
	{
		private static readonly NamespaceId s_namespace = new NamespaceId("accounting");

		private sealed class CapturingSink : ILogEventSink
		{
			internal ConcurrentQueue<LogEvent> Events { get; } = new ConcurrentQueue<LogEvent>();
			public void Emit(LogEvent logEvent) => Events.Enqueue(logEvent);
		}

		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Tracked, true, "estimate")]
		[DataRow(FilesystemUsageTrackingMode.Tracked, false, "scan")]
		[DataRow(FilesystemUsageTrackingMode.Observe, true, "scan")]
		[DataRow(FilesystemUsageTrackingMode.Legacy, true, "scan")]
		public async Task GcLogsSerializeTheSelectedSourceWithoutChangingTemplatesAsync(FilesystemUsageTrackingMode mode, bool trackedWrites, string expectedSource)
		{
			CapturingSink sink = new CapturingSink();
			await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
			using SerilogLoggerFactory logging = new SerilogLoggerFactory(logger, dispose: false);
			await using Fixture fixture = new Fixture(mode, logging.CreateLogger<FileSystemStore>());
			fixture.Settings.MaxSizeBytes = 100;
			await SeedAsync(fixture, s_namespace, 1, tracked: trackedWrites);
			Assert.AreEqual(0UL, await fixture.Store.CleanupInternalAsync());

			fixture.Settings.MaxSizeBytes = 10;
			Assert.AreEqual(1UL, await fixture.Store.CleanupInternalAsync());

			await SeedAsync(fixture, s_namespace, 1, tracked: trackedWrites);
			fixture.Settings.TriggerThresholdPercentage = 1;
			fixture.Settings.TargetThresholdPercentage = 1;
			Assert.AreEqual(0UL, await fixture.Store.CleanupInternalAsync());

			fixture.Backend.Usage.MarkUncertain(0xabcd);
			fixture.Settings.MaxSizeBytes = 100;
			Assert.AreEqual(0UL, await fixture.Store.CleanupInternalAsync());
			logger.Information("Outside filesystem GC");

			LogEvent[] decisions = sink.Events.Where(entry => entry.Properties.ContainsKey("UsedDiskSize")).ToArray();
			Assert.AreEqual(4, decisions.Length);
			Assert.AreEqual("Filesystem cleanup not running. Disksize used: '{UsedDiskSize}'. Namespace: '{Namespace}'. Trigger size was {TriggerSize}", decisions[0].MessageTemplate.Text);
			Assert.AreEqual("Filesystem cleanup running. Disksize used: '{UsedDiskSize}'.Namespace: '{Namespace}'. Trigger size was {TriggerSize}", decisions[1].MessageTemplate.Text);
			Assert.AreEqual("Filesystem cleanup reached target size. Disksize used: '{UsedDiskSize}'. Namespace: '{Namespace}'. Target size was {TargetSize}", decisions[2].MessageTemplate.Text);
			Assert.AreEqual(decisions[0].MessageTemplate.Text, decisions[3].MessageTemplate.Text);
			for (int index = 0; index < decisions.Length; index++)
			{
				using StringWriter output = new StringWriter(CultureInfo.InvariantCulture);
				new JsonFormatter().Format(decisions[index], output);
				using JsonDocument document = JsonDocument.Parse(output.ToString());
				JsonElement properties = document.RootElement.GetProperty("Properties");
				Assert.AreEqual(index == 3 ? "scan" : expectedSource, properties.GetProperty("UsageSource").GetString());
				Assert.AreEqual(10L, properties.GetProperty("UsedDiskSize").GetInt64());
				Assert.AreEqual("All", properties.GetProperty("Namespace").GetString());
			}
			Assert.IsFalse(sink.Events.Last().Properties.ContainsKey("UsageSource"), "The pass scope must not leak into later logs.");
		}

		private sealed class TestClock : TimeProvider
		{
			private DateTimeOffset _utcNow = DateTimeOffset.UtcNow.AddMinutes(1);
			public override DateTimeOffset GetUtcNow() => _utcNow;
			internal void Advance(TimeSpan elapsed) => _utcNow += elapsed;
		}

		private static BlobId Blob(int index) => new BlobId("abcd" + index.ToString("x36", CultureInfo.InvariantCulture));
		private static ValueTask ContinueAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			return ValueTask.CompletedTask;
		}

		private static async Task SeedAsync(Fixture fixture, NamespaceId ns, int count, int size = 10, bool tracked = true, bool recent = false)
		{
			for (int index = 0; index < count; index++)
			{
				FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, ns, Blob(index));
				if (tracked)
				{
					await fixture.Store.PutObjectAsync(ns, new byte[size], Blob(index));
				}
				else
				{
					file.Directory!.Create();
					await File.WriteAllBytesAsync(file.FullName, new byte[size]);
				}
				File.SetLastWriteTimeUtc(file.FullName, recent ? DateTime.UtcNow.AddDays(1) : DateTime.UtcNow.AddDays(-30));
			}
		}

		[TestMethod]
		[DataRow(65536, 1L, 0, true)]
		[DataRow(65535, 1L, 0, false)]
		[DataRow(0, 0L, 0, false)]
		[DataRow(65536, -1L, 0, false)]
		[DataRow(65536, 1L, 48, true)]
		[DataRow(65536, 1L, 49, false)]
		[DataRow(65536, 1L, -1, false)]
		public async Task EstimateEligibilityRequiresCompleteRecentNonnegativeUsageAsync(int leaves, long bytes, int ageHours, bool expected)
		{
			TestClock clock = new TestClock();
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked, timeProvider: clock);
			FilesystemUsageTracker.UsageReport report = new FilesystemUsageTracker.UsageReport(bytes, leaves, clock.GetUtcNow().AddHours(-ageHours).Ticks);
			Assert.AreEqual(expected, fixture.Store.IsUsageEligible(report));
			Assert.IsFalse(fixture.Store.IsUsageEligible(report with { LastReconciliationTicks = 0 }));
			fixture.Settings.UsageTracking.MaxReconciliationAge = TimeSpan.Zero;
			Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => fixture.Store.IsUsageEligible(report));
		}

		[TestMethod]
		public async Task StartsAtTriggerAndReachesTargetWithoutDoubleSubtractionAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			fixture.Settings.MaxSizeBytes = 100;
			await SeedAsync(fixture, s_namespace, 19, size: 5);
			Assert.AreEqual(2UL, await fixture.Store.CleanupInternalAsync());
			Assert.AreEqual(85L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(85L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
		}

		[TestMethod]
		[DataRow(60, 0)]
		[DataRow(0, 49)]
		[DataRow(-60, 0)]
		[DataRow(0, -1)]
		public async Task StaleRestoreCannotBecomeEligibleByCheckpointingAgainAsync(int checkpointAgeMinutes, int reconciliationAgeHours)
		{
			await using Fixture fixture = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked);
			await SeedAsync(fixture, s_namespace, 1);
			using FilesystemUsageSnapshot snapshot = fixture.Backend.Usage.CreateSnapshot();
			snapshot.LastReconciliationTicks = DateTime.UtcNow.AddHours(-reconciliationAgeHours).Ticks;
			Guid identity = new Guid(await File.ReadAllBytesAsync(Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
			string path = Path.Combine(fixture.Store.UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(s_namespace));
			await FilesystemUsageCheckpoint.WriteAsync(path, identity, s_namespace, snapshot, DateTime.UtcNow.AddMinutes(-checkpointAgeMinutes).Ticks, CancellationToken.None);
			await using Fixture restarted = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked, root: fixture.Root, cleanup: false);
			Assert.AreEqual((10L, false), restarted.Usage);
			await restarted.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await using Fixture restartedAgain = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked, root: fixture.Root, cleanup: false);
			Assert.AreEqual((10L, false), restartedAgain.Usage);
		}

		[TestMethod]
		[DataRow("corrupt")]
		[DataRow("identity")]
		[DataRow("partial")]
		public async Task UnusableCheckpointStillAllowsColdGcAsync(string kind)
		{
			await using Fixture fixture = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked);
			await SeedAsync(fixture, s_namespace, 10, tracked: false);
			string path = Path.Combine(fixture.Store.UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(s_namespace));
			if (kind == "corrupt")
			{
				await File.WriteAllBytesAsync(path, new byte[100]);
			}
			else
			{
				Guid identity = kind == "identity" ? Guid.NewGuid() : new Guid(await File.ReadAllBytesAsync(Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
				using FilesystemUsageSnapshot snapshot = new FilesystemUsageSnapshot { LastReconciliationTicks = DateTime.UtcNow.Ticks };
				snapshot.RentPage(0xab)[0xcd] = new FilesystemLeafUsage { Bytes = 50 };
				await FilesystemUsageCheckpoint.WriteAsync(path, identity, s_namespace, snapshot, DateTime.UtcNow.Ticks, CancellationToken.None);
			}
			await using Fixture restarted = new Fixture(FilesystemUsageTrackingMode.Tracked, root: fixture.Root, cleanup: false);
			restarted.Settings.MaxSizeBytes = 100;
			Assert.AreEqual(2UL, await restarted.Store.CleanupInternalAsync());
			Assert.AreEqual(80L, await restarted.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
		}

		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Legacy, 37L)]
		[DataRow(FilesystemUsageTrackingMode.Observe, 37L)]
		[DataRow(FilesystemUsageTrackingMode.Tracked, 10L)]
		public async Task SizingUsesEligibleEstimatesOnlyInTrackedModeAsync(FilesystemUsageTrackingMode mode, long expected)
		{
			await using Fixture fixture = new Fixture(mode);
			await SeedAsync(fixture, s_namespace, 1);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, s_namespace.ToString(), "untracked.tmp"), new byte[27]);
			Assert.AreEqual(expected, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace));
			Assert.AreEqual(expected, await fixture.Store.CalculateDiskSpaceUsedAsync());
			Assert.AreEqual(37L, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace, forceScan: true));
			Assert.AreEqual(37L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			fixture.Settings.UsageTracking.Mode = FilesystemUsageTrackingMode.Legacy;
			Assert.AreEqual(expected, await fixture.Store.CalculateDiskSpaceUsedAsync(), "Mode is selected at startup.");
		}

		[TestMethod]
		[DataRow("unknown")]
		[DataRow("partial")]
		[DataRow("negative")]
		[DataRow("stale")]
		public async Task IneligibleNamespaceFallsBackToExistingScanAsync(string kind)
		{
			TestClock clock = new TestClock();
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked, timeProvider: clock);
			await SeedAsync(fixture, s_namespace, 1, tracked: kind != "unknown");
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, s_namespace.ToString(), "untracked.tmp"), new byte[27]);
			if (kind == "partial")
			{
				fixture.Backend.Usage.MarkUncertain(0xabcd);
			}
			else if (kind == "negative")
			{
				fixture.Backend.Usage.Record(0xabcd, -20);
			}
			else if (kind == "stale")
			{
				clock.Advance(TimeSpan.FromHours(49));
			}
			Assert.AreEqual(37L, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace));
			Assert.AreEqual(37L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}

		[TestMethod]
		public async Task GlobalEstimateRequiresAllDiscoveredNamespacesAndCannotOverflowAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			NamespaceId other = new NamespaceId("other");
			await SeedAsync(fixture, s_namespace, 1);
			await SeedAsync(fixture, other, 1, size: 20);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, "untracked.tmp"), new byte[27]);
			Assert.AreEqual(30L, await fixture.Store.CalculateDiskSpaceUsedAsync());
			fixture.Store.GetBackend(other).Usage.Record(0xabcd, long.MaxValue - 20);
			Assert.AreEqual(57L, await fixture.Store.CalculateDiskSpaceUsedAsync(), "An overflowing total must fall back to a scan.");
			fixture.Store.GetBackend(other).Usage.Reset(knownEmpty: true);
			fixture.Store.GetBackend(other).Usage.Record(0xabcd, 20);
			NamespaceId unknown = new NamespaceId("unknown");
			await SeedAsync(fixture, unknown, 1, size: 40, tracked: false);
			Assert.AreEqual(97L, await fixture.Store.CalculateDiskSpaceUsedAsync(), "Unregistered directories must not be omitted.");
			Assert.AreEqual(10L, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace));
		}

		[TestMethod]
		public async Task ColdCacheReclaimsAndResumesUsingAReconciledCheckpointAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			fixture.Settings.MaxSizeBytes = 100;
			await SeedAsync(fixture, s_namespace, 10, tracked: false);
			Assert.IsFalse(Directory.Exists(fixture.Store.UsageCheckpointDirectory));
			Assert.AreEqual((0L, false), fixture.Usage);
			Assert.AreEqual(2UL, await fixture.Store.CleanupInternalAsync());
			Assert.AreEqual(80L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
			for (int leaf = 0; leaf < FilesystemUsageTracker.LeafCount; leaf++)
			{
				await fixture.Backend.ReconcileLeafAsync(leaf, ContinueAsync, CancellationToken.None);
				fixture.Backend.Usage.AdvanceCursor(leaf);
			}
			Assert.AreEqual((80L, true), fixture.Usage);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, s_namespace.ToString(), "untracked.tmp"), new byte[27]);
			await using Fixture restarted = new Fixture(FilesystemUsageTrackingMode.Tracked, root: fixture.Root, cleanup: false);
			Assert.AreEqual(80L, await restarted.Store.CalculateDiskSpaceUsedAsync());
			Assert.AreEqual((80L, true), restarted.Usage);
			Assert.AreEqual(107L, await restarted.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
		}

		[TestMethod]
		public async Task NamespaceQuotaOverridesStillUseExistingGcAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			fixture.Settings.PerNamespaceGC = true;
			fixture.Settings.MaxSizeBytes = 1000;
			fixture.Policies.Setup(policy => policy.GetPoliciesForNs(s_namespace)).Returns(new NamespacePolicy { MaxFilesystemStorageBytes = 100 });
			NamespaceId unknown = new NamespaceId("unknown");
			await SeedAsync(fixture, s_namespace, 10);
			await SeedAsync(fixture, unknown, 10, tracked: false);
			Assert.AreEqual(2UL, await fixture.Store.CleanupInternalAsync());
			Assert.AreEqual(80L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(100L, await fixture.Store.CalculateDiskSpaceUsedAsync(unknown));
			fixture.Settings.PerNamespaceGC = false;
			fixture.Settings.MaxSizeBytes = 100;
			Assert.AreEqual(10UL, await fixture.Store.CleanupInternalAsync());
			Assert.AreEqual(80L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
		}

		[TestMethod]
		public async Task PersistenceFailureDoesNotDisableFreshLiveEstimatesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked);
			await SeedAsync(fixture, s_namespace, 1);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, s_namespace.ToString(), "untracked.tmp"), new byte[27]);
			Directory.Delete(fixture.Store.UsageCheckpointDirectory, true);
			await File.WriteAllTextAsync(fixture.Store.UsageCheckpointDirectory, "blocked checkpoint directory");
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Assert.AreEqual(10L, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace));
		}

		[TestMethod]
		public async Task ExistingGcUsesTheSelectedEstimateAndFallsBackWhenCoverageIsLostAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			fixture.Settings.MaxSizeBytes = 20;
			await SeedAsync(fixture, s_namespace, 1);
			string temporary = Path.Combine(fixture.Root, s_namespace.ToString(), "untracked.tmp");
			await File.WriteAllBytesAsync(temporary, new byte[27]);
			File.SetLastWriteTimeUtc(temporary, DateTime.UtcNow.AddDays(-30));
			Assert.AreEqual(0UL, await fixture.Store.CleanupInternalAsync(), "The complete 10-byte estimate is below the trigger.");
			Assert.AreEqual(37L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			fixture.Backend.Usage.MarkUncertain(0xabcd);
			Assert.IsTrue(await fixture.Store.CleanupInternalAsync() > 0, "Incomplete coverage must use the 37-byte scan and trigger cleanup.");
			Assert.IsTrue(await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true) <= 17);
		}

		[TestMethod]
		public async Task KnownEmptyNamespaceHasAnEligibleBaselineAsync()
		{
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Tracked);
			await SeedAsync(fixture, s_namespace, 1);
			await fixture.Store.DeleteNamespaceAsync(s_namespace);
			Assert.AreEqual((0L, true), fixture.Usage);
			Assert.IsTrue(fixture.Store.IsUsageEligible(fixture.Tracker.GetReport(s_namespace)));
			Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync(s_namespace));
			Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}
	}
}
