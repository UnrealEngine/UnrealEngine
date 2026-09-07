// Copyright Epic Games, Inc. All Rights Reserved.

using System;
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

		private static PendingRebuild Pending(string prefix, int segments = 1, TableType type = TableType.Blob)
		{
			return new PendingRebuild(type, new KeyspaceId("test"), prefix, segments, DateTime.UtcNow.AddHours(-2));
		}

		private static TestableRebuildService CreateService(Mock<IDataStoreTableService> tableService, DataStoreSettings? settings = null)
		{
			settings ??= new DataStoreSettings { Enabled = true };
			IOptionsMonitor<DataStoreSettings> settingsMonitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
			IServiceProvider provider = Mock.Of<IServiceProvider>(p => p.GetService(typeof(IDataStoreTableService)) == tableService.Object);

			return new TestableRebuildService(provider, settingsMonitor);
		}

		private static Mock<IDataStoreTableService> CreateTableService(params PendingRebuild[] pending)
		{
			Mock<IDataStoreTableService> tableService = new Mock<IDataStoreTableService>();
			tableService.Setup(s => s.GetPendingRebuilds()).Returns(pending);
			tableService.Setup(s => s.GetTableTypes()).Returns(new[] { TableType.Blob, TableType.Cid, TableType.Ref });
			tableService
				.Setup(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(true);
			return tableService;
		}

		[TestMethod]
		public async Task ThePassRebuildsEveryPendingPartition()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));
			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Exactly(3));
		}

		/// <summary>
		/// Partitions with nothing pending are never touched. The whole point of deferring is that a partition replays
		/// its log once a day rather than every fifteen minutes, so a pass that rebuilt everything it walked would put
		/// the cost straight back.
		/// </summary>
		[TestMethod]
		public async Task ThePassOnlyTouchesPartitionsThatOweARebuild()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService();
			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		/// <summary>
		/// One unreadable partition must not abandon every partition after it. The pass runs fleet wide once a day, so a
		/// throw that escaped would leave most of the fleet unrebuilt for a full day rather than just the bad one.
		/// </summary>
		[TestMethod]
		public async Task AFailingPartitionDoesNotAbandonTheRestOfThePass()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));
			tableService
				.Setup(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "01", It.IsAny<CancellationToken>()))
				.ThrowsAsync(new InvalidOperationException("this partition cannot be rebuilt"));

			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), "02", It.IsAny<CancellationToken>()), Times.Once);
		}

		/// <summary>
		/// The pass is expected to outlast the pod drain budget, so cancellation is checked between partitions. That
		/// makes a drain cost the partition in flight instead of the rest of the pass, and is why the pass itself does
		/// not have to be shortened to fit the budget.
		/// </summary>
		[TestMethod]
		public async Task CancellationStopsThePassBetweenPartitions()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"), Pending("01"), Pending("02"));

			int rebuilt = 0;
			tableService
				.Setup(s => s.RebuildPrefixIfPendingAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					rebuilt++;
					cancellation.Cancel();
					return true;
				});

			await using TestableRebuildService service = CreateService(tableService);

			await service.OnRunAsync(cancellation.Token);

			Assert.AreEqual(1, rebuilt, "the pass should have stopped at the first partition that saw the token cancelled");
		}

		[TestMethod]
		public async Task ADisabledDataStoreRunsNoPass()
		{
			Mock<IDataStoreTableService> tableService = CreateTableService(Pending("00"));
			await using TestableRebuildService service = CreateService(tableService, new DataStoreSettings { Enabled = false });

			await service.OnRunAsync(CancellationToken.None);

			tableService.Verify(s => s.GetPendingRebuilds(), Times.Never);
		}

		/// <summary>
		/// The schedule is read from the live settings on every tick rather than captured at construction, which is what
		/// lets a deployment change it without a restart.
		/// </summary>
		[TestMethod]
		public async Task TheScheduleFollowsTheSettings()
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
