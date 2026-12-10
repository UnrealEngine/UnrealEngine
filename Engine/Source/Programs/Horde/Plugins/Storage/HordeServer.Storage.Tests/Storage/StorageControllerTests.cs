// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Claims;
using System.Text.Json;
using HordeServer.Storage;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Storage
{
	[TestClass]
	[DoNotParallelize]
	public class StorageControllerTests : GcTestSetup
	{
		[TestMethod]
		public async Task RepairRejectsInvalidPrefixSelectionAsync()
		{
			(ObjectId start, ObjectId end) = await SetupRepairAsync();
			StorageController controller = CreateController();
			foreach (string prefix in new[] { "", "folder", "folder/\0/", "folder/\ud800/", new string('x', 1024) + "/", new string('\u00e9', 512) + "/" })
			{
				ActionResult<GcRepairRunResponse> response = await controller.CreateGcRepairRunAsync(new CreateGcRepairRunRequest
				{
					Mode = GcRepairMode.Report, Namespaces = [NamespaceId], BlobPrefix = prefix,
					FromBlobId = start.ToString(), ToBlobId = end.ToString(),
				}, CancellationToken.None);
				Assert.IsInstanceOfType<BadRequestObjectResult>(response.Result);
			}
			foreach (int count in new[] { 0, 2 })
			{
				ActionResult<GcRepairRunResponse> response = await controller.CreateGcRepairRunAsync(new CreateGcRepairRunRequest
				{
					Mode = GcRepairMode.Report, BlobPrefix = "folder/",
					Namespaces = count == 0 ? null : [NamespaceId, new EpicGames.Horde.Storage.NamespaceId("second")],
					FromBlobId = start.ToString(), ToBlobId = end.ToString(),
				}, CancellationToken.None);
				Assert.IsInstanceOfType<BadRequestObjectResult>(response.Result);
			}
		}

		[TestMethod]
		[DataRow(null)]
		[DataRow("folder/")]
		[DataRow("\U0001f600/\u00e9/")]
		public async Task RepairResponsesAndTuningPreserveSelectionAsync(string? prefix)
		{
			(ObjectId start, ObjectId end) = await SetupRepairAsync();
			StorageController controller = CreateController();
			ActionResult<GcRepairRunResponse> result = await controller.CreateGcRepairRunAsync(new CreateGcRepairRunRequest
			{
				Mode = GcRepairMode.Report, Namespaces = [NamespaceId], BlobPrefix = prefix,
				FromBlobId = start.ToString(), ToBlobId = end.ToString(),
			}, CancellationToken.None);
			Assert.IsInstanceOfType<CreatedResult>(result.Result);
			GcRepairRunResponse created = (GcRepairRunResponse)((CreatedResult)result.Result).Value!;
			Assert.AreEqual(prefix, created.BlobPrefix);
			Assert.AreEqual(GcRepairReferenceFilter.ImportsAndRefs, created.ReferenceFilter);
			GcRepairRunCollection runs = ServiceProvider.GetRequiredService<GcRepairRunCollection>();
			GcRepairRunDocument run = (await runs.FindAsync(ObjectId.Parse(created.RunId), CancellationToken.None))!;
			run.LastCompletedBlobPath = prefix == null ? null : prefix + "completed";
			run.LastCompletedBlobId = prefix == null ? start : null;
			Assert.IsTrue(await runs.TryReplaceAsync(run, Clock.UtcNow, CancellationToken.None));
			// Unknown selection fields cannot change the request's five tuning fields.
			UpdateGcRepairTuningRequest patch = JsonSerializer.Deserialize<UpdateGcRepairTuningRequest>(
				"""{"BlobPrefix":"other/","LastCompletedBlobPath":"other/skip","Tuning":{"ImportCheckConcurrency":2,"MaxDocumentsPerSecond":10,"BatchSize":5,"MaxNewEntriesPerSecond":3,"QueueCeiling":20}}""")!;
			GcRepairRunResponse tuned = (await controller.TuneGcRepairRunAsync(created.RunId, patch)).Value!;
			Assert.AreEqual(prefix, tuned.BlobPrefix);
			Assert.AreEqual(run.LastCompletedBlobPath, tuned.LastCompletedBlobPath);
			Assert.AreEqual(run.LastCompletedBlobId?.ToString(), tuned.LastCompletedBlobId);
			Assert.AreEqual(start.ToString(), tuned.StartId);
			Assert.AreEqual(end.ToString(), tuned.EndId);
			Assert.AreEqual(5, tuned.Tuning.BatchSize);
			GcRepairRunResponse fetched = (await controller.GetGcRepairRunAsync(created.RunId)).Value!;
			Assert.AreEqual(prefix, fetched.BlobPrefix);
			Assert.AreEqual(run.LastCompletedBlobPath, fetched.LastCompletedBlobPath);
		}

		async Task<(ObjectId Start, ObjectId End)> SetupRepairAsync()
		{
			await SetupAsync(config =>
			{
				config.EnableGcRepair = true;
				config.Namespaces.Add(new NamespaceConfig { Id = new EpicGames.Horde.Storage.NamespaceId("second"), Backend = BackendId });
			});
			ObjectId start = StorageService.CreateMinimumObjectId(Clock.UtcNow - TimeSpan.FromDays(2));
			ObjectId end = StorageService.CreateMinimumObjectId(Clock.UtcNow - TimeSpan.FromDays(1));
			await MongoService.Database.GetCollection<BsonDocument>("SingletonsV2").UpdateOneAsync(new BsonDocument("_id", "gc-state"),
				new BsonDocument("$set", new BsonDocument { { "LastImportBlobInfoId", end }, { "Reset", false } }), new UpdateOptions { IsUpsert = true });
			return (start, end);
		}

		StorageController CreateController()
		{
			StorageController controller = ActivatorUtilities.CreateInstance<StorageController>(ServiceProvider);
			controller.ControllerContext = new ControllerContext
			{
				HttpContext = new DefaultHttpContext { User = new ClaimsPrincipal(new ClaimsIdentity([HordeClaims.AdminClaim.ToClaim()])) },
			};
			return controller;
		}
	}

#if false
	[TestClass]
	public class StorageControllerTests : ControllerIntegrationTest
	{
		static readonly Guid s_guid = Guid.Parse("{8B9701C9-9677-4E3C-895F-2D654267C4CB}");

		[TestMethod]
		public async Task TestBlobImportsAsync()
		{
			ILogger logger = ServiceProvider.GetRequiredService<ILogger<StorageControllerTests>>();
			HttpStorageBackend backend = new HttpStorageBackend("api/v1/storage/default", () => CreateHttpClient(), () => CreateHttpClient(), logger);
			await using BundleCache cache = new BundleCache();
			using BundleStorageClient client = new BundleStorageClient(backend, cache, null, logger);

			IBlobRef blobRef1;
			IBlobRef blobRef2;
			await using (IBlobWriter writer = client.CreateBlobWriter())
			{
				writer.WriteInt32(1234);
				blobRef1 = await writer.CompleteAsync(new BlobType(s_guid, 0));
				await writer.FlushAsync();

				writer.WriteBlobRef(blobRef1);
				blobRef2 = await writer.CompleteAsync(new BlobType(s_guid, 0));
			}

			BlobLocator locator1 = blobRef1.GetLocator();
			BlobLocator locator2 = blobRef2.GetLocator();

			StorageService storageService = ServiceProvider.GetRequiredService<StorageService>();
			IMongoCollection<StorageService.BlobInfo> blobCollection = storageService.BlobCollection;

			StorageService.BlobInfo blob2 = await blobCollection.Find(x => x.Path == locator2.BaseLocator.ToString()).FirstAsync();
			Assert.IsNotNull(blob2.Imports);
			Assert.AreEqual(1, blob2.Imports.Count);
			Assert.AreEqual(blob2.Path, locator2.BaseLocator.ToString());

			StorageService.BlobInfo blob1 = await blobCollection.Find(x => x.Id == blob2.Imports![0]).FirstAsync();
			Assert.IsNotNull(blob1.Imports);
			Assert.AreEqual(0, blob1.Imports.Count);
			Assert.AreEqual(blob1.Path, locator1.BaseLocator.ToString());
		}
	}
#endif
}
