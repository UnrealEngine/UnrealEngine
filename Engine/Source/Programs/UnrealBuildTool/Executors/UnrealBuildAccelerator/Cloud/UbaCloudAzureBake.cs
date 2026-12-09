// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.Linq;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// The automatic helper image bake for Azure (parity with <see cref="UbaCloudAwsBake"/> and <see cref="UbaCloudGcpBake"/>):
	///  1. a temporary storage account in the install's resource group (no public blob access, TLS 1.2, HTTPS only) with one
	///     private container `bake`; the same archive (this engine's UBA agent files and the bake scripts, SHA-256 checked) is
	///     uploaded with a write-only service SAS valid for one hour;
	///  2. one standard (not Spot) Standard_D2s_v5 builder from Canonical's Ubuntu 24.04 LTS image, with no managed identity,
	///     password login off and a discarded SSH key, on the install's subnet (the NSG admits nothing but HelperPort from the
	///     workstation); its customData downloads the archive with a read-only service SAS for that one blob (one hour),
	///     checks both hashes, runs bake.sh, deprovisions the Azure agent's per-VM state and powers off;
	///  3. deallocate and generalize the builder, then a managed image from it, tagged uba-cloud-install and uba-version;
	///  4. the builder (with its NIC, IP and disk) and the storage account are deleted whatever happened.
	/// Every SAS is a <see cref="UbaCloudSecret"/> and is redacted from logs; no account key ever leaves Resource Manager.
	/// </summary>
	sealed class UbaCloudAzureBake : IDisposable
	{
		/// <summary>Storage API version.</summary>
		public const string StorageApi = "2023-05-01";

		readonly UbaCloudConfig _config;
		readonly UbaCloudArm _arm;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromMinutes(10) };

		/// <summary>Seconds between polls (tests set it low).</summary>
		public int PollSeconds { get; set; } = 15;

		/// <summary>The builder's VM size.</summary>
		public string BuilderSize { get; set; } = "Standard_D2s_v5";

		public UbaCloudAzureBake(UbaCloudConfig config, UbaCloudSecret token, string subscription, ILogger logger)
		{
			_config = config;
			_arm = new UbaCloudArm(config, token, subscription);
			_logger = logger;
		}

		string Install => UbaCloudAzureProvider.NameValue(_config.InstallId);
		string Location => UbaCloudAzureProvider.Location(_config);

		/// <summary>The blob endpoint of a storage account (a loopback fake serves it under /blob/&lt;account&gt;).</summary>
		string BlobBase(string account) => String.IsNullOrEmpty(_config.Endpoint) ? $"https://{account}.blob.core.windows.net" : $"{_config.Endpoint.TrimEnd('/')}/blob/{account}";

		/// <summary>The builder's customData. Exposed for tests.</summary>
		public static string BuilderCustomData(string url, string outerSha, string innerSha) => String.Join("\n",
			"#!/bin/bash",
			"set -euo pipefail",
			"exec > /var/log/uba-bake.log 2>&1",
			"mkdir -p /tmp/uba-bake && cd /tmp/uba-bake",
			$"curl -fsSL '{url}' -o bake.tgz",
			$"echo '{outerSha}  bake.tgz' | sha256sum -c -",
			"tar -xzf bake.tgz",
			$"bash ./bake.sh file:///tmp/uba-bake/uba.tar.gz {innerSha}",
			"cd / && rm -rf /tmp/uba-bake",
			"waagent -deprovision+user -force || true",
			"cloud-init clean --logs --seed || true",
			"shutdown -h now",
			"");

		/// <summary>A service SAS for one blob (ListServiceSas: the account key never leaves Resource Manager).</summary>
		async Task<UbaCloudSecret> BlobSasAsync(string account, string container, string blob, string permissions, CancellationToken cancellationToken)
		{
			JsonObject request = new()
			{
				["canonicalizedResource"] = $"/blob/{account}/{container}/{blob}",
				["signedResource"] = "b",
				["signedPermission"] = permissions,
				["signedProtocol"] = "https",
				["signedExpiry"] = DateTimeOffset.UtcNow.AddHours(1).ToString("yyyy-MM-ddTHH:mm:ssZ", CultureInfo.InvariantCulture),
			};
			(int status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Post, $"{_arm.ResourcePath("Microsoft.Storage", "storageAccounts", account)}/ListServiceSas", StorageApi, request, cancellationToken);
			string? sas = status == 200 ? body?["serviceSasToken"]?.GetValue<string>() : null;
			if (String.IsNullOrEmpty(sas))
			{
				throw new InvalidOperationException($"storageAccounts.listServiceSas failed ({status}): {UbaCloudArm.Error(body)}");
			}
			return new UbaCloudSecret(sas.TrimStart('?'));
		}

		async Task PutCheckedAsync(string path, string api, JsonObject body, string what, CancellationToken cancellationToken)
		{
			(int status, JsonNode? reply) = await _arm.SendAsync(HttpMethod.Put, path, api, body, cancellationToken);
			if (status is not (200 or 201 or 202))
			{
				throw new InvalidOperationException($"{what} failed ({status}): {UbaCloudArm.Error(reply)}");
			}
			DateTime deadline = DateTime.UtcNow.AddMinutes(10);
			for (; ; )
			{
				(status, reply) = await _arm.SendAsync(HttpMethod.Get, path, api, null, cancellationToken);
				string state = reply?["properties"]?["provisioningState"]?.GetValue<string>() ?? "Succeeded";
				if (status == 200 && state == "Succeeded")
				{
					return;
				}
				if (state == "Failed" || DateTime.UtcNow > deadline)
				{
					throw new InvalidOperationException($"{what} did not finish ({status}, {state})");
				}
				await Task.Delay(TimeSpan.FromSeconds(Math.Min(PollSeconds, 5)), cancellationToken);
			}
		}

		async Task PostCheckedAsync(string path, string api, string what, CancellationToken cancellationToken)
		{
			(int status, JsonNode? reply) = await _arm.SendAsync(HttpMethod.Post, path, api, null, cancellationToken);
			if (status is not (200 or 202 or 204))
			{
				throw new InvalidOperationException($"{what} failed ({status}): {UbaCloudArm.Error(reply)}");
			}
		}

		/// <summary>The builder's power state code (PowerState/running, PowerState/stopped, PowerState/deallocated), or empty.</summary>
		async Task<string> PowerStateAsync(string vm, CancellationToken cancellationToken)
		{
			(int status, JsonNode? view) = await _arm.SendAsync(HttpMethod.Get, $"{_arm.ResourcePath("Microsoft.Compute", "virtualMachines", vm)}/instanceView", UbaCloudArm.ComputeApi, null, cancellationToken);
			return status != 200 ? String.Empty : (view?["statuses"]?.AsArray() ?? []).Select(s => s?["code"]?.GetValue<string>() ?? "").FirstOrDefault(c => c.StartsWith("PowerState/", StringComparison.Ordinal)) ?? String.Empty;
		}

		/// <summary>Bake a helper image for `ubaVersion`; returns its resource id. Every temporary resource is removed.</summary>
		public async Task<string> BakeAsync(string agentDir, string imagesDir, string ubaVersion, CancellationToken cancellationToken)
		{
			(byte[] archive, string innerSha) = UbaCloudAwsBake.PackArchive(agentDir, imagesDir);
			string outerSha = AwsSigV4.Sha256Hex(archive);
			string suffix = Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(4));
			string account = new string($"ubabake{Install}".Where(Char.IsAsciiLetterOrDigit).ToArray());
			account = (account.Length > 16 ? account[..16] : account) + suffix; // 3-24 lowercase letters and digits
			string builder = $"uba-bake-{Install}-{suffix}";
			long expires = DateTimeOffset.UtcNow.AddMinutes(90).ToUnixTimeSeconds();
			JsonObject tags = new() { ["uba-cloud-install"] = Install, ["uba-cloud-role"] = "bake", ["uba-cloud-expires"] = expires.ToString(CultureInfo.InvariantCulture) };
			string group = Uri.UnescapeDataString(_arm.GroupPath);
			bool accountMade = false, builderMade = false, networkMade = false;
			try
			{
				await PutCheckedAsync(_arm.ResourcePath("Microsoft.Storage", "storageAccounts", account), StorageApi, new JsonObject
				{
					["location"] = Location, ["tags"] = tags.DeepClone(), ["kind"] = "StorageV2", ["sku"] = new JsonObject { ["name"] = "Standard_LRS" },
					["properties"] = new JsonObject { ["allowBlobPublicAccess"] = false, ["minimumTlsVersion"] = "TLS1_2", ["supportsHttpsTrafficOnly"] = true },
				}, $"storage account {account}", cancellationToken);
				accountMade = true;
				(int cs, JsonNode? cb) = await _arm.SendAsync(HttpMethod.Put, $"{_arm.ResourcePath("Microsoft.Storage", "storageAccounts", account)}/blobServices/default/containers/bake", StorageApi,
					new JsonObject { ["properties"] = new JsonObject { ["publicAccess"] = "None" } }, cancellationToken);
				if (cs is not (200 or 201))
				{
					throw new InvalidOperationException($"container bake failed ({cs}): {UbaCloudArm.Error(cb)}");
				}
				UbaCloudSecret write = await BlobSasAsync(account, "bake", "bake.tgz", "cw", cancellationToken);
				using (HttpRequestMessage put = new(HttpMethod.Put, new Uri($"{BlobBase(account)}/bake/bake.tgz?{write.Reveal()}")) { Content = new ByteArrayContent(archive) })
				{
					put.Headers.Add("x-ms-blob-type", "BlockBlob");
					put.Content.Headers.ContentType = new MediaTypeHeaderValue("application/gzip");
					using HttpResponseMessage response = await _http.SendAsync(put, cancellationToken);
					if ((int)response.StatusCode != 201)
					{
						throw new InvalidOperationException($"blob upload failed ({(int)response.StatusCode}): {UbaCloudRedactor.Redact(await response.Content.ReadAsStringAsync(cancellationToken))}");
					}
				}
				_logger.LogInformation("UbaCloud bake: {Bytes:N0} bytes of UBA {Version} staged in a temporary private storage account for the builder", archive.Length, ubaVersion);
				UbaCloudSecret read = await BlobSasAsync(account, "bake", "bake.tgz", "r", cancellationToken);
				string url = $"{BlobBase(account)}/bake/bake.tgz?{read.Reveal()}";
				UbaCloudRedactor.Register(url);

				// the builder: its own IP (WineHQ and apt need outbound access) and NIC on the install's subnet
				networkMade = true;
				await PutCheckedAsync(_arm.ResourcePath("Microsoft.Network", "publicIPAddresses", $"{builder}-ip"), UbaCloudArm.NetworkApi, new JsonObject
				{
					["location"] = Location, ["tags"] = tags.DeepClone(), ["sku"] = new JsonObject { ["name"] = "Standard" },
					["properties"] = new JsonObject { ["publicIPAllocationMethod"] = "Static" },
				}, "builder public IP", cancellationToken);
				await PutCheckedAsync(_arm.ResourcePath("Microsoft.Network", "networkInterfaces", $"{builder}-nic"), UbaCloudArm.NetworkApi, new JsonObject
				{
					["location"] = Location, ["tags"] = tags.DeepClone(),
					["properties"] = new JsonObject
					{
						["ipConfigurations"] = new JsonArray(new JsonObject
						{
							["name"] = "ipconfig1",
							["properties"] = new JsonObject
							{
								["subnet"] = new JsonObject { ["id"] = $"{group}/providers/Microsoft.Network/virtualNetworks/{UbaCloudAzureProvider.VnetName(_config)}/subnets/helpers" },
								["publicIPAddress"] = new JsonObject { ["id"] = $"{group}/providers/Microsoft.Network/publicIPAddresses/{builder}-ip", ["properties"] = new JsonObject { ["deleteOption"] = "Delete" } },
							},
						}),
					},
				}, "builder NIC", cancellationToken);
				string script = BuilderCustomData(url, outerSha, innerSha);
				UbaCloudRedactor.Register(script);
				string customData = Convert.ToBase64String(Encoding.UTF8.GetBytes(script));
				UbaCloudRedactor.Register(customData);
				string vmPath = _arm.ResourcePath("Microsoft.Compute", "virtualMachines", builder);
				builderMade = true;
				await PutCheckedAsync(vmPath, UbaCloudArm.ComputeApi, new JsonObject
				{
					["location"] = Location, ["tags"] = tags.DeepClone(),
					["properties"] = new JsonObject
					{
						["hardwareProfile"] = new JsonObject { ["vmSize"] = BuilderSize },
						["storageProfile"] = new JsonObject
						{
							["imageReference"] = new JsonObject { ["publisher"] = "Canonical", ["offer"] = "ubuntu-24_04-lts", ["sku"] = "server", ["version"] = "latest" },
							["osDisk"] = new JsonObject { ["createOption"] = "FromImage", ["deleteOption"] = "Delete", ["diskSizeGB"] = 150, ["managedDisk"] = new JsonObject { ["storageAccountType"] = "StandardSSD_LRS" } },
						},
						["osProfile"] = new JsonObject
						{
							["computerName"] = builder, ["adminUsername"] = "ubacloud", ["customData"] = customData,
							["linuxConfiguration"] = new JsonObject
							{
								["disablePasswordAuthentication"] = true,
								["ssh"] = new JsonObject { ["publicKeys"] = new JsonArray(new JsonObject { ["path"] = "/home/ubacloud/.ssh/authorized_keys", ["keyData"] = UbaCloudAzureProvider.SshRsaPublicKey() }) },
							},
						},
						["networkProfile"] = new JsonObject
						{
							["networkInterfaces"] = new JsonArray(new JsonObject { ["id"] = $"{group}/providers/Microsoft.Network/networkInterfaces/{builder}-nic", ["properties"] = new JsonObject { ["deleteOption"] = "Delete" } }),
						},
					},
				}, $"builder {builder}", cancellationToken);
				_logger.LogInformation("UbaCloud bake: builder {Builder} ({Size}) from Canonical Ubuntu 24.04 LTS; baking takes about 10 minutes", builder, BuilderSize);

				DateTime deadline = DateTime.UtcNow.AddMinutes(45);
				while (await PowerStateAsync(builder, cancellationToken) is not ("PowerState/stopped" or "PowerState/deallocated"))
				{
					if (DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"the builder {builder} did not power off within 45 minutes (boot diagnostics, /var/log/uba-bake.log)");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}
				await PostCheckedAsync($"{vmPath}/deallocate", UbaCloudArm.ComputeApi, "virtualMachines.deallocate", cancellationToken);
				deadline = DateTime.UtcNow.AddMinutes(15);
				while (await PowerStateAsync(builder, cancellationToken) != "PowerState/deallocated")
				{
					if (DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"the builder {builder} did not deallocate within 15 minutes");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}
				await PostCheckedAsync($"{vmPath}/generalize", UbaCloudArm.ComputeApi, "virtualMachines.generalize", cancellationToken);

				string image = $"uba-helper-{Install}-{DateTime.UtcNow:yyyyMMddHHmmss}";
				string imagePath = _arm.ResourcePath("Microsoft.Compute", "images", image);
				await PutCheckedAsync(imagePath, UbaCloudArm.ComputeApi, new JsonObject
				{
					["location"] = Location,
					["tags"] = new JsonObject { ["uba-cloud-install"] = Install, ["uba-version"] = ubaVersion },
					["properties"] = new JsonObject { ["sourceVirtualMachine"] = new JsonObject { ["id"] = Uri.UnescapeDataString(vmPath) }, ["hyperVGeneration"] = "V2" },
				}, $"image {image}", cancellationToken);
				string id = Uri.UnescapeDataString(imagePath);
				_logger.LogInformation("UbaCloud bake: image {Image} is ready, tagged uba-version={Version}", image, ubaVersion);
				return id;
			}
			finally
			{
				using CancellationTokenSource cleanup = new(TimeSpan.FromMinutes(5));
				try
				{
					if (builderMade)
					{
						await _arm.SendAsync(HttpMethod.Delete, _arm.ResourcePath("Microsoft.Compute", "virtualMachines", builder), UbaCloudArm.ComputeApi, null, cleanup.Token, "&forceDeletion=true");
					}
					if (networkMade)
					{
						// the VM's deletion takes NIC and IP; these are for a builder that never started (404 then)
						for (int attempt = 0; attempt < 10; attempt++)
						{
							(int ns, _) = await _arm.SendAsync(HttpMethod.Delete, _arm.ResourcePath("Microsoft.Network", "networkInterfaces", $"{builder}-nic"), UbaCloudArm.NetworkApi, null, cleanup.Token);
							if (ns is 200 or 202 or 204 or 404)
							{
								break;
							}
							await Task.Delay(TimeSpan.FromSeconds(String.IsNullOrEmpty(_config.Endpoint) ? 15 : 0.5), cleanup.Token);
						}
						await _arm.SendAsync(HttpMethod.Delete, _arm.ResourcePath("Microsoft.Network", "publicIPAddresses", $"{builder}-ip"), UbaCloudArm.NetworkApi, null, cleanup.Token);
					}
					if (accountMade)
					{
						await _arm.SendAsync(HttpMethod.Delete, _arm.ResourcePath("Microsoft.Storage", "storageAccounts", account), StorageApi, null, cleanup.Token);
					}
				}
				catch (Exception ex)
				{
					_logger.LogWarning("UbaCloud bake: cleanup incomplete ({Message}); -Mode=UbaCloud -Provider=Azure -Teardown removes the builder and the storage account", UbaCloudRedactor.Redact(ex.Message));
				}
			}
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			_arm.Dispose();
			_http.Dispose();
		}
	}
}
