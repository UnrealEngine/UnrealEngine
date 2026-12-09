// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Net.Http;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// `-Mode=UbaCloud -Provider=Azure` setup, status, teardown and doctor. Setup makes, all tagged
	/// uba-cloud-install=&lt;install&gt;: the resource group uba-cloud-&lt;install&gt;, the network security group
	/// uba-cloud-&lt;install&gt;-nsg with one inbound rule (TCP HelperPort from this workstation's IP; a re-run replaces the
	/// address), and the virtual network uba-cloud-&lt;install&gt;-vnet with one subnet `helpers` bound to that NSG. Helper
	/// images are managed images in the group tagged uba-cloud-install and uba-version.
	/// </summary>
	sealed class UbaCloudAzureAdmin : IDisposable
	{
		readonly UbaCloudConfig _config;
		readonly UbaCloudArm _arm;
		readonly ILogger _logger;

		public UbaCloudAzureAdmin(UbaCloudConfig config, UbaCloudSecret token, string subscription, ILogger logger)
		{
			_config = config;
			_arm = new UbaCloudArm(config, token, subscription);
			_logger = logger;
		}

		string Install => UbaCloudAzureProvider.NameValue(_config.InstallId);
		string Location => UbaCloudAzureProvider.Location(_config);
		JsonObject Tags => new() { ["uba-cloud-install"] = Install };

		/// <summary>The resource group's name.</summary>
		public string ResourceGroup => _arm.ResourceGroup;

		/// <summary>The NSG's inbound rule (exposed for tests).</summary>
		public static JsonObject NsgRule(int port, string egressIp) => new()
		{
			["name"] = "uba-agent-from-workstation",
			["properties"] = new JsonObject
			{
				["description"] = "UBA Cloud helpers: the UBA agent port from the workstation only",
				["protocol"] = "Tcp",
				["sourceAddressPrefix"] = $"{egressIp}/32",
				["sourcePortRange"] = "*",
				["destinationAddressPrefix"] = "*",
				["destinationPortRange"] = port.ToString(CultureInfo.InvariantCulture),
				["access"] = "Allow",
				["priority"] = 100,
				["direction"] = "Inbound",
			},
		};

		async Task PutAsync(string path, string api, JsonObject body, string what, CancellationToken cancellationToken)
		{
			(int status, JsonNode? reply) = await _arm.SendAsync(HttpMethod.Put, path, api, body, cancellationToken);
			if (status is not (200 or 201))
			{
				throw new InvalidOperationException($"{what} failed ({status}): {UbaCloudArm.Error(reply)}");
			}
			await WaitSucceededAsync(path, api, what, cancellationToken);
		}

		async Task WaitSucceededAsync(string path, string api, string what, CancellationToken cancellationToken)
		{
			DateTime deadline = DateTime.UtcNow.AddMinutes(5);
			for (; ; )
			{
				(int status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Get, path, api, null, cancellationToken);
				string state = body?["properties"]?["provisioningState"]?.GetValue<string>() ?? "Succeeded";
				if (status == 200 && state == "Succeeded")
				{
					return;
				}
				if (state == "Failed" || DateTime.UtcNow > deadline)
				{
					throw new InvalidOperationException($"{what} did not finish ({status}, {state})");
				}
				await Task.Delay(TimeSpan.FromSeconds(String.IsNullOrEmpty(_config.Endpoint) ? 5 : 0.2), cancellationToken);
			}
		}

		/// <summary>Setup: the resource group, the NSG (its rule replaced with this workstation's IP) and the network. Idempotent.</summary>
		public async Task SetupAsync(string egressIp, CancellationToken cancellationToken)
		{
			await PutAsync(_arm.GroupPath, UbaCloudArm.ResourcesApi, new JsonObject { ["location"] = Location, ["tags"] = Tags }, $"resource group {ResourceGroup}", cancellationToken);
			string nsg = UbaCloudAzureProvider.NsgName(_config);
			string nsgPath = _arm.ResourcePath("Microsoft.Network", "networkSecurityGroups", nsg);
			await PutAsync(nsgPath, UbaCloudArm.NetworkApi, new JsonObject
			{
				["location"] = Location, ["tags"] = Tags,
				["properties"] = new JsonObject { ["securityRules"] = new JsonArray(NsgRule(_config.HelperPort, egressIp)) },
			}, $"network security group {nsg}", cancellationToken);
			string vnet = UbaCloudAzureProvider.VnetName(_config);
			await PutAsync(_arm.ResourcePath("Microsoft.Network", "virtualNetworks", vnet), UbaCloudArm.NetworkApi, new JsonObject
			{
				["location"] = Location, ["tags"] = Tags,
				["properties"] = new JsonObject
				{
					["addressSpace"] = new JsonObject { ["addressPrefixes"] = new JsonArray("10.71.0.0/16") },
					["subnets"] = new JsonArray(new JsonObject
					{
						["name"] = "helpers",
						["properties"] = new JsonObject { ["addressPrefix"] = "10.71.0.0/20", ["networkSecurityGroup"] = new JsonObject { ["id"] = Uri.UnescapeDataString(nsgPath) } },
					}),
				},
			}, $"virtual network {vnet}", cancellationToken);
			_logger.LogInformation("UbaCloud setup: resource group {Group} ({Location}); NSG {Nsg} admits tcp:{Port} from {Ip} only; network {Vnet}", ResourceGroup, Location, nsg, _config.HelperPort, egressIp, vnet);
		}

		/// <summary>Consumption (Cost Management) API version.</summary>
		public const string ConsumptionApi = "2023-05-01";

		/// <summary>The install's budget name.</summary>
		public string BudgetName => $"uba-cloud-{Install}";

		/// <summary>
		/// The budget body: monthly, from the first day of this month, at `amount` US dollars, alerts at 80 % and 100 % of the
		/// actual cost and 100 % of the forecast, to `email` (else to the group's Owners). Exposed for tests.
		/// </summary>
		public static JsonObject BudgetBody(double amount, string? email, DateTime nowUtc, string? eTag = null)
		{
			JsonObject Notification(string type, int threshold)
			{
				JsonObject n = new() { ["enabled"] = true, ["operator"] = "GreaterThan", ["threshold"] = threshold, ["thresholdType"] = type };
				if (!String.IsNullOrEmpty(email))
				{
					n["contactEmails"] = new JsonArray(email);
				}
				else
				{
					n["contactEmails"] = new JsonArray();
					n["contactRoles"] = new JsonArray("Owner");
				}
				return n;
			}
			JsonObject body = new()
			{
				["properties"] = new JsonObject
				{
					["category"] = "Cost",
					["amount"] = amount,
					["timeGrain"] = "Monthly",
					["timePeriod"] = new JsonObject { ["startDate"] = new DateTime(nowUtc.Year, nowUtc.Month, 1, 0, 0, 0, DateTimeKind.Utc).ToString("yyyy-MM-ddTHH:mm:ssZ", CultureInfo.InvariantCulture) },
					["notifications"] = new JsonObject
					{
						["Actual_GreaterThan_80_Percent"] = Notification("Actual", 80),
						["Actual_GreaterThan_100_Percent"] = Notification("Actual", 100),
						["Forecasted_GreaterThan_100_Percent"] = Notification("Forecasted", 100),
					},
				},
			};
			if (!String.IsNullOrEmpty(eTag))
			{
				body["eTag"] = eTag;
			}
			return body;
		}

		/// <summary>
		/// Setup: the Cost Management budget on the install's resource group at MonthlyBudgetUsd (created, or updated with its
		/// eTag). Cloud-side alerts are the second line of defence beside UBT's own ledger. A failure is a warning, not an error
		/// (some subscription offers have no budgets). Returns true when the budget is in place.
		/// </summary>
		public async Task<bool> SetupBudgetAsync(string? email, CancellationToken cancellationToken)
		{
			if (_config.MonthlyBudgetUsd <= 0)
			{
				_logger.LogInformation("UbaCloud setup: MonthlyBudgetUsd is 0: no Azure budget");
				return false;
			}
			string path = $"{_arm.GroupPath}/providers/Microsoft.Consumption/budgets/{BudgetName}";
			(int status, JsonNode? existing) = await _arm.SendAsync(HttpMethod.Get, path, ConsumptionApi, null, cancellationToken);
			string? eTag = status == 200 ? existing?["eTag"]?.GetValue<string>() : null;
			(status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Put, path, ConsumptionApi, BudgetBody(_config.MonthlyBudgetUsd, email, DateTime.UtcNow, eTag), cancellationToken);
			if (status is not (200 or 201))
			{
				_logger.LogWarning("UbaCloud setup: the Azure budget {Budget} was not set ({Status}): {Error}. Set one in Cost Management by hand; UBT's own MonthlyBudgetUsd estimate still applies", BudgetName, status, UbaCloudArm.Error(body));
				return false;
			}
			_logger.LogInformation("UbaCloud setup: Azure budget {Budget} on {Group}: ${Amount:F0} a month, alerts at 80 % and 100 % (actual) and 100 % (forecast) to {To}",
				BudgetName, ResourceGroup, _config.MonthlyBudgetUsd, String.IsNullOrEmpty(email) ? "the group's Owners (no e-mail in the sign-in; pass -AlertEmail=)" : email);
			return true;
		}

		/// <summary>This install's helper image for `ubaVersion` (its resource id), or null.</summary>
		public async Task<string?> FindImageAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			List<JsonNode> images = await _arm.ListAsync($"{_arm.GroupPath}/providers/Microsoft.Compute/images", UbaCloudArm.ComputeApi, cancellationToken);
			return images.Where(i => UbaCloudArm.Tag(i, "uba-cloud-install") == Install && UbaCloudArm.Tag(i, "uba-version") == ubaVersion)
				.Select(i => i["id"]?.GetValue<string>()).FirstOrDefault(id => !String.IsNullOrEmpty(id));
		}

		/// <summary>This install's VMs (name, provisioning state, expires epoch tag).</summary>
		public async Task<List<(string Name, string State, long? Expires)>> ListHelpersAsync(CancellationToken cancellationToken)
		{
			List<JsonNode> vms = await _arm.ListAsync($"{_arm.GroupPath}/providers/Microsoft.Compute/virtualMachines", UbaCloudArm.ComputeApi, cancellationToken);
			return vms.Where(v => UbaCloudArm.Tag(v, "uba-cloud-install") == Install)
				.Select(v => (v["name"]!.GetValue<string>(), v["properties"]?["provisioningState"]?.GetValue<string>() ?? "?",
					Int64.TryParse(UbaCloudArm.Tag(v, "uba-cloud-expires"), out long e) ? (long?)e : null)).ToList();
		}

		async Task<List<string>> DeleteTaggedAsync(string provider, string type, string api, CancellationToken cancellationToken)
		{
			List<string> removed = [];
			foreach (JsonNode item in await _arm.ListAsync($"{_arm.GroupPath}/providers/{provider}/{type}", api, cancellationToken))
			{
				string name = item["name"]!.GetValue<string>();
				if (UbaCloudArm.Tag(item, "uba-cloud-install") != Install)
				{
					continue;
				}
				(int status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Delete, _arm.ResourcePath(provider, type, name), api, null, cancellationToken,
					type == "virtualMachines" ? "&forceDeletion=true" : "");
				if (status is 200 or 202 or 204 or 404)
				{
					removed.Add($"{type} {name}");
				}
				else
				{
					_logger.LogWarning("UbaCloud teardown: {Type} {Name} not deleted ({Status}): {Error}", type, name, status, UbaCloudArm.Error(body));
				}
			}
			return removed;
		}

		/// <summary>
		/// Teardown: helpers and their schedules, then NICs, public IPs, the network, the NSG and (unless images are kept) the
		/// install's images. The empty resource group stays: the least-privilege role is assigned at its scope, and deleting
		/// the group would delete that assignment too (`az group delete -n uba-cloud-&lt;install&gt;` removes it by hand).
		/// </summary>
		public async Task<List<string>> TeardownAsync(bool deleteImages, CancellationToken cancellationToken)
		{
			List<string> removed = [];
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Compute", "virtualMachines", UbaCloudArm.ComputeApi, cancellationToken));
			removed.AddRange(await DeleteTaggedAsync("Microsoft.DevTestLab", "schedules", UbaCloudArm.SchedulesApi, cancellationToken));
			DateTime deadline = DateTime.UtcNow.AddMinutes(10);
			while ((await ListHelpersAsync(cancellationToken)).Count > 0 && DateTime.UtcNow < deadline)
			{
				await Task.Delay(TimeSpan.FromSeconds(String.IsNullOrEmpty(_config.Endpoint) ? 10 : 0.5), cancellationToken); // NICs leave the subnet with their VMs
			}
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Network", "networkInterfaces", UbaCloudArm.NetworkApi, cancellationToken));
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Network", "publicIPAddresses", UbaCloudArm.NetworkApi, cancellationToken));
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Network", "virtualNetworks", UbaCloudArm.NetworkApi, cancellationToken));
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Network", "networkSecurityGroups", UbaCloudArm.NetworkApi, cancellationToken));
			removed.AddRange(await DeleteTaggedAsync("Microsoft.Storage", "storageAccounts", UbaCloudAzureBake.StorageApi, cancellationToken)); // a bake's leftovers
			if (deleteImages)
			{
				removed.AddRange(await DeleteTaggedAsync("Microsoft.Compute", "images", UbaCloudArm.ComputeApi, cancellationToken));
			}
			return removed;
		}

		/// <summary>Doctor: expired helpers, the NSG and its single rule, and an image for this engine's UBA version.</summary>
		public async Task<List<string>> DoctorAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			List<string> findings = [];
			long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
			foreach ((string name, string state, long? expires) in await ListHelpersAsync(cancellationToken))
			{
				if (expires != null && expires < now)
				{
					findings.Add($"orphan: helper {name} ({state}) expired at {DateTimeOffset.FromUnixTimeSeconds(expires.Value):o}: -Teardown or the next build's sweep removes it");
				}
			}
			string nsg = UbaCloudAzureProvider.NsgName(_config);
			(int status, JsonNode? body) = await _arm.SendAsync(HttpMethod.Get, _arm.ResourcePath("Microsoft.Network", "networkSecurityGroups", nsg), UbaCloudArm.NetworkApi, null, cancellationToken);
			JsonArray rules = body?["properties"]?["securityRules"]?.AsArray() ?? [];
			if (status != 200)
			{
				findings.Add($"no network security group {nsg}: run -Setup");
			}
			else if (rules.Count != 1 || rules[0]?["properties"]?["access"]?.GetValue<string>() != "Allow"
				|| rules[0]?["properties"]?["destinationPortRange"]?.GetValue<string>() != _config.HelperPort.ToString(CultureInfo.InvariantCulture)
				|| rules[0]?["properties"]?["sourceAddressPrefix"]?.GetValue<string>() is not string source || !source.EndsWith("/32", StringComparison.Ordinal))
			{
				findings.Add($"network security group {nsg} has {rules.Count} rule(s), not the single /32 HelperPort rule setup makes: run -Setup again");
			}
			if (await FindImageAsync(ubaVersion, cancellationToken) == null)
			{
				findings.Add($"no helper image of this install for UBA {ubaVersion} in {ResourceGroup}: run -Setup (it bakes one) or -Setup -Bake");
			}
			if (_config.MonthlyBudgetUsd > 0)
			{
				(int budgetStatus, JsonNode? budget) = await _arm.SendAsync(HttpMethod.Get, $"{_arm.GroupPath}/providers/Microsoft.Consumption/budgets/{BudgetName}", ConsumptionApi, null, cancellationToken);
				double amount = budgetStatus == 200 ? budget?["properties"]?["amount"]?.GetValue<double>() ?? 0 : 0;
				if (budgetStatus != 200)
				{
					findings.Add($"no Azure budget {BudgetName} on {ResourceGroup} ({budgetStatus}): run -Setup again");
				}
				else if (Math.Abs(amount - _config.MonthlyBudgetUsd) > 0.5)
				{
					findings.Add($"Azure budget {BudgetName} is ${amount:F0}, MonthlyBudgetUsd is ${_config.MonthlyBudgetUsd:F0}: run -Setup again");
				}
			}
			return findings;
		}

		/// <inheritdoc/>
		public void Dispose() => _arm.Dispose();
	}
}
