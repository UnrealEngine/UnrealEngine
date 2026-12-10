// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Controllers;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public class CacheContentIdStore : RelayStore, IContentIdStore
	{

		public CacheContentIdStore(IOptionsMonitor<UpstreamRelaySettings> settings, IHttpClientFactory httpClientFactory, IServiceCredentials serviceCredentials) : base(settings, httpClientFactory, serviceCredentials)
		{
		}

		public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken)
		{
			foreach (BlobId blobIdentifier in blobIdentifiers)
			{
				using HttpRequestMessage putContentIdRequest = await BuildHttpRequestAsync(HttpMethod.Put, new Uri($"api/v1/content-id/{ns}/{contentId}/update/{blobIdentifier}/{compressedSize}/{rawSize}", UriKind.Relative), cancellationToken);
				using HttpResponseMessage response = await HttpClient.SendAsync(putContentIdRequest, cancellationToken);

				response.EnsureSuccessStatusCode();
			}
		}

		public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId identifier, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			using HttpRequestMessage request = await BuildHttpRequestAsync(HttpMethod.Get, new Uri($"api/v1/content-id/{ns}/{identifier}", UriKind.Relative), cancellationToken);
			using HttpResponseMessage response = await HttpClient.SendAsync(request, cancellationToken);
			if (response.StatusCode == HttpStatusCode.NotFound)
			{
				yield break;
			}
			response.EnsureSuccessStatusCode();
			ResolvedContentIdResponse resolved = await response.Content.ReadFromJsonAsync<ResolvedContentIdResponse>(cancellationToken) ?? throw new InvalidContentIdException(identifier);
			yield return new ContentIdMapping(0, resolved.Blobs);
		}
	}
}
