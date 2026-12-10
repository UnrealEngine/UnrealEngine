// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.DataStore;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.Objects;

/// <summary>Exercise the shared DTOs through the existing HTTP formatters before adding the native controller.</summary>
[TestClass]
public class DataStoreProtocolSerializationTests : FunctionalTestBase
{
	private HttpClient? _client;

	[TestInitialize]
	public async Task SetupAsync()
	{
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer()
			.ConfigureServices(services => services.AddControllers(options =>
			{
				options.ReturnHttpNotAcceptable = true;
				options.InputFormatters.Add(new CbInputFormatter());
				options.OutputFormatters.Add(new CbOutputFormatter());
			}).AddApplicationPart(typeof(DataStoreProtocolFixtureController).Assembly)
				.AddJsonOptions(options => BaseStartup.ConfigureJsonOptions(options.JsonSerializerOptions)))
			.Configure(app =>
			{
				app.UseRouting();
				app.UseEndpoints(endpoints => endpoints.MapControllers());
			})).Build());
		await host.StartAsync();
		_client = host.GetTestClient();
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
		_client?.Dispose();
		await CleanupHostsAsync();
	}

	[TestMethod]
	[DataRow("application/json", false)]
	[DataRow("application/x-ue-cb", false)]
	[DataRow("application/json", true)]
	[DataRow("application/x-ue-cb", true)]
	public async Task ExistingFormattersBindPutModelsAsync(string mediaType, bool isFinalized)
	{
		byte[] payload = Convert.FromHexString(DataStoreProtocolFixtureController.RefPayload);
		DataStorePutRequest model = new DataStorePutRequest { Payload = payload, IsFinalized = isFinalized };
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Put, "/protocol-fixture/record");
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(mediaType));
		request.Content = mediaType == "application/json" ? JsonContent.Create(model) : new ByteArrayContent(CbSerializer.Serialize(model).GetView().ToArray());
		request.Content.Headers.ContentType = new MediaTypeHeaderValue(mediaType);
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
		DataStorePutRequest copy = await ReadAsync<DataStorePutRequest>(response, mediaType);
		Assert.AreEqual(isFinalized, copy.IsFinalized);
		CollectionAssert.AreEqual(payload, copy.Payload.ToArray());
	}

	[TestMethod]
	[DataRow("application/json", false)]
	[DataRow("application/x-ue-cb", false)]
	[DataRow("application/json", true)]
	[DataRow("application/x-ue-cb", true)]
	public async Task ExistingFormattersPreserveRecordViewsAsync(string mediaType, bool projection)
	{
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, "/protocol-fixture/record?projection=" + projection);
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(mediaType));
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
		Assert.AreEqual(mediaType, response.Content.Headers.ContentType!.MediaType);
		DataStoreRecordResponse copy = await ReadAsync<DataStoreRecordResponse>(response, mediaType);
		byte[] payload = Convert.FromHexString(DataStoreProtocolFixtureController.RefPayload);
		Assert.IsTrue(copy.IsFinalized);
		Assert.AreEqual(payload.Length, copy.SerializedLength);
		if (projection)
		{
			Assert.IsNull(copy.Payload);
			Assert.IsTrue(copy.Header.HasValue);
			CollectionAssert.AreEqual(payload.AsMemory(0, 24).ToArray(), copy.Header.Value.ToArray());
		}
		else
		{
			Assert.IsNull(copy.Header);
			Assert.IsTrue(copy.Payload.HasValue);
			CollectionAssert.AreEqual(payload, copy.Payload.Value.ToArray());
		}
	}

	[TestMethod]
	[DataRow("application/json")]
	[DataRow("application/x-ue-cb")]
	public async Task ExistingFormattersPreserveProblemDetailsAsync(string mediaType)
	{
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, "/protocol-fixture/missing");
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(mediaType));
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/problem+json"));
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		Assert.AreEqual("application/problem+json", response.Content.Headers.ContentType!.MediaType);
		ProblemDetails? problem = await response.Content.ReadFromJsonAsync<ProblemDetails>();
		Assert.IsNotNull(problem);
		Assert.AreEqual(404, problem.Status);
		Assert.AreEqual("record_not_found", problem.Type);
		Assert.AreEqual("DataStore record was not found.", problem.Title);
	}

	[TestMethod]
	public async Task UnsupportedAcceptReturnsNotAcceptableAsync()
	{
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, "/protocol-fixture/record");
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/xml"));
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.NotAcceptable, response.StatusCode);
	}

	private static async Task<T> ReadAsync<T>(HttpResponseMessage response, string mediaType) where T : class => mediaType == "application/json"
		? (await response.Content.ReadFromJsonAsync<T>())!
		: CbSerializer.Deserialize<T>(await response.Content.ReadAsByteArrayAsync());
}

// This test-only controller does not expose the production datastore route or dispatch table operations.
public class DataStoreProtocolFixtureController : ControllerBase
{
	public const string RefPayload = "6437b3ac38465133ffb63b75273a8db548c55846fcffffff01020102030405060708090a0b0c0080ec012014d708616263";

	[HttpPut("/protocol-fixture/record")]
	public IActionResult Put([FromBody] DataStorePutRequest request) => Ok(request);

	[HttpGet("/protocol-fixture/record")]
	public IActionResult Record(bool projection = false)
	{
		byte[] payload = Convert.FromHexString(RefPayload);
		if (projection)
		{
			return Ok(new DataStoreRecordResponse { Header = payload.AsMemory(0, 24), SerializedLength = payload.Length, IsFinalized = true });
		}
		return Ok(new DataStoreRecordResponse { Payload = payload, SerializedLength = payload.Length, IsFinalized = true });
	}

	[HttpGet("/protocol-fixture/missing")]
	public IActionResult Missing() => NotFound(new ProblemDetails { Status = 404, Type = "record_not_found", Title = "DataStore record was not found." });
}
