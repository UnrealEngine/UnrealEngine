// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Covers the scheduled pass that replaces the rebuild garbage collection used to trigger on every five minute poll.
	/// The table service is mocked, so what is pinned here is the behaviour of the pass itself: that it drives every
	/// pending partition, that one bad partition does not cost the rest of the fleet its rebuild, and that a drain stops
	/// it between partitions rather than part way through one.
	/// </summary>
	[TestClass]
	public class DataStoreRebuildServiceTest
	{
		private sealed class TestableRebuildService : DataStoreRebuildService
		{
			public TestableRebuildService(IServiceProvider provider, IOptionsMonitor<DataStoreSettings> settings)
				: base(provider, settings, Mock.Of<IOptionsMonitor<JupiterSettings>>(m => m.CurrentValue == new JupiterSettings()), NullLogger<DataStoreRebuildService>.Instance)
			{
			}

			public string ExposedCronExpression => CronExpression;

			public TimeSpan ExposedJitterWindow => JitterWindow;
		}

		private static PendingPartitionMaintenance Pending(string prefix, PartitionMaintenanceReason reasons = PartitionMaintenanceReason.Retention, TableType type = TableType.Blob)
		{
			return new PendingPartitionMaintenance(type, new KeyspaceId("test"), prefix, reasons);
		}

		private static TestableRebuildService CreateService(Mock<IDataStoreTableService> tableService, DataStoreSettings? settings = null)
		{
			settings ??= new DataStoreSettings { Enabled = true };
			IOptionsMonitor<DataStoreSettings> settingsMonitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
			IServiceProvider provider = Mock.Of<IServiceProvider>(p => p.GetService(typeof(IDataStoreTableService)) == tableService.Object);

			return new TestableRebuildService(provider, settingsMonitor);
		}

		private static Mock<IDataStoreTableService> CreateTableService(params PendingPartitionMaintenance[] pending)
		{
			Mock<IDataStoreTableService> tableService = new Mock<IDataStoreTableService>();
			tableService.Setup(s => s.GetPendingMaintenance()).Returns(pending);
			tableService.Setup(s => s.GetLocalTableTypes()).Returns(new[] { TableType.Blob, TableType.Cid, TableType.Ref });
			tableService
				.Setup(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(PartitionMaintenanceOutcome.Rebuilt);
			return tableService;
		}

		[TestMethod]
		public async Task ThePassRebuildsEveryPendingPartitionAsync()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));
			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Exactly(3));
		}

		/// <summary>
		/// Partitions with nothing pending are never touched. The whole point of deferring is that a partition replays
		/// its log once a day rather than every fifteen minutes, so a pass that rebuilt everything it walked would put
		/// the cost straight back.
		/// </summary>
		[TestMethod]
		public async Task ThePassOnlyTouchesPartitionsThatOweARebuildAsync()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService();
			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		/// <summary>
		/// One unreadable partition must not abandon every partition after it. The pass runs fleet wide once a day, so a
		/// throw that escaped would leave most of the fleet unrebuilt for a full day rather than just the bad one.
		/// </summary>
		[TestMethod]
		public async Task AFailingPartitionDoesNotAbandonTheRestOfThePassAsync()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));
			tableService
				.Setup(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "01", It.IsAny<CancellationToken>()))
				.ThrowsAsync(new InvalidOperationException("this partition cannot be rebuilt"));

			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "02", It.IsAny<CancellationToken>()), Times.Once);
		}

		/// <summary>
		/// The pass is expected to outlast the pod drain budget, so cancellation is checked between partitions. That
		/// makes a drain cost the partition in flight instead of the rest of the pass, and is why the pass itself does
		/// not have to be shortened to fit the budget.
		/// </summary>
		[TestMethod]
		public async Task CancellationStopsThePassBetweenPartitionsAsync()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));

			int rebuilt = 0;
			tableService
				.Setup(s => s.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					rebuilt++;
					cancellation.Cancel();
					return PartitionMaintenanceOutcome.Rebuilt;
				});

			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(cancellation.Token);

			Assert.AreEqual(1, rebuilt, "the pass should have stopped at the first partition that saw the token cancelled");
		}

		[TestMethod]
		public async Task ADisabledDataStoreRunsNoPassAsync()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"));
			await using TestableRebuildService service = CreateService(tableService, new DataStoreSettings { Enabled = false });

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.GetPendingMaintenance(), Times.Never);
		}

		[TestMethod]
		public async Task ReclamationOnlyCandidatesAreScheduledAsync()
		{
			Mock<IDataStoreTableService> tables = CreateTableService(Pending("00", PartitionMaintenanceReason.BlockReclamation));
			await using TestableRebuildService service = CreateService(tables);
			await service.OnRunAsync(default);
			tables.Verify(t => t.MaintainPrefixAsync(TableType.Blob, new KeyspaceId("test"), "00", It.IsAny<CancellationToken>()), Times.Once);
			tables.Verify(t => t.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task DeferredOrUnexpectedlyCanceledPartitionDoesNotAbandonLaterCandidatesAsync(bool throwCancellation)
		{
			Mock<IDataStoreTableService> tables = CreateTableService(Pending("00"), Pending("01"));
			tables.Setup(t => t.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "00", It.IsAny<CancellationToken>()))
				.Returns(() => throwCancellation ? Task.FromException<PartitionMaintenanceOutcome>(new OperationCanceledException("local cancellation")) : Task.FromResult(PartitionMaintenanceOutcome.Deferred));
			await using TestableRebuildService service = CreateService(tables);
			await service.OnRunAsync(default);
			tables.Verify(t => t.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "01", It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public async Task CandidateSnapshotLeavesNewPartitionsForTheNextPassAsync()
		{
			List<PendingPartitionMaintenance> pending = new() { Pending("00") };
			Mock<IDataStoreTableService> tables = CreateTableService();
			tables.Setup(t => t.GetPendingMaintenance()).Returns(pending);
			tables.Setup(t => t.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "00", It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					pending.Clear();
					pending.Add(Pending("01"));
					return PartitionMaintenanceOutcome.Rebuilt;
				});
			await using TestableRebuildService service = CreateService(tables);
			await service.OnRunAsync(default);
			tables.Verify(t => t.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "01", It.IsAny<CancellationToken>()), Times.Never);
			await service.OnRunAsync(default);
			tables.Verify(t => t.MaintainPrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "01", It.IsAny<CancellationToken>()), Times.Once);
		}

		/// <summary>
		/// The schedule is read from the live settings on every tick rather than captured at construction, which is what
		/// lets a deployment change it without a restart.
		/// </summary>
		[TestMethod]
		public async Task TheScheduleFollowsTheSettingsAsync()
		{
			DataStoreSettings settings = new DataStoreSettings { Enabled = true };
			await using TestableRebuildService service = CreateService(CreateTableService(), settings);

			Assert.AreEqual("0 1 * * *", service.ExposedCronExpression);
			Assert.AreEqual(TimeSpan.FromMinutes(15), service.ExposedJitterWindow);

			settings.RebuildCron = "0 4 * * *";
			settings.RebuildJitterSeconds = 60;

			Assert.AreEqual("0 4 * * *", service.ExposedCronExpression);
			Assert.AreEqual(TimeSpan.FromMinutes(1), service.ExposedJitterWindow);
		}

		/// <summary>
		/// The shipped default has to be a valid expression that fires in the measured traffic trough - it is validated
		/// at boot, so a typo here would crash loop every pod that has the DataStore enabled.
		/// </summary>
		[TestMethod]
		public void TheDefaultScheduleIsDailyInTheTrafficTrough()
		{
			CronSchedule schedule = CronSchedule.Parse(new DataStoreSettings().RebuildCron);

			DateTime? next = schedule.GetNextOccurrence(new DateTime(2026, 9, 1, 0, 0, 0, DateTimeKind.Utc));

			Assert.AreEqual(new DateTime(2026, 9, 1, 1, 0, 0, DateTimeKind.Utc), next, "the default is 01:00 UTC, which is inside the measured trough and lands just before the traffic ramp");
			Assert.AreEqual(new DateTime(2026, 9, 2, 1, 0, 0, DateTimeKind.Utc), schedule.GetNextOccurrence(next!.Value), "and it fires once a day");
		}

		/// <summary>
		/// Deferral ships on. That the kill switch actually reverts the behaviour is covered by the functional test
		/// TurningOffTheDeferralRebuildsOnTheCollectionPassAsync, not here.
		/// </summary>
		[TestMethod]
		public void DeferralIsOnByDefault()
		{
			Assert.IsTrue(new DataStoreSettings().DeferRebuildToSchedule);
		}

		/// <summary>
		/// The jitter has to stay well inside the interval of the schedule, otherwise it pushes a pass past the following
		/// occurrence and stretches the effective period.
		/// </summary>
		[TestMethod]
		public void TheJitterDefaultIsWellInsideADailySchedule()
		{
			Assert.IsTrue(new DataStoreSettings().RebuildJitterSeconds < TimeSpan.FromHours(1).TotalSeconds);
		}
	}
}
