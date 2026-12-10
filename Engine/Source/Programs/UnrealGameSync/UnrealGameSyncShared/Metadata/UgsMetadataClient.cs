// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net.Http;
using System.Net.Http.Json;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Ugs;

namespace UnrealGameSync.Metadata
{
	/// <summary>
	/// One-shot client for the UGS metadata service (the Horde /ugs endpoints, or the legacy metadata server),
	/// which holds CI badges and user votes per change. The WinForms client polls this service incrementally
	/// in EventMonitor; this class is for callers that want one bounded query.
	/// </summary>
	public sealed class UgsMetadataClient : IDisposable
	{
		readonly HttpClient _httpClient;
		readonly bool _ownsHttpClient;

		/// <summary>
		/// Base URL of the service, without a trailing slash (eg. https://horde.example.com/ugs)
		/// </summary>
		public string ApiUrl { get; }

		/// <summary>
		/// Timeout for each request. Badges are supplementary, so callers should not wait on a slow server for long.
		/// </summary>
		public TimeSpan Timeout { get; init; } = TimeSpan.FromSeconds(20.0);

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="apiUrl">Base URL of the service</param>
		/// <param name="httpClient">Client to send requests with; a private one is created if null</param>
		/// <param name="ownsHttpClient">Whether to dispose <paramref name="httpClient"/> with this object</param>
		public UgsMetadataClient(string apiUrl, HttpClient? httpClient = null, bool ownsHttpClient = false)
		{
			ApiUrl = apiUrl.TrimEnd('/');
			if (httpClient == null)
			{
				_httpClient = new HttpClient();
				_ownsHttpClient = true;
			}
			else
			{
				_httpClient = httpClient;
				_ownsHttpClient = ownsHttpClient;
			}
		}

		public void Dispose()
		{
			if (_ownsHttpClient)
			{
				_httpClient.Dispose();
			}
		}

		class LatestResponse
		{
			public int Version { get; set; }
		}

		/// <summary>
		/// Queries the service's API version. Version 2 (Horde) serves /api/metadata; older servers report 1 or omit the field.
		/// </summary>
		public async Task<int> GetApiVersionAsync(CancellationToken cancellationToken)
		{
			LatestResponse? response = await GetAsync<LatestResponse>($"{ApiUrl}/api/latest", cancellationToken);
			return (response == null || response.Version == 0) ? 1 : response.Version;
		}

		/// <summary>
		/// Fetches badges and votes for a range of changes. The server has no limit of its own, so a range must
		/// always be given.
		/// </summary>
		/// <param name="stream">Stream, as returned by <see cref="SplitStreamAndProject"/> (eg. //ue5/main)</param>
		/// <param name="project">Project path within the stream, or null/empty for stream-wide metadata only</param>
		/// <param name="minChange">Lowest change to include</param>
		/// <param name="maxChange">Highest change to include, or null for no upper bound</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task<GetUgsMetadataListResponse> GetMetadataAsync(string stream, string? project, int minChange, int? maxChange, CancellationToken cancellationToken)
		{
			StringBuilder url = new StringBuilder();
			url.Append(ApiUrl).Append("/api/metadata?stream=").Append(Uri.EscapeDataString(stream));
			url.Append("&minchange=").Append(minChange);
			if (maxChange != null)
			{
				url.Append("&maxchange=").Append(maxChange.Value);
			}
			if (!String.IsNullOrEmpty(project))
			{
				url.Append("&project=").Append(Uri.EscapeDataString(project));
			}

			GetUgsMetadataListResponse? response = await GetAsync<GetUgsMetadataListResponse>(url.ToString(), cancellationToken);
			return response ?? new GetUgsMetadataListResponse();
		}

		async Task<T?> GetAsync<T>(string url, CancellationToken cancellationToken) where T : class
		{
			using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeoutSource.CancelAfter(Timeout);
			return await _httpClient.GetFromJsonAsync<T>(url, Utility.DefaultJsonSerializerOptions, timeoutSource.Token);
		}

		/// <summary>
		/// Splits a depot directory into the stream and project parameters the metadata service expects, the way the
		/// WinForms client's EventMonitor does: everything is lowercased, the stream is the first two path components
		/// and the project is whatever follows them. For example //Fortnite/Main/FortniteGame gives
		/// ("//fortnite/main", "fortnitegame"), and //UE5/Main gives ("//ue5/main", "").
		/// </summary>
		/// <param name="projectDirectory">Depot path of the project directory, typically ProjectInfo.TelemetryProjectIdentifier</param>
		public static (string Stream, string Project) SplitStreamAndProject(string projectDirectory)
		{
			string stream = projectDirectory.ToLowerInvariant().TrimEnd('/');
			string project = String.Empty;
			if (stream.StartsWith("//", StringComparison.Ordinal))
			{
				int nextIdx = stream.IndexOf('/', 2);
				if (nextIdx != -1)
				{
					nextIdx = stream.IndexOf('/', nextIdx + 1);
					if (nextIdx != -1)
					{
						project = stream.Substring(nextIdx + 1);
						stream = stream.Substring(0, nextIdx);
					}
				}
			}
			return (stream, project);
		}
	}
}
