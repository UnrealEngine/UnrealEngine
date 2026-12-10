// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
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
public class S3DataStoreDownloadTests
{
	[TestMethod]
	public async Task MissingKeyReturnsFalseAsync()
	{
		using DownloadFixture fixture = new();
		fixture.FailWith(new AmazonS3Exception("Missing key") { ErrorCode = "NoSuchKey", StatusCode = HttpStatusCode.NotFound });

		Assert.IsFalse(await fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, CancellationToken.None));
		Assert.IsFalse(fixture.Destination.Exists);
	}

	[TestMethod]
	[DataRow("NoSuchBucket", HttpStatusCode.NotFound)]
	[DataRow("AccessDenied", HttpStatusCode.Forbidden)]
	[DataRow("SlowDown", HttpStatusCode.ServiceUnavailable)]
	public async Task StorageErrorsAreNotReportedAsMissingKeysAsync(string errorCode, HttpStatusCode statusCode)
	{
		using DownloadFixture fixture = new();
		AmazonS3Exception failure = new("Storage failure") { ErrorCode = errorCode, StatusCode = statusCode };
		fixture.FailWith(failure);

		AmazonS3Exception exception = await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() =>
			fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, CancellationToken.None));

		Assert.AreSame(failure, exception);
	}

	private sealed class DownloadFixture : IDisposable
	{
		private readonly string _root = Directory.CreateTempSubdirectory("s3-datastore-tests-").FullName;
		private readonly Mock<IAmazonS3> _client = new(MockBehavior.Strict);
		public AmazonS3Store Store { get; }
		public FileInfo Destination { get; }

		public DownloadFixture()
		{
			S3Settings settings = new()
			{
				SiteBucketsPerStoragePool = new Dictionary<string, Dictionary<string, string>>
				{
					["pool"] = new() { ["site"] = "bucket" }
				}
			};
			IOptionsMonitor<S3Settings> options = Mock.Of<IOptionsMonitor<S3Settings>>(monitor => monitor.CurrentValue == settings);
			JupiterSettings jupiter = new() { CurrentSite = "site" };
			Tracer tracer = TracerProvider.Default.GetTracer(nameof(S3DataStoreDownloadTests));
			BufferedPayloadOptions payloadOptions = new() { FilesystemTempPayloadRoot = _root };
			BufferedPayloadFactory payloadFactory = new(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(monitor => monitor.CurrentValue == payloadOptions), tracer, NullLogger<BufferedPayloadFactory>.Instance);
			S3StorageBackendFactory backendFactory = new(_client.Object, options, tracer, NullLogger<AmazonStorageBackend>.Instance, payloadFactory);
			Store = new AmazonS3Store(_client.Object, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(monitor => monitor.CurrentValue == jupiter),
				Mock.Of<INamespacePolicyResolver>(), NullLogger<AmazonS3Store>.Instance, backendFactory, Mock.Of<IServiceProvider>());
			Destination = new FileInfo(Path.Combine(_root, "segment.bulk"));
		}

		public void FailWith(Exception exception)
		{
			_client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>())).ThrowsAsync(exception);
		}

		public void Dispose() => Directory.Delete(_root, recursive: true);
	}
}
