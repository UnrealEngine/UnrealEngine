// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// `-Mode=UbaCloud -Provider=Gcp` setup, status, teardown and doctor. Setup makes one firewall rule
	/// (uba-cloud-&lt;install&gt;: tcp HelperPort from this workstation's IP to instances with the network tag
	/// uba-cloud-&lt;install&gt;); helper images carry the labels uba-cloud-install and uba-version (label-safe).
	/// </summary>
	sealed class UbaCloudGcpAdmin : IDisposable
	{
		readonly UbaCloudConfig _config;
		readonly UbaCloudSecret _token;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };

		public UbaCloudGcpAdmin(UbaCloudConfig config, UbaCloudSecret token, ILogger logger)
		{
			_config = config;
			_token = token;
			_logger = logger;
		}

		string Install => UbaCloudGcpProvider.LabelValue(_config.InstallId);
		string Zone => !String.IsNullOrEmpty(_config.Zone) ? _config.Zone : $"{_config.Region}-a";
		string Project => $"{(!String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint.TrimEnd('/') : "https://compute.googleapis.com")}/compute/v1/projects/{Uri.EscapeDataString(_config.GcpProject)}";

		/// <summary>The firewall rule's name.</summary>
		public string FirewallName => $"uba-cloud-{Install}";

		async Task<(int Status, JsonNode? Body)> SendAsync(HttpMethod method, string url, JsonNode? body, CancellationToken cancellationToken)
		{
			using HttpRequestMessage request = new(method, new Uri(url));
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token.Reveal());
			if (body != null)
			{
				request.Content = new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
			}
			using HttpResponseMessage response = await _http.SendAsync(request, cancellationToken);
			string text = await response.Content.ReadAsStringAsync(cancellationToken);
			try
			{
				return ((int)response.StatusCode, String.IsNullOrEmpty(text) ? null : JsonNode.Parse(text));
			}
			catch (JsonException)
			{
				return ((int)response.StatusCode, null);
			}
		}

		static string Error(JsonNode? body) => UbaCloudRedactor.Redact(body?["error"]?["message"]?.GetValue<string>() ?? "no body");

		async Task<List<JsonNode>> ListAsync(string url, CancellationToken cancellationToken)
		{
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Get, url, null, cancellationToken);
			if (status != 200)
			{
				throw new InvalidOperationException($"GET {url} failed ({status}): {Error(body)}");
			}
			return (body?["items"]?.AsArray() ?? []).Where(n => n != null).Select(n => n!).ToList();
		}

		/// <summary>This install's instances (name, status, expires epoch label).</summary>
		public async Task<List<(string Name, string Status, long? Expires)>> ListHelpersAsync(CancellationToken cancellationToken)
		{
			List<JsonNode> items = await ListAsync($"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances?filter={Uri.EscapeDataString($"labels.uba-cloud-install={Install}")}", cancellationToken);
			return items.Select(i => (i["name"]!.GetValue<string>(), i["status"]?.GetValue<string>() ?? "?",
				Int64.TryParse(i["labels"]?["uba-cloud-expires"]?.GetValue<string>(), out long e) ? (long?)e : null)).ToList();
		}

		/// <summary>Setup: the firewall rule for this workstation's IP (created, or its source range replaced). Idempotent.</summary>
		public async Task SetupAsync(string egressIp, CancellationToken cancellationToken)
		{
			JsonObject rule = new()
			{
				["name"] = FirewallName,
				["network"] = "global/networks/default",
				["direction"] = "INGRESS",
				["description"] = "UBA Cloud helpers: UBA agent port from the workstation only",
				["allowed"] = new JsonArray(new JsonObject { ["IPProtocol"] = "tcp", ["ports"] = new JsonArray(_config.HelperPort.ToString(System.Globalization.CultureInfo.InvariantCulture)) }),
				["sourceRanges"] = new JsonArray($"{egressIp}/32"),
				["targetTags"] = new JsonArray($"uba-cloud-{Install}"),
			};
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Post, $"{Project}/global/firewalls", rule, cancellationToken);
			if (status == 409)
			{
				// exists: replace its source range with the current IP (the threat model's T12: no stale addresses)
				(status, body) = await SendAsync(HttpMethod.Patch, $"{Project}/global/firewalls/{FirewallName}", new JsonObject { ["sourceRanges"] = new JsonArray($"{egressIp}/32") }, cancellationToken);
			}
			if (status != 200)
			{
				throw new InvalidOperationException($"firewall {FirewallName} failed ({status}): {Error(body)}");
			}
			_logger.LogInformation("UbaCloud setup: firewall rule {Rule} admits tcp:{Port} from {Ip} to tag uba-cloud-{Install}", FirewallName, _config.HelperPort, egressIp, Install);
		}

		/// <summary>An image of this install labelled with `ubaVersion` (label-safe), or null.</summary>
		public async Task<string?> FindImageAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			List<JsonNode> images = await ListAsync($"{Project}/global/images?filter={Uri.EscapeDataString($"labels.uba-cloud-install={Install}")}", cancellationToken);
			string want = UbaCloudGcpProvider.LabelValue(ubaVersion);
			return images.Where(i => i["labels"]?["uba-version"]?.GetValue<string>() == want).Select(i => i["name"]!.GetValue<string>()).FirstOrDefault();
		}

		/// <summary>Teardown: instances, the firewall rule, this install's images. Returns what was removed.</summary>
		public async Task<List<string>> TeardownAsync(bool deleteImages, CancellationToken cancellationToken)
		{
			List<string> removed = [];
			foreach ((string name, _, _) in await ListHelpersAsync(cancellationToken))
			{
				(int s, JsonNode? b) = await SendAsync(HttpMethod.Delete, $"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances/{name}", null, cancellationToken);
				if (s is 200 or 404)
				{
					removed.Add($"instance {name}");
				}
				else
				{
					_logger.LogWarning("UbaCloud teardown: instance {Name} not deleted ({Status}): {Error}", name, s, Error(b));
				}
			}
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Delete, $"{Project}/global/firewalls/{FirewallName}", null, cancellationToken);
			if (status == 200)
			{
				removed.Add($"firewall {FirewallName}");
			}
			else if (status != 404)
			{
				_logger.LogWarning("UbaCloud teardown: firewall {Rule} not deleted ({Status}): {Error}", FirewallName, status, Error(body));
			}
			if (deleteImages)
			{
				foreach (JsonNode image in await ListAsync($"{Project}/global/images?filter={Uri.EscapeDataString($"labels.uba-cloud-install={Install}")}", cancellationToken))
				{
					string name = image["name"]!.GetValue<string>();
					(int s, _) = await SendAsync(HttpMethod.Delete, $"{Project}/global/images/{name}", null, cancellationToken);
					if (s is 200 or 404)
					{
						removed.Add($"image {name}");
					}
				}
			}
			return removed;
		}

		/// <summary>Doctor: expired helpers, the image's UBA version vs this engine's.</summary>
		public async Task<List<string>> DoctorAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			List<string> findings = [];
			long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
			foreach ((string name, string status, long? expires) in await ListHelpersAsync(cancellationToken))
			{
				if (expires != null && expires < now)
				{
					findings.Add($"orphan: helper {name} ({status}) expired at {DateTimeOffset.FromUnixTimeSeconds(expires.Value):o}: -Teardown or the next build's sweep removes it");
				}
			}
			if (await FindImageAsync(ubaVersion, cancellationToken) == null)
			{
				findings.Add($"no helper image of this install for UBA {ubaVersion}: bake one (Engine/Extras/UBACloud/Images/bake.sh on a GCE VM; label it uba-cloud-install and uba-version) and pass -ImageId=");
			}
			return findings;
		}

		/// <inheritdoc/>
		public void Dispose() => _http.Dispose();
	}
}
