// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoMigrationTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("galileo-migration");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = new RefId(new string('1', 40));
	private static readonly BlobId s_blob = new BlobId(new byte[20]);
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task ReferenceRepairDoesNotDelayResponseAsync(bool mismatch, bool failRepair)
	{
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoReferencesStore> logger = new RepairLogger<GalileoReferencesStore>();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>();
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>();
		byte[] payload = [1, 2, 3];
		byte[]? repairPayload = null;
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, payload, s_blob, true);
		TaskCompletionSource<RefRecord> comparison = new TaskCompletionSource<RefRecord>(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(record);
		datastore.Setup(s => s.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).Returns(comparison.Task);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, true, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, BucketId bucket, RefId key, BlobId blob, byte[] bytes, bool finalized, bool overwrite, CancellationToken token) =>
			{
				repairPayload = bytes;
				return repair.Run(token);
			});
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(), logger);
		using CancellationTokenSource request = new CancellationTokenSource();

		Task<RefRecord> read = store.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, request.Token);
		Assert.IsFalse(read.IsCompleted, "The comparison read must still be awaited.");
		if (mismatch)
		{
			comparison.SetResult(new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, new BlobId(new string('2', 40)), false));
		}
		else
		{
			comparison.SetException(new RefNotFoundException(s_namespace, s_bucket, s_ref));
		}

		try
		{
			Assert.AreSame(record, await read.WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled, "Repair must be independent of request cancellation.");
			Assert.IsNotNull(repairPayload);
			Assert.AreNotSame(payload, repairPayload);
			payload[0] = 9;
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, repairPayload);
			Assert.IsFalse(logger.Completed.Task.IsCompleted, "The response must precede repair completion.");
		}
		finally
		{
			repair.Release();
		}

		Assert.AreEqual(failRepair ? LogLevel.Error : LogLevel.Information, await logger.Completed.Task.WaitAsync(s_timeout));
		datastore.Verify(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, true, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlobRepairDoesNotDelayResponseAsync(bool failRepair)
	{
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoBlobIndex> logger = new RepairLogger<GalileoBlobIndex>();
		Mock<IBlobIndex> scylla = new Mock<IBlobIndex>();
		Mock<IBlobIndex> datastore = new Mock<IBlobIndex>();
		const string region = "other-region";
		scylla.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, region, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		datastore.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, region, It.IsAny<CancellationToken>())).ReturnsAsync(false);
		datastore.Setup(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 0, region, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, BlobId blob, ulong rawSize, string? requestedRegion, CancellationToken token) => repair.Run(token));
		GalileoBlobIndex store = new GalileoBlobIndex(scylla.Object, datastore.Object, Settings(), logger);
		using CancellationTokenSource request = new CancellationTokenSource();

		try
		{
			Assert.IsTrue(await store.BlobExistsInRegionAsync(s_namespace, s_blob, region, request.Token).WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsFalse(logger.Completed.Task.IsCompleted);
		}
		finally
		{
			repair.Release();
		}

		Assert.AreEqual(failRepair ? LogLevel.Error : LogLevel.Information, await logger.Completed.Task.WaitAsync(s_timeout));
		datastore.Verify(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 0, region, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentIdRepairDoesNotDelayResponseAsync(bool failRepair)
	{
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoContentIdStore> logger = new RepairLogger<GalileoContentIdStore>();
		Mock<IContentIdStore> scylla = new Mock<IContentIdStore>();
		Mock<IContentIdStore> datastore = new Mock<IContentIdStore>();
		ContentId contentId = new ContentId(new byte[20]);
		BlobId[] blobs = [s_blob];
		TaskCompletionSource mappingsAvailable = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.ResolveAsync(s_namespace, contentId, true, It.IsAny<CancellationToken>())).ReturnsAsync(blobs);
		datastore.Setup(s => s.ResolveAsync(s_namespace, contentId, true, It.IsAny<CancellationToken>())).ReturnsAsync((BlobId[]?)null);
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => GetMappingsAsync(mappingsAvailable.Task, blobs, token));
		datastore.Setup(s => s.PutAsync(s_namespace, contentId, blobs, 123, 0, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, BlobId[] referencedBlobs, ulong compressedSize, ulong rawSize, CancellationToken token) => repair.Run(token));
		datastore.Setup(s => s.PutAsync(s_namespace, contentId, blobs, 456, 0, It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		GalileoContentIdStore store = new GalileoContentIdStore(scylla.Object, datastore.Object, Settings(), logger);
		using CancellationTokenSource request = new CancellationTokenSource();

		try
		{
			Assert.AreSame(blobs, await store.ResolveAsync(s_namespace, contentId, true, request.Token).WaitAsync(s_timeout));
			await request.CancelAsync();
			mappingsAvailable.SetResult();
			await repair.Started.Task.WaitAsync(s_timeout);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsFalse(logger.Completed.Task.IsCompleted);
		}
		finally
		{
			mappingsAvailable.TrySetResult();
			repair.Release();
		}

		Assert.AreEqual(failRepair ? LogLevel.Error : LogLevel.Information, await logger.Completed.Task.WaitAsync(s_timeout));
		scylla.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, CancellationToken.None), Times.Once);
		datastore.Verify(s => s.PutAsync(s_namespace, contentId, blobs, 123, 0, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(s => s.PutAsync(s_namespace, contentId, blobs, 456, 0, CancellationToken.None), failRepair ? Times.Never() : Times.Once());
	}

	[TestMethod]
	public async Task IncompleteReferenceStateDoesNotTriggerRepairAsync()
	{
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>();
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, true);
		scylla.Setup(s => s.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(record);
		datastore.Setup(s => s.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
			.ThrowsAsync(new Jupiter.DataStore.PartitionStateIncompleteException(Jupiter.DataStore.TableType.Ref, new Jupiter.DataStore.KeyspaceId("test"), "prefix"));
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(), new RepairLogger<GalileoReferencesStore>());

		Assert.AreSame(record, await store.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		datastore.Verify(s => s.GetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()), Times.Once);
		datastore.VerifyNoOtherCalls();
	}

	private static IOptionsMonitor<GalileoSettings> Settings()
	{
		return Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { Repair = true, WriteOnly = false });
	}

	private static async IAsyncEnumerable<ContentIdMapping> GetMappingsAsync(Task available, BlobId[] blobs, [EnumeratorCancellation] CancellationToken cancellationToken)
	{
		await available.WaitAsync(cancellationToken);
		cancellationToken.ThrowIfCancellationRequested();
		yield return new ContentIdMapping(123, blobs);
		yield return new ContentIdMapping(456, blobs);
	}

	private sealed class AmbientRequest : IDisposable
	{
		public HttpContextAccessor Accessor { get; } = new();
		public HttpContext Context { get; } = new DefaultHttpContext();

		public AmbientRequest()
		{
			Accessor.HttpContext = Context;
		}

		public void Dispose() => Accessor.HttpContext = null;
	}

	private sealed class BlockingRepair : IDisposable
	{
		private readonly ManualResetEventSlim _release = new ManualResetEventSlim();
		private readonly bool _fail;

		public BlockingRepair(bool fail)
		{
			_fail = fail;
		}

		public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public CancellationToken Token { get; private set; }
		public HttpContext? HttpContext { get; private set; }

		public Task Run(CancellationToken token)
		{
			Token = token;
			HttpContext = new HttpContextAccessor().HttpContext;
			Started.TrySetResult();
			// Block before returning a Task to cover synchronous work in DataStore writes too.
			if (!_release.Wait(s_timeout, CancellationToken.None))
			{
				throw new TimeoutException("The request waited for the repair.");
			}
			token.ThrowIfCancellationRequested();
			return _fail ? Task.FromException(new InvalidOperationException("Repair failed")) : Task.CompletedTask;
		}

		public void Release() => _release.Set();
		public void Dispose() => _release.Dispose();
	}

	private sealed class RepairLogger<T> : ILogger<T>
	{
		public TaskCompletionSource<LogLevel> Completed { get; } = new TaskCompletionSource<LogLevel>(TaskCreationOptions.RunContinuationsAsynchronously);

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			if (logLevel == LogLevel.Information || logLevel == LogLevel.Error)
			{
				Completed.TrySetResult(logLevel);
			}
		}
	}
}
