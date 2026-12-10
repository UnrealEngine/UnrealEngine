// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class RemoteDataStoreTableTests
{
	private static readonly KeyspaceId s_keyspace = new KeyspaceId("pool");
	private static readonly DataStorePartitionKey s_key = new DataStorePartitionKey(new byte[20]);
	private static readonly DataStoreCidRecord s_record = new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 1, 2, 3 })) { Weight = 5 };

	[TestMethod]
	public async Task RequestsPreserveNativeBytesAndRefreshCredentialsAsync()
	{
		int calls = 0;
		TrackingContent? responseContent = null;
		using Handler handler = new Handler(async (request, token) =>
		{
			calls++;
			Assert.AreEqual("Bearer", request.Headers.Authorization!.Scheme);
			Assert.AreEqual("application/x-ue-cb, application/problem+json", request.Headers.Accept.ToString());
			Assert.AreEqual("token-" + calls, request.Headers.Authorization.Parameter);
			Assert.AreEqual("application/x-ue-cb", request.Content!.Headers.ContentType!.MediaType);
			byte[] bytes = await request.Content.ReadAsByteArrayAsync(token);
			DataStorePutRequest model = CbSerializer.Deserialize<DataStorePutRequest>(bytes);
			CollectionAssert.AreEqual(DataStoreCidRecord.Serialize(s_record), model.Payload.ToArray());
			Assert.IsFalse(model.IsFinalized);
			Assert.AreEqual("/base/api/v2/datastore/cid/pool/ab/" + new string('0', 40), request.RequestUri!.AbsolutePath);
			responseContent = new TrackingContent(Array.Empty<byte>());
			return new HttpResponseMessage(HttpStatusCode.NoContent) { Content = responseContent };
		});
		int tokens = 0;
		Mock<IServiceCredentials> credentials = new Mock<IServiceCredentials>();
		credentials.Setup(c => c.GetTokenAsync(It.IsAny<CancellationToken>())).Returns(() => Task.FromResult<string?>("token-" + ++tokens));
		credentials.Setup(c => c.GetAuthenticationScheme()).Returns("Bearer");
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler, credentials.Object);
		await table.InsertAsync(s_keyspace, "ab", s_key, s_record, false, default);
		Assert.IsTrue(responseContent!.Disposed);
		await table.InsertAsync(s_keyspace, "ab", s_key, s_record, false, default);
		Assert.IsTrue(responseContent!.Disposed);
		Assert.AreEqual(2, tokens);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ReadsPreserveProjectionAndPhysicalFinalizationAsync(bool payload, bool refresh)
	{
		byte[] native = DataStoreCidRecord.Serialize(s_record);
		DataStoreRecordResponse model = payload
			? new DataStoreRecordResponse { Payload = native, IsFinalized = false, SerializedLength = native.Length }
			: new DataStoreRecordResponse { Header = native, IsFinalized = false, SerializedLength = native.Length };
		using Handler handler = new Handler((request, _) =>
		{
			StringAssert.Contains(request.RequestUri!.Query, "consistentRead=True", StringComparison.Ordinal);
			StringAssert.Contains(request.RequestUri.Query, "throwOnIncompleteState=True", StringComparison.Ordinal);
			StringAssert.Contains(request.RequestUri.Query, $"includePayload={payload}", StringComparison.Ordinal);
			StringAssert.Contains(request.RequestUri.Query, $"refresh={refresh}", StringComparison.Ordinal);
			return Task.FromResult(ModelResponse(model));
		});
		DataStoreRecordView view = await Table(handler).FindAsync(s_keyspace, "ab", s_key, true, true, payload, refresh);
		Assert.IsTrue(view.Found);
		Assert.IsFalse(view.IsFinalized);
		Assert.AreEqual(native.Length, view.SerializedLength);
		Assert.AreEqual(payload, view.Payload != null);
		CollectionAssert.AreEqual(native, payload ? view.Payload : view.Header.ToArray());
	}

	[TestMethod]
	[DataRow("record_not_found", true)]
	[DataRow("unknown_table", false)]
	[DataRow("", false)]
	public async Task OnlyExplicitRecordMissesReturnMissingAsync(string type, bool missing)
	{
		using Handler handler = new Handler((_, _) => Task.FromResult(Problem(HttpStatusCode.NotFound, type)));
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler);
		if (missing)
		{
			Assert.IsFalse((await table.FindAsync(s_keyspace, "ab", s_key)).Found);
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.FindAsync(s_keyspace, "ab", s_key));
		}
	}

	[TestMethod]
	public async Task NativeReadFailuresKeepTheirMeaningAsync()
	{
		string type = "incomplete_state";
		using Handler handler = new Handler((_, _) => Task.FromResult(Problem(HttpStatusCode.ServiceUnavailable, type)));
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler);
		PartitionStateIncompleteException incomplete = await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => table.FindAsync(s_keyspace, "ab", s_key));
		Assert.AreEqual(s_keyspace, incomplete.Keyspace);
		Assert.AreEqual(TableType.Cid, incomplete.TableType);
		type = "admission_overload";
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => table.FindAsync(s_keyspace, "ab", s_key));
	}

	[TestMethod]
	[DataRow("record_not_found", true)]
	[DataRow("unknown_table", false)]
	[DataRow("", false)]
	public async Task RefreshOnlyReportsMissingForExplicitRecordMissesAsync(string type, bool missing)
	{
		using Handler handler = new Handler((_, _) => Task.FromResult(Problem(HttpStatusCode.NotFound, type)));
		Task<bool> refresh = Table(handler).EnsureRefreshAsync(s_keyspace, "ab", s_key, true, default);
		if (missing)
		{
			Assert.IsFalse(await refresh);
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => refresh);
		}
	}

	[TestMethod]
	[DataRow("insert")]
	[DataRow("delete")]
	[DataRow("refresh")]
	[DataRow("merge")]
	public async Task MutationFailuresAreNotAutomaticallyRetriedAsync(string operation)
	{
		int calls = 0;
		TrackingContent? content = null;
		using Handler handler = new Handler((_, _) =>
		{
			calls++;
			content = new TrackingContent(Encoding.UTF8.GetBytes("upstream unavailable"));
			return Task.FromResult(new HttpResponseMessage(HttpStatusCode.BadGateway) { Content = content });
		});
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler);
		Task mutation = operation switch
		{
			"insert" => table.InsertAsync(s_keyspace, "ab", s_key, s_record, true, default),
			"delete" => table.DeleteAsync(s_keyspace, "ab", s_key, default),
			"refresh" => table.EnsureRefreshAsync(s_keyspace, "ab", s_key, true, default),
			_ => table.MergeAsync(s_keyspace, "ab", s_key, s_record, default),
		};
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => mutation);
		Assert.AreEqual(1, calls);
		Assert.IsTrue(content!.Disposed);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task MalformedSuccessfulResponsesFailAsync(int shape)
	{
		DataStoreRecordResponse model = shape switch
		{
			0 => new DataStoreRecordResponse { IsFinalized = true, SerializedLength = 0 },
			1 => new DataStoreRecordResponse { IsFinalized = true, SerializedLength = 24, Payload = new byte[] { 1 } },
			_ => new DataStoreRecordResponse { IsFinalized = true, SerializedLength = 1, Payload = new byte[] { 1 }, Header = new byte[] { 1 } },
		};
		using Handler handler = new Handler((_, _) => Task.FromResult(ModelResponse(model)));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).FindAsync(s_keyspace, "ab", s_key));
	}

	[TestMethod]
	public async Task JsonSuccessResponseIsRejectedAsync()
	{
		DataStoreRecordResponse model = new DataStoreRecordResponse { Payload = DataStoreCidRecord.Serialize(s_record), IsFinalized = true, SerializedLength = DataStoreCidRecord.SerializedLength };
		using Handler handler = new Handler((_, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
		{
			Content = new StringContent(JsonSerializer.Serialize(model), Encoding.UTF8, "application/json"),
		}));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).FindAsync(s_keyspace, "ab", s_key));
	}

	[TestMethod]
	public async Task CompactBinaryRequiresStorageMetadataAsync()
	{
		CbWriter writer = new CbWriter();
		writer.BeginObject();
		writer.WriteBinary("payload", DataStoreCidRecord.Serialize(s_record));
		writer.WriteInteger("serializedLength", DataStoreCidRecord.SerializedLength);
		writer.EndObject();
		using Handler handler = new Handler((_, _) =>
		{
			ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
			content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
			return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = content });
		});
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).FindAsync(s_keyspace, "ab", s_key));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DeadlineAndCancellationCoverResponseBodyAsync(bool cancelCaller)
	{
		BlockingContent content = new BlockingContent();
		using Handler handler = new Handler((_, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = content }));
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler, timeout: cancelCaller ? TimeSpan.FromSeconds(10) : TimeSpan.FromSeconds(1));
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		Task<DataStoreRecordView> pending = table.FindAsync(s_keyspace, "ab", s_key, cancellationToken: cancellation.Token);
		try
		{
			await content.Entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			if (cancelCaller)
			{
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => pending.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			else
			{
				RemoteServiceException exception = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => pending.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.IsInstanceOfType<OperationCanceledException>(exception.InnerException);
			}
		}
		finally
		{
			content.Release.TrySetCanceled();
		}

		Assert.IsTrue(content.Disposed);
	}

	[TestMethod]
	[DataRow(false, null, DataStoreMergeOutcome.NoOp)]
	[DataRow(true, null, DataStoreMergeOutcome.Changed)]
	[DataRow(false, false, DataStoreMergeOutcome.NoOp)]
	[DataRow(true, false, DataStoreMergeOutcome.Updated)]
	[DataRow(true, true, DataStoreMergeOutcome.Inserted)]
	public async Task MergeClassifiesNewAndLegacyResponsesAsync(bool changed, bool? inserted, DataStoreMergeOutcome expected)
	{
		using Handler handler = new((_, _) => Task.FromResult(ModelResponse(new DataStoreMergeResponse
		{
			Changed = [changed], Inserted = inserted.HasValue ? [inserted.Value] : null,
		})));
		Assert.AreEqual(expected, await Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	[DataRow(false, DataStoreMergeOutcome.NoOp)]
	[DataRow(true, DataStoreMergeOutcome.Changed)]
	public async Task MergeAcceptsLegacyResponseWithoutInsertedFieldAsync(bool changed, DataStoreMergeOutcome expected)
	{
		CbWriter writer = new();
		writer.BeginObject();
		writer.BeginArray("changed");
		writer.WriteBoolValue(changed);
		writer.EndArray();
		writer.EndObject();
		byte[] bytes = writer.ToByteArray();
		Assert.IsFalse(new CbObject(bytes)["inserted"].HasValue());
		using Handler handler = new((_, _) => Task.FromResult(CompactBinaryResponse(bytes)));
		Assert.AreEqual(expected, await Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	[DataRow("changed", false, false)]
	[DataRow("changed", false, true)]
	[DataRow("inserted", false, false)]
	[DataRow("inserted", false, true)]
	[DataRow("inserted", true, false)]
	[DataRow("inserted", true, true)]
	public async Task MergeRejectsDuplicateResultFieldsAsync(string fieldName, bool firstNull, bool secondMalformed)
	{
		CbWriter writer = new();
		writer.BeginObject();
		if (fieldName != "changed")
		{
			writer.BeginArray("changed");
			writer.WriteBoolValue(true);
			writer.EndArray();
		}
		if (firstNull)
		{
			writer.WriteNull(fieldName);
		}
		else
		{
			writer.BeginArray(fieldName);
			writer.WriteBoolValue(true);
			writer.EndArray();
		}
		writer.BeginArray(fieldName);
		if (secondMalformed)
		{
			writer.WriteIntegerValue(1);
		}
		else
		{
			writer.WriteBoolValue(false);
		}
		writer.EndArray();
		writer.EndObject();
		using Handler handler = new((_, _) => Task.FromResult(CompactBinaryResponse(writer.ToByteArray())));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	[DataRow("changed", "uniform_trailing")]
	[DataRow("inserted", "uniform_trailing")]
	[DataRow("changed", "uniform_empty")]
	[DataRow("inserted", "uniform_empty")]
	[DataRow("changed", "count_zero")]
	[DataRow("inserted", "count_zero")]
	[DataRow("changed", "count_two")]
	[DataRow("inserted", "count_two")]
	[DataRow("changed", "missing_value")]
	[DataRow("inserted", "missing_value")]
	[DataRow("changed", "extra_value")]
	[DataRow("inserted", "extra_value")]
	[DataRow("changed", "not_boolean")]
	[DataRow("inserted", "not_boolean")]
	public async Task MergeRejectsInvalidOrUnsupportedResultArraysAsync(string fieldName, string encoding)
	{
		CbWriter writer = new();
		writer.BeginObject();
		if (fieldName != "changed")
		{
			writer.BeginArray("changed");
			writer.WriteBoolValue(true);
			writer.EndArray();
		}
		byte[] payload = encoding switch
		{
			"uniform_trailing" => [3, 1, (byte)CbFieldType.BoolTrue, 0],
			"uniform_empty" => [2, 1, (byte)CbFieldType.BoolTrue],
			"count_zero" => [2, 0, (byte)CbFieldType.BoolTrue],
			"count_two" => [2, 2, (byte)CbFieldType.BoolTrue],
			"missing_value" => [1, 1],
			"extra_value" => [3, 1, (byte)CbFieldType.BoolTrue, (byte)CbFieldType.BoolFalse],
			"not_boolean" => [3, 1, (byte)CbFieldType.IntegerPositive, 1],
			_ => throw new ArgumentOutOfRangeException(nameof(encoding)),
		};
		CbFieldType type = encoding.StartsWith("uniform", StringComparison.Ordinal) ? CbFieldType.UniformArray : CbFieldType.Array;
		payload.CopyTo(writer.WriteField(type, fieldName, payload.Length));
		writer.EndObject();
		using Handler handler = new((_, _) => Task.FromResult(CompactBinaryResponse(writer.ToByteArray())));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MergeRejectsInconsistentInsertionResultsAsync(bool wrongLength)
	{
		using Handler handler = new((_, _) => Task.FromResult(ModelResponse(new DataStoreMergeResponse
		{
			Changed = [false], Inserted = wrongLength ? [] : [true],
		})));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	public async Task MergeRequiresExactlyOneResultAsync()
	{
		using Handler handler = new Handler((_, _) => Task.FromResult(ModelResponse(new DataStoreMergeResponse { Changed = Array.Empty<bool>() })));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).MergeAsync(s_keyspace, "ab", s_key, s_record, default));
	}

	[TestMethod]
	[DataRow(1, false)]
	[DataRow(64, false)]
	[DataRow(64, true)]
	public async Task BatchMergePreservesOrderAndNewOrLegacyOutcomesAsync(int count, bool legacy)
	{
		(DataStorePartitionKey Key, DataStoreCidRecord Record)[] records = Enumerable.Range(0, count)
			.Select(index => (new DataStorePartitionKey(Enumerable.Repeat((byte)index, 20).ToArray()), s_record with { Weight = index })).ToArray();
		using Handler handler = new(async (request, token) =>
		{
			DataStoreMergeRequest model = CbSerializer.Deserialize<DataStoreMergeRequest>(await request.Content!.ReadAsByteArrayAsync(token));
			Assert.HasCount(count, model.Records);
			for (int index = 0; index < count; index++)
			{
				Assert.AreEqual(Convert.ToHexStringLower(records[index].Key.ToByteArray()), model.Records[index].Key);
				CollectionAssert.AreEqual(DataStoreCidRecord.Serialize(records[index].Record), model.Records[index].Payload.ToArray());
			}
			return ModelResponse(new DataStoreMergeResponse
			{
				Changed = Enumerable.Range(0, count).Select(index => index % 3 != 0).ToArray(),
				Inserted = legacy ? null : Enumerable.Range(0, count).Select(index => index % 3 == 1).ToArray(),
			});
		});
		DataStoreMergeOutcome[] actual = await Table(handler).MergeBatchAsync(s_keyspace, "ab", records, default);
		DataStoreMergeOutcome[] expected = Enumerable.Range(0, count).Select(index => index % 3 == 0 ? DataStoreMergeOutcome.NoOp :
			legacy ? DataStoreMergeOutcome.Changed : index % 3 == 1 ? DataStoreMergeOutcome.Inserted : DataStoreMergeOutcome.Updated).ToArray();
		CollectionAssert.AreEqual(expected, actual);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(65)]
	public void BatchMergeRejectsUnsupportedCountsBeforeSending(int count)
	{
		using Handler handler = new((_, _) => throw new AssertFailedException("Invalid batch reached the API."));
		(DataStorePartitionKey, DataStoreCidRecord)[] records = Enumerable.Repeat((s_key, s_record), count).ToArray();
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => Table(handler).MergeBatchAsync(s_keyspace, "ab", records, default));
	}

	[TestMethod]
	[DataRow("changed_count")]
	[DataRow("inserted_count")]
	[DataRow("insertion_without_change")]
	[DataRow("oversized_body")]
	public async Task BatchMergeRejectsInvalidResponsesAsync(string fault)
	{
		CbWriter oversized = new();
		oversized.BeginObject();
		oversized.BeginArray("changed");
		oversized.WriteBoolValue(true);
		oversized.WriteBoolValue(false);
		oversized.EndArray();
		oversized.WriteBinary("padding", new byte[8192]);
		oversized.EndObject();
		using Handler handler = new((_, _) => Task.FromResult(fault == "oversized_body" ? CompactBinaryResponse(oversized.ToByteArray()) :
			ModelResponse(new DataStoreMergeResponse
			{
				Changed = fault == "changed_count" ? [true] : [true, false],
				Inserted = fault == "inserted_count" ? [true] : [true, fault == "insertion_without_change"],
			})));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler).MergeBatchAsync(s_keyspace, "ab", [(s_key, s_record), (s_key, s_record)], default));
	}

	[TestMethod]
	public void BatchMergeRejectsOversizedEncodedRequestsBeforeSending()
	{
		using Handler handler = new((_, _) => throw new AssertFailedException("Oversized batch reached the API."));
		IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue ==
			new DataStoreSettings { RemoteEndpoint = new Uri("http://destination/"), RefMergeWritesEnabled = true });
		RemoteDataStoreTable<DataStoreRefRecord> table = new(TableType.Ref, new Factory(handler, null), Mock.Of<IServiceCredentials>(), options, TracerProvider.Default.GetTracer("test"));
		DataStoreRefRecord record = new(BlobId.FromBlob([1]), new byte[65512]);
		Assert.AreEqual(65536, DataStoreRefRecord.Serialize(record).Length);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => table.MergeBatchAsync(s_keyspace, "ab", Enumerable.Repeat((s_key, record), 4).ToArray(), default));
	}

	[TestMethod]
	public async Task CancellationWhileReceivingBatchDisposesResponseAsync()
	{
		BlockingContent content = new();
		using Handler handler = new((_, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = content }));
		using CancellationTokenSource cancellation = new();
		Task<DataStoreMergeOutcome[]> pending = Table(handler).MergeBatchAsync(s_keyspace, "ab", [(s_key, s_record), (s_key, s_record)], cancellation.Token);
		await content.Entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => pending.WaitAsync(TimeSpan.FromSeconds(5)));
		Assert.IsTrue(content.Disposed);
	}

	[TestMethod]
	public async Task DeadlineIncludesCredentialAcquisitionAsync()
	{
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IServiceCredentials> credentials = new Mock<IServiceCredentials>();
		credentials.Setup(c => c.GetTokenAsync(It.IsAny<CancellationToken>())).Returns(async (CancellationToken token) =>
		{
			await release.Task.WaitAsync(token);
			return (string?)null;
		});
		using Handler handler = new Handler((_, _) => throw new AssertFailedException("Expired credentials reached the remote API."));
		RemoteDataStoreTable<DataStoreCidRecord> table = Table(handler, credentials: credentials.Object, timeout: TimeSpan.FromSeconds(1));
		try
		{
			RemoteServiceException exception = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.FindAsync(s_keyspace, "ab", s_key).WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.IsInstanceOfType<OperationCanceledException>(exception.InnerException);
			credentials.Verify(c => c.GetTokenAsync(It.IsAny<CancellationToken>()), Times.Once);
		}
		finally
		{
			release.TrySetCanceled();
		}
	}

	[TestMethod]
	[DataRow("rejected")]
	[DataRow("missing_token")]
	[DataRow("null_response")]
	public async Task CredentialFailuresAreRemoteDependencyFailuresAsync(string failureKind)
	{
		Exception failure = failureKind switch
		{
			"rejected" => new AuthenticationFailedException("OAuth rejected the request."),
			"missing_token" => new InvalidOperationException("OAuth returned no access token."),
			_ => new Exception("Unable to deserialize client credential response."),
		};
		Mock<IServiceCredentials> credentials = new Mock<IServiceCredentials>();
		credentials.Setup(c => c.GetTokenAsync(It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		using Handler handler = new Handler((_, _) => throw new AssertFailedException("Failed credentials reached the API."));
		RemoteServiceException exception = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => Table(handler, credentials.Object).FindAsync(s_keyspace, "ab", s_key));
		Assert.AreSame(failure, exception.InnerException);
	}

	[TestMethod]
	[DataRow("APPLICATION/X-UE-CB")]
	[DataRow("Application/Problem+Json")]
	[DataRow("APPLICATION/JSON")]
	public async Task ResponseMediaTypesAreCaseInsensitiveAsync(string mediaType)
	{
		bool found = mediaType.EndsWith("CB", StringComparison.Ordinal);
		using Handler handler = new Handler((_, _) =>
		{
			HttpResponseMessage response = found
				? ModelResponse(new DataStoreRecordResponse { Payload = DataStoreCidRecord.Serialize(s_record), IsFinalized = true, SerializedLength = DataStoreCidRecord.SerializedLength })
				: Problem(HttpStatusCode.NotFound, "record_not_found");
			response.Content.Headers.ContentType = new MediaTypeHeaderValue(mediaType);
			return Task.FromResult(response);
		});
		Assert.AreEqual(found, (await Table(handler).FindAsync(s_keyspace, "ab", s_key)).Found);
	}

	[TestMethod]
	public void RemoteRefRequiresMergeAwareWrites()
	{
		DataStoreSettings settings = new DataStoreSettings { RemoteEndpoint = new Uri("https://datastore/") };
		IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == settings);
		Assert.ThrowsExactly<InvalidOperationException>(() => new RemoteDataStoreTable<DataStoreRefRecord>(TableType.Ref,
			Mock.Of<IHttpClientFactory>(), Mock.Of<IServiceCredentials>(), options, TracerProvider.Default.GetTracer("remote-tests")));
	}

	[TestMethod]
	[DataRow(null)]
	[DataRow("relative")]
	[DataRow("ftp://host/")]
	[DataRow("https://host/?query")]
	[DataRow("https://user:password@host/")]
	public void InvalidEndpointsFailBeforeRequests(string? endpoint)
	{
		using Handler handler = new Handler((_, _) => throw new AssertFailedException("Invalid settings sent a request."));
		DataStoreSettings settings = new DataStoreSettings { RemoteEndpoint = endpoint == null ? null : new Uri(endpoint, UriKind.RelativeOrAbsolute) };
		Assert.ThrowsExactly<InvalidOperationException>(() => Table(handler, configuration: settings));
	}

	private static RemoteDataStoreTable<DataStoreCidRecord> Table(Handler handler, IServiceCredentials? credentials = null, TimeSpan? timeout = null, DataStoreSettings? configuration = null)
	{
		DataStoreSettings settings = configuration ?? new DataStoreSettings { RemoteEndpoint = new Uri("https://datastore/base") };
		IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == settings);
		return new RemoteDataStoreTable<DataStoreCidRecord>(TableType.Cid, new Factory(handler, timeout), credentials ?? Mock.Of<IServiceCredentials>(), options, TracerProvider.Default.GetTracer("remote-tests"));
	}

	private static HttpResponseMessage ModelResponse<T>(T model)
		=> CompactBinaryResponse(CbSerializer.Serialize(model).GetView().ToArray());

	private static HttpResponseMessage CompactBinaryResponse(byte[] bytes)
	{
		ByteArrayContent content = new ByteArrayContent(bytes);
		content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
		return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
	}

	private static HttpResponseMessage Problem(HttpStatusCode status, string type)
		=> new HttpResponseMessage(status) { Content = new StringContent(JsonSerializer.Serialize(new { type }), Encoding.UTF8, "application/problem+json") };

	private sealed class Factory(Handler handler, TimeSpan? timeout) : IHttpClientFactory
	{
		public HttpClient CreateClient(string name) => new HttpClient(handler, disposeHandler: false) { Timeout = timeout ?? TimeSpan.FromSeconds(10) };
	}

	private sealed class Handler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> send) : HttpMessageHandler
	{
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => send(request, cancellationToken);
	}

	private sealed class TrackingContent(byte[] bytes) : ByteArrayContent(bytes)
	{
		public bool Disposed { get; private set; }
		protected override void Dispose(bool disposing)
		{
			Disposed = true;
			base.Dispose(disposing);
		}
	}

	private sealed class BlockingContent : HttpContent
	{
		public TaskCompletionSource Entered { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource Release { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public bool Disposed { get; private set; }
		protected override bool TryComputeLength(out long length)
		{
			length = 0;
			return false;
		}
		protected override Task SerializeToStreamAsync(Stream stream, TransportContext? context) => throw new NotSupportedException();
		protected override Task SerializeToStreamAsync(Stream stream, TransportContext? context, CancellationToken cancellationToken)
		{
			Entered.TrySetResult();
			return Release.Task.WaitAsync(cancellationToken);
		}
		protected override void Dispose(bool disposing)
		{
			Disposed = true;
			base.Dispose(disposing);
		}
	}
}
