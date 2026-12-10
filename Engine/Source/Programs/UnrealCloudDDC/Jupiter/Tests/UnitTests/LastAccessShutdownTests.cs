// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class LastAccessShutdownTests
	{
		[TestMethod]
		public async Task ShutdownSkipsDeletedReferencesAndFlushesTheRestAsync()
		{
			NamespaceId ns = new NamespaceId("test");
			BucketId bucket = new BucketId("bucket");
			RefId deleted = RefId.FromName("deleted");
			RefId live = RefId.FromName("live");
			DateTime accessTime = DateTime.UtcNow;
			Mock<ILastAccessCache<LastAccessRecord>> cache = new Mock<ILastAccessCache<LastAccessRecord>>();
			cache.Setup(c => c.GetLastAccessedRecords()).ReturnsAsync(new List<(LastAccessRecord, DateTime)>
			{
				(new LastAccessRecord(ns, bucket, deleted), accessTime),
				(new LastAccessRecord(ns, bucket, live), accessTime),
			});
			Mock<IReferencesStore> store = new Mock<IReferencesStore>();
			store.Setup(s => s.UpdateLastAccessTimeAsync(ns, bucket, deleted, accessTime, It.IsAny<CancellationToken>()))
				.ThrowsAsync(new RefNotFoundException(ns, bucket, deleted));
			store.Setup(s => s.UpdateLastAccessTimeAsync(ns, bucket, live, accessTime, It.IsAny<CancellationToken>()))
				.Returns(Task.CompletedTask);
			INamespacePolicyResolver policies = Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(ns) == new NamespacePolicy { LastAccessTracking = true });
			using LastAccessServiceReferences service = new LastAccessServiceReferences(
				Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(m => m.CurrentValue == new UnrealCloudDDCSettings()),
				cache.Object, store.Object, new LastAccessPolicy(
					Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(m => m.CurrentValue == new UnrealCloudDDCSettings()),
					Mock.Of<IOptionsMonitor<GCSettings>>(m => m.CurrentValue == new GCSettings()), policies), TracerProvider.Default.GetTracer("test"), NullLogger<LastAccessServiceReferences>.Instance);

			await service.StopAsync(CancellationToken.None);

			store.Verify(s => s.UpdateLastAccessTimeAsync(ns, bucket, live, accessTime, It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public async Task ShutdownDoesNotTakeAFinalSnapshotOrFlushQueuedRecordsAsync()
		{
			NamespaceId ns = new NamespaceId("test");
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Mock<ILastAccessCache<LastAccessRecord>> cache = new Mock<ILastAccessCache<LastAccessRecord>>();
			cache.SetupSequence(c => c.GetLastAccessedRecords())
				.Returns(() =>
				{
					started.SetResult();
					return Task.FromResult(new List<(LastAccessRecord, DateTime)>());
				})
				.ReturnsAsync(new List<(LastAccessRecord, DateTime)> { (new LastAccessRecord(ns, new BucketId("bucket"), RefId.FromName("queued")), DateTime.Now) });
			Mock<IReferencesStore> store = new Mock<IReferencesStore>();
			IOptionsMonitor<UnrealCloudDDCSettings> settings = Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(m => m.CurrentValue == new UnrealCloudDDCSettings());
			LastAccessPolicy policy = new LastAccessPolicy(settings,
				Mock.Of<IOptionsMonitor<GCSettings>>(m => m.CurrentValue == new GCSettings()),
				Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(ns) == new NamespacePolicy()));
			using Meter meter = new Meter("last-access-shutdown-test");
			using LastAccessBackgroundService service = new LastAccessBackgroundService(settings, cache.Object, store.Object, policy, meter,
				TracerProvider.Default.GetTracer("test"), NullLogger<LastAccessBackgroundService>.Instance);
			await service.StartAsync(CancellationToken.None);
			await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			cache.Verify(c => c.GetLastAccessedRecords(), Times.Once);
			store.Verify(s => s.UpdateLastAccessTimeAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<DateTime>(), It.IsAny<CancellationToken>()), Times.Never);
			Assert.IsFalse(service.Running);
		}
	}
}
