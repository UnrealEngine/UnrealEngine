// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreTableOwnershipTests
{
	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	[DataRow(4)]
	[DataRow(5)]
	[DataRow(6)]
	[DataRow(7)]
	public void RoutesEveryApplicationTableSubset(int mask)
	{
		ServiceCollection services = Services(mask);
		using ServiceProvider provider = services.BuildServiceProvider();
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		AssertRoute<DataStoreRefRecord>(provider, TableType.Ref, mask);
		AssertRoute<DataStoreBlobRecord>(provider, TableType.Blob, mask);
		AssertRoute<DataStoreCidRecord>(provider, TableType.Cid, mask);
		Assert.AreSame(tables.GetLocalTableByType<DataStoreImportReceipt>(), tables.GetTableByType<DataStoreImportReceipt>());
		CollectionAssert.AreEquivalent(Enum.GetValues<TableType>(), tables.GetKnownTableTypes().ToArray());
		CollectionAssert.AreEquivalent(Enum.GetValues<TableType>().Where(t => t == TableType.ImportReceipt || (mask & (1 << (int)t)) == 0).ToArray(), tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(tables.SupportsMerging(TableType.Ref));
		Assert.IsTrue(tables.SupportsMerging(TableType.Cid));
		Assert.IsFalse(tables.SupportsMerging(TableType.Blob), "Ownership must not add unsupported merge semantics.");
		Assert.IsFalse(tables.SupportsMerging(TableType.ImportReceipt));
		Assert.IsFalse(tables.SupportsMerging((TableType)100));
		Assert.AreEqual(0, tables.GetPendingRebuilds().Count());
		Assert.AreEqual(0, tables.GetPendingMaintenance().Count());
	}

	private static void AssertRoute<T>(ServiceProvider provider, TableType type, int mask) where T : struct, IDataStoreTableObject<T>
	{
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		Assert.IsNull(provider.GetService<IDataStoreTable<T>>());
		if ((mask & (1 << (int)type)) != 0)
		{
			Assert.IsFalse(tables.IsLocal(type));
			Assert.ThrowsExactly<NotSupportedException>(() => tables.RequireLocal(type));
			Assert.IsInstanceOfType<RemoteDataStoreTable<T>>(tables.GetTableByType<T>());
			Assert.AreSame(tables.GetTableByType<T>(), tables.GetTableByType<T>());
			Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<T>());
		}
		else
		{
			Assert.IsTrue(tables.IsLocal(type));
			tables.RequireLocal(type);
			Assert.AreSame(tables.GetLocalTableByType<T>(), tables.GetTableByType<T>());
		}
	}

	[TestMethod]
	public void RemoteTablesRequireAnEndpointAtConstruction()
	{
		ServiceCollection services = Services(1 << (int)TableType.Blob);
		services.Configure<DataStoreSettings>(settings => settings.RemoteEndpoint = null);
		using ServiceProvider provider = services.BuildServiceProvider();
		InvalidOperationException exception = Assert.ThrowsExactly<InvalidOperationException>(() => provider.GetRequiredService<IDataStoreTableService>());
		StringAssert.Contains(exception.Message, "RemoteEndpoint", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(null)]
	[DataRow("relative/endpoint")]
	[DataRow("ftp://unused/")]
	public void DisabledDataStoreIgnoresRemoteOwnershipAndEndpoint(string? endpoint)
	{
		ServiceCollection services = Services(7);
		services.Configure<DataStoreSettings>(settings =>
		{
			settings.Enabled = false;
			settings.RemoteEndpoint = endpoint == null ? null : new Uri(endpoint, UriKind.RelativeOrAbsolute);
			settings.RefMergeWritesEnabled = false;
			settings.RemoteTables.Add(TableType.ImportReceipt);
			settings.RemoteTables.Add((TableType)100);
		});
		services.AddSingleton(Mock.Of<IHttpClientFactory>(MockBehavior.Strict));
		using ServiceProvider provider = services.BuildServiceProvider();
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		CollectionAssert.AreEquivalent(Enum.GetValues<TableType>(), tables.GetLocalTableTypes().ToArray());
		AssertRoute<DataStoreRefRecord>(provider, TableType.Ref, 0);
		AssertRoute<DataStoreBlobRecord>(provider, TableType.Blob, 0);
		AssertRoute<DataStoreCidRecord>(provider, TableType.Cid, 0);
		Assert.HasCount(5, provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RemoteTables);
	}

	[TestMethod]
	public void RejectsRemoteReceiptsAndUnknownTables()
	{
		DataStoreSettings settings = new DataStoreSettings { Enabled = true };
		IOptionsMonitor<DataStoreSettings> monitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
		ServiceCollection services = Services(0);
		services.AddSingleton(monitor);
		using ServiceProvider provider = services.BuildServiceProvider();
		settings.RemoteTables.Add(TableType.ImportReceipt);
		Assert.ThrowsExactly<InvalidOperationException>(() => new DataStoreTableService(provider));
		settings.RemoteTables.Clear();
		settings.RemoteTables.Add((TableType)100);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new DataStoreTableService(provider));
		settings.RemoteTables.Clear();
		DataStoreTableService tables = new DataStoreTableService(provider);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => tables.RequireLocal((TableType)100));
	}

	[TestMethod]
	public void OwnershipIsUnaffectedBySettingsMutationOrReload()
	{
		DataStoreSettings settings = new DataStoreSettings { Enabled = true, RemoteEndpoint = new Uri("http://datastore/"), RefMergeWritesEnabled = true };
		settings.RemoteTables.Add(TableType.Ref);
		Mock<IOptionsMonitor<DataStoreSettings>> monitor = new Mock<IOptionsMonitor<DataStoreSettings>>();
		monitor.SetupGet(m => m.CurrentValue).Returns(settings);
		ServiceCollection services = Services(0);
		services.AddSingleton(monitor.Object);
		using ServiceProvider provider = services.BuildServiceProvider();
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		IDataStoreTable<DataStoreRefRecord> remote = tables.GetTableByType<DataStoreRefRecord>();
		settings.RemoteTables.Clear();
		settings.RemoteTables.Add(TableType.Cid);
		monitor.SetupGet(m => m.CurrentValue).Returns(new DataStoreSettings());
		Assert.IsFalse(tables.IsLocal(TableType.Ref));
		Assert.IsTrue(tables.IsLocal(TableType.Cid));
		Assert.IsTrue(tables.IsLocal(TableType.ImportReceipt));
		Assert.AreSame(remote, tables.GetTableByType<DataStoreRefRecord>());
		Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<DataStoreRefRecord>());
	}

	[TestMethod]
	public async Task RawMergeUsesRemoteSchemaWithoutConstructingLocalEngineAsync()
	{
		ServiceCollection services = Services(1 << (int)TableType.Cid);
		KeyspaceId keyspace = new KeyspaceId("pool");
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		DataStoreCidRecord record = new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 1 }));
		int merges = 0;
		services.AddHttpClient("DataStore").ConfigurePrimaryHttpMessageHandler(() => new Handler(async (request, token) =>
		{
			merges++;
			Assert.AreEqual(HttpMethod.Post, request.Method);
			Assert.AreEqual("/api/v2/datastore/cid/pool/ab/merge", request.RequestUri!.AbsolutePath);
			DataStoreMergeRequest model = CbSerializer.Deserialize<DataStoreMergeRequest>(await request.Content!.ReadAsByteArrayAsync(token));
			Assert.HasCount(1, model.Records);
			Assert.AreEqual(Convert.ToHexStringLower(key.ToByteArray()), model.Records[0].Key);
			CollectionAssert.AreEqual(DataStoreCidRecord.Serialize(record), model.Records[0].Payload.ToArray());
			ByteArrayContent content = new ByteArrayContent(CbSerializer.Serialize(new DataStoreMergeResponse { Changed = new[] { true } }).GetView().ToArray());
			content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
		}));
		using ServiceProvider provider = services.BuildServiceProvider();
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		List<DataStoreMergeOutcome> outcomes = new();
		await tables.MergeAsync(TableType.Cid, keyspace, "ab", [(key, DataStoreCidRecord.Serialize(record))], outcomes.Add, null, default);
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.Changed }, outcomes);
		Assert.AreEqual(1, merges);
		Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<DataStoreCidRecord>());
	}

	[TestMethod]
	[DataRow("http")]
	[DataRow("response")]
	[DataRow("caller")]
	[DataRow("callback")]
	public async Task RemoteBatchDoesNotRetryOtherFailuresAsync(string failure)
	{
		ServiceCollection services = Services(1 << (int)TableType.Cid);
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		byte[] payload = DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 1 })));
		using CancellationTokenSource cancellation = new();
		int requests = 0;
		services.AddHttpClient("DataStore").ConfigurePrimaryHttpMessageHandler(() => new Handler(async (_, token) =>
		{
			requests++;
			if (failure == "http")
			{
				throw new HttpRequestException("Request failed.");
			}
			if (failure == "caller")
			{
				await cancellation.CancelAsync();
				token.ThrowIfCancellationRequested();
			}
			ByteArrayContent content = new(CbSerializer.Serialize(new DataStoreMergeResponse
			{
				Changed = failure == "response" ? new[] { true } : new[] { true, true },
			}).GetView().ToArray());
			content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
		}));
		using ServiceProvider provider = services.BuildServiceProvider();
		IDataStoreTableService tables = provider.GetRequiredService<IDataStoreTableService>();
		int acknowledgements = 0;
		Task MergeAsync() => tables.MergeAsync(TableType.Cid, new KeyspaceId("pool"), "ab", [(key, payload), (key, payload)], _ =>
		{
			acknowledgements++;
			throw new OperationCanceledException("Callback failed.");
		}, null, cancellation.Token);
		if (failure is "caller" or "callback")
		{
			await Assert.ThrowsAsync<OperationCanceledException>(MergeAsync);
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(MergeAsync);
		}
		Assert.AreEqual(1, requests);
		Assert.AreEqual(failure == "callback" ? 1 : 0, acknowledgements);
	}

	private static ServiceCollection Services(int mask)
	{
		ServiceCollection services = new ServiceCollection();
		services.AddLogging();
		services.Configure<DataStoreSettings>(settings =>
		{
			settings.Enabled = true;
			settings.RemoteTables.AddRange(Enum.GetValues<TableType>().Where(t => t != TableType.ImportReceipt && (mask & (1 << (int)t)) != 0));
			settings.RemoteEndpoint = mask == 0 ? null : new Uri("http://datastore/");
			settings.RefMergeWritesEnabled = true;
		});
		services.AddHttpClient("DataStore");
		services.AddSingleton(Mock.Of<IServiceCredentials>());
		services.AddSingleton<IDataStoreTableService, DataStoreTableService>();
		services.AddSingleton(Mock.Of<IDataStoreTableLogService>(MockBehavior.Strict));
		services.AddSingleton(TracerProvider.Default.GetTracer("table-ownership-tests"));
		return services;
	}

	private sealed class Handler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> send) : HttpMessageHandler
	{
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => send(request, cancellationToken);
	}
}
