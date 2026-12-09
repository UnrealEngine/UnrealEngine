// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.Linq;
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
	/// GCP credentials for UBA Cloud: an OAuth2 access token, from (1) Application Default Credentials through the
	/// gcloud CLI (`gcloud auth application-default print-access-token`: user login, service account impersonation or
	/// Workload Identity Federation), or (2) a service-account JSON key kept in the OS keychain (`-StoreKey -Provider=Gcp`),
	/// exchanged for a token with a signed JWT. Never from ini files, logs, command lines or helpers.
	/// </summary>
	static class UbaCloudGcpAuth
	{
		/// <summary>Keychain entry of an install's service-account key.</summary>
		public static string KeyTarget(string installId) => $"UnrealBuildAccelerator/Cloud/Gcp/{installId}";

		/// <summary>The compute scope helpers need.</summary>
		public const string Scope = "https://www.googleapis.com/auth/compute";

		/// <summary>An access token, or null (and logs why).</summary>
		public static async Task<(UbaCloudSecret? Token, string Source)> GetTokenAsync(string installId, IUbaCloudCredentialStore store, ILogger logger,
			HttpClient http, Func<CancellationToken, Task<string?>>? runGcloud = null, CancellationToken cancellationToken = default)
		{
			runGcloud ??= RunGcloudAsync;
			string? adc = await runGcloud(cancellationToken);
			if (!String.IsNullOrWhiteSpace(adc))
			{
				return (new UbaCloudSecret(adc.Trim()), "gcloud application-default credentials");
			}
			(string UserName, UbaCloudSecret Secret)? stored = store.Read(KeyTarget(installId));
			if (stored != null)
			{
				UbaCloudSecret? token = await ExchangeServiceAccountKeyAsync(stored.Value.Secret, http, cancellationToken);
				if (token != null)
				{
					return (token, $"service account {stored.Value.UserName} (OS keychain)");
				}
			}
			logger.LogInformation("UbaCloud: no GCP credentials (run `gcloud auth application-default login`, or store a service-account key with -StoreKey -Provider=Gcp)");
			return (null, "none");
		}

		/// <summary>The service account's client_email of a key JSON, or null.</summary>
		public static string? ClientEmail(string keyJson)
		{
			try
			{
				return JsonNode.Parse(keyJson)?["client_email"]?.GetValue<string>();
			}
			catch (JsonException)
			{
				return null;
			}
		}

		/// <summary>A signed JWT assertion for the token endpoint (RS256). Exposed for tests.</summary>
		public static string JwtAssertion(string keyJson, DateTimeOffset now)
		{
			JsonNode key = JsonNode.Parse(keyJson) ?? throw new ArgumentException("not a service-account key");
			string email = key["client_email"]!.GetValue<string>();
			string tokenUri = key["token_uri"]?.GetValue<string>() ?? "https://oauth2.googleapis.com/token";
			string pem = key["private_key"]!.GetValue<string>();
			static string B64(byte[] b) => Convert.ToBase64String(b).TrimEnd('=').Replace('+', '-').Replace('/', '_');
			string header = B64(Encoding.UTF8.GetBytes("{\"alg\":\"RS256\",\"typ\":\"JWT\"}"));
			string claims = B64(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new Dictionary<string, object>
			{
				["iss"] = email, ["scope"] = Scope, ["aud"] = tokenUri, ["iat"] = now.ToUnixTimeSeconds(), ["exp"] = now.ToUnixTimeSeconds() + 3600,
			})));
			using RSA rsa = RSA.Create();
			rsa.ImportFromPem(pem);
			byte[] signature = rsa.SignData(Encoding.ASCII.GetBytes($"{header}.{claims}"), HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
			return $"{header}.{claims}.{B64(signature)}";
		}

		static async Task<UbaCloudSecret?> ExchangeServiceAccountKeyAsync(UbaCloudSecret keyJson, HttpClient http, CancellationToken cancellationToken)
		{
			try
			{
				string json = keyJson.Reveal();
				string tokenUri = JsonNode.Parse(json)?["token_uri"]?.GetValue<string>() ?? "https://oauth2.googleapis.com/token";
				string assertion = JwtAssertion(json, DateTimeOffset.UtcNow);
				UbaCloudRedactor.Register(assertion);
				using FormUrlEncodedContent body = new([new("grant_type", "urn:ietf:params:oauth:grant-type:jwt-bearer"), new("assertion", assertion)]);
				using HttpResponseMessage response = await http.PostAsync(new Uri(tokenUri), body, cancellationToken);
				if (!response.IsSuccessStatusCode)
				{
					return null;
				}
				string text = await response.Content.ReadAsStringAsync(cancellationToken);
				string? token = JsonNode.Parse(text)?["access_token"]?.GetValue<string>();
				return token == null ? null : new UbaCloudSecret(token);
			}
			catch (Exception ex) when (ex is JsonException or CryptographicException or ArgumentException or HttpRequestException)
			{
				return null;
			}
		}

		static async Task<string?> RunGcloudAsync(CancellationToken cancellationToken)
		{
			ProcessStartInfo info = new(OperatingSystem.IsWindows() ? "gcloud.cmd" : "gcloud")
			{
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			foreach (string arg in new[] { "auth", "application-default", "print-access-token" })
			{
				info.ArgumentList.Add(arg);
			}
			try
			{
				using Process? process = Process.Start(info);
				if (process == null)
				{
					return null;
				}
				Task<string> stdout = process.StandardOutput.ReadToEndAsync(cancellationToken);
				Task<string> stderr = process.StandardError.ReadToEndAsync(cancellationToken);
				await process.WaitForExitAsync(cancellationToken);
				string output = await stdout;
				await stderr;
				return process.ExitCode == 0 ? output : null;
			}
			catch (System.ComponentModel.Win32Exception)
			{
				return null; // no gcloud on PATH
			}
		}
	}

	/// <summary>
	/// UBA Cloud's GCP provider: SPOT VMs with instanceTerminationAction=DELETE and maxRunDuration (the cloud ends
	/// them even if this workstation dies), created with instances.bulkInsert from the helper image, labelled
	/// uba-cloud-install / uba-cloud-session / uba-cloud-expires (epoch seconds), network tag uba-cloud-&lt;install&gt; (the
	/// firewall rule setup made admits only the workstation's IP on the helper port), the session key in the startup-script
	/// metadata. Compute Engine REST API with an OAuth2 bearer token (no Google SDK). The endpoint override (loopback only)
	/// is for an API fake.
	/// </summary>
	sealed class UbaCloudGcpProvider : IUbaCloudProvider
	{
		readonly UbaCloudConfig _config;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };
		readonly string _sessionId = Guid.NewGuid().ToString("N")[..12];
		UbaCloudSecret? _token;
		DateTime _tokenUtc;
		bool _testToken;
		int _serial;
		const double TokenRefreshMinutes = 40; // R5: access tokens last an hour

		public UbaCloudGcpProvider(UbaCloudConfig config, ILogger logger)
		{
			_config = config;
			_logger = logger;
		}

		/// <inheritdoc/>
		public string Name => "Gcp";

		string Zone => !String.IsNullOrEmpty(_config.Zone) ? _config.Zone : $"{_config.Region}-a";

		string ApiBase => (!String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint.TrimEnd('/') : "https://compute.googleapis.com") + "/compute/v1";

		string ZoneUrl => $"{ApiBase}/projects/{Uri.EscapeDataString(_config.GcpProject)}/zones/{Uri.EscapeDataString(Zone)}";

		/// <summary>Label-safe install id (lowercase letters, digits, dashes).</summary>
