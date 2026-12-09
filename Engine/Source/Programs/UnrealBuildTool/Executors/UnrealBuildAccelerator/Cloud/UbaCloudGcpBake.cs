// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// The automatic helper image bake for GCP (parity with <see cref="UbaCloudAwsBake"/>):
	///  1. the same archive (this engine's UBA agent files and the bake scripts, SHA-256 checked) goes to a temporary private
	///     GCS bucket with uniform bucket-level access;
	///  2. one standard (not spot) e2-standard-2 builder from Canonical's ubuntu-2404-lts-amd64 family, with the project's
	///     default service account limited to the devstorage.read_only scope, downloads it with a metadata-server token
	///     (nothing secret in its metadata), checks both hashes, runs bake.sh and powers off;
	///  3. images.insert from the builder's stopped boot disk, labelled uba-cloud-install and uba-version, family
	///     uba-helper-&lt;install&gt;;
	///  4. the builder (and its disk) and the bucket are deleted whatever happened.
	/// Helpers themselves run with no service account at all (UbaCloudGcpProvider).
	/// </summary>
	sealed class UbaCloudGcpBake : IDisposable
	{
		readonly UbaCloudConfig _config;
		readonly UbaCloudSecret _token;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromMinutes(5) };

		/// <summary>Seconds between polls (tests set it low).</summary>
		public int PollSeconds { get; set; } = 15;

		public UbaCloudGcpBake(UbaCloudConfig config, UbaCloudSecret token, ILogger logger)
		{
			_config = config;
			_token = token;
			_logger = logger;
		}

		string? Root => !String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint.TrimEnd('/') : null;
		string ComputeBase => (Root ?? "https://compute.googleapis.com") + "/compute/v1";
		string StorageBase => Root ?? "https://storage.googleapis.com";
		string Zone => !String.IsNullOrEmpty(_config.Zone) ? _config.Zone : $"{_config.Region}-a";
		string Project => $"{ComputeBase}/projects/{Uri.EscapeDataString(_config.GcpProject)}";
		string Install => UbaCloudGcpProvider.LabelValue(_config.InstallId);

		async Task<(int Status, JsonNode? Body)> SendAsync(HttpMethod method, string url, HttpContent? content, CancellationToken cancellationToken)
		{
			using HttpRequestMessage request = new(method, new Uri(url)) { Content = content };
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token.Reveal());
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

		async Task<JsonNode?> CheckedAsync(HttpMethod method, string url, HttpContent? content, string what, CancellationToken cancellationToken)
		{
			(int status, JsonNode? body) = await SendAsync(method, url, content, cancellationToken);
			if (status != 200)
			{
				throw new InvalidOperationException($"{what} failed ({status}): {UbaCloudRedactor.Redact(body?["error"]?["message"]?.GetValue<string>() ?? "no body")}");
			}
			return body;
		}

		static StringContent Json(JsonNode node) => new(node.ToJsonString(), Encoding.UTF8, "application/json");

		/// <summary>The builder's startup script. Exposed for tests.</summary>
		public static string BuilderStartupScript(string bucket, string outerSha, string innerSha, string storageBase = "https://storage.googleapis.com") => String.Join("\n",
			"#!/bin/bash",
			"set -euo pipefail",
			// R5 (UbaCloudAwsBake.cs:141): a failed step powers the builder off at once with a marker on the console, which
			// the poller reads (before, the builder kept running and setup polled for 45 minutes)
			"trap 'rc=$?; if [ $rc -ne 0 ]; then echo \"UBA-BAKE-FAILED rc=$rc\" | tee /dev/console /dev/ttyS0 >/dev/null 2>&1 || true; shutdown -h now; fi' EXIT",
			"exec > /var/log/uba-bake.log 2>&1",
			"mkdir -p /tmp/uba-bake && cd /tmp/uba-bake",
			"TOKEN=$(curl -fs -H 'Metadata-Flavor: Google' http://metadata.google.internal/computeMetadata/v1/instance/service-accounts/default/token | sed -E 's/.*\"access_token\":\"([^\"]+)\".*/\\1/')",
			$"curl -fsSL -H \"Authorization: Bearer $TOKEN\" '{storageBase}/storage/v1/b/{bucket}/o/bake.tgz?alt=media' -o bake.tgz",
			"unset TOKEN",
			$"echo '{outerSha}  bake.tgz' | sha256sum -c -",
			"tar -xzf bake.tgz",
			$"bash ./bake.sh file:///tmp/uba-bake/uba.tar.gz {innerSha}",
			"shutdown -h now",
			"");

		/// <summary>
		/// The builder runs as the project's default compute service account (scope devstorage.read_only). Projects whose
		/// organization policy stops the default account's automatic Editor grant give it no access to the bucket, and the
		/// bake would fail at the download: grant it objectViewer on this temporary bucket only (it goes with the bucket).
		/// </summary>
		async Task GrantBuilderReadAsync(string bucket, CancellationToken cancellationToken)
		{
			JsonNode? project = await CheckedAsync(HttpMethod.Get, Project, null, "projects.get", cancellationToken);
			string? account = project?["defaultServiceAccount"]?.GetValue<string>();
			if (String.IsNullOrEmpty(account))
			{
				_logger.LogWarning("UbaCloud bake: project {Project} reports no default compute service account; the builder may not read the bucket", _config.GcpProject);
				return;
			}
			string url = $"{StorageBase}/storage/v1/b/{bucket}/iam";
			JsonObject policy = (await CheckedAsync(HttpMethod.Get, url, null, "buckets.getIamPolicy", cancellationToken)) as JsonObject ?? new JsonObject();
			JsonArray bindings = policy["bindings"] as JsonArray ?? new JsonArray();
			bindings.Add(new JsonObject { ["role"] = "roles/storage.objectViewer", ["members"] = new JsonArray($"serviceAccount:{account}") });
			policy["bindings"] = bindings;
			await CheckedAsync(HttpMethod.Put, url, Json(policy), "buckets.setIamPolicy", cancellationToken);
			_logger.LogInformation("UbaCloud bake: {Account} may read the bake bucket (objectViewer on that bucket only)", account);
		}

		/// <summary>Bake a helper image for `ubaVersion`; returns its name.</summary>
		public async Task<string> BakeAsync(string agentDir, string imagesDir, string ubaVersion, CancellationToken cancellationToken)
		{
			(byte[] archive, string innerSha) = UbaCloudAwsBake.PackArchive(agentDir, imagesDir);
			string outerSha = AwsSigV4.Sha256Hex(archive);
			string suffix = Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(4));
			string bucket = $"uba-cloud-bake-{Install}-{suffix}";
			bucket = bucket.Length > 63 ? bucket[..63] : bucket;
			string builder = $"uba-bake-{Install}-{suffix}";
			builder = builder.Length > 63 ? builder[..63] : builder;
			bool bucketMade = false, objectMade = false, builderMade = false;
			try
			{
				await CheckedAsync(HttpMethod.Post, $"{StorageBase}/storage/v1/b?project={Uri.EscapeDataString(_config.GcpProject)}", Json(new JsonObject
				{
					["name"] = bucket,
					["location"] = _config.Region.ToUpperInvariant(),
					["iamConfiguration"] = new JsonObject { ["uniformBucketLevelAccess"] = new JsonObject { ["enabled"] = true }, ["publicAccessPrevention"] = "enforced" },
					["labels"] = new JsonObject { ["uba-cloud-install"] = Install, ["uba-cloud-role"] = "bake" },
				}), "buckets.insert", cancellationToken);
				bucketMade = true;
				await GrantBuilderReadAsync(bucket, cancellationToken);
				ByteArrayContent body = new(archive);
				body.Headers.ContentType = new MediaTypeHeaderValue("application/gzip");
				await CheckedAsync(HttpMethod.Post, $"{StorageBase}/upload/storage/v1/b/{bucket}/o?uploadType=media&name=bake.tgz", body, "objects.insert", cancellationToken);
				objectMade = true;
				_logger.LogInformation("UbaCloud bake: {Bytes:N0} bytes of UBA {Version} staged in a private bucket for the builder", archive.Length, ubaVersion);

				JsonNode? family = await CheckedAsync(HttpMethod.Get, $"{ComputeBase}/projects/ubuntu-os-cloud/global/images/family/ubuntu-2404-lts-amd64", null, "images.getFromFamily", cancellationToken);
				string baseImage = family?["selfLink"]?.GetValue<string>() ?? throw new InvalidOperationException("no Ubuntu 24.04 image in family ubuntu-2404-lts-amd64");
				long expires = DateTimeOffset.UtcNow.AddMinutes(90).ToUnixTimeSeconds();
				string script = BuilderStartupScript(bucket, outerSha, innerSha, String.IsNullOrEmpty(_config.Endpoint) ? "https://storage.googleapis.com" : StorageBase);
				await CheckedAsync(HttpMethod.Post, $"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances", Json(new JsonObject
				{
					["name"] = builder,
					["machineType"] = $"zones/{Zone}/machineTypes/e2-standard-2",
					["disks"] = new JsonArray(new JsonObject { ["boot"] = true, ["autoDelete"] = true, ["initializeParams"] = new JsonObject { ["sourceImage"] = baseImage, ["diskSizeGb"] = "150" } }),
					["networkInterfaces"] = new JsonArray(new JsonObject { ["accessConfigs"] = new JsonArray(new JsonObject { ["type"] = "ONE_TO_ONE_NAT", ["name"] = "External NAT" }) }),
					["serviceAccounts"] = new JsonArray(new JsonObject { ["email"] = "default", ["scopes"] = new JsonArray("https://www.googleapis.com/auth/devstorage.read_only") }),
					["metadata"] = new JsonObject { ["items"] = new JsonArray(new JsonObject { ["key"] = "startup-script", ["value"] = script }) },
					["labels"] = new JsonObject { ["uba-cloud-install"] = Install, ["uba-cloud-role"] = "builder", ["uba-cloud-expires"] = expires.ToString(CultureInfo.InvariantCulture) },
				}), "instances.insert (builder)", cancellationToken);
				builderMade = true;
				_logger.LogInformation("UbaCloud bake: builder {Builder} from {Image}; baking takes about 10 minutes", builder, baseImage.Split('/')[^1]);

				DateTime deadline = DateTime.UtcNow.AddMinutes(45);
				for (; ; )
				{
					JsonNode? inst = await CheckedAsync(HttpMethod.Get, $"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances/{builder}", null, "instances.get", cancellationToken);
					string status = inst?["status"]?.GetValue<string>() ?? "PROVISIONING";
					if (status == "TERMINATED")
					{
						// powered off: bake.sh finished, or (R5) a step failed and the trap wrote the marker to the serial port
						(int serialStatus, JsonNode? serial) = await SendAsync(HttpMethod.Get, $"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances/{builder}/serialPort?port=1", null, cancellationToken);
						string text = serialStatus == 200 ? serial?["contents"]?.GetValue<string>() ?? String.Empty : String.Empty;
						if (text.Contains("UBA-BAKE-FAILED", StringComparison.Ordinal))
						{
							throw new InvalidOperationException($"the bake failed on the builder {builder} ({text[text.IndexOf("UBA-BAKE-FAILED", StringComparison.Ordinal)..].Split('\n')[0].Trim()})");
						}
						break;
					}
					if (DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"the builder {builder} did not finish within 45 minutes (serial console: /var/log/uba-bake.log)");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}

				string image = $"uba-helper-{Install}-{UbaCloudGcpProvider.LabelValue(ubaVersion).Replace('_', '-')}-{DateTime.UtcNow:yyyyMMddHHmmss}";
				image = image.Length > 63 ? image[..63].TrimEnd('-') : image;
				await CheckedAsync(HttpMethod.Post, $"{Project}/global/images", Json(new JsonObject
				{
					["name"] = image,
					["family"] = $"uba-helper-{Install}",
					["sourceDisk"] = $"zones/{Zone}/disks/{builder}",
					["description"] = "UBA Cloud helper: Ubuntu 24.04, WineHQ, UbaAgent (Engine/Extras/UBACloud/Images/bake.sh)",
					["labels"] = new JsonObject { ["uba-cloud-install"] = Install, ["uba-version"] = UbaCloudGcpProvider.LabelValue(ubaVersion) },
				}), "images.insert", cancellationToken);
				deadline = DateTime.UtcNow.AddMinutes(30);
				for (; ; )
				{
					JsonNode? img = await CheckedAsync(HttpMethod.Get, $"{Project}/global/images/{image}", null, "images.get", cancellationToken);
					string status = img?["status"]?.GetValue<string>() ?? "PENDING";
					if (status == "READY")
					{
						break;
					}
					if (status == "FAILED" || DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"image {image} ended as {status}");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}
				_logger.LogInformation("UbaCloud bake: image {Image} is ready, labelled uba-version={Version}", image, UbaCloudGcpProvider.LabelValue(ubaVersion));
				return image;
			}
			finally
			{
				using CancellationTokenSource cleanup = new(TimeSpan.FromMinutes(2));
				try
				{
					if (builderMade)
					{
						await SendAsync(HttpMethod.Delete, $"{Project}/zones/{Uri.EscapeDataString(Zone)}/instances/{builder}", null, cleanup.Token);
					}
					if (objectMade)
					{
						await SendAsync(HttpMethod.Delete, $"{StorageBase}/storage/v1/b/{bucket}/o/bake.tgz", null, cleanup.Token);
					}
					if (bucketMade)
					{
						await SendAsync(HttpMethod.Delete, $"{StorageBase}/storage/v1/b/{bucket}", null, cleanup.Token);
					}
				}
				catch (Exception ex)
				{
					_logger.LogWarning("UbaCloud bake: cleanup incomplete ({Message}); -Mode=UbaCloud -Provider=Gcp -Teardown removes the builder; delete bucket {Bucket} by hand", UbaCloudRedactor.Redact(ex.Message), bucket);
				}
			}
		}

		/// <inheritdoc/>
		public void Dispose() => _http.Dispose();
	}
}
