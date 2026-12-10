// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Amazon.S3;
using Amazon.S3.Model;
using EpicGames.Horde.Storage;
using HordeServer.Storage;
using HordeServer.Storage.ObjectStores;
using Microsoft.Extensions.Logging.Abstractions;
using Moq;

namespace HordeServer.Tests.Storage
{
	[TestClass]
	public sealed class AwsObjectStoreTests
	{
		[TestMethod]
		public async Task DeleteManyAsync_SplitsRequestsAndMapsKeyErrorsBackAsync()
		{
			ObjectKey[] keys = CreateKeys(2500);
			List<DeleteObjectsRequest> requests = new List<DeleteObjectsRequest>();
			Mock<IAmazonS3> client = new Mock<IAmazonS3>();
			client.Setup(x => x.DeleteObjectsAsync(It.IsAny<DeleteObjectsRequest>(), It.IsAny<CancellationToken>()))
				.Returns((DeleteObjectsRequest request, CancellationToken _) =>
				{
					requests.Add(request);
					if (request.Objects.Any(x => x.Key == "base/obj/1500.blob"))
					{
						// The SDK throws when a request succeeds but some keys were not deleted
						DeleteObjectsResponse response = new DeleteObjectsResponse { DeleteErrors = [new DeleteError { Key = "base/obj/1500.blob", Code = "AccessDenied" }] };
						return Task.FromException<DeleteObjectsResponse>(new DeleteObjectsException(response));
					}
					return Task.FromResult(new DeleteObjectsResponse());
				});
			IObjectStore store = CreateStore(client.Object);

			IReadOnlyList<ObjectKey> failedKeys = await store.DeleteManyAsync(keys);

			CollectionAssert.AreEqual(new[] { 1000, 1000, 500 }, requests.Select(x => x.Objects.Count).ToArray());
			CollectionAssert.AreEqual(keys.Select(x => $"base/{x}").ToArray(), requests.SelectMany(x => x.Objects).Select(x => x.Key).ToArray());
			CollectionAssert.AreEqual(new[] { "obj/1500.blob" }, failedKeys.Select(x => x.ToString()).ToArray());
		}

		[TestMethod]
		public async Task DeleteManyAsync_UnattributableFailure_ReportsEveryKeyOfThatRequestAsync()
		{
			ObjectKey[] keys = CreateKeys(2500);
			DeleteObjectsResponse unknownKeyResponse = new DeleteObjectsResponse { DeleteErrors = [new DeleteError { Key = "unknown.blob", Code = "InternalError" }] };
			Mock<IAmazonS3> client = new Mock<IAmazonS3>();
			client.SetupSequence(x => x.DeleteObjectsAsync(It.IsAny<DeleteObjectsRequest>(), It.IsAny<CancellationToken>()))
				.ThrowsAsync(new AmazonS3Exception("SlowDown"))
				.ThrowsAsync(new DeleteObjectsException(unknownKeyResponse))
				.ReturnsAsync(new DeleteObjectsResponse());
			IObjectStore store = CreateStore(client.Object);

			IReadOnlyList<ObjectKey> failedKeys = await store.DeleteManyAsync(keys);

			CollectionAssert.AreEquivalent(keys.Take(2000).Select(x => x.ToString()).ToArray(), failedKeys.Select(x => x.ToString()).ToArray());
			client.Verify(x => x.DeleteObjectsAsync(It.IsAny<DeleteObjectsRequest>(), It.IsAny<CancellationToken>()), Times.Exactly(3));
		}

		static ObjectKey[] CreateKeys(int count)
			=> Enumerable.Range(0, count).Select(x => new ObjectKey($"obj/{x}.blob")).ToArray();

		static readonly SemaphoreSlim s_semaphore = new SemaphoreSlim(1);

		static AwsObjectStore CreateStore(IAmazonS3 client)
		{
			BackendConfig options = new BackendConfig { AwsBucketName = "bucket", AwsBucketPath = "base" };
			return new AwsObjectStore(client, options, s_semaphore, NullLogger<AwsObjectStore>.Instance);
		}
	}
}
