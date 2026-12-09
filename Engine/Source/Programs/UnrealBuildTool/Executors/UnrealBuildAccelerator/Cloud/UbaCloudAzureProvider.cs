// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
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
	/// <summary>An Azure service principal: tenant, application (client) id, subscription and the client secret.</summary>
	sealed record UbaCloudAzureServicePrincipal(string TenantId, string ClientId, string SubscriptionId, UbaCloudSecret ClientSecret)
	{
		/// <inheritdoc/>
		public override string ToString() => $"Azure service principal {ClientId} in tenant {TenantId}";
	}

	/// <summary>
	/// Azure credentials for UBA Cloud: an Azure Resource Manager access token, from (1) the Azure CLI login
	/// (`az login`, then `az account get-access-token`), (2) the standard service-principal environment variables
	/// AZURE_TENANT_ID / AZURE_CLIENT_ID / AZURE_CLIENT_SECRET (+ AZURE_SUBSCRIPTION_ID), or (3) a service principal kept in
	/// the OS keychain (`-Mode=UbaCloud -StoreKey -Provider=Azure`), exchanged for a token with the OAuth2 client-credentials
	/// grant. Never from ini files, logs, command lines or helpers. No Azure SDK: plain REST, as for AWS and GCP.
	/// </summary>
	static class UbaCloudAzureAuth
	{
		/// <summary>The ARM scope a token is requested for.</summary>
		public const string Scope = "https://management.azure.com/.default";

		/// <summary>Microsoft Entra ID's token host.</summary>
		public const string LoginHost = "https://login.microsoftonline.com";

		/// <summary>Keychain entry of an install's service principal (user name: tenant|client|subscription; secret: the client secret).</summary>
		public static string KeyTarget(string installId) => $"UnrealBuildAccelerator/Cloud/Azure/{installId}";

		/// <summary>The keychain user name of a service principal.</summary>
		public static string UserName(string tenantId, string clientId, string subscriptionId) => $"{tenantId}|{clientId}|{subscriptionId}";

		/// <summary>True for a GUID (tenant, client and subscription ids are GUIDs).</summary>
		public static bool IsGuid(string? value) => Guid.TryParse(value, out _);

		/// <summary>A service principal from its keychain entry, or null.</summary>
		public static UbaCloudAzureServicePrincipal? FromStored(string userName, UbaCloudSecret secret)
		{
			string[] parts = userName.Split('|');
			return parts.Length == 3 && IsGuid(parts[0]) && IsGuid(parts[1]) && !secret.IsEmpty
				? new UbaCloudAzureServicePrincipal(parts[0], parts[1], IsGuid(parts[2]) ? parts[2] : String.Empty, secret) : null;
		}

		/// <summary>
		/// A service principal from the JSON that `az ad sp create-for-rbac` prints ({"appId","password","tenant"}) or the
		/// older `--sdk-auth` form ({"clientId","clientSecret","tenantId","subscriptionId"}). Null when it is neither.
		/// </summary>
		public static UbaCloudAzureServicePrincipal? ParseServicePrincipalJson(string json, string? subscriptionId)
		{
			try
			{
				JsonNode? node = JsonNode.Parse(json);
				string? Get(params string[] names) => names.Select(n => node?[n]?.GetValue<string>()).FirstOrDefault(v => !String.IsNullOrEmpty(v));
				string? tenant = Get("tenant", "tenantId");
				string? client = Get("appId", "clientId");
				string? secret = Get("password", "clientSecret");
				string? subscription = Get("subscriptionId") ?? subscriptionId;
				if (!IsGuid(tenant) || !IsGuid(client) || String.IsNullOrEmpty(secret))
				{
					return null;
				}
				return new UbaCloudAzureServicePrincipal(tenant!, client!, IsGuid(subscription) ? subscription! : String.Empty, new UbaCloudSecret(secret));
			}
			catch (Exception ex) when (ex is JsonException or InvalidOperationException)
			{
				return null;
			}
		}

		/// <summary>
		/// The signed-in user's e-mail from an ARM token's claims (email, upn or unique_name with an @), or null (a service
		/// principal's token has none). The token is not verified here: it only addresses the budget alert.
		/// </summary>
		public static string? EmailFromToken(UbaCloudSecret token)
		{
			string[] parts = token.Reveal().Split('.');
			if (parts.Length != 3)
			{
				return null;
			}
			try
			{
				string b64 = parts[1].Replace('-', '+').Replace('_', '/');
				b64 += new string('=', (4 - b64.Length % 4) % 4);
				JsonNode? claims = JsonNode.Parse(Encoding.UTF8.GetString(Convert.FromBase64String(b64)));
				return new[] { "email", "upn", "unique_name", "preferred_username" }.Select(c => claims?[c]?.GetValue<string>()).FirstOrDefault(v => v != null && v.Contains('@', StringComparison.Ordinal));
			}
			catch (Exception ex) when (ex is FormatException or JsonException or InvalidOperationException)
			{
				return null;
			}
		}

		/// <summary>The client-credentials request body (exposed for tests).</summary>
		public static List<KeyValuePair<string, string>> TokenRequestForm(UbaCloudAzureServicePrincipal principal) =>
		[
			new("grant_type", "client_credentials"),
			new("client_id", principal.ClientId),
			new("client_secret", principal.ClientSecret.Reveal()),
			new("scope", Scope),
		];

		/// <summary>
		/// An ARM token and the subscription to use, or (null, why). With a loopback `endpoint` (an API fake), the Azure CLI and
		/// the keychain are never used and the token request goes to the fake, so no real credential reaches a test.
		/// </summary>
		public static async Task<(UbaCloudSecret? Token, string Source, string Subscription)> GetTokenAsync(UbaCloudConfig config, IUbaCloudCredentialStore store, ILogger logger,
			HttpClient http, IReadOnlyDictionary<string, string?>? environment = null, Func<CancellationToken, Task<string?>>? runAz = null, CancellationToken cancellationToken = default)
		{
			bool fake = !String.IsNullOrEmpty(config.Endpoint);
			environment ??= ReadEnvironment();
			runAz ??= RunAzAsync;
			string subscription = config.AzureSubscription;

			if (!fake)
			{
				string? az = await runAz(cancellationToken);
				if (!String.IsNullOrWhiteSpace(az))
				{
					try
					{
						JsonNode? node = JsonNode.Parse(az);
						string? token = node?["accessToken"]?.GetValue<string>();
						string? azSubscription = node?["subscription"]?.GetValue<string>();
						if (!String.IsNullOrEmpty(token))
						{
							return (new UbaCloudSecret(token), "the Azure CLI login", !String.IsNullOrEmpty(subscription) ? subscription : azSubscription ?? String.Empty);
						}
					}
					catch (JsonException)
					{
					}
				}
			}

			UbaCloudAzureServicePrincipal? principal = null;
			string source = String.Empty;
			string? tenant = Get(environment, "AZURE_TENANT_ID");
			string? client = Get(environment, "AZURE_CLIENT_ID");
			string? secret = Get(environment, "AZURE_CLIENT_SECRET");
			if (IsGuid(tenant) && IsGuid(client) && !String.IsNullOrEmpty(secret))
			{
				principal = new UbaCloudAzureServicePrincipal(tenant!, client!, Get(environment, "AZURE_SUBSCRIPTION_ID") ?? String.Empty, new UbaCloudSecret(secret));
				source = "AZURE_* environment variables";
			}
			else if (!fake)
			{
				(string UserName, UbaCloudSecret Secret)? stored = store.Read(KeyTarget(config.InstallId));
				principal = stored == null ? null : FromStored(stored.Value.UserName, stored.Value.Secret);
				source = "the OS keychain";
			}
			if (principal == null)
			{
				logger.LogInformation("UbaCloud: no Azure credentials (run `az login`, set AZURE_TENANT_ID/AZURE_CLIENT_ID/AZURE_CLIENT_SECRET, or store a service principal with -StoreKey -Provider=Azure)");
				return (null, "none", subscription);
			}
			string login = fake ? config.Endpoint.TrimEnd('/') : LoginHost;
			try
			{
				using FormUrlEncodedContent body = new(TokenRequestForm(principal));
				using HttpResponseMessage response = await http.PostAsync(new Uri($"{login}/{Uri.EscapeDataString(principal.TenantId)}/oauth2/v2.0/token"), body, cancellationToken);
				string text = await response.Content.ReadAsStringAsync(cancellationToken);
				if (!response.IsSuccessStatusCode)
				{
					string? error = null;
					try
					{
						error = JsonNode.Parse(text)?["error"]?.GetValue<string>();
					}
					catch (JsonException)
					{
					}
					logger.LogInformation("UbaCloud: the Azure token request for {Principal} failed ({Status} {Error}); check the client secret (it may have expired)", principal, (int)response.StatusCode, error ?? "no error code");
					return (null, source, subscription);
				}
				string? token = JsonNode.Parse(text)?["access_token"]?.GetValue<string>();
				if (String.IsNullOrEmpty(token))
				{
					return (null, source, subscription);
				}
				return (new UbaCloudSecret(token), $"{principal} ({source})", !String.IsNullOrEmpty(subscription) ? subscription : principal.SubscriptionId);
			}
			catch (Exception ex) when (ex is HttpRequestException or JsonException or TaskCanceledException)
			{
				logger.LogInformation("UbaCloud: the Azure token request failed: {Message}", UbaCloudRedactor.Redact(ex.Message));
				return (null, source, subscription);
			}
		}

		static string? Get(IReadOnlyDictionary<string, string?> environment, string name) => environment.TryGetValue(name, out string? value) ? value : null;

		static Dictionary<string, string?> ReadEnvironment()
		{
			Dictionary<string, string?> result = new(StringComparer.OrdinalIgnoreCase);
			foreach (string name in new[] { "AZURE_TENANT_ID", "AZURE_CLIENT_ID", "AZURE_CLIENT_SECRET", "AZURE_SUBSCRIPTION_ID" })
			{
				result[name] = Environment.GetEnvironmentVariable(name);
			}
			return result;
		}

		/// <summary>`az account get-access-token --resource https://management.azure.com/ --output json` (stdout parsed, never logged).</summary>
		static async Task<string?> RunAzAsync(CancellationToken cancellationToken)
		{
			ProcessStartInfo info = new(OperatingSystem.IsWindows() ? "az.cmd" : "az")
			{
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			foreach (string arg in new[] { "account", "get-access-token", "--resource", "https://management.azure.com/", "--output", "json" })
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
				return null; // no Azure CLI on PATH
			}
		}
	}

	/// <summary>Azure Resource Manager REST calls shared by the Azure provider and its admin (bearer token, JSON).</summary>
	sealed class UbaCloudArm : IDisposable
	{
		/// <summary>Compute API version (virtual machines, images).</summary>
		public const string ComputeApi = "2024-07-01";
		/// <summary>Network API version (NSGs, virtual networks, NICs, public IPs).</summary>
		public const string NetworkApi = "2024-05-01";
		/// <summary>Resource groups API version.</summary>
		public const string ResourcesApi = "2022-09-01";
		/// <summary>Subscriptions API version.</summary>
		public const string SubscriptionsApi = "2022-12-01";
		/// <summary>DevTest Labs schedules (VM auto-shutdown) API version.</summary>
		public const string SchedulesApi = "2018-09-15";

		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };
		UbaCloudSecret _token;

		public UbaCloudArm(UbaCloudConfig config, UbaCloudSecret token, string subscription)
		{
			_token = token;
			TokenUtc = DateTime.UtcNow;
			Base = !String.IsNullOrEmpty(config.Endpoint) ? config.Endpoint.TrimEnd('/') : "https://management.azure.com";
			Subscription = subscription;
			ResourceGroup = UbaCloudAzureProvider.ResourceGroupName(config);
		}

		/// <summary>The ARM endpoint (management.azure.com, or a loopback fake).</summary>
		public string Base { get; }

		/// <summary>When the bearer token was obtained (R5: tokens last about an hour; providers refresh before that).</summary>
		public DateTime TokenUtc { get; private set; }

		/// <summary>Replace the bearer token (a refresh).</summary>
		public void SetToken(UbaCloudSecret token)
		{
			_token = token;
			TokenUtc = DateTime.UtcNow;
		}

		/// <summary>The subscription id.</summary>
		public string Subscription { get; }

		/// <summary>The install's resource group.</summary>
		public string ResourceGroup { get; }

		/// <summary>/subscriptions/{id}</summary>
		public string SubscriptionPath => $"/subscriptions/{Uri.EscapeDataString(Subscription)}";

		/// <summary>/subscriptions/{id}/resourceGroups/{rg}</summary>
		public string GroupPath => $"{SubscriptionPath}/resourceGroups/{Uri.EscapeDataString(ResourceGroup)}";

		/// <summary>A resource path in the install's group.</summary>
		public string ResourcePath(string provider, string type, string name) => $"{GroupPath}/providers/{provider}/{type}/{Uri.EscapeDataString(name)}";

		/// <summary>Send one ARM request; returns (status, body).</summary>
		public Task<(int Status, JsonNode? Body)> SendAsync(HttpMethod method, string path, string apiVersion, JsonNode? body, CancellationToken cancellationToken, string extraQuery = "")
			=> SendUriAsync(method, new Uri($"{Base}{path}?api-version={apiVersion}{extraQuery}"), body, cancellationToken);

		async Task<(int Status, JsonNode? Body)> SendUriAsync(HttpMethod method, Uri uri, JsonNode? body, CancellationToken cancellationToken)
		{
			using HttpRequestMessage request = new(method, uri);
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

		/// <summary>The `value` array of a list call (following nextLink), or throws with the error.</summary>
		public async Task<List<JsonNode>> ListAsync(string path, string apiVersion, CancellationToken cancellationToken)
		{
			(int status, JsonNode? body) = await SendAsync(HttpMethod.Get, path, apiVersion, null, cancellationToken);
			if (status == 404)
			{
				return []; // no resource group yet
			}
			List<JsonNode> result = [];
			for (int page = 0; ; ++page)
			{
				if (status != 200)
				{
					throw new InvalidOperationException($"GET {path} failed ({status}): {Error(body)}");
				}
				result.AddRange((body?["value"]?.AsArray() ?? []).Where(n => n != null).Select(n => n!));
				// R5 (UbaCloudAzureProvider.cs:317): every page, so sweep, list and teardown see every resource
				string? next = body?["nextLink"]?.GetValue<string>();
				if (String.IsNullOrEmpty(next) || page >= 100)
				{
					return result;
				}
				// the bearer goes only to the ARM endpoint itself
				if (!Uri.TryCreate(next, UriKind.Absolute, out Uri? nextUri) || !String.Equals(nextUri.GetLeftPart(UriPartial.Authority), new Uri(Base).GetLeftPart(UriPartial.Authority), StringComparison.OrdinalIgnoreCase))
				{
					throw new InvalidOperationException($"GET {path}: nextLink points outside {Base}");
				}
				(status, body) = await SendUriAsync(HttpMethod.Get, nextUri, null, cancellationToken);
			}
		}

		/// <summary>An ARM error as "Code: message" with secrets removed.</summary>
		public static string Error(JsonNode? body) => UbaCloudRedactor.Redact(body?["error"] is JsonNode e
			? $"{e["code"]?.GetValue<string>()}: {e["message"]?.GetValue<string>()}" : body?.ToJsonString() ?? "no body");

		/// <summary>The ARM error code, or empty.</summary>
		public static string ErrorCode(JsonNode? body) => body?["error"]?["code"]?.GetValue<string>() ?? String.Empty;

		/// <summary>A tag value of a resource, or null.</summary>
		public static string? Tag(JsonNode resource, string name) => resource["tags"]?[name]?.GetValue<string>();

		/// <inheritdoc/>
		public void Dispose() => _http.Dispose();
	}

	/// <summary>
	/// UBA Cloud's Azure provider: Spot VMs (priority Spot, evictionPolicy Delete, maxPrice -1) from the install's
	/// helper image, in the install's resource group (uba-cloud-&lt;install&gt;), each with its own Standard public IP and NIC
	/// on the subnet whose NSG setup made (inbound TCP HelperPort from the workstation's IP only; Azure's default rules deny
	/// all other inbound internet traffic). NIC, public IP and OS disk carry deleteOption=Delete, so deleting the VM (or an
	/// eviction) removes them. Tags uba-cloud-install / uba-cloud-session / uba-cloud-expires; the session key in customData;
	/// no managed identity (helpers carry no credentials, threat model T27); password login off and an SSH key whose private
	/// half is never kept (nobody can log in). Azure has no maximum run time for a VM, so each helper also gets a DevTest Labs
	/// auto-shutdown schedule at its expiry (deallocates it: compute billing stops even if this workstation dies) and the next
	/// session's orphan sweep deletes it (threat model T26). Plain ARM REST with a bearer token (no Azure SDK).
	/// </summary>
	sealed class UbaCloudAzureProvider : IUbaCloudProvider
	{
		/// <summary>ARM error codes that mean "no Spot capacity or quota for this size here": the next size is tried.</summary>
		static readonly HashSet<string> s_capacityCodes = new(StringComparer.OrdinalIgnoreCase)
		{
			"SkuNotAvailable", "AllocationFailed", "OverconstrainedAllocationRequest", "ZonalAllocationFailed", "OperationNotAllowed", "QuotaExceeded",
		};

		readonly UbaCloudConfig _config;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };
		readonly string _sessionId = Guid.NewGuid().ToString("N")[..12];
		readonly string _sshPublicKey = SshRsaPublicKey();
		UbaCloudArm? _arm;
		int _counter;
		DateTime _powerCheckUtc = DateTime.MinValue;
		const double TokenRefreshMinutes = 40; // R5: ARM tokens last 60-90 min; refresh well before

		public UbaCloudAzureProvider(UbaCloudConfig config, ILogger logger)
		{
			_config = config;
			_logger = logger;
		}

		/// <inheritdoc/>
		public string Name => "Azure";

		/// <summary>The session id in the helpers' names and tags.</summary>
		public string SessionId => _sessionId;

		/// <summary>Tag- and name-safe install id (lowercase letters, digits, dashes).</summary>
