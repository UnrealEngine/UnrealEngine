// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class S3DataStoreStoragePoolTests
{
	private const string RemotePath = "Objects/Blob/default/ab/segment.bulk";
	private static readonly KeyspaceId s_defaultKeyspace = KeyspaceId.FromStoragePool(string.Empty);

	[TestMethod]
	[DataRow("enumerate")]
	[DataRow("download")]
	[DataRow("upload")]
	[DataRow("delete")]
	public async Task DefaultPoolFileOperationsUseBaseBucketAsync(string operation)
	{
		using StorageFixture fixture = new();
		switch (operation)
		{
			case "enumerate":
				await fixture.VerifyListingAsync(s_defaultKeyspace, "base-bucket");
				break;
			case "download":
				fixture.Client.Setup(client => client.GetObjectAsync("base-bucket", RemotePath, It.IsAny<CancellationToken>()))
					.ThrowsAsync(new AmazonS3Exception("Missing key") { ErrorCode = "NoSuchKey", StatusCode = HttpStatusCode.NotFound });
				Assert.IsFalse(await fixture.Store.GetFileAsync(s_defaultKeyspace, RemotePath, fixture.LocalFile, CancellationToken.None));
				fixture.Client.Verify(client => client.GetObjectAsync("base-bucket", RemotePath, It.IsAny<CancellationToken>()), Times.Once);
				break;
			case "upload":
				await File.WriteAllTextAsync(fixture.LocalFile.FullName, "payload");
				fixture.Client.Setup(client => client.PutObjectAsync(It.Is<PutObjectRequest>(request => request.BucketName == "base-bucket" && request.Key == RemotePath), It.IsAny<CancellationToken>()))
					.ReturnsAsync(new PutObjectResponse());
				await fixture.Store.PutFileAsync(s_defaultKeyspace, fixture.LocalFile, RemotePath, CancellationToken.None);
				fixture.Client.Verify(client => client.PutObjectAsync(It.Is<PutObjectRequest>(request => request.BucketName == "base-bucket" && request.Key == RemotePath), It.IsAny<CancellationToken>()), Times.Once);
				break;
			case "delete":
				fixture.ExpectListing("base-bucket");
				fixture.Client.Setup(client => client.DeleteObjectsAsync(It.Is<DeleteObjectsRequest>(request => request.BucketName == "base-bucket" && request.Objects.Count == 1 && request.Objects[0].Key == RemotePath), It.IsAny<CancellationToken>()))
					.ReturnsAsync(new DeleteObjectsResponse());
				await fixture.Store.DeleteFilesAsync(s_defaultKeyspace, RemotePath, CancellationToken.None);
				fixture.Client.Verify(client => client.DeleteObjectsAsync(It.Is<DeleteObjectsRequest>(request => request.BucketName == "base-bucket" && request.Objects.Count == 1 && request.Objects[0].Key == RemotePath), It.IsAny<CancellationToken>()), Times.Once);
				break;
			default:
				throw new ArgumentOutOfRangeException(nameof(operation));
		}
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task DefaultPoolUsesEmptyPoolBucketOverrideAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.StoragePoolBucketOverride[string.Empty] = "override-bucket";
		await fixture.VerifyListingAsync(s_defaultKeyspace, "override-bucket");
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task DefaultPoolPrefersEmptyPoolRegionalMappingToOverrideAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.StoragePoolBucketOverride[string.Empty] = "override-bucket";
		fixture.Settings.SiteBucketsPerStoragePool[string.Empty] = new() { ["site"] = "regional-bucket" };
		await fixture.VerifyListingAsync(s_defaultKeyspace, "regional-bucket");
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task ExplicitDefaultPoolMappingRetainsPrecedenceAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.StoragePoolBucketOverride[string.Empty] = "override-bucket";
		fixture.Settings.SiteBucketsPerStoragePool[string.Empty] = new() { ["site"] = "empty-pool-bucket" };
		fixture.Settings.SiteBucketsPerStoragePool[NamespacePolicy.DefaultStoragePoolName] = new() { ["site"] = "explicit-default-bucket" };
		await fixture.VerifyListingAsync(s_defaultKeyspace, "explicit-default-bucket");
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task DefaultPoolIgnoresMappingForAnotherSiteAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.SiteBucketsPerStoragePool[NamespacePolicy.DefaultStoragePoolName] = new() { ["other-site"] = "other-bucket" };
		await fixture.VerifyListingAsync(s_defaultKeyspace, "base-bucket");
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task NamedPoolUsesRegionalMappingWithoutNamespacePolicyAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.SiteBucketsPerStoragePool["pool"] = new() { ["site"] = "pool-bucket" };
		await fixture.VerifyListingAsync(KeyspaceId.FromStoragePool("pool"), "pool-bucket");
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow("", false, false, "base-bucket")]
	[DataRow("pool", false, false, "base-bucket-pool")]
	[DataRow("pool", true, false, "override-bucket")]
	[DataRow("pool", true, true, "regional-bucket")]
	public async Task NamespaceKeyspaceRetainsPoolResolutionAsync(string pool, bool useOverride, bool useRegionalMapping, string expectedBucket)
	{
		using StorageFixture fixture = new();
		NamespaceId ns = new("test.namespace");
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(ns)).Returns(new NamespacePolicy { StoragePool = pool });
		if (useOverride)
		{
			fixture.Settings.StoragePoolBucketOverride[pool] = "override-bucket";
		}
		if (useRegionalMapping)
		{
			fixture.Settings.SiteBucketsPerStoragePool[pool] = new() { ["site"] = "regional-bucket" };
		}
		await fixture.VerifyListingAsync(KeyspaceId.FromNamespace(ns), expectedBucket);
		fixture.Policies.Verify(policies => policies.GetPoliciesForNs(ns), Times.Once);
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task UnknownKeyspaceStillRequiresNamespacePolicyAsync()
	{
		using StorageFixture fixture = new();
		NamespaceId ns = new("unknown.namespace");
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(ns)).Throws(new NamespaceNotFoundException(ns));
		await Assert.ThrowsExactlyAsync<NamespaceNotFoundException>(async () =>
		{
			await foreach (DataStoreFile file in fixture.Store.EnumerateFilesAsync(KeyspaceId.FromNamespace(ns), RemotePath, CancellationToken.None))
			{
				Assert.Fail($"Unexpected file {file.Path}");
			}
		});
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(TableType.Ref, "ue.ddc", "pool", "Objects/Ref/ue.ddc/")]
	[DataRow(TableType.Cid, "pool", "pool", "Objects/Cid/pool/")]
	[DataRow(TableType.Cid, "default", "", "Objects/Cid/default/")]
	public async Task ScopedDiscoveryListsOnlySelectedKeyspaceAsync(TableType type, string keyspace, string pool, string root)
	{
		using StorageFixture fixture = new();
		fixture.Settings.SiteBucketsPerStoragePool[pool] = new() { ["site"] = "shared-bucket" };
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(new NamespaceId("ue.ddc"))).Returns(new NamespacePolicy { StoragePool = pool });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "shared-bucket" && request.Prefix == root && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { root + "ab/", root + "ab/", root + "cd/" } });
		List<(KeyspaceId, string)> partitions = new();
		await foreach ((KeyspaceId selected, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(type, new KeyspaceId(keyspace), default))
		{
			partitions.Add((selected, prefix));
		}
		CollectionAssert.AreEquivalent(new[] { (new KeyspaceId(keyspace), "ab"), (new KeyspaceId(keyspace), "cd") }, partitions);
		fixture.Client.VerifyAll();
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task DiscoveryFallbackStaysScopedAndDeduplicatesPagesAsync()
	{
		using StorageFixture fixture = new();
		const string Root = "Objects/Cid/default/";
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket" && request.Prefix == Root && request.Delimiter == "/" && request.ContinuationToken == null), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { S3Objects = new() { new() { Key = Root + "ab/first.bulk" } }, IsTruncated = true, NextContinuationToken = "next" });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket" && request.Prefix == Root && request.Delimiter == "/" && request.ContinuationToken == "next"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { S3Objects = new() { new() { Key = Root + "ab/second.bulk" }, new() { Key = Root + "cd/third.bulk" }, new() { Key = "Objects/Cid/other/ef/file.bulk" } } });
		List<string> prefixes = new();
		await foreach ((KeyspaceId keyspace, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Cid, s_defaultKeyspace, default))
		{
			Assert.AreEqual(s_defaultKeyspace, keyspace);
			prefixes.Add(prefix);
		}
		CollectionAssert.AreEqual(new[] { "ab", "cd" }, prefixes);
	}

	[TestMethod]
	[DataRow("NoSuchBucket")]
	[DataRow("AccessDenied")]
	public async Task ScopedDiscoveryDoesNotHideBackendFailuresAsync(string error)
	{
		using StorageFixture fixture = new();
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ThrowsAsync(new AmazonS3Exception(error) { ErrorCode = error });
		await Assert.ThrowsExactlyAsync<AmazonS3Exception>(async () =>
		{
			await foreach ((KeyspaceId _, string _) in fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Cid, s_defaultKeyspace, default))
			{
				Assert.Fail();
			}
		});
	}

	[TestMethod]
	public async Task DiscoveryHonorsCancellationBeforeListingAsync()
	{
		using StorageFixture fixture = new();
		using CancellationTokenSource cancellation = new();
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(async () =>
		{
			await foreach ((KeyspaceId _, string _) in fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Cid, s_defaultKeyspace, cancellation.Token))
			{
				Assert.Fail();
			}
		});
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(TableType.Ref, false)]
	[DataRow(TableType.Cid, false)]
	[DataRow(TableType.Ref, true)]
	[DataRow(TableType.Cid, true)]
	public async Task WildcardDiscoveryUsesCurrentSiteBucketsAndDeduplicatesPoolsAsync(TableType type, bool sharedBucket)
	{
		using StorageFixture fixture = new();
		string namespaceBucket = sharedBucket ? "base-bucket" : "namespace-bucket";
		fixture.Settings.SiteBucketsPerStoragePool[""] = new() { ["site"] = namespaceBucket };
		fixture.Settings.SiteBucketsPerStoragePool["default"] = new() { ["site"] = "base-bucket" };
		fixture.Settings.SiteBucketsPerStoragePool["remote"] = new() { ["other-site"] = "other-site-bucket" };
		fixture.Settings.StoragePoolBucketOverride["unmapped"] = "unconfigured-bucket";
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
		NamespaceId unknown = new("unknown");
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(unknown)).Throws(new NamespaceNotFoundException(unknown));
		List<string> listedBuckets = new();
		// Ref namespaces use the empty-pool mapping; the default pool keyspace uses its explicit mapping.
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) =>
			{
				Assert.AreEqual("/", request.Delimiter);
				if (request.Prefix == $"Objects/{type}/")
				{
					listedBuckets.Add(request.BucketName);
					return new ListObjectsV2Response { CommonPrefixes = type == TableType.Ref ? new() { request.Prefix + "ue.ddc/", request.Prefix + "ue.ddc.other/" } : new() { request.Prefix + "default/", request.Prefix + "unknown/" } };
				}
				return new ListObjectsV2Response { CommonPrefixes = new() { request.Prefix + "ab/", request.Prefix + "ab/" } };
			});
		List<(KeyspaceId, string)> partitions = new();
		await foreach ((KeyspaceId keyspace, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(type, null, default))
		{
			partitions.Add((keyspace, prefix));
		}
		Assert.HasCount(type == TableType.Ref ? 2 : 1, partitions);
		Assert.IsTrue(partitions.TrueForAll(partition => partition.Item2 == "ab"));
		CollectionAssert.AreEquivalent(sharedBucket ? new[] { "base-bucket" } : new[] { "namespace-bucket", "base-bucket" }, listedBuckets);
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	[DataRow(TableType.Blob)]
	public async Task WildcardDiscoveryUsesNormalKeyspaceResolutionForEveryTableAsync(TableType type)
	{
		using StorageFixture fixture = new();
		fixture.Settings.SiteBucketsPerStoragePool["default"] = new() { ["site"] = "base-bucket" };
		fixture.Settings.SiteBucketsPerStoragePool["mapped"] = new() { ["site"] = "base-bucket" };
		fixture.Settings.SiteBucketsPerStoragePool["misplaced"] = new() { ["site"] = "other-bucket" };
		NamespaceId logical = new("logical");
		NamespaceId unresolved = new("unresolved");
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(logical)).Returns(new NamespacePolicy());
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(unresolved)).Throws(new NamespaceNotFoundException(unresolved));
		string root = $"Objects/{type}/";
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket" && request.Prefix == root && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { root + "mapped/", root + "logical/", root + "unresolved/", root + "misplaced/" } });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "other-bucket" && request.Prefix == root && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response());
		foreach (string keyspace in new[] { "mapped", "logical" })
		{
			fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket" && request.Prefix == root + keyspace + "/" && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
				.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { root + keyspace + "/ab/" } });
		}
		List<(KeyspaceId, string)> partitions = new();
		await foreach ((KeyspaceId keyspace, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(type, null, default))
		{
			partitions.Add((keyspace, prefix));
		}
		CollectionAssert.AreEquivalent(new[] { (new KeyspaceId("mapped"), "ab"), (new KeyspaceId("logical"), "ab") }, partitions);
		fixture.Policies.Verify(policies => policies.GetPoliciesForNs(new NamespaceId("mapped")), Times.Never);
		fixture.Policies.Verify(policies => policies.GetPoliciesForNs(logical), Times.Once);
		fixture.Client.VerifyAll();
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task WildcardDiscoveryRequiresCurrentSiteBucketMappingsAsync(bool otherSiteConfigured)
	{
		using StorageFixture fixture = new();
		fixture.Settings.StoragePoolBucketOverride["pool"] = "unconfigured-bucket";
		if (otherSiteConfigured)
		{
			fixture.Settings.SiteBucketsPerStoragePool["pool"] = new() { ["other-site"] = "other-site-bucket" };
		}
		await Assert.ThrowsExactlyAsync<Exception>(async () =>
		{
			await foreach ((KeyspaceId _, string _) in fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Cid, null, default))
			{
				Assert.Fail("No bucket is configured for the current site.");
			}
		});
		fixture.Client.VerifyNoOtherCalls();
		fixture.Policies.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task PoolKeyspaceWithoutRegionalMappingRetainsNamespaceResolutionAsync()
	{
		using StorageFixture fixture = new();
		fixture.Settings.StoragePoolBucketOverride["pool"] = "pool-bucket";
		// Existing DataStore file operations resolve this keyspace through its namespace policy.
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(new NamespaceId("pool"))).Returns(new NamespacePolicy());
		KeyspaceId keyspace = KeyspaceId.FromStoragePool("pool");
		await fixture.VerifyListingAsync(keyspace, "base-bucket");
		const string Root = "Objects/Cid/pool/";
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket" && request.Prefix == Root && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { Root + "ab/" } });
		List<(KeyspaceId, string)> partitions = new();
		await foreach ((KeyspaceId selected, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Cid, keyspace, default))
		{
			partitions.Add((selected, prefix));
		}
		CollectionAssert.AreEqual(new[] { (keyspace, "ab") }, partitions);
		fixture.Client.VerifyAll();
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	public async Task WildcardDiscoveryUsesConfiguredInternalNamespaceBucketAsync(TableType type)
	{
		using StorageFixture fixture = new();
		NamespaceId internalNamespace = INamespacePolicyResolver.JupiterInternalNamespace;
		NamespaceId pool = new("internal-pool");
		fixture.Settings.SiteBucketsPerStoragePool[pool.ToString()] = new() { ["site"] = "base-bucket-internal-pool" };
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(internalNamespace)).Returns(new NamespacePolicy { StoragePool = pool.ToString() });
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(pool)).Throws(new NamespaceNotFoundException(pool));
		string root = $"Objects/{type}/";
		string keyspace = type == TableType.Ref ? internalNamespace.ToString() : pool.ToString();
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket-internal-pool" && request.Prefix == root && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { root + keyspace + "/" } });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == "base-bucket-internal-pool" && request.Prefix == root + keyspace + "/" && request.Delimiter == "/"), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new ListObjectsV2Response { CommonPrefixes = new() { root + keyspace + "/ab/" } });
		List<(KeyspaceId, string)> partitions = new();
		await foreach ((KeyspaceId selected, string prefix) in fixture.Store.EnumerateReplicationPrefixesAsync(type, null, default))
		{
			partitions.Add((selected, prefix));
		}
		CollectionAssert.AreEqual(new[] { (new KeyspaceId(keyspace), "ab") }, partitions);
		fixture.Policies.Verify(policies => policies.GetPoliciesForNs(pool), Times.Never);
		fixture.Client.VerifyAll();
		fixture.Client.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task NamespaceWhoseNameIsAlsoPoolRetainsExplicitPolicyAsync()
	{
		using StorageFixture fixture = new();
		NamespaceId ns = new("pool");
		NamespacePolicy policy = new() { StoragePool = "other" };
		fixture.Policies.Setup(policies => policies.GetPoliciesForNs(ns)).Returns(policy);
		fixture.Settings.StoragePoolBucketOverride["pool"] = "ignored-bucket";
		fixture.Settings.StoragePoolBucketOverride["other"] = "expected-bucket";
		await fixture.VerifyListingAsync(KeyspaceId.FromNamespace(ns), "expected-bucket");
	}

	[TestMethod]
	[DataRow("delimited")]
	[DataRow("fallback")]
	[DataRow("replication")]
	public async Task PrefixDiscoveryRetriesTheCurrentPageAsync(string discovery)
	{
		using StorageFixture fixture = new();
		fixture.Settings.SiteBucketsPerStoragePool["pool"] = new() { ["site"] = "bucket" };
		List<string> tokens = new();
		bool failed = false;
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) =>
			{
				if (request.Prefix == "Objects/Blob/")
				{
					if (discovery == "fallback" && request.Delimiter != null)
					{
						return new ListObjectsV2Response();
					}
					if (discovery != "fallback")
					{
						return new ListObjectsV2Response { CommonPrefixes = new() { "Objects/Blob/pool/" } };
					}
				}
				tokens.Add(request.ContinuationToken ?? "first");
				if (request.ContinuationToken != null && !failed)
				{
					failed = true;
					throw DataStoreS3RetryTests.Throttle();
				}
				string prefix = request.ContinuationToken == null ? "ab" : "cd";
				return new ListObjectsV2Response
				{
					CommonPrefixes = discovery == "fallback" ? new() : new() { $"Objects/Blob/pool/{prefix}/" },
					S3Objects = discovery == "fallback" ? new() { new() { Key = $"Objects/Blob/pool/{prefix}/segment.bulk" } } : new(),
					IsTruncated = request.ContinuationToken == null,
					NextContinuationToken = request.ContinuationToken == null ? "page2" : null
				};
			});
		async Task<List<(KeyspaceId, string)>> ReadAsync()
		{
			List<(KeyspaceId, string)> result = new();
			IAsyncEnumerable<(KeyspaceId, string)> source = discovery == "replication"
				? fixture.Store.EnumerateReplicationPrefixesAsync(TableType.Blob, new KeyspaceId("pool"), default)
				: fixture.Store.EnumeratePrefixesAsync(TableType.Blob, default);
			await foreach ((KeyspaceId keyspace, string prefix) in source)
			{
				result.Add((keyspace, prefix));
			}
			return result;
		}
		Task<List<(KeyspaceId, string)>> read = ReadAsync();
		await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
		fixture.Clock.Advance(TimeSpan.FromSeconds(5));
		CollectionAssert.AreEqual(new[] { (new KeyspaceId("pool"), "ab"), (new KeyspaceId("pool"), "cd") }, await read);
		CollectionAssert.AreEqual(new[] { "first", "page2", "page2" }, tokens);
	}

	private sealed class StorageFixture : IDisposable
	{
		private readonly string _root = Directory.CreateTempSubdirectory("s3-datastore-pool-tests-").FullName;
		public Mock<IAmazonS3> Client { get; } = new(MockBehavior.Strict);
		public Mock<INamespacePolicyResolver> Policies { get; } = new(MockBehavior.Strict);
		public S3Settings Settings { get; } = new()
		{
			BucketName = "base-bucket",
			CreateBucketIfMissing = false,
			SetBucketPolicies = false,
			UseMultiPartUpload = false
		};
		public AmazonS3Store Store { get; }
		public S3RetryTestClock Clock { get; } = new();
		public FileInfo LocalFile { get; }

		public StorageFixture()
		{
			IOptionsMonitor<S3Settings> options = Mock.Of<IOptionsMonitor<S3Settings>>(monitor => monitor.CurrentValue == Settings);
			JupiterSettings jupiter = new() { CurrentSite = "site" };
			Tracer tracer = TracerProvider.Default.GetTracer(nameof(S3DataStoreStoragePoolTests));
			BufferedPayloadOptions payloadOptions = new() { FilesystemTempPayloadRoot = _root };
			BufferedPayloadFactory payloadFactory = new(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(monitor => monitor.CurrentValue == payloadOptions), tracer, NullLogger<BufferedPayloadFactory>.Instance);
			S3StorageBackendFactory factory = new(Client.Object, options, tracer, NullLogger<AmazonStorageBackend>.Instance, payloadFactory);
			Store = new AmazonS3Store(Client.Object, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(monitor => monitor.CurrentValue == jupiter),
				Policies.Object, NullLogger<AmazonS3Store>.Instance, factory, Mock.Of<IServiceProvider>(), Clock);
			LocalFile = new FileInfo(Path.Combine(_root, "segment.bulk"));
		}

		public void ExpectListing(string bucket)
		{
			Client.Setup(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == bucket && request.Prefix == RemotePath), It.IsAny<CancellationToken>()))
				.ReturnsAsync(new ListObjectsV2Response
				{
					S3Objects = new List<S3Object> { new() { Key = RemotePath, Size = 7, LastModified = DateTime.UnixEpoch } },
					IsTruncated = false
				});
		}

		public async Task VerifyListingAsync(KeyspaceId keyspace, string bucket)
		{
			ExpectListing(bucket);
			List<DataStoreFile> files = new();
			await foreach (DataStoreFile file in Store.EnumerateFilesAsync(keyspace, RemotePath, CancellationToken.None))
			{
				files.Add(file);
			}
			Assert.HasCount(1, files);
			Assert.AreEqual("segment.bulk", files[0].Path);
			Client.Verify(client => client.ListObjectsV2Async(It.Is<ListObjectsV2Request>(request => request.BucketName == bucket && request.Prefix == RemotePath), It.IsAny<CancellationToken>()), Times.Once);
		}

		public void Dispose() => Directory.Delete(_root, recursive: true);
	}
}
