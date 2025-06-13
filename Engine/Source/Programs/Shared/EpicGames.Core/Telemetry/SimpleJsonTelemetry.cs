// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Net.Http;
using System.Text.Json;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace EpicGames.Core.Telemetry
{
	/// <summary>
	/// Simple telemetry wrapper for accessing JSON data
	/// </summary>
	public class SimpleJsonTelemetry
	{
		private readonly HttpClient _httpClient;

		/// <summary>
		/// Constructor
		/// </summary>
		public SimpleJsonTelemetry(string server)
		{
			_httpClient = new()
			{
				BaseAddress = new Uri(server),
			};
		}

		/// <summary>
		/// Fetch the data at a given endpoint and return it as string
		/// </summary>
		public async Task<T?> GetAsync<T>(string endpoint)
			where T: new()
		{
			try
			{
				using HttpResponseMessage response = await _httpClient.GetAsync(endpoint);

				response.EnsureSuccessStatusCode();

				System.IO.Stream responseStream = await response.Content.ReadAsStreamAsync();

				return await JsonSerializer.DeserializeAsync<T>(responseStream)!;
			}
			catch (HttpRequestException e)
			{
				Log.Logger.LogWarning("GetAsync: failed to retrieve {endpoint}: {1}", endpoint, e.Message);
				return new T();
			}
		}
	};
}
