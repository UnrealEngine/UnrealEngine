// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.UnitTests
{
	using BlobNotFoundException = Jupiter.Implementation.BlobNotFoundException;
	using IBlobStore = Implementation.IBlobStore;

	[TestClass]
	public class StaleBlobIndexEntryTests
	{
		private const string CurrentSite = "local-site";
		private const string PeerSite = "peer-site";

		private readonly NamespaceId Ns = new NamespaceId("test-namespace");
		private readonly NamespaceId NsReplicated = new NamespaceId("test-namespace-replicated");
		private readonly MemoryBlobStore _cacheStore = new MemoryBlobStore(throwOnOverwrite: false);
		private readonly MemoryBlobStore _rootStore = new MemoryBlobStore(throwOnOverwrite: false);
		private readonly Mock<IBlobIndex> _blobIndexMock = new Mock<IBlobIndex>();
		private readonly Mock<IPeerStatusService> _peerStatusMock = new Mock<IPeerStatusService>();
		private readonly UnrealCloudDDCSettings _settings = new UnrealCloudDDCSettings();
		private BlobService _blobService = null!;

		private readonly BlobId _missingBlob = new BlobId(new string('a', 40));

		[TestInitialize]
		public void Setup()
		{
			IOptionsMonitor<UnrealCloudDDCSettings> settingsMonitor = Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(_ => _.CurrentValue == _settings);
			IOptionsMonitor<JupiterSettings> jupiterSettingsMonitor = Mock.Of<IOptionsMonitor<JupiterSettings>>(_ => _.CurrentValue == new JupiterSettings { CurrentSite = CurrentSite });
			Mock<INamespacePolicyResolver> policyResolver = new Mock<INamespacePolicyResolver>();
			policyResolver.Setup(x => x.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
			policyResolver.Setup(x => x.GetPoliciesForNs(NsReplicated)).Returns(new NamespacePolicy { OnDemandReplication = true });

			PeerStatus peerStatus = new PeerStatus(new PeerSettings { Name = PeerSite, FullName = PeerSite, Endpoints = new List<PeerEndpoints> { new PeerEndpoints { Url = new Uri("http://peer.invalid") } } });
			_peerStatusMock.Setup(x => x.GetPeersByLatency(It.IsAny<IEnumerable<string>>())).Returns(new List<(int, string)> { (1, PeerSite) });
			_peerStatusMock.Setup(x => x.GetPeerStatus(PeerSite)).Returns(peerStatus);

			Mock<IHttpClientFactory> httpClientFactory = new Mock<IHttpClientFactory>();
			httpClientFactory.Setup(x => x.CreateClient(It.IsAny<string>())).Returns(() => new HttpClient(new NotFoundHandler()));

			Tracer tracer = TracerProvider.Default.GetTracer("TestTracer");
			BufferedPayloadFactory bufferedPayloadFactory = new BufferedPayloadFactory(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(_ => _.CurrentValue == new BufferedPayloadOptions()), tracer, NullLogger<BufferedPayloadFactory>.Instance);

			// the default store configuration is resolved on construction, the stores used by the tests are set below
			Mock<IServiceProvider> serviceProvider = new Mock<IServiceProvider>();
			serviceProvider.Setup(x => x.GetService(typeof(MemoryBlobStore))).Returns(new MemoryBlobStore());

			_blobService = new BlobService(serviceProvider.Object, settingsMonitor, jupiterSettingsMonitor, _blobIndexMock.Object, Mock.Of<IReplicationLog>(), _peerStatusMock.Object, httpClientFactory.Object, Mock.Of<IServiceCredentials>(), policyResolver.Object, Mock.Of<IHttpContextAccessor>(), new RequestTiming(), null, tracer, bufferedPayloadFactory, NullLogger<BlobService>.Instance, null);
			_blobService.BlobStore = new List<IBlobStore> { _cacheStore, _rootStore };
		}

		[TestMethod]
		public async Task MissRemovesStaleLocalEntryAsync()
		{
			_blobIndexMock.Setup(x => x.BlobExistsInRegionAsync(Ns, _missingBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(true);

			await Assert.ThrowsExactlyAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(Ns, _missingBlob));

			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(Ns, _missingBlob, CurrentSite, It.IsAny<CancellationToken>()), Times.Once);
		}

		[TestMethod]
		public async Task MissWithoutIndexEntryDoesNotDeleteAsync()
		{
			_blobIndexMock.Setup(x => x.BlobExistsInRegionAsync(Ns, _missingBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(false);

			await Assert.ThrowsExactlyAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(Ns, _missingBlob));

			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task HitDoesNotTouchIndexAsync()
		{
			byte[] content = Encoding.ASCII.GetBytes("present");
			BlobId blob = BlobId.FromBlob(content);
			await _rootStore.PutObjectAsync(Ns, content, blob);

			await using BlobContents contents = await _blobService.GetObjectAsync(Ns, blob);

			_blobIndexMock.Verify(x => x.BlobExistsInRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task DisabledSettingLeavesIndexAloneAsync()
		{
			_settings.RemoveStaleBlobIndexEntriesOnMiss = false;
			_blobIndexMock.Setup(x => x.BlobExistsInRegionAsync(Ns, _missingBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(true);

			await Assert.ThrowsExactlyAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(Ns, _missingBlob));

			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task IndexFailureDoesNotChangeOutcomeAsync()
		{
			_blobIndexMock.Setup(x => x.BlobExistsInRegionAsync(Ns, _missingBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(true);
			_blobIndexMock.Setup(x => x.RemoveBlobFromRegionAsync(Ns, _missingBlob, CurrentSite, It.IsAny<CancellationToken>())).ThrowsAsync(new RemoteServiceException("scylla unavailable", new Exception()));

			await Assert.ThrowsExactlyAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(Ns, _missingBlob));
		}

		[TestMethod]
		public async Task ConcurrentUploadKeepsIndexEntryAsync()
		{
			// an upload of the blob completes after the miss but before the index is checked, it has written the root store before adding its index entry so that entry is valid
			byte[] content = Encoding.ASCII.GetBytes("uploadedConcurrently");
			BlobId blob = BlobId.FromBlob(content);
			_blobIndexMock.Setup(x => x.BlobExistsInRegionAsync(Ns, blob, null, It.IsAny<CancellationToken>()))
				.Returns(async () =>
				{
					await _rootStore.PutObjectAsync(Ns, content, blob);
					return true;
				});

			await Assert.ThrowsExactlyAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(Ns, blob));

			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task PeerMissLeavesPeerEntryToPeerAsync()
		{
			// the index claims the blob exists in the peer region, which answers 404 when asked for it. The peer removes its own entry on that miss, as only it can re-check its root store
			_blobIndexMock.Setup(x => x.GetBlobRegionsAsync(NsReplicated, _missingBlob, It.IsAny<CancellationToken>())).ReturnsAsync(new List<string> { PeerSite });

			await Assert.ThrowsAsync<BlobNotFoundException>(() => _blobService.GetObjectAsync(NsReplicated, _missingBlob));

			_blobIndexMock.Verify(x => x.RemoveBlobFromRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		}

		private sealed class NotFoundHandler : HttpMessageHandler
		{
			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.NotFound));
			}
		}
	}
}
