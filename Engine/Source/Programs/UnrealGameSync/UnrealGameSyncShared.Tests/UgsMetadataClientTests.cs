// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Ugs;
using UnrealGameSync.Metadata;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// UgsMetadataClient builds the metadata service's query URLs and reads its responses. A fake handler captures
	/// the requests and serves canned JSON, including a sample captured from the Fortnite Main feed.
	/// </summary>
	public sealed class UgsMetadataClientTests
	{
		sealed class FakeHandler : HttpMessageHandler
		{
			public List<Uri> Requests { get; } = new List<Uri>();
			public string ResponseJson { get; set; } = "{}";
			public HttpStatusCode StatusCode { get; set; } = HttpStatusCode.OK;

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				Requests.Add(request.RequestUri!);
				HttpResponseMessage response = new HttpResponseMessage(StatusCode) { Content = new StringContent(ResponseJson, Encoding.UTF8, "application/json") };
				return Task.FromResult(response);
			}
		}

		const string SampleJson = @"{
  ""sequenceNumber"": 639265025957475200,
  ""items"": [
    { ""change"": 58816202, ""project"": """",
      ""badges"": [ { ""name"": ""EdTest"", ""url"": ""https://horde.example.com/job/6abf0b7c3d0e231674bdbcee?label=17"", ""state"": ""Starting"" },
                    { ""name"": ""CanEcoCoronado"", ""state"": ""Success"" } ],
      ""users"": [ { ""user"": ""some.user"", ""syncTime"": 639264783692713500 }, { ""user"": ""other.user"", ""vote"": ""Good"", ""starred"": true } ] },
    { ""change"": 58816060, ""project"": """", ""badges"": [ { ""name"": ""Merge"", ""state"": ""Warning"" } ] }
  ]
}";

		[Fact]
		public async Task GetMetadataAsyncBuildsTheQueryTheServerExpects()
		{
			FakeHandler handler = new FakeHandler { ResponseJson = "{\"sequenceNumber\":1,\"items\":[]}" };
			using HttpClient httpClient = new HttpClient(handler);
			using UgsMetadataClient client = new UgsMetadataClient("https://horde.example.com/ugs/", httpClient);

			Assert.Equal("https://horde.example.com/ugs", client.ApiUrl);

			await client.GetMetadataAsync("//fortnite/main", "fortnitegame", 1, 5, CancellationToken.None);
			Assert.Equal("https://horde.example.com/ugs/api/metadata?stream=%2F%2Ffortnite%2Fmain&minchange=1&maxchange=5&project=fortnitegame", handler.Requests[0].ToString());

			await client.GetMetadataAsync("//fortnite/main", "", 7, null, CancellationToken.None);
			Assert.Equal("https://horde.example.com/ugs/api/metadata?stream=%2F%2Ffortnite%2Fmain&minchange=7", handler.Requests[1].ToString());

			await client.GetMetadataAsync("//fortnite/main", null, 7, 9, CancellationToken.None);
			Assert.Equal("https://horde.example.com/ugs/api/metadata?stream=%2F%2Ffortnite%2Fmain&minchange=7&maxchange=9", handler.Requests[2].ToString());
		}

		[Fact]
		public async Task GetMetadataAsyncReadsACapturedFeedSample()
		{
			FakeHandler handler = new FakeHandler { ResponseJson = SampleJson };
			using HttpClient httpClient = new HttpClient(handler);
			using UgsMetadataClient client = new UgsMetadataClient("https://horde.example.com/ugs", httpClient);

			GetUgsMetadataListResponse response = await client.GetMetadataAsync("//fortnite/main", "fortnitegame", 58816000, 58817000, CancellationToken.None);

			Assert.Equal(639265025957475200L, response.SequenceNumber);
			Assert.Equal(2, response.Items.Count);

			GetUgsMetadataResponse first = response.Items[0];
			Assert.Equal(58816202, first.Change);
			Assert.Equal("", first.Project);
			Assert.NotNull(first.Badges);
			Assert.Equal(UgsBadgeState.Starting, first.Badges![0].State);
			Assert.Equal("https://horde.example.com/job/6abf0b7c3d0e231674bdbcee?label=17", first.Badges[0].Url!.ToString());
			Assert.Null(first.Badges[1].Url);
			Assert.NotNull(first.Users);
			Assert.Null(first.Users![0].Vote);
			Assert.Equal(UgsUserVote.Good, first.Users[1].Vote);
			Assert.True(first.Users[1].Starred);

			GetUgsMetadataResponse second = response.Items[1];
			Assert.Null(second.Users);
			Assert.Equal(UgsBadgeState.Warning, second.Badges![0].State);
		}

		[Fact]
		public async Task GetApiVersionAsyncReadsTheVersionAndDefaultsToOne()
		{
			FakeHandler handler = new FakeHandler { ResponseJson = "{\"version\":2}" };
			using HttpClient httpClient = new HttpClient(handler);
			using UgsMetadataClient client = new UgsMetadataClient("https://horde.example.com/ugs", httpClient);

			Assert.Equal(2, await client.GetApiVersionAsync(CancellationToken.None));
			Assert.Equal("https://horde.example.com/ugs/api/latest", handler.Requests[0].ToString());

			// The legacy server's response has no version field
			handler.ResponseJson = "{\"lastBuildId\":10}";
			Assert.Equal(1, await client.GetApiVersionAsync(CancellationToken.None));
		}

		[Fact]
		public async Task GetMetadataAsyncThrowsOnHttpErrors()
		{
			FakeHandler handler = new FakeHandler { StatusCode = HttpStatusCode.NotFound, ResponseJson = "<html>Horde Server</html>" };
			using HttpClient httpClient = new HttpClient(handler);
			using UgsMetadataClient client = new UgsMetadataClient("https://horde.example.com/ugs", httpClient);

			await Assert.ThrowsAsync<HttpRequestException>(() => client.GetMetadataAsync("//fortnite/main", null, 1, 2, CancellationToken.None));
		}
	}
}
