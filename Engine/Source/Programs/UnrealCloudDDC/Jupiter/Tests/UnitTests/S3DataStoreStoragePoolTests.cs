// Copyright Epic Games, Inc. All Rights Reserved.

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
		public FileInfo LocalFile { get; }

		public StorageFixture()
		{
			IOptionsMonitor<S3Settings> options = Mock.Of<IOptionsMonitor<S3Settings>>(monitor => monitor.CurrentValue == Settings);
			JupiterSettings jupiter = new() { CurrentSite = "site" };
			Tracer tracer = TracerProvider.Default.GetTracer(nameof(S3DataStoreStoragePoolTests));
			BufferedPayloadOptions payloadOptions = new() { FilesystemTempPayloadRoot = _root };
			BufferedPayloadFactory payloadFactory = new(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(monitor => monitor.CurrentValue == payloadOptions), tracer);
			S3StorageBackendFactory factory = new(Client.Object, options, tracer, NullLogger<AmazonStorageBackend>.Instance, payloadFactory);
			Store = new AmazonS3Store(Client.Object, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(monitor => monitor.CurrentValue == jupiter),
				Policies.Object, NullLogger<AmazonS3Store>.Instance, factory, Mock.Of<IServiceProvider>());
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
