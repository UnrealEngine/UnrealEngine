// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.References;

[TestClass]
[DoNotParallelize]
public class DataStoreNativeRefTests : FunctionalTestBase
{
	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task NativeRefNeedsAndDeletionSurviveRealSegmentReplayAsync(bool paged)
	{
		string root = Path.Combine(Path.GetTempPath(), "jupiter-native-ref-" + Guid.NewGuid().ToString("N"));
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:EnableForceSubmitRefBlobToBlobStore"] = "false",
			["DataStore:Enabled"] = "false",
			["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:DehydrationEnabled"] = "true",
			["DataStore:RootDir"] = root,
			["DataStore:BlockPartitions:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["CacheRef:Enabled"] = "false",
			["Redis:Enabled"] = "false",
		};
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").UseStartup<JupiterStartup>()
			.ConfigureTestServices(services => services.AddSingleton<IDataStoreObjectStore>(new InMemoryDataStoreObjectStore()))).Build());
		try
		{
			await host.StartAsync();
			IServiceProvider services = host.GetTestServer().Services;
			IRefService refs = services.GetRequiredService<IRefService>();
			IReferencesStore store = services.GetRequiredService<IReferencesStore>();
			IDataStoreTableService tables = services.GetRequiredService<IDataStoreTableService>();
			NamespaceId ns = new("test-native-ref");
			BucketId bucket = new("bucket");
			RefId key = RefId.FromName("native");
			KeyspaceId keyspace = KeyspaceId.FromNamespace(ns);
			IDataStoreTableLog log = services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, bucket.ToString());
			CbObject original = CbObject.Empty;
			BlobId originalHash = BlobId.FromBlob(original.GetView().ToArray());
			Assert.IsTrue((await refs.PutAsync(ns, bucket, key, originalHash, original)).IsComplete);
			BlobId missing = BlobId.FromBlob(new byte[] { 42 });
			CbObject replacement = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", missing.AsIoHash()));
			BlobId replacementHash = BlobId.FromBlob(replacement.GetView().ToArray());
			RefWriteResult result = await refs.PutAsync(ns, bucket, key, replacementHash, replacement, allowOverwrite: true);
			Assert.IsFalse(result.IsComplete);
			Assert.AreEqual(missing.ToString(), result.Needs.Single().ToString());
			RefRecord retained = (await store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!;
			Assert.IsTrue(retained.IsFinalized);
			Assert.AreEqual(replacementHash, retained.BlobIdentifier);
			await Assert.ThrowsExactlyAsync<ObjectHashMismatchException>(() => refs.FinalizeAsync(ns, bucket, key, originalHash));
			await log.FlushAsync();
			Assert.IsTrue(await tables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, bucket.ToString(), TimeSpan.Zero, default));
			retained = (await store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!;
			Assert.IsTrue(retained.IsFinalized);
			Assert.AreEqual(replacementHash, retained.BlobIdentifier);
			await store.DeleteAsync(ns, bucket, key);
			await log.FlushAsync();
			Assert.IsTrue(await tables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, bucket.ToString(), TimeSpan.Zero, default));
			Assert.IsNull(await store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
			Assert.AreEqual(0, await store.GetRecordsWithoutAccessTimeAsync().CountAsync());
			await store.PutAsync(ns, bucket, key, originalHash, original.GetView().ToArray(), false);
			await log.FlushAsync();
			Assert.IsTrue(await tables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, bucket.ToString(), TimeSpan.Zero, default));
			retained = (await store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!;
			Assert.IsFalse(retained.IsFinalized);
		}
		finally
		{
			await CleanupHostsAsync();
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
		}
	}
}
