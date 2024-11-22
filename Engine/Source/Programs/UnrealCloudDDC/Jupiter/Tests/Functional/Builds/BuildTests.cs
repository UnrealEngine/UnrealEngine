// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Mime;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Serialization;
using Jupiter.Common.Utils;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Serilog.Core;

namespace Jupiter.FunctionalTests.Builds
{
	public abstract class BuildTests
	{
		protected BuildTests(string namespaceSuffix)
		{
			TestNamespace = new NamespaceId($"test-builds-{namespaceSuffix}");
		}

		private static (byte[],byte[]) CreateBlockContents(params byte[][] parameters)
		{
			CbWriter indexWriter = new CbWriter();
			indexWriter.BeginObject();

			int lengthParams = parameters.Sum(bytes => bytes.Length);
			byte[] blockData = new byte[lengthParams];

			indexWriter.BeginUniformArray("offsets", CbFieldType.IntegerPositive);

			int offset = 0;
			foreach (byte[] parameter in parameters)
			{
				Array.Copy(parameter, 0, blockData, offset, parameter.Length);

				indexWriter.WriteIntegerValue(offset);
				offset += parameter.Length;
			}

			indexWriter.EndUniformArray();

			indexWriter.BeginUniformArray("lengths", CbFieldType.IntegerPositive);
			foreach (byte[] parameter in parameters)
			{
				indexWriter.WriteIntegerValue(parameter.Length);
			}
			indexWriter.EndUniformArray();
			indexWriter.BeginUniformArray("rawhashes", CbFieldType.Hash);
			foreach (byte[] parameter in parameters)
			{
				indexWriter.WriteHashValue(IoHash.Compute(parameter));
			}
			indexWriter.EndUniformArray();

			// blocks can contain object ids but we want them deterministic if used in the tests so disabling for now
			/*indexWriter.BeginUniformArray("ids", CbFieldType.ObjectId);
			foreach (byte[] _ in parameters)
			{
				indexWriter.WriteObjectIdValue(CbObjectId.NewObjectId());
			}
			indexWriter.EndUniformArray();*/

			indexWriter.BeginObject("metadata");
			indexWriter.WriteString("createdBy", "jupiter-tests");
			indexWriter.EndObject();
			indexWriter.EndObject();
			byte[] indexBuffer = indexWriter.ToByteArray();

			return (blockData, indexBuffer);
		}

		private TestServer? _server;
		private HttpClient? _httpClient;
		protected NamespaceId TestNamespace { get; init; }
		protected BucketId BucketId { get; init; } = new BucketId("project.type.branch.platform");
		protected BucketId SearchBucketId { get; init; } = new BucketId("searchProject.type.branch.platform");

		private byte[] _looseFileContents = null!;
		private byte[] _smallFile1Contents = null!;
		private byte[] _smallFile2Contents = null!;
		private byte[] _largeFileContents = null!;
		
		private byte[] _block0Contents = null!;
		private BlobId _block0Hash = null!;
		private byte[] _block0Index = null!;

		private BlobId _looseFileHash = null!;
		private BlobId _largeFileHash = null!;

		private byte[] _existingBlockContents = null!;
		private BlobId _existingBlockBlobId = null!;
		private byte[] _existingBlockIndex = null!;

		// base line for when builds got created so we can do comparision search
		private DateTime _creationBaseline;

		[TestInitialize]
		public async Task SetupAsync()
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				// we are not reading the base appSettings here as we want exact control over what runs in the tests
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings())
				.AddEnvironmentVariables()
				.Build();

			Logger logger = new LoggerConfiguration()
				.ReadFrom.Configuration(configuration)
				.CreateLogger();

			TestServer server = new TestServer(new WebHostBuilder()
				.UseConfiguration(configuration)
				.UseEnvironment("Testing")
				.ConfigureServices(collection => collection.AddSerilog(logger))
				.UseStartup<JupiterStartup>()
			);
			_httpClient = server.CreateClient();
			_server = server;

