// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.References;

/// <summary>Exercises Ref paging through the public store and the production hydration and rebuild paths.</summary>
[TestClass]
[DoNotParallelize]
public class DataStorePagedRebuildTests : DataStoreRebuildTests
{
	protected override bool BlockEnabled => true;
	protected override bool PagePayloads => true;

	[TestMethod]
	public async Task MetadataReadsStayColdAndFullReadsSurviveRehydrationAsync()
	{
		RefId key = RefId.FromName("pagedMetadata");
		await SubmitReferenceAsync(key, "paged reference");
		await RehydrateAsync();
		BlockPayloadStorage storage = Server.Services.GetRequiredService<BlockPayloadStorage>();
		BlockPayloadPagingSettings paging = Server.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.BlockPartitions.PayloadPaging;
		Assert.AreEqual(0L, paging.MaxDiskBytes);
		Assert.AreEqual(8L * 1024 * 1024 * 1024, paging.MaxResidentBytes);
		IReferencesStore refs = Server.Services.GetRequiredService<IReferencesStore>();
		NamespaceId ns = new("test-namespace-datastore-rebuild");
		BucketId bucket = new("bucket");
		int reads = 0;
		storage.BeforeRead = () => Interlocked.Increment(ref reads);
		try
		{
			RefRecord? metadata = await refs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None);
			Assert.IsNotNull(metadata);
			Assert.IsNull(metadata.InlinePayload);
			Assert.IsTrue(metadata.IsFinalized);
			Assert.AreEqual(0, reads);
			Assert.AreEqual(0L, storage.Statistics.ResidentBytes);
			RefRecord? full = await refs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
			Assert.IsNotNull(full);
			Assert.AreEqual(metadata.BlobIdentifier, full.BlobIdentifier);
			Assert.IsNotNull(full.InlinePayload);
			Assert.IsTrue(reads > 0);
			await VerifyReferenceAsync(key, "paged reference");
			await RehydrateAsync();
			await VerifyReferenceAsync(key, "paged reference");
		}
		finally
		{
			storage.BeforeRead = null;
		}
	}

	[TestMethod]
	public async Task MissingServingFileIsUnavailableWhileMetadataRemainsReadableAsync()
	{
		RefId key = RefId.FromName("missingPage");
		await SubmitReferenceAsync(key, "known reference");
		await RehydrateAsync();
		DataStoreSettings settings = Server.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue;
		string[] files = Directory.GetFiles(settings.BlockPartitions.PayloadPaging.RootDir, "*.payload", SearchOption.AllDirectories);
		Assert.IsTrue(files.Any());
		foreach (string file in files)
		{
			File.Delete(file);
		}
		IReferencesStore refs = Server.Services.GetRequiredService<IReferencesStore>();
		NamespaceId ns = new("test-namespace-datastore-rebuild");
		BucketId bucket = new("bucket");
		RefRecord? metadata = await refs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(metadata);
		Assert.IsTrue(metadata.IsFinalized);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => refs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
	}

	private async Task RehydrateAsync()
	{
		await FlushLogAsync();
		IDataStoreTableService tables = Server.Services.GetRequiredService<IDataStoreTableService>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(new NamespaceId("test-namespace-datastore-rebuild"));
		Assert.IsTrue(await tables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, "bucket", TimeSpan.Zero, CancellationToken.None));
		// Hydration leaves serving payloads on disk without warming the foreground cache.
		await tables.HydratePrefixAsync(TableType.Ref, keyspace, "bucket", CancellationToken.None);
	}
}