#pragma warning disable CA1308 // Azure resource names must be lowercase
		public static string NameValue(string value) => new string(value.ToLowerInvariant().Select(c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '-' ? c : '-').ToArray());
#pragma warning restore CA1308

		/// <summary>The Azure location: Region, or eastus when Region keeps the AWS default.</summary>
		public static string Location(UbaCloudConfig config) => String.IsNullOrEmpty(config.Region) || config.Region == "us-east-1" ? "eastus" : config.Region;

		/// <summary>The install's resource group.</summary>
		public static string ResourceGroupName(UbaCloudConfig config) => !String.IsNullOrEmpty(config.AzureResourceGroup) ? config.AzureResourceGroup : $"uba-cloud-{NameValue(config.InstallId)}";

		/// <summary>The install's network security group.</summary>
		public static string NsgName(UbaCloudConfig config) => $"uba-cloud-{NameValue(config.InstallId)}-nsg";

		/// <summary>The install's virtual network (one subnet, `helpers`).</summary>
		public static string VnetName(UbaCloudConfig config) => $"uba-cloud-{NameValue(config.InstallId)}-vnet";

		/// <summary>
		/// An OpenSSH `ssh-rsa` public key whose private key is discarded at once: Azure requires a key or a password for a
		/// Linux VM, and this gives one that nobody holds (no SSH login is possible, and the NSG admits only HelperPort anyway).
		/// </summary>
		public static string SshRsaPublicKey()
		{
			using RSA rsa = RSA.Create(2048);
			RSAParameters key = rsa.ExportParameters(false);
			using MemoryStream stream = new();
			void Write(byte[] data)
			{
				byte[] length = BitConverter.GetBytes(data.Length);
				if (BitConverter.IsLittleEndian)
				{
					Array.Reverse(length);
				}
				stream.Write(length);
				stream.Write(data);
			}
			static byte[] Mpint(byte[] value) => (value[0] & 0x80) != 0 ? [0, .. value] : value;
			Write(Encoding.ASCII.GetBytes("ssh-rsa"));
			Write(Mpint(key.Exponent!));
			Write(Mpint(key.Modulus!));
			return $"ssh-rsa {Convert.ToBase64String(stream.ToArray())} uba-cloud-no-login";
		}

		/// <summary>The helper's customData script (cloud-init runs it): the session key and the agent. Exposed for tests.</summary>
		public static string CustomData(UbaCloudConfig config, UbaCloudSecret crypto) => String.Join("\n",
			"#!/bin/bash",
			$"/opt/uba/start-agent.sh --port {config.HelperPort} --maxidle {config.MaxIdleSeconds} --crypto {crypto.Reveal()}",
			"");

		/// <summary>The tags every helper resource carries.</summary>
		JsonObject Tags(long expires) => new()
		{
			["uba-cloud-install"] = NameValue(_config.InstallId),
			["uba-cloud-session"] = _sessionId,
			["uba-cloud-expires"] = expires.ToString(CultureInfo.InvariantCulture),
		};

		/// <summary>The VM's PUT body. Exposed for tests.</summary>
		public JsonObject VmBody(string subscription, string name, string size, UbaCloudSecret crypto, long expires)
		{
			string group = $"/subscriptions/{subscription}/resourceGroups/{ResourceGroupName(_config)}";
			string image = _config.LaunchTemplate.StartsWith("/subscriptions/", StringComparison.OrdinalIgnoreCase)
				? _config.LaunchTemplate : $"{group}/providers/Microsoft.Compute/images/{_config.LaunchTemplate}";
			string script = CustomData(_config, crypto);
			UbaCloudRedactor.Register(script);
			string customData = Convert.ToBase64String(Encoding.UTF8.GetBytes(script));
			UbaCloudRedactor.Register(customData);
			JsonObject properties = new()
			{
				["hardwareProfile"] = new JsonObject { ["vmSize"] = size },
				["storageProfile"] = new JsonObject
				{
					["imageReference"] = new JsonObject { ["id"] = image },
					["osDisk"] = new JsonObject
					{
						["createOption"] = "FromImage", ["deleteOption"] = "Delete", ["diskSizeGB"] = 150,
						["managedDisk"] = new JsonObject { ["storageAccountType"] = "StandardSSD_LRS" },
					},
				},
				["osProfile"] = new JsonObject
				{
					["computerName"] = name,
					["adminUsername"] = "ubacloud",
					["customData"] = customData,
					["linuxConfiguration"] = new JsonObject
					{
						["disablePasswordAuthentication"] = true,
						["ssh"] = new JsonObject { ["publicKeys"] = new JsonArray(new JsonObject { ["path"] = "/home/ubacloud/.ssh/authorized_keys", ["keyData"] = _sshPublicKey }) },
					},
				},
				["networkProfile"] = new JsonObject
				{
					["networkInterfaces"] = new JsonArray(new JsonObject
					{
						["id"] = $"{group}/providers/Microsoft.Network/networkInterfaces/{name}-nic",
						["properties"] = new JsonObject { ["primary"] = true, ["deleteOption"] = "Delete" },
					}),
				},
			};
			if (!_config.AllowOnDemand)
			{
				properties["priority"] = "Spot";
				properties["evictionPolicy"] = "Delete";
				properties["billingProfile"] = new JsonObject { ["maxPrice"] = -1 };
			}
			// no "identity": helpers get no managed identity, so nothing on a helper can call Azure (threat model T27)
			return new JsonObject { ["location"] = Location(_config), ["tags"] = Tags(expires), ["properties"] = properties };
		}

		/// <summary>The NIC's PUT body (the install's subnet, its own public IP, deleted with the VM). Exposed for tests.</summary>
		public JsonObject NicBody(string subscription, string name, long expires)
		{
			string group = $"/subscriptions/{subscription}/resourceGroups/{ResourceGroupName(_config)}";
			return new JsonObject
			{
				["location"] = Location(_config),
				["tags"] = Tags(expires),
				["properties"] = new JsonObject
				{
					["ipConfigurations"] = new JsonArray(new JsonObject
					{
						["name"] = "ipconfig1",
						["properties"] = new JsonObject
						{
							["subnet"] = new JsonObject { ["id"] = $"{group}/providers/Microsoft.Network/virtualNetworks/{VnetName(_config)}/subnets/helpers" },
							["privateIPAllocationMethod"] = "Dynamic",
							["publicIPAddress"] = new JsonObject
							{
								["id"] = $"{group}/providers/Microsoft.Network/publicIPAddresses/{name}-ip",
								["properties"] = new JsonObject { ["deleteOption"] = "Delete" },
							},
						},
					}),
				},
			};
		}

		/// <summary>The auto-shutdown schedule body: deallocate the helper at its expiry (UTC). Exposed for tests.</summary>
		public JsonObject ShutdownScheduleBody(string vmId, DateTimeOffset at, long expires) => new()
		{
			["location"] = Location(_config),
			["tags"] = Tags(expires),
			["properties"] = new JsonObject
			{
				["status"] = "Enabled",
				["taskType"] = "ComputeVmShutdownTask",
				["dailyRecurrence"] = new JsonObject { ["time"] = at.UtcDateTime.ToString("HHmm", CultureInfo.InvariantCulture) },
				["timeZoneId"] = "UTC",
				["targetResourceId"] = vmId,
				["notificationSettings"] = new JsonObject { ["status"] = "Disabled" },
			},
		};

		/// <inheritdoc/>
		public async Task<(bool Ok, string Reason)> InitAsync(CancellationToken cancellationToken)
		{
			if (!String.IsNullOrEmpty(_config.Endpoint) && !(Uri.TryCreate(_config.Endpoint, UriKind.Absolute, out Uri? endpoint) && endpoint.IsLoopback))
			{
				return (false, $"Endpoint={_config.Endpoint} is not a loopback address (the override is for local API fakes only)");
			}
			if (String.IsNullOrEmpty(_config.LaunchTemplate))
			{
				return (false, $"no LaunchTemplate (the helper image) in [{_config.Section}]: run `RunUBT.bat -Mode=UbaCloud -Setup -Provider=Azure` first");
			}
			(UbaCloudSecret? token, string source, string subscription) = await UbaCloudAzureAuth.GetTokenAsync(_config, UbaCloudCredentials.DefaultStore(), _logger, _http, cancellationToken: cancellationToken);
			if (token == null)
			{
				return (false, "no Azure credentials");
			}
			if (!UbaCloudAzureAuth.IsGuid(subscription))
			{
				return (false, $"no Azure subscription id (AzureSubscription in [{_config.Section}], AZURE_SUBSCRIPTION_ID, or the stored service principal)");
			}
			_logger.LogInformation("UbaCloud: Azure credentials from {Source}", source);
			_arm = new UbaCloudArm(_config, token, subscription);
			(int status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Get, _arm.SubscriptionPath, UbaCloudArm.SubscriptionsApi, null, cancellationToken);
			if (status == 403)
			{
				// a principal whose role is assigned at the resource group's scope (the recommended least privilege) cannot read
				// the subscription; reading its group is enough
				(status, body) = await _arm.SendAsync(HttpMethod.Get, _arm.GroupPath, UbaCloudArm.ResourcesApi, null, cancellationToken);
				if (status != 200)
				{
					return (false, $"resourceGroups.get {_arm.ResourceGroup} failed ({status}): {UbaCloudArm.Error(body)}");
				}
				body = new JsonObject { ["state"] = "Enabled" };
			}
			else if (status != 200)
			{
				return (false, $"subscriptions.get {subscription} failed ({status}): {UbaCloudArm.Error(body)}");
			}
			string state = body?["state"]?.GetValue<string>() ?? "?";
			if (!String.Equals(state, "Enabled", StringComparison.OrdinalIgnoreCase))
			{
				return (false, $"subscription {subscription} is {state}, not Enabled");
			}
			_logger.LogInformation("UbaCloud: Azure subscription {Subscription}, resource group {Group}, location {Location}", subscription, _arm.ResourceGroup, Location(_config));
			return (true, "ok");
		}

		async Task<List<UbaCloudHelper>?> ListAsync(Func<JsonNode, bool> filter, CancellationToken cancellationToken)
		{
			List<JsonNode> vms;
			try
			{
				vms = await _arm!.ListAsync($"{_arm.GroupPath}/providers/Microsoft.Compute/virtualMachines", UbaCloudArm.ComputeApi, cancellationToken);
			}
			catch (InvalidOperationException ex)
			{
				// BugHawk W (2026-10-31): a failed list is null, not empty: RefreshAsync must not take it as "every helper is gone"
				// (they were marked Terminated after 2 minutes and then never deleted at the end of the build)
				_logger.LogInformation("UbaCloud: virtualMachines.list failed: {Error}", ex.Message);
				return null;
			}
			List<UbaCloudHelper> result = [];
			foreach (JsonNode vm in vms.Where(v => UbaCloudArm.Tag(v, "uba-cloud-install") == NameValue(_config.InstallId) && filter(v)))
			{
				string state = vm["properties"]?["provisioningState"]?.GetValue<string>() ?? "Creating";
				string? expires = UbaCloudArm.Tag(vm, "uba-cloud-expires");
				result.Add(new UbaCloudHelper
				{
					Id = vm["name"]!.GetValue<string>(),
					Kind = vm["properties"]?["hardwareProfile"]?["vmSize"]?.GetValue<string>() ?? "?",
					Cores = _config.CoresPerHelper,
					Port = _config.HelperPort,
					State = state switch { "Succeeded" => UbaCloudHelperState.Running, "Creating" or "Updating" => UbaCloudHelperState.Pending, _ => UbaCloudHelperState.Terminated },
					ExpiresUtc = Int64.TryParse(expires, out long e) ? DateTimeOffset.FromUnixTimeSeconds(e).UtcDateTime : null,
				});
			}
			return result;
		}

		/// <inheritdoc/>
		public async Task<int> SweepOrphansAsync(CancellationToken cancellationToken)
		{
			List<UbaCloudHelper> expired = (await ListAsync(_ => true, cancellationToken) ?? []).Where(h => h.ExpiresUtc != null && h.ExpiresUtc < DateTime.UtcNow).ToList();
			await TerminateAsync(expired, cancellationToken);
			return expired.Count;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<UbaCloudHelper>> LaunchAsync(int count, UbaCloudSecret sessionCrypto, CancellationToken cancellationToken)
		{
			UbaCloudArm arm = _arm!;
			DateTimeOffset expiresAt = DateTimeOffset.UtcNow.AddMinutes(_config.MaxSessionMinutes + 10);
			long expires = expiresAt.ToUnixTimeSeconds();
			List<UbaCloudHelper> launched = [];
			await EnsureFreshTokenAsync(cancellationToken);
			for (int i = 0; i < count; i++)
			{
				string name = $"uba-{NameValue(_config.InstallId)}-{_sessionId}-{++_counter:00}";
				bool vmRequested = false;
				string? size = null;
				try
				{
				JsonObject ip = new()
				{
					["location"] = Location(_config), ["tags"] = Tags(expires), ["sku"] = new JsonObject { ["name"] = "Standard" },
					["properties"] = new JsonObject { ["publicIPAllocationMethod"] = "Static", ["publicIPAddressVersion"] = "IPv4" },
				};
				(int status, JsonNode? body) = await arm.SendAsync(HttpMethod.Put, arm.ResourcePath("Microsoft.Network", "publicIPAddresses", $"{name}-ip"), UbaCloudArm.NetworkApi, ip, cancellationToken);
				if (status is 200 or 201)
				{
					(status, body) = await arm.SendAsync(HttpMethod.Put, arm.ResourcePath("Microsoft.Network", "networkInterfaces", $"{name}-nic"), UbaCloudArm.NetworkApi, NicBody(arm.Subscription, name, expires), cancellationToken);
				}
				if (status is not (200 or 201))
				{
					_logger.LogInformation("UbaCloud: helper network for {Name} failed ({Status}): {Error}", name, status, UbaCloudArm.Error(body));
					await DeleteNetworkAsync(name, cancellationToken);
					break;
				}
				foreach (string candidate in _config.VmSizes)
				{
					vmRequested = true;
					(status, body) = await arm.SendAsync(HttpMethod.Put, arm.ResourcePath("Microsoft.Compute", "virtualMachines", name), UbaCloudArm.ComputeApi, VmBody(arm.Subscription, name, candidate, sessionCrypto, expires), cancellationToken);
					if (status is 200 or 201)
					{
						size = candidate;
						break;
					}
					string code = UbaCloudArm.ErrorCode(body);
					if (!s_capacityCodes.Contains(code))
					{
						_logger.LogInformation("UbaCloud: virtualMachines.createOrUpdate {Name} ({Size}) failed ({Status}): {Error}", name, candidate, status, UbaCloudArm.Error(body));
						break;
					}
					_logger.LogInformation("UbaCloud: no Spot capacity for {Size} in {Location} ({Code}); trying the next size", candidate, Location(_config), code);
				}
				if (size == null)
				{
					await DeleteNetworkAsync(name, cancellationToken);
					break; // the next helper would fail the same way
				}
				string vmId = $"{arm.GroupPath}/providers/Microsoft.Compute/virtualMachines/{name}";
				(int scheduleStatus, JsonNode? scheduleBody) = await arm.SendAsync(HttpMethod.Put, arm.ResourcePath("Microsoft.DevTestLab", "schedules", $"shutdown-computevm-{name}"), UbaCloudArm.SchedulesApi,
					ShutdownScheduleBody(Uri.UnescapeDataString(vmId), DateTimeOffset.UtcNow.AddMinutes(_config.MaxSessionMinutes), expires), cancellationToken);
				if (scheduleStatus is not (200 or 201))
				{
					_logger.LogWarning("UbaCloud: auto-shutdown for {Name} not set ({Status}): {Error}; the orphan sweep and -Teardown still remove it", name, scheduleStatus, UbaCloudArm.Error(scheduleBody));
				}
				launched.Add(new UbaCloudHelper { Id = name, Kind = size, Cores = _config.CoresPerHelper, Port = _config.HelperPort, ExpiresUtc = expiresAt.UtcDateTime });
				}
				catch (Exception ex) when (ex is OperationCanceledException || ex is HttpRequestException || ex is InvalidOperationException)
				{
					// R5 (UbaCloudAzureProvider.cs:650): a timeout or cancel mid-loop used to lose the VMs already created (and
					// this one's IP/NIC). Return what exists; a VM whose PUT may have gone through is tracked as Pending, so
					// RefreshAsync and TerminateAsync reconcile it (a delete of a VM that never came is a 404)
					_logger.LogWarning("UbaCloud: launching {Name} stopped ({Message}); keeping {Count} helper(s) already made", name, UbaCloudRedactor.Redact(ex.Message), launched.Count);
					if (vmRequested)
					{
						launched.Add(new UbaCloudHelper { Id = name, Kind = size ?? "?", Cores = _config.CoresPerHelper, Port = _config.HelperPort, ExpiresUtc = expiresAt.UtcDateTime });
					}
					else
					{
						try
						{
							using CancellationTokenSource cleanup = new(TimeSpan.FromSeconds(60));
							await DeleteNetworkAsync(name, cleanup.Token);
						}
						catch (Exception cleanupEx) when (cleanupEx is OperationCanceledException || cleanupEx is HttpRequestException)
						{
							_logger.LogWarning("UbaCloud: network of {Name} not removed now ({Message}); the sweep and -Teardown remove it", name, cleanupEx.Message);
						}
					}
					break;
				}
			}
			return launched;
		}

		/// <summary>R5 (UbaCloudAzureProvider.cs:547): a fresh ARM token before it expires (it was resolved once, so after
		/// about an hour refresh, launch and the final terminate failed and every helper kept billing).</summary>
		async Task EnsureFreshTokenAsync(CancellationToken cancellationToken, bool force = false)
		{
			UbaCloudArm? arm = _arm;
			if (arm == null || (!force && (DateTime.UtcNow - arm.TokenUtc).TotalMinutes < TokenRefreshMinutes))
			{
				return;
			}
			try
			{
				(UbaCloudSecret? token, string _, string _) = await UbaCloudAzureAuth.GetTokenAsync(_config, UbaCloudCredentials.DefaultStore(), _logger, _http, cancellationToken: cancellationToken);
				if (token != null)
				{
					arm.SetToken(token);
				}
			}
			catch (Exception ex) when (ex is HttpRequestException || ex is InvalidOperationException || ex is OperationCanceledException)
			{
				_logger.LogWarning("UbaCloud: Azure token refresh failed ({Message})", UbaCloudRedactor.Redact(ex.Message));
			}
		}

		async Task DeleteNetworkAsync(string name, CancellationToken cancellationToken)
		{
			UbaCloudArm arm = _arm!;
			await arm.SendAsync(HttpMethod.Delete, arm.ResourcePath("Microsoft.Network", "networkInterfaces", $"{name}-nic"), UbaCloudArm.NetworkApi, null, cancellationToken);
			await arm.SendAsync(HttpMethod.Delete, arm.ResourcePath("Microsoft.Network", "publicIPAddresses", $"{name}-ip"), UbaCloudArm.NetworkApi, null, cancellationToken);
		}

		/// <inheritdoc/>
		public async Task RefreshAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			if (helpers.Count == 0)
			{
				return;
			}
			await EnsureFreshTokenAsync(cancellationToken);
			UbaCloudArm arm = _arm!;
			List<UbaCloudHelper>? listed = await ListAsync(v => UbaCloudArm.Tag(v, "uba-cloud-session") == _sessionId, cancellationToken);
			if (listed == null)
			{
				return; // states unknown this tick: change nothing
			}
			Dictionary<string, UbaCloudHelper> now = listed.ToDictionary(h => h.Id);
			List<UbaCloudHelper> failed = [];
			foreach (UbaCloudHelper helper in helpers)
			{
				if (now.TryGetValue(helper.Id, out UbaCloudHelper? fresh))
				{
					if (fresh.State == UbaCloudHelperState.Running && helper.Address == null)
					{
						(int status, JsonNode? ip) = await arm.SendAsync(HttpMethod.Get, arm.ResourcePath("Microsoft.Network", "publicIPAddresses", $"{helper.Id}-ip"), UbaCloudArm.NetworkApi, null, cancellationToken);
						string? address = status == 200 ? ip?["properties"]?["ipAddress"]?.GetValue<string>() : null;
						helper.Address = String.IsNullOrEmpty(address) ? null : address;
					}
					// R5 (UbaCloudAzureProvider.cs:709): compare before assigning, or failed provisioning is never cleaned up
					if (fresh.State == UbaCloudHelperState.Terminated && helper.State != UbaCloudHelperState.Terminated)
					{
						failed.Add(helper);
					}
					helper.State = fresh.State == UbaCloudHelperState.Running && helper.Address == null ? UbaCloudHelperState.Pending : fresh.State;
				}
				else if (helper.State != UbaCloudHelperState.Terminated && (DateTime.UtcNow - helper.LaunchedUtc).TotalMinutes > 2)
				{
					helper.State = UbaCloudHelperState.Terminated; // gone (a Spot eviction deletes it)
				}
				if (helper.State == UbaCloudHelperState.Terminated)
				{
					helper.EndedUtc ??= DateTime.UtcNow;
				}
			}
			// R5 (start-agent.sh:45): an agent that idled out powers its VM off, and a Stopped (not deallocated) VM still
			// bills compute: once a minute the running helpers' power states are read and stopped ones deleted
			if ((DateTime.UtcNow - _powerCheckUtc).TotalSeconds >= 60)
			{
				_powerCheckUtc = DateTime.UtcNow;
				foreach (UbaCloudHelper helper in helpers.Where(h => h.State == UbaCloudHelperState.Running && !failed.Contains(h)))
				{
					(int status, JsonNode? view) = await arm.SendAsync(HttpMethod.Get, arm.ResourcePath("Microsoft.Compute", "virtualMachines", helper.Id) + "/instanceView", UbaCloudArm.ComputeApi, null, cancellationToken);
					string power = status != 200 ? String.Empty : (view?["statuses"]?.AsArray() ?? []).Select(s => s?["code"]?.GetValue<string>() ?? "").FirstOrDefault(c => c.StartsWith("PowerState/", StringComparison.Ordinal)) ?? String.Empty;
					if (power is "PowerState/stopped" or "PowerState/stopping" or "PowerState/deallocated")
					{
						_logger.LogInformation("UbaCloud: helper {Name} is {Power} (its agent idled out); deleting it", helper.Id, power);
						failed.Add(helper);
					}
				}
			}
			if (failed.Count > 0)
			{
				foreach (UbaCloudHelper helper in failed)
				{
					helper.State = UbaCloudHelperState.Pending; // TerminateAsync marks it Terminated once the delete is accepted
				}
				await TerminateAsync(failed, cancellationToken); // provisioning failed (for example a late Spot allocation failure)
			}
		}

		/// <inheritdoc/>
		public async Task TerminateAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			await EnsureFreshTokenAsync(cancellationToken);
			UbaCloudArm arm = _arm!;
			// R5 (UbaCloudAzureProvider.cs:733): in parallel (8 at a time), so many helpers fit the 2-minute teardown budget
			using SemaphoreSlim gate = new(8);
			bool refreshed = false;
			async Task DeleteOneAsync(UbaCloudHelper helper)
			{
				await gate.WaitAsync(cancellationToken);
				try
				{
					(int status, JsonNode? body) = await arm.SendAsync(HttpMethod.Delete, arm.ResourcePath("Microsoft.Compute", "virtualMachines", helper.Id), UbaCloudArm.ComputeApi, null, cancellationToken, "&forceDeletion=true");
					if (status is 401 && !refreshed)
					{
						refreshed = true; // R5: an expired token is refreshed once and the delete retried
						await EnsureFreshTokenAsync(cancellationToken, force: true);
						(status, body) = await arm.SendAsync(HttpMethod.Delete, arm.ResourcePath("Microsoft.Compute", "virtualMachines", helper.Id), UbaCloudArm.ComputeApi, null, cancellationToken, "&forceDeletion=true");
					}
					if (status is 200 or 202 or 204 or 404)
					{
						helper.State = UbaCloudHelperState.Terminated;
						helper.EndedUtc ??= DateTime.UtcNow;
					}
					else
					{
						_logger.LogError("UbaCloud: virtualMachines.delete {Name} failed ({Status}): {Error}; it keeps billing until the sweep or its auto-shutdown", helper.Id, status, UbaCloudArm.Error(body));
					}
					// NIC, public IP and disk go with the VM (deleteOption=Delete); the schedule is a separate resource
					await arm.SendAsync(HttpMethod.Delete, arm.ResourcePath("Microsoft.DevTestLab", "schedules", $"shutdown-computevm-{helper.Id}"), UbaCloudArm.SchedulesApi, null, cancellationToken);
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
			_arm?.Dispose();
			_http.Dispose();
			return ValueTask.CompletedTask;
		}
	}
}