#pragma warning disable CA1308 // GCP label values must be lowercase
		public static string LabelValue(string value) => new string(value.ToLowerInvariant().Select(c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '-' or '_' ? c : '-').ToArray());
#pragma warning restore CA1308

		async Task<(int Status, JsonNode? Body)> SendAsync(HttpMethod method, string url, JsonNode? body, CancellationToken cancellationToken)
		{
			using HttpRequestMessage request = new(method, new Uri(url));
			request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token!.Reveal());
			if (body != null)
			{
				request.Content = new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
			}
			using HttpResponseMessage response = await _http.SendAsync(request, cancellationToken);
			string text = await response.Content.ReadAsStringAsync(cancellationToken);
			JsonNode? node = null;
			try
			{
				node = String.IsNullOrEmpty(text) ? null : JsonNode.Parse(text);
			}
			catch (JsonException)
			{
			}
			return ((int)response.StatusCode, node);
		}

		static string ErrorText(JsonNode? body) => UbaCloudRedactor.Redact(body?["error"]?["message"]?.GetValue<string>() ?? body?.ToJsonString() ?? "no body");

		/// <inheritdoc/>
		public async Task<(bool Ok, string Reason)> InitAsync(CancellationToken cancellationToken)
		{
			if (!String.IsNullOrEmpty(_config.Endpoint) && !(Uri.TryCreate(_config.Endpoint, UriKind.Absolute, out Uri? endpoint) && endpoint.IsLoopback))
			{
				return (false, $"Endpoint={_config.Endpoint} is not a loopback address (the override is for local API fakes only)");
			}
			if (String.IsNullOrEmpty(_config.GcpProject))
			{
				return (false, $"no GcpProject in [{_config.Section}]");
			}
			if (String.IsNullOrEmpty(_config.LaunchTemplate))
			{
				return (false, $"no LaunchTemplate (the helper image) in [{_config.Section}]: run `RunUBT.bat -Mode=UbaCloud -Setup -Provider=Gcp` first");
			}
			string? testToken = Environment.GetEnvironmentVariable("UBA_CLOUD_GCP_TEST_TOKEN");
			if (!String.IsNullOrEmpty(testToken) && !String.IsNullOrEmpty(_config.Endpoint))
			{
				_token = new UbaCloudSecret(testToken); // API fakes only: the endpoint is loopback (checked above)
				_testToken = true;
			}
			else
			{
				(_token, string source) = await UbaCloudGcpAuth.GetTokenAsync(_config.InstallId, UbaCloudCredentials.DefaultStore(), _logger, _http, cancellationToken: cancellationToken);
				if (_token == null)
				{
					return (false, "no GCP credentials");
				}
				_logger.LogInformation("UbaCloud: GCP credentials from {Source}", source);
			}
			_tokenUtc = DateTime.UtcNow;
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Get, $"{ApiBase}/projects/{Uri.EscapeDataString(_config.GcpProject)}", null, cancellationToken);
			if (status != 200)
			{
				return (false, $"projects.get {_config.GcpProject} failed ({status}): {ErrorText(body)}");
			}
			// R5 (UbaCloudGcpProvider.cs:172): the zone must exist (the default <region>-a does not in every region, e.g.
			// us-east1); before this, every call failed later while Init passed and builds silently got no helpers
			(status, body) = await SendAsync(HttpMethod.Get, ZoneUrl, null, cancellationToken);
			if (status != 200)
			{
				return (false, $"zone {Zone} not usable ({status}): {ErrorText(body)}; set Zone= in [{_config.Section}] (or -Zone=)");
			}
			_logger.LogInformation("UbaCloud: GCP project {Project}, zone {Zone}", _config.GcpProject, Zone);
			return (true, "ok");
		}

		/// <summary>The helper's startup script (the session key, the agent, power off when it exits). Exposed for tests.</summary>
		public static string StartupScript(UbaCloudConfig config, UbaCloudSecret crypto) => String.Join("\n",
			"#!/bin/bash",
			$"/opt/uba/start-agent.sh --port {config.HelperPort} --maxidle {config.MaxIdleSeconds} --crypto {crypto.Reveal()}",
			"");

		/// <summary>The next `count` helper names of this session (R5: explicit and unique, so LaunchAsync knows exactly what it
		/// asked for).</summary>
		public List<string> NextNames(int count)
			=> Enumerable.Range(0, count).Select(_ => $"uba-{LabelValue(_config.InstallId)}-{_sessionId}-{++_serial:D4}").ToList();

		/// <summary>The bulkInsert request body for `count` new names. Exposed for tests.</summary>
		public JsonObject BulkInsertBody(int count, UbaCloudSecret crypto) => BulkInsertBody(NextNames(count), crypto);

		/// <summary>The bulkInsert request body for these instance names (perInstanceProperties). Exposed for tests.</summary>
		public JsonObject BulkInsertBody(IReadOnlyList<string> names, UbaCloudSecret crypto)
		{
			int count = names.Count;
			long expires = DateTimeOffset.UtcNow.AddMinutes(_config.MaxSessionMinutes + 10).ToUnixTimeSeconds();
			string install = LabelValue(_config.InstallId);
			string image = _config.LaunchTemplate.StartsWith("projects/", StringComparison.Ordinal) || _config.LaunchTemplate.StartsWith("https://", StringComparison.Ordinal)
				? _config.LaunchTemplate : $"projects/{_config.GcpProject}/global/images/{_config.LaunchTemplate}";
			string script = StartupScript(_config, crypto);
			UbaCloudRedactor.Register(script);
			JsonObject scheduling = new()
			{
				["provisioningModel"] = _config.AllowOnDemand ? "STANDARD" : "SPOT",
				["instanceTerminationAction"] = "DELETE",
				["maxRunDuration"] = new JsonObject { ["seconds"] = (_config.MaxSessionMinutes * 60).ToString(CultureInfo.InvariantCulture) },
				["automaticRestart"] = false,
				["onHostMaintenance"] = "TERMINATE",
			};
			return new JsonObject
			{
				["count"] = count.ToString(CultureInfo.InvariantCulture),
				["minCount"] = "1",
				["perInstanceProperties"] = new JsonObject(names.Select(n => new KeyValuePair<string, JsonNode?>(n, new JsonObject()))),
				["instanceProperties"] = new JsonObject
				{
					["machineType"] = _config.MachineType,
					["scheduling"] = scheduling,
					["disks"] = new JsonArray(new JsonObject
					{
						["boot"] = true, ["autoDelete"] = true,
						["initializeParams"] = new JsonObject { ["sourceImage"] = image, ["diskSizeGb"] = "150", ["diskType"] = "pd-balanced" },
					}),
					["networkInterfaces"] = new JsonArray(new JsonObject { ["accessConfigs"] = new JsonArray(new JsonObject { ["type"] = "ONE_TO_ONE_NAT", ["name"] = "External NAT" }) }),
					["metadata"] = new JsonObject { ["items"] = new JsonArray(new JsonObject { ["key"] = "startup-script", ["value"] = script }) },
					["labels"] = new JsonObject { ["uba-cloud-install"] = install, ["uba-cloud-session"] = _sessionId, ["uba-cloud-expires"] = expires.ToString(CultureInfo.InvariantCulture) },
					["tags"] = new JsonObject { ["items"] = new JsonArray($"uba-cloud-{install}") },
					["serviceAccounts"] = new JsonArray(), // helpers carry no credentials (threat model T11)
					["shieldedInstanceConfig"] = new JsonObject { ["enableSecureBoot"] = false },
				},
			};
		}

		async Task<List<UbaCloudHelper>?> ListAsync(string filter, CancellationToken cancellationToken)
		{
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Get, $"{ZoneUrl}/instances?filter={Uri.EscapeDataString(filter)}", null, cancellationToken);
			if (status != 200)
			{
				// BugHawk W (2026-10-31): a failed list is null, not empty: RefreshAsync must not take it as "every helper is gone"
				// (they were marked Terminated after 2 minutes and then never deleted at the end of the build)
				_logger.LogInformation("UbaCloud: instances.list failed ({Status}): {Error}", status, ErrorText(body));
				return null;
			}
			List<UbaCloudHelper> result = [];
			foreach (JsonNode? item in body?["items"]?.AsArray() ?? [])
			{
				if (item == null)
				{
					continue;
				}
				string state = item["status"]?.GetValue<string>() ?? "PROVISIONING";
				string? ip = item["networkInterfaces"]?[0]?["accessConfigs"]?[0]?["natIP"]?.GetValue<string>();
				string? expires = item["labels"]?["uba-cloud-expires"]?.GetValue<string>();
				result.Add(new UbaCloudHelper
				{
					Id = item["name"]!.GetValue<string>(),
					Kind = (item["machineType"]?.GetValue<string>() ?? _config.MachineType).Split('/').Last(),
					Cores = _config.CoresPerHelper,
					Address = String.IsNullOrEmpty(ip) ? null : ip,
					Port = _config.HelperPort,
					State = state switch { "RUNNING" => UbaCloudHelperState.Running, "PROVISIONING" or "STAGING" => UbaCloudHelperState.Pending, _ => UbaCloudHelperState.Terminated },
					ExpiresUtc = Int64.TryParse(expires, out long e) ? DateTimeOffset.FromUnixTimeSeconds(e).UtcDateTime : null,
				});
			}
			return result;
		}

		/// <inheritdoc/>
		public async Task<int> SweepOrphansAsync(CancellationToken cancellationToken)
		{
			List<UbaCloudHelper> found = await ListAsync($"labels.uba-cloud-install={LabelValue(_config.InstallId)}", cancellationToken) ?? [];
			List<UbaCloudHelper> expired = ExpiredHelpers(found, DateTime.UtcNow);
			await TerminateAsync(expired, cancellationToken);
			return expired.Count;
		}

		/// <summary>
		/// The helpers whose expiry has passed, in any state: a helper whose agent idled out powers itself off (TERMINATED)
		/// but keeps its disk, which bills until the instance is deleted.
		/// </summary>
		/// <param name="helpers">The install's listed helpers</param>
		/// <param name="nowUtc">The current time</param>
		/// <returns>The helpers to delete</returns>
		internal static List<UbaCloudHelper> ExpiredHelpers(IEnumerable<UbaCloudHelper> helpers, DateTime nowUtc)
			=> [.. helpers.Where(h => h.ExpiresUtc != null && h.ExpiresUtc < nowUtc)];

		/// <inheritdoc/>
		public async Task<IReadOnlyList<UbaCloudHelper>> LaunchAsync(int count, UbaCloudSecret sessionCrypto, CancellationToken cancellationToken)
		{
			// R5 (UbaCloudGcpProvider.cs:341): the helpers are exactly the names this call asked for, tracked from now on even
			// when they are not listed yet (RefreshAsync drops a name that never appears after 2 minutes); listing by session
			// label returned earlier batches again and missed instances created after the 5 s wait
			await EnsureFreshTokenAsync(cancellationToken);
			List<string> names = NextNames(count);
			List<UbaCloudHelper> Tracked() => names.Select(n => new UbaCloudHelper { Id = n, Kind = _config.MachineType, Cores = _config.CoresPerHelper, Port = _config.HelperPort }).ToList();
			int status;
			JsonNode? body;
			try
			{
				(status, body) = await SendAsync(HttpMethod.Post, $"{ZoneUrl}/instances/bulkInsert", BulkInsertBody(names, sessionCrypto), cancellationToken);
			}
			catch (Exception ex) when (ex is HttpRequestException || ex is OperationCanceledException)
			{
				_logger.LogWarning("UbaCloud: instances.bulkInsert did not answer ({Message}); tracking its {Count} name(s) in case it went through", ex.Message, count);
				return Tracked();
			}
			if (status >= 500)
			{
				_logger.LogWarning("UbaCloud: instances.bulkInsert failed ({Status}): {Error}; tracking its names in case some were made", status, ErrorText(body));
				return Tracked();
			}
			if (status != 200)
			{
				_logger.LogInformation("UbaCloud: instances.bulkInsert failed ({Status}): {Error}", status, ErrorText(body));
				return [];
			}
			return Tracked();
		}

		/// <summary>R5 (UbaCloudGcpProvider.cs:226): a fresh access token before the old one expires (resolved once, it made
		/// refresh, launch and the final terminate fail after about an hour while every helper kept billing).</summary>
		async Task EnsureFreshTokenAsync(CancellationToken cancellationToken, bool force = false)
		{
			if (_testToken || (!force && (DateTime.UtcNow - _tokenUtc).TotalMinutes < TokenRefreshMinutes))
			{
				return;
			}
			try
			{
				(UbaCloudSecret? token, string _) = await UbaCloudGcpAuth.GetTokenAsync(_config.InstallId, UbaCloudCredentials.DefaultStore(), _logger, _http, cancellationToken: cancellationToken);
				if (token != null)
				{
					_token = token;
					_tokenUtc = DateTime.UtcNow;
				}
			}
			catch (Exception ex) when (ex is HttpRequestException || ex is InvalidOperationException || ex is OperationCanceledException)
			{
				_logger.LogWarning("UbaCloud: GCP token refresh failed ({Message})", UbaCloudRedactor.Redact(ex.Message));
			}
		}

		/// <inheritdoc/>
		public async Task RefreshAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			if (helpers.Count == 0)
			{
				return;
			}
			await EnsureFreshTokenAsync(cancellationToken);
			List<UbaCloudHelper>? listed = await ListAsync($"labels.uba-cloud-session={_sessionId}", cancellationToken);
			if (listed == null)
			{
				return; // states unknown this tick: change nothing
			}
			Dictionary<string, UbaCloudHelper> now = listed.ToDictionary(h => h.Id);
			List<UbaCloudHelper> stopped = [];
			foreach (UbaCloudHelper helper in helpers)
			{
				if (now.TryGetValue(helper.Id, out UbaCloudHelper? fresh))
				{
					// R5 (start-agent.sh:45): a helper whose agent idled out powers off; a TERMINATED instance that still exists
					// keeps its 150 GB disk billing, so it is deleted
					if (fresh.State == UbaCloudHelperState.Terminated && helper.State != UbaCloudHelperState.Terminated)
					{
						stopped.Add(helper);
					}
					helper.Address = fresh.Address;
					helper.State = fresh.State == UbaCloudHelperState.Terminated ? UbaCloudHelperState.Pending : fresh.State;
				}
				else if (helper.State != UbaCloudHelperState.Terminated && (DateTime.UtcNow - helper.LaunchedUtc).TotalMinutes > 2)
				{
					helper.State = UbaCloudHelperState.Terminated; // gone (spot preemption deletes it)
				}
				if (helper.State == UbaCloudHelperState.Terminated)
				{
					helper.EndedUtc ??= DateTime.UtcNow;
				}
			}
			if (stopped.Count > 0)
			{
				_logger.LogInformation("UbaCloud: deleting {Count} powered-off helper(s): {Names}", stopped.Count, String.Join(", ", stopped.Select(h => h.Id)));
				await TerminateAsync(stopped, cancellationToken);
			}
		}

		/// <inheritdoc/>
		public async Task TerminateAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			await EnsureFreshTokenAsync(cancellationToken);
			// R5 (UbaCloudGcpProvider.cs:373): in parallel (8 at a time) within the 2-minute teardown budget; an expired token
			// is refreshed once and the delete retried; a failure is an error (the helper keeps billing)
			using SemaphoreSlim gate = new(8);
			bool refreshed = false;
			async Task DeleteOneAsync(UbaCloudHelper helper)
			{
				await gate.WaitAsync(cancellationToken);
				try
				{
					string url = $"{ZoneUrl}/instances/{Uri.EscapeDataString(helper.Id)}";
					(int status, JsonNode? body) = await SendAsync(HttpMethod.Delete, url, null, cancellationToken);
					if (status == 401 && !refreshed)
					{
						refreshed = true;
						await EnsureFreshTokenAsync(cancellationToken, force: true);
						(status, body) = await SendAsync(HttpMethod.Delete, url, null, cancellationToken);
					}
					if (status is 200 or 404)
					{
						helper.State = UbaCloudHelperState.Terminated;
						helper.EndedUtc ??= DateTime.UtcNow;
					}
					else
					{
						_logger.LogError("UbaCloud: instances.delete {Name} failed ({Status}): {Error}; it keeps billing until the sweep or its maxRunDuration", helper.Id, status, ErrorText(body));
					}
				}
				finally
				{
					gate.Release();
				}
			}
			await Task.WhenAll(helpers.Select(DeleteOneAsync));
		}

		/// <inheritdoc/>
		public ValueTask DisposeAsync()
		{
			_http.Dispose();
			return ValueTask.CompletedTask;
		}
	}
}