			// Seed storage
			await SeedAsync(_server.Services);
		}

		protected abstract IEnumerable<KeyValuePair<string, string?>> GetSettings();

		protected virtual async Task SeedAsync(IServiceProvider services)
		{
			CompressedBufferUtils compressedBufferUtils = services.GetService<CompressedBufferUtils>()!;

			// read the raw contents
			byte[] looseFileContents = await File.ReadAllBytesAsync("Builds/TestData/SampleBuild/loose-file.bin");
			byte[] smallFile1Contents = await File.ReadAllBytesAsync("Builds/TestData/SampleBuild/small-file-1.bin");
			byte[] smallFile2Contents = await File.ReadAllBytesAsync("Builds/TestData/SampleBuild/small-file-2.bin");
			byte[] largeFileContents = await File.ReadAllBytesAsync("Builds/TestData/SampleBuild/large-file.bin");

			// calculate hash of the uncompressed content
			_looseFileHash = BlobId.FromBlob(looseFileContents);
			_largeFileHash = BlobId.FromBlob(largeFileContents);

			// compress the content and use that
			{
				using MemoryStream ms = new MemoryStream();
				compressedBufferUtils.CompressContent(ms, OoodleCompressorMethod.Kraken, OoodleCompressionLevel.Fast, looseFileContents);
				_looseFileContents = ms.ToArray();
			}

			{
				using MemoryStream ms = new MemoryStream();
				compressedBufferUtils.CompressContent(ms, OoodleCompressorMethod.Kraken, OoodleCompressionLevel.Fast, smallFile1Contents);
				_smallFile1Contents = ms.ToArray();
			}

			{
				using MemoryStream ms = new MemoryStream();
				compressedBufferUtils.CompressContent(ms, OoodleCompressorMethod.Kraken, OoodleCompressionLevel.Fast, smallFile2Contents);
				_smallFile2Contents = ms.ToArray();
			}

			{
				using MemoryStream ms = new MemoryStream();
				compressedBufferUtils.CompressContent(ms, OoodleCompressorMethod.Kraken, OoodleCompressionLevel.Fast, largeFileContents);
				_largeFileContents = ms.ToArray();
			}

			(_block0Contents, _block0Index) = CreateBlockContents(_smallFile1Contents, _smallFile2Contents);
			_block0Hash = BlobId.FromBlob(_block0Contents);

			byte[] file1Contents = await File.ReadAllBytesAsync("Builds/TestData/ExistingBlocks/file-1.bin");
			byte[] file2Contents = await File.ReadAllBytesAsync("Builds/TestData/ExistingBlocks/file-2.bin");

			(_existingBlockContents, _existingBlockIndex) = CreateBlockContents(file1Contents, file2Contents);
			_existingBlockBlobId = BlobId.FromBlob(_existingBlockContents);
			BlobId blockMetadataId = BlobId.FromBlob(_existingBlockIndex);

			IBlobService blobService = services.GetService<IBlobService>()!;
			await blobService.PutObjectAsync(TestNamespace, _existingBlockContents, _existingBlockBlobId);
			await blobService.PutObjectAsync(TestNamespace, _existingBlockIndex, blockMetadataId);

			BlockContext blockContext = new BlockContext("test-project-blocks.branch-blocks.windows");
			IBlockStore blockStore = services.GetService<IBlockStore>()!;
			await blockStore.PutBlockMetadataAsync(TestNamespace, _existingBlockBlobId, blockMetadataId);
			await blockStore.AddBlockToContextAsync(TestNamespace, blockContext, blockMetadataId);

			CbObject GetSearchBuild0(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1337);
				writer.WriteString("platform", "windows");
				writer.WriteDateTime("createdAt", baseline);

				writer.EndObject();
				return writer.ToObject();
			}

			CbObject GetSearchBuild1(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1338);
				writer.WriteString("platform", "windows");
				writer.WriteDateTime("createdAt", baseline.AddHours(1.1));

				writer.EndObject();
				return writer.ToObject();
			}

			CbObject GetSearchBuild2(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1339);
				writer.WriteString("platform", "windows");
				writer.WriteDateTime("createdAt", baseline.AddHours(2.1));

				writer.EndObject();
				return writer.ToObject();
			}

			CbObject GetSearchBuild3(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1340);
				writer.WriteString("platform", "windows");
				writer.WriteDateTime("createdAt", baseline.AddHours(3.1));

				writer.EndObject();
				return writer.ToObject();
			}

			CbObject GetSearchBuild4(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1341);
				writer.WriteString("platform", "windows");
				writer.WriteDateTime("createdAt", baseline.AddHours(4.1));

				writer.EndObject();
				return writer.ToObject();
			}

			CbObject GetSearchBuild5(DateTime baseline)
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();

				writer.WriteInteger("changelist", 1341);
				writer.WriteString("platform", "linux");
				writer.WriteDateTime("createdAt", baseline.AddHours(5.1));

				writer.EndObject();
				return writer.ToObject();
			}

			_creationBaseline = DateTime.Now.AddDays(-1);
			IBuildStore buildStore = services.GetService<IBuildStore>()!;
			uint ttl = 5000u;
			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-0"), GetSearchBuild0(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-0"));

			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-1"), GetSearchBuild1(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-1"));

			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-2"), GetSearchBuild2(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-2"));

			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-3"), GetSearchBuild3(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-3"));
			
			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-4"), GetSearchBuild4(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-4"));

			await buildStore.PutBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-5"), GetSearchBuild5(_creationBaseline), ttl);
			await buildStore.FinalizeBuildAsync(TestNamespace, SearchBucketId, new BuildName("search-build-5"));
		}

		protected abstract Task Teardown(IServiceProvider provider);

		[TestCleanup]
		public async Task MyTeardownAsync()
		{
			await Teardown(_server!.Services);
		}

		/// <summary>
		/// uploads and fetches a new build that does not exist
		/// </summary>
		/// <returns></returns>
		[TestMethod]
		public async Task GetPutDeleteNewBuildAsync()
		{
			CbObject sampleBuild = GetSampleBuildObject();
			CbObject sampleBuildPartObject = GetSampleBuildPartObject();

			BuildName buildName = new BuildName("test-build");
			
			// we hardcode the partId so that we always overwrite it, thus we do not need to cleanup the db between runs of the test
			CbObjectId objectId = CbObjectId.Parse("d12ac1ba0000000150aca240");

			// register the build
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuild.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the first build part
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuildPartObject.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				PutObjectResponse response = await result.Content.ReadAsAsync<PutObjectResponse>();

				// all files should be missing
				Assert.AreEqual(3, response.Needs.Length);
			}

			// upload each blob
			{
				using HttpContent requestContent = new ByteArrayContent(_looseFileContents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blobs/{_looseFileHash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			
			// upload each blob
			{
				using HttpContent requestContent = new ByteArrayContent(_largeFileContents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blobs/{_largeFileHash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the block
			{
				using HttpContent requestContent = new ByteArrayContent(_block0Contents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{_block0Hash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the block metadata
			{
				using HttpContent requestContent = new ByteArrayContent(_block0Index);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{_block0Hash}/metadata", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// verify that all files in the part is uploaded
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuildPartObject.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				PutObjectResponse response = await result.Content.ReadAsAsync<PutObjectResponse>();

				// all parts are now present
				Assert.AreEqual(0, response.Needs.Length);
			}

			// finish the build upload
			{
				using HttpResponseMessage result = await _httpClient!.PostAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/finalize", UriKind.Relative), null);
				result.EnsureSuccessStatusCode();
			}

			// fetch the submitted build
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}.uecb", UriKind.Relative));
				result.EnsureSuccessStatusCode();

				byte[] response = await result.Content.ReadAsByteArrayAsync();
				CbObject o = new CbObject(response);

				Assert.AreEqual("windows", o["platform"].AsString());
				Assert.AreEqual("test-project", o["project"].AsString());
				Assert.AreEqual("branch", o["branch"].AsString());

				// verify that the parts of the build are listed
				Assert.AreNotEqual(CbField.Empty, o.Find("parts"), "parts field missing");
				CbObject parts = o["parts"].AsObject();
				Assert.AreNotEqual(CbObject.Empty, parts);
				Assert.AreEqual(1, parts.Count());
				CbField part = parts.First();
				Utf8String partName = part.Name;
				CbObjectId partId = part.AsObjectId();

				Assert.AreEqual("samplePart", partName.ToString());
				Assert.AreEqual(objectId, partId);
			}

			// fetch the submitted build part
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}", UriKind.Relative));
				result.EnsureSuccessStatusCode();

				byte[] response = await result.Content.ReadAsByteArrayAsync();
				CbObject o = new CbObject(response);

				CollectionAssert.AreEqual(o.ToList(), sampleBuildPartObject.ToList());
			}

			// delete the build
			{
				using HttpResponseMessage result = await _httpClient!.DeleteAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}", UriKind.Relative));
				result.EnsureSuccessStatusCode();
			}

			// make sure the build and part can not be found
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}", UriKind.Relative));
				Assert.AreEqual(HttpStatusCode.NotFound, result.StatusCode);
			}

			// fetch the submitted build part
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}", UriKind.Relative));
				Assert.AreEqual(HttpStatusCode.NotFound, result.StatusCode);
			}
		}

		/// <summary>
		/// lists blocks to find a block to use and submits new blocks
		/// </summary>
		/// <returns></returns>
		[TestMethod]
		public async Task ListAndUseBlocksAsync()
		{
			// register a build so we can reason about its block context
			// this build references an existing block as well as a new one
			CbObject blockBuild = GetBlockBuildObject();
			BuildName buildName = new BuildName("test-build-blocks");
			
			(byte[] newBlockContents, byte[] newBlockIndex) = CreateBlockContents(_smallFile2Contents);
			BlobId newBlockHash = BlobId.FromBlob(newBlockContents);

			CbObject blockBuildPartObject = GetBlockBuildPartObject(newBlockHash);
			CbObjectId objectId = CbObjectId.Parse("d12c8f4100000001aea6602c");

			// register the build
			{
				using HttpContent requestContent = new ByteArrayContent(blockBuild.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// list blocks, one block should already exist
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/listBlocks", UriKind.Relative));
				result.EnsureSuccessStatusCode();

				byte[] listBlocksResponse = await result.Content.ReadAsByteArrayAsync();
				CbObject o = new CbObject(listBlocksResponse);
				Assert.AreNotEqual(CbField.Empty, o["blocks"]);
				CbArray blocks = o["blocks"].AsArray();

				Assert.AreEqual(1, blocks.Count);
				// Check that the one block that did exist was the one we expected
				foreach (CbField field in blocks)
				{
					CollectionAssert.AreEqual(_existingBlockIndex, field.AsObject().GetView().ToArray());	
				}
			}

			// upload the new block
			{
				using HttpContent requestContent = new ByteArrayContent(newBlockContents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{newBlockHash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the new block metadata
			{
				using HttpContent requestContent = new ByteArrayContent(newBlockIndex);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{newBlockHash}/metadata", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// verify that all files in the part is uploaded
			{
				using HttpContent requestContent = new ByteArrayContent(blockBuildPartObject.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				PutObjectResponse response = await result.Content.ReadAsAsync<PutObjectResponse>();

				// all parts are now present
				Assert.AreEqual(0, response.Needs.Length);
			}

			// finish the build upload
			{
				using HttpResponseMessage result = await _httpClient!.PostAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/finalize", UriKind.Relative), null);
				result.EnsureSuccessStatusCode();
			}

			// list blocks again, make sure that the new block is found
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/listBlocks", UriKind.Relative));
				result.EnsureSuccessStatusCode();

				byte[] listBlocksResponse = await result.Content.ReadAsByteArrayAsync();
				CbObject o = new CbObject(listBlocksResponse);
				Assert.AreNotEqual(CbField.Empty, o["blocks"]);
				CbArray blocks = o["blocks"].AsArray();

				Assert.AreEqual(2, blocks.Count);
				List<CbField> arrayFields = blocks.ToList();
				ReadOnlyMemory<byte> view0;
				Assert.IsTrue(arrayFields[0].TryGetView(out view0));
				byte[] bytes0 = view0.ToArray();

				ReadOnlyMemory<byte> view1;
				Assert.IsTrue(arrayFields[1].TryGetView(out view1));
				byte[] bytes1 = view1.ToArray();

				// the blocks were just updated in the finalize, thus the sorting is not strictly defined (as they are both used in the lastest build and thus their use time is now)
				CollectionAssert.AreEqual(bytes0.Length == newBlockIndex.Length ? newBlockIndex : _existingBlockIndex, bytes0);
				CollectionAssert.AreEqual(bytes1.Length == newBlockIndex.Length ? newBlockIndex : _existingBlockIndex, bytes1);
			}
		}

		/// <summary>
		/// given a couple of builds do searches for them
		/// </summary>
		/// <returns></returns>
		[TestMethod]
		public async Task SearchBuildJsonAsync()
		{
			// Greater then search
			{
				using StringContent content = new StringContent("{ \"query\": { \"changelist\": { \"$gt\": 1338 }}}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(4, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());
			}

			// Greater then search with max results
			{
				using StringContent content = new StringContent("{ \"query\": { \"changelist\": { \"$gt\": 1338} }, \"options\": { \"limit\": 1 }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			// Less then search
			{
				using StringContent content = new StringContent("{ \"query\": { \"changelist\": { \"$lt\": 1338} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-0", searchResult.Results[0].BuildName.ToString());
			}

			// Less then or equal search
			{
				using StringContent content = new StringContent("{ \"query\": { \"changelist\": { \"$lte\": 1338} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(2, searchResult.Results.Count);

				Assert.AreEqual("search-build-1", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[1].BuildName.ToString());
			}

			// Equal search
			{
				using StringContent content = new StringContent("{ \"query\": { \"platform\": { \"$eq\": \"windows\"} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(5, searchResult.Results.Count);

				Assert.AreEqual("search-build-4", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[3].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[4].BuildName.ToString());
			}

			// Not Equals search
			{
				using StringContent content = new StringContent("{ \"query\": { \"platform\": { \"$neq\": \"windows\"} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			// In search
			{
				using StringContent content = new StringContent("{ \"query\": { \"platform\": { \"$in\": [\"windows\", \"linux\"]} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(6, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[4].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[5].BuildName.ToString());
			}

			// Not in search
			{
				using StringContent content = new StringContent("{ \"query\": { \"platform\": { \"$nin\": [\"windows\"]} }}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			// Date Time search greater then
			{
				using StringContent content = new StringContent($"{{ \"query\": {{ \"createdAt\": {{ \"$gt\": \"{_creationBaseline.AddHours(2)}\"}} }}}}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(4, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());
			}

			// Date Time search between
			{
				using StringContent content = new StringContent($"{{ \"query\": {{ \"createdAt\": {{ \"$gt\": \"{_creationBaseline.AddHours(2)}\", \"$lt\": \"{_creationBaseline.AddHours(4)}\"}} }}}}");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(2, searchResult.Results.Count);

				Assert.AreEqual("search-build-3", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[1].BuildName.ToString());
			}

			// Or Search
			{
				using StringContent content = new StringContent("{ \"query\": { \"$or\": { \"changelist\": { \"$lte\": 1338 }, \"platform\": { \"$eq\": \"linux\" } } } }");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(3, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[2].BuildName.ToString());
			}
		}

		/// <summary>
		/// uploads a new build, checks its ttl and attempts to fetch it
		/// </summary>
		/// <returns></returns>
		[TestMethod]
		public async Task BuildTTLAsync()
		{
			CbObject sampleBuild = GetSampleBuildObject();
			CbObject sampleBuildPartObject = GetSampleBuildPartObject();

			BuildName buildName = new BuildName("test-build-ttl");
			
			// we hardcode the partId so that we always overwrite it, thus we do not need to cleanup the db between runs of the test
			CbObjectId objectId = CbObjectId.Parse("d12ac1ba0000000150aca240");

			// register the build
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuild.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the first build part
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuildPartObject.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				PutObjectResponse response = await result.Content.ReadAsAsync<PutObjectResponse>();

				// all files should be missing
				Assert.AreEqual(3, response.Needs.Length);
			}

			// upload each blob
			{
				using HttpContent requestContent = new ByteArrayContent(_looseFileContents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blobs/{_looseFileHash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			
			// upload each blob
			{
				using HttpContent requestContent = new ByteArrayContent(_largeFileContents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompressedBuffer);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blobs/{_largeFileHash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the block
			{
				using HttpContent requestContent = new ByteArrayContent(_block0Contents);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{_block0Hash}", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// upload the block metadata
			{
				using HttpContent requestContent = new ByteArrayContent(_block0Index);
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}/blocks/{_block0Hash}/metadata", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
			}

			// verify that all files in the part is uploaded
			{
				using HttpContent requestContent = new ByteArrayContent(sampleBuildPartObject.GetView().ToArray());
				requestContent.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/parts/{objectId}.json", UriKind.Relative), requestContent);
				result.EnsureSuccessStatusCode();
				PutObjectResponse response = await result.Content.ReadAsAsync<PutObjectResponse>();

				// all parts are now present
				Assert.AreEqual(0, response.Needs.Length);
			}

			// finish the build upload
			{
				using HttpResponseMessage result = await _httpClient!.PostAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/finalize", UriKind.Relative), null);
				result.EnsureSuccessStatusCode();
			}

			// fetch the submitted build
			{
				using HttpResponseMessage result = await _httpClient!.GetAsync(new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}.uecb", UriKind.Relative));
				result.EnsureSuccessStatusCode();
			}

			// fetch the submitted builds ttl
			{
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/ttl", UriKind.Relative));
				request.Headers.Add("Accept", MediaTypeNames.Application.Json);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				GetTTLResponse? ttlResponse = await result.Content.ReadAsAsync<GetTTLResponse>();
				// default ttl is 14 days or 1209600 seconds
				Assert.IsTrue(ttlResponse.TTL <= 1209600u);
				Assert.IsTrue(ttlResponse.TTL >= 1209000u);
			}

			// update the ttl
			{
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/updateTTL", UriKind.Relative));
				request.Headers.Add("Accept", MediaTypeNames.Application.Json);
				using StringContent content = new StringContent("{ \"ttl\": 1338 }");
				content.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Json);
				request.Content = content;
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();
			}

			// fetch the ttl to make sure its updated
			{
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, new Uri($"api/v2/builds/{TestNamespace}/{BucketId}/{buildName}/ttl", UriKind.Relative));
				request.Headers.Add("Accept", MediaTypeNames.Application.Json);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				GetTTLResponse? ttlResponse = await result.Content.ReadAsAsync<GetTTLResponse>();
				// ttl starts to countdown when its submitted above so give it some fudge to vary
				Assert.IsTrue(ttlResponse.TTL <= 1338u);
				Assert.IsTrue(ttlResponse.TTL >= 1300u);
			}
		}

		/// <summary>
		/// given a couple of builds do searches for them with queries being compact binary
		/// </summary>
		/// <returns></returns>
		[TestMethod]
		public async Task SearchBuildCompactBinaryAsync()
		{
			// Greater then search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("changelist");
				writer.WriteInteger("$gt", 1338);
				writer.EndObject(); // changelist
				writer.EndObject(); // query
				writer.EndObject();
				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);

				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(4, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());
			}

			// Greater then search with max results
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("changelist");
				writer.WriteInteger("$gt", 1338);
				writer.EndObject(); // changelist
				writer.EndObject(); // query
				writer.BeginObject("options");
				writer.WriteInteger("limit", 1);
				writer.EndObject(); // options
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			
			// Less then search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("changelist");
				writer.WriteInteger("$lt", 1338);
				writer.EndObject(); // changelist
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-0", searchResult.Results[0].BuildName.ToString());
			}

			// Less then or equal search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("changelist");
				writer.WriteInteger("$lte", 1338);
				writer.EndObject(); // changelist
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(2, searchResult.Results.Count);

				Assert.AreEqual("search-build-1", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[1].BuildName.ToString());
			}

			// Equal search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("platform");
				writer.WriteString("$eq", "windows");
				writer.EndObject(); // platform
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(5, searchResult.Results.Count);

				Assert.AreEqual("search-build-4", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[3].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[4].BuildName.ToString());
			}

			// Not Equals search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("platform");
				writer.WriteString("$neq", "windows");
				writer.EndObject(); // platform
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			// In search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("platform");
				writer.BeginArray("$in");
				writer.WriteStringValue("windows");
				writer.WriteStringValue("linux");
				writer.EndArray(); // in
				writer.EndObject(); // platform
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(6, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[4].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[5].BuildName.ToString());
			}

			// Not in search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("platform");
				writer.BeginArray("$nin");
				writer.WriteStringValue("windows");
				writer.EndArray(); // in
				writer.EndObject(); // platform
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(1, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
			}

			// Date Time search greater then
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("createdAt");
				writer.WriteDateTime("$gt", _creationBaseline.AddHours(2));
				writer.EndObject(); // createdAt
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(4, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-4", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-3", searchResult.Results[2].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[3].BuildName.ToString());

			}

			// Date Time search between
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("createdAt");
				writer.WriteDateTime("$gt", _creationBaseline.AddHours(2));
				writer.WriteDateTime("$lt", _creationBaseline.AddHours(4));
				writer.EndObject(); // createdAt
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(2, searchResult.Results.Count);

				Assert.AreEqual("search-build-3", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-2", searchResult.Results[1].BuildName.ToString());
			}

			// Or Search
			{
				CbWriter writer = new CbWriter();
				writer.BeginObject();
				writer.BeginObject("query");
				writer.BeginObject("$or");
				writer.BeginObject("changelist");
				writer.WriteInteger("$lte", 1338);
				writer.EndObject(); // changelist
				writer.BeginObject("platform");
				writer.WriteString("$eq", "linux");
				writer.EndObject(); // platform
				writer.EndObject(); // or
				writer.EndObject(); // query
				writer.EndObject();

				using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, new Uri($"api/v2/builds/{TestNamespace}/{SearchBucketId}/search", UriKind.Relative));
				request.Content = content;
				request.Headers.Add("Accept", CustomMediaTypeNames.UnrealCompactBinary);
				using HttpResponseMessage result = await _httpClient!.SendAsync(request);
				result.EnsureSuccessStatusCode();

				SearchResult searchResult = await result.Content.ReadAsCompactBinaryAsync<SearchResult>();
				Assert.AreEqual(3, searchResult.Results.Count);

				Assert.AreEqual("search-build-5", searchResult.Results[0].BuildName.ToString());
				Assert.AreEqual("search-build-1", searchResult.Results[1].BuildName.ToString());
				Assert.AreEqual("search-build-0", searchResult.Results[2].BuildName.ToString());
			}
		}

		private static CbObject GetBlockBuildObject()
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("project", "test-project-blocks");
			writer.WriteString("branch", "branch-blocks");
			writer.WriteString("baselineBranch", "dev-main-blocks");
			writer.WriteString("platform", "windows");
			writer.EndObject();

			return writer.ToObject();
		}

		CbObject GetBlockBuildPartObject(BlobId newBlockHash)
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("name", "samplePart");
			writer.WriteBinaryAttachment("existingBlock", _existingBlockBlobId.AsIoHash());
			writer.WriteBinaryAttachment("newBlock", newBlockHash.AsIoHash());
			writer.EndObject();

			return writer.ToObject();
		}

		static CbObject GetSampleBuildObject()
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("project", "test-project");
			writer.WriteString("branch", "branch");
			writer.WriteString("baselineBranch", "dev-main");
			writer.WriteString("platform", "windows");
			writer.EndObject();

			return writer.ToObject();
		}

		CbObject GetSampleBuildPartObject()
		{
			CbWriter writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("name", "samplePart");
			writer.WriteBinaryAttachment("looseFile", _looseFileHash.AsIoHash());
			writer.WriteBinaryAttachment("block0", _block0Hash.AsIoHash());
			writer.WriteBinaryAttachment("largeFile", _largeFileHash.AsIoHash());
			writer.EndObject();

			return writer.ToObject();
		}
	}

	[TestClass]
	public class MemoryBuildTests : BuildTests
	{
		public MemoryBuildTests() : base("memory")
		{
		}
		protected override IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BuildStoreImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.Memory.ToString()),
			};
		}

		protected override Task SeedAsync(IServiceProvider provider)
		{
			return base.SeedAsync(provider);
		}

		protected override Task Teardown(IServiceProvider provider)
		{
			return Task.CompletedTask;
		}
	}
	
	[TestClass]
	public class ScyllaBuildTests : BuildTests
	{
		public ScyllaBuildTests() : base("scylla")
		{
		}
		protected override IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.Scylla.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.Scylla.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.Scylla.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BuildStoreImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.Scylla.ToString()),
			};
		}

		protected override Task SeedAsync(IServiceProvider provider)
		{
			return base.SeedAsync(provider);
		}

		protected override Task Teardown(IServiceProvider provider)
		{
			return Task.CompletedTask;
		}
	}
}
