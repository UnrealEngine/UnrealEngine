// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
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
				cache.Object, store.Object, policies, TracerProvider.Default.GetTracer("test"), NullLogger<LastAccessServiceReferences>.Instance);

			await service.StopAsync(CancellationToken.None);

			store.Verify(s => s.UpdateLastAccessTimeAsync(ns, bucket, live, accessTime, It.IsAny<CancellationToken>()), Times.Once);
		}
	}
}
