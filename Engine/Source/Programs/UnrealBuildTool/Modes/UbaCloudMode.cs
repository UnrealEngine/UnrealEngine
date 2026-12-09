// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// UBA Cloud administration: `RunUBT.bat -Mode=UbaCloud -Setup|-Status|-Teardown|-Doctor|-StoreKey|-ForgetKey`
	/// with -Provider=Aws (default), Gcp or Azure.
	/// Setup checks the identity (root refused), creates the tagged security group and launch template from a baked helper
	/// image (-ImageId=), and prints, or with -WriteConfig=&lt;ini&gt; writes, the non-secret provider section. Teardown removes
	/// everything of the install. Credentials come from UbaCloudCredentials, never from the command line.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE1006:Naming Styles", Justification = "UnrealBuildTool naming style")]
	internal sealed class UbaCloudMode : IToolMode<UbaCloudMode>
	{
		public static string Name => "UbaCloud";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig;

		[CommandLine("-Setup")] public bool bSetup = false;
		[CommandLine("-Status")] public bool bStatus = false;
		[CommandLine("-Teardown")] public bool bTeardown = false;
		[CommandLine("-Doctor")] public bool bDoctor = false;
		[CommandLine("-StoreKey")] public bool bStoreKey = false;
		[CommandLine("-ForgetKey")] public bool bForgetKey = false;
		[CommandLine("-KeepImages")] public bool bKeepImages = false;
		[CommandLine("-Bake")] public bool bBake = false;
		[CommandLine("-BakePollSeconds=")] public int BakePollSeconds = 15;
		[CommandLine("-Provider=")] public string Provider = "Aws";
		[CommandLine("-Region=")] public string? Region = null;
		[CommandLine("-Profile=")] public string? Profile = null;
		[CommandLine("-InstallId=")] public string? InstallId = null;
		[CommandLine("-ImageId=")] public string? ImageId = null;
		[CommandLine("-EgressIp=")] public string? EgressIp = null;
		[CommandLine("-Endpoint=")] public string? Endpoint = null;
		[CommandLine("-WriteConfig=")] public FileReference? WriteConfig = null;
		[CommandLine("-Section=")] public string Section = UbaCloudConfig.ProviderPrefix;
		[CommandLine("-GcpProject=")] public string? GcpProject = null;
		[CommandLine("-Zone=")] public string? Zone = null;
		[CommandLine("-KeyFile=")] public FileReference? KeyFile = null;
		[CommandLine("-Subscription=")] public string? Subscription = null;
		[CommandLine("-ResourceGroup=")] public string? ResourceGroup = null;
		[CommandLine("-AlertEmail=")] public string? AlertEmail = null;

		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			arguments.ApplyTo(this);
			// a mistyped switch (for example a build's -UBACloudEndpoint= instead of -Endpoint=) must stop here: going on would
			// send the credentials to the real cloud while the user meant a local API fake (fresh-agent run)
			List<string> unused = arguments.GetUnusedArguments().ToList();
			if (unused.Count > 0)
			{
				logger.LogError("UbaCloud: unknown argument(s) {Arguments}; nothing was sent to any cloud (the API-fake switch of -Mode=UbaCloud is -Endpoint=, the build's is -UBACloudEndpoint=)", String.Join(" ", unused));
				return 2;
			}
			if (String.Equals(Provider, "Gcp", StringComparison.OrdinalIgnoreCase))
			{
				return await ExecuteGcpAsync(logger);
			}
			if (String.Equals(Provider, "Azure", StringComparison.OrdinalIgnoreCase))
			{
				return await ExecuteAzureAsync(logger);
			}
			if (!String.Equals(Provider, "Aws", StringComparison.OrdinalIgnoreCase))
			{
				logger.LogError("UbaCloud: -Provider={Provider} is not supported (Aws, Gcp, Azure; Loopback needs no setup)", Provider);
				return 2;
			}
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, null, BuildHostPlatform.Current.Platform);
			UbaCloudConfig config = UbaCloudConfig.Load(ini, Section);
			config.Provider = "Aws";
			config.Region = Region ?? config.Region;
			config.Profile = Profile ?? config.Profile;
			config.InstallId = InstallId ?? config.InstallId;
			config.Endpoint = Endpoint ?? config.Endpoint;
			IUbaCloudCredentialStore store = UbaCloudCredentials.DefaultStore();
			using CancellationTokenSource cts = new();
			Console.CancelKeyPress += (_, e) =>
			{
				e.Cancel = true;
				cts.Cancel();
			};

			if (bForgetKey)
			{
				bool deleted = UbaCloudCredentials.DeleteAwsKey(store, config.InstallId);
				logger.LogInformation("UbaCloud: {Result} for install {Install}", deleted ? "stored key removed" : "no stored key", config.InstallId);
				return 0;
			}
			if (bStoreKey)
			{
				if (IsStoreKeyUnsupported(store, logger))
				{
					return 2;
				}
				Console.Write("AWS access key id: ");
				string? keyId = Console.IsInputRedirected ? null : Console.ReadLine()?.Trim();
				UbaCloudSecret? secret = keyId == null ? null : UbaCloudCredentials.PromptMasked("AWS secret access key (not shown): ");
				if (keyId == null || secret == null || secret.IsEmpty)
				{
					logger.LogError("UbaCloud: -StoreKey needs an interactive console (a key is never read from a pipe or the command line)");
					return 2;
				}
				try
				{
					UbaCloudCredentials.StoreAwsKey(store, config.InstallId, keyId, secret);
				}
				catch (System.IO.IOException ex)
				{
					logger.LogError("UbaCloud: the key was not stored: {Message}", ex.Message);
					return 2;
				}
				logger.LogInformation("UbaCloud: key {KeyId} stored in the OS keychain for install {Install}", UbaCloudAwsCredentials.MaskKeyId(keyId), config.InstallId);
				return 0;
			}

			UbaCloudAwsCredentials? credentials = await UbaCloudCredentials.ResolveAwsAsync(config.Profile, config.InstallId, store, logger, cancellationToken: cts.Token);
			if (credentials == null)
			{
				logger.LogError("UbaCloud: no AWS credentials. Use `aws sso login` (and -Profile=), the AWS_* environment variables, or -StoreKey");
				return 2;
			}
			await using UbaCloudAwsProvider probe = new(new UbaCloudConfig { Section = config.Section, Region = config.Region, Profile = config.Profile, InstallId = config.InstallId, Endpoint = config.Endpoint, LaunchTemplate = "check" }, logger);
			(bool ok, string reason) = await probe.InitAsync(cts.Token);
			if (!ok)
			{
				logger.LogError("UbaCloud: {Reason}", reason);
				return 2;
			}
			using UbaCloudAwsAdmin admin = new(config, credentials, logger);

			if (bSetup)
			{
				if (String.IsNullOrEmpty(ImageId))
				{
					// an image of this install for this engine's UBA version, or bake one (helpers and host must match)
					string version = UbaVersion();
					ImageId = bBake ? null : await admin.FindImageAsync(version, cts.Token);
					if (ImageId != null)
					{
						logger.LogInformation("UbaCloud setup: using helper image {Image} (uba-version {Version})", ImageId, version);
					}
					else
					{
						if (String.IsNullOrEmpty(version))
						{
							// R5 (UbaCloudMode.cs:123): as Azure does: an image tagged uba-version='' would be re-baked on every setup
							logger.LogError("UbaCloud setup: no UbaAgent.exe in this engine to bake a helper image from (build UnrealBuildAccelerator first), or pass -ImageId=");
							return 2;
						}
						if (IsBakeOverBudget(new UbaCloudBudget(config), logger))
						{
							return 2;
						}
						using UbaCloudAwsBake bake = new(config, credentials, logger) { PollSeconds = Math.Max(1, BakePollSeconds) };
						string agentDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", "x64").FullName;
						string imagesDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Extras", "UBACloud", "Images").FullName;
						ImageId = await RecordBakeAsync(new UbaCloudBudget(config), "Aws", () => bake.BakeAsync(agentDir, imagesDir, version, cts.Token), logger);
					}
				}
				string egress = EgressIp ?? await DetectEgressIpAsync(cts.Token) ?? String.Empty;
				if (String.IsNullOrEmpty(egress))
				{
					logger.LogError("UbaCloud setup: could not tell this workstation's public IP; pass -EgressIp=");
					return 2;
				}
				string template = await admin.SetupAsync(ImageId, egress, cts.Token);
				string section = ConfigSection(config, template);
				if (WriteConfig != null)
				{
					WriteIniSection(WriteConfig, config.Section, section);
					logger.LogInformation("UbaCloud setup: wrote [{Section}] and the provider line to {File}", config.Section, WriteConfig);
				}
				else
				{
					logger.LogInformation("UbaCloud setup: add this to your UserEngine.ini (non-secret):\n{Ini}", section);
				}
				return 0;
			}
			if (bTeardown)
			{
				List<string> removed = await admin.TeardownAsync(!bKeepImages, cts.Token);
				logger.LogInformation("UbaCloud teardown: removed {Count} resource(s){List}", removed.Count, removed.Count == 0 ? "" : ": " + String.Join(", ", removed));
				return 0;
			}
			if (bDoctor)
			{
				List<string> findings = await admin.DoctorAsync(UbaVersion(), cts.Token);
				foreach (string finding in findings)
				{
					logger.LogWarning("UbaCloud doctor: {Finding}", finding);
				}
				logger.LogInformation("UbaCloud doctor: {Count} finding(s)", findings.Count);
				return findings.Count == 0 ? 0 : 1;
			}
			// -Status (the default)
			List<(string Id, string State, string? Expires)> helpers = await admin.ListHelpersAsync(cts.Token);
			UbaCloudBudget budget = new(config);
			logger.LogInformation("UbaCloud status: install {Install}, region {Region}: {Count} live helper(s){List}; month to date about ${Usd:F2} of ${Budget:F2}",
				config.InstallId, config.Region, helpers.Count, helpers.Count == 0 ? "" : " (" + String.Join(", ", helpers.Select(h => $"{h.Id} {h.State}")) + ")",
				budget.MonthToDateUsd(DateTime.UtcNow), config.MonthlyBudgetUsd);
			return 0;
		}

		/// <summary>`-Provider=Gcp`: the same verbs against Compute Engine.</summary>
		async Task<int> ExecuteGcpAsync(ILogger logger)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, null, BuildHostPlatform.Current.Platform);
			UbaCloudConfig config = UbaCloudConfig.Load(ini, Section);
			config.Provider = "Gcp";
			config.Region = Region ?? (config.Region == "us-east-1" ? "us-central1" : config.Region);
			config.InstallId = InstallId ?? config.InstallId;
			config.Endpoint = Endpoint ?? config.Endpoint;
			config.GcpProject = GcpProject ?? config.GcpProject;
			config.Zone = Zone ?? config.Zone;
			IUbaCloudCredentialStore store = UbaCloudCredentials.DefaultStore();
			using CancellationTokenSource cts = new();
			Console.CancelKeyPress += (_, e) =>
			{
				e.Cancel = true;
				cts.Cancel();
			};

			if (bForgetKey)
			{
				bool deleted = store.Delete(UbaCloudGcpAuth.KeyTarget(config.InstallId));
				logger.LogInformation("UbaCloud: {Result} for install {Install}", deleted ? "stored service-account key removed" : "no stored key", config.InstallId);
				return 0;
			}
			if (bStoreKey)
			{
				if (IsStoreKeyUnsupported(store, logger))
				{
					return 2;
				}
				// a service-account key arrives as the JSON file GCP gave the user; it goes to the keychain, and the user deletes the file
				if (KeyFile == null || !FileReference.Exists(KeyFile))
				{
					logger.LogError("UbaCloud: -StoreKey -Provider=Gcp needs -KeyFile=<service-account key JSON> (prefer `gcloud auth application-default login`: no key at all)");
					return 2;
				}
				UbaCloudSecret json = new(await FileReference.ReadAllTextAsync(KeyFile, cts.Token));
				string? compactKey = UbaCloudCredentials.CompactGcpKey(json.Reveal());
				string? email = compactKey == null ? null : UbaCloudGcpAuth.ClientEmail(compactKey);
				if (email == null || compactKey == null)
				{
					logger.LogError("UbaCloud: {File} is not a service-account key JSON", KeyFile);
					return 2;
				}
				try
				{
					store.Write(UbaCloudGcpAuth.KeyTarget(config.InstallId), email, new UbaCloudSecret(compactKey));
				}
				catch (System.IO.IOException ex)
				{
					logger.LogError("UbaCloud: the key was not stored: {Message}", ex.Message);
					return 2;
				}
				logger.LogInformation("UbaCloud: key of {Email} stored in the OS keychain for install {Install}; delete {File} now", email, config.InstallId, KeyFile);
				return 0;
			}

			UbaCloudConfig probeConfig = new() { Section = config.Section, Provider = "Gcp", Region = config.Region, InstallId = config.InstallId, Endpoint = config.Endpoint,
				GcpProject = config.GcpProject, Zone = config.Zone, LaunchTemplate = "check" };
			await using UbaCloudGcpProvider probe = new(probeConfig, logger);
			(bool ok, string reason) = await probe.InitAsync(cts.Token);
			if (!ok)
			{
				logger.LogError("UbaCloud: {Reason}", reason);
				return 2;
			}
			UbaCloudSecret token;
			string? testToken = Environment.GetEnvironmentVariable("UBA_CLOUD_GCP_TEST_TOKEN");
			if (!String.IsNullOrEmpty(testToken) && !String.IsNullOrEmpty(config.Endpoint))
			{
				token = new UbaCloudSecret(testToken); // API fakes only (the probe checked that the endpoint is loopback)
			}
			else
			{
				using System.Net.Http.HttpClient http = new();
				(UbaCloudSecret? t, string _) = await UbaCloudGcpAuth.GetTokenAsync(config.InstallId, store, logger, http, cancellationToken: cts.Token);
				if (t == null)
				{
					return 2;
				}
				token = t;
			}
			using UbaCloudGcpAdmin admin = new(config, token, logger);
			string version = UbaVersion();
			if (bSetup)
			{
				string? image = ImageId ?? (bBake ? null : await admin.FindImageAsync(version, cts.Token));
				if (image == null)
				{
					if (String.IsNullOrEmpty(version))
					{
						// R5 (UbaCloudMode.cs:123): as Azure does
						logger.LogError("UbaCloud setup: no UbaAgent.exe in this engine to bake a helper image from (build UnrealBuildAccelerator first), or pass -ImageId=");
						return 2;
					}
					if (IsBakeOverBudget(new UbaCloudBudget(config), logger))
					{
						return 2;
					}
					using UbaCloudGcpBake bake = new(config, token, logger) { PollSeconds = Math.Max(1, BakePollSeconds) };
					string agentDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", "x64").FullName;
					string imagesDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Extras", "UBACloud", "Images").FullName;
					image = await RecordBakeAsync(new UbaCloudBudget(config), "Gcp", () => bake.BakeAsync(agentDir, imagesDir, version, cts.Token), logger);
				}
				else
				{
					logger.LogInformation("UbaCloud setup: using helper image {Image}", image);
				}
				if (image == null)
				{
					logger.LogError("UbaCloud setup: no GCP helper image of install {Install} for UBA {Version}. Bake one with Engine/Extras/UBACloud/Images/bake.sh on a GCE VM (Ubuntu 24.04), create an image labelled uba-cloud-install={Install} and uba-version={Label}, and pass -ImageId=<image> (the automatic GCP bake is a follow-up)",
						config.InstallId, version, UbaCloudGcpProvider.LabelValue(config.InstallId), UbaCloudGcpProvider.LabelValue(version));
					return 2;
				}
				string egress = EgressIp ?? await DetectEgressIpAsync(cts.Token) ?? String.Empty;
				if (String.IsNullOrEmpty(egress))
				{
					logger.LogError("UbaCloud setup: could not tell this workstation's public IP; pass -EgressIp=");
					return 2;
				}
				await admin.SetupAsync(egress, cts.Token);
				StringBuilder sb = new();
				sb.Append("[UbaController]\r\n+Providers=").Append(config.Section).Append("\r\n\r\n[").Append(config.Section).Append("]\r\n");
				sb.Append("Provider=Gcp\r\nGcpProject=").Append(config.GcpProject).Append("\r\nRegion=").Append(config.Region);
				if (!String.IsNullOrEmpty(config.Zone))
				{
					sb.Append("\r\nZone=").Append(config.Zone);
				}
				sb.Append("\r\nInstallId=").Append(config.InstallId).Append("\r\nLaunchTemplate=").Append(image).Append("\r\nMachineType=").Append(config.MachineType);
				if (!String.IsNullOrEmpty(config.Endpoint))
				{
					sb.Append("\r\nEndpoint=").Append(config.Endpoint);
				}
				sb.Append("\r\nMaxCores=").Append(config.MaxCores).Append("\r\nMaxHelpers=").Append(config.MaxHelpers).Append("\r\nMaxSessionMinutes=").Append(config.MaxSessionMinutes);
				sb.Append("\r\nMonthlyBudgetUsd=").Append(config.MonthlyBudgetUsd.ToString(System.Globalization.CultureInfo.InvariantCulture)).Append("\r\n");
				if (WriteConfig != null)
				{
					WriteIniSection(WriteConfig, config.Section, sb.ToString());
					logger.LogInformation("UbaCloud setup: wrote [{Section}] and the provider line to {File}", config.Section, WriteConfig);
				}
				else
				{
					logger.LogInformation("UbaCloud setup: add this to your UserEngine.ini (non-secret):\n{Ini}", sb.ToString());
				}
				return 0;
			}
			if (bTeardown)
			{
				List<string> removed = await admin.TeardownAsync(!bKeepImages, cts.Token);
				logger.LogInformation("UbaCloud teardown: removed {Count} resource(s){List}", removed.Count, removed.Count == 0 ? "" : ": " + String.Join(", ", removed));
				return 0;
			}
			if (bDoctor)
			{
				List<string> findings = await admin.DoctorAsync(version, cts.Token);
				foreach (string finding in findings)
				{
					logger.LogWarning("UbaCloud doctor: {Finding}", finding);
				}
				logger.LogInformation("UbaCloud doctor: {Count} finding(s)", findings.Count);
				return findings.Count == 0 ? 0 : 1;
			}
			List<(string Name, string Status, long? Expires)> helpers = await admin.ListHelpersAsync(cts.Token);
			UbaCloudBudget budget = new(config);
			logger.LogInformation("UbaCloud status: install {Install}, project {Project}: {Count} helper(s){List}; month to date about ${Usd:F2} of ${Budget:F2}",
				config.InstallId, config.GcpProject, helpers.Count, helpers.Count == 0 ? "" : " (" + String.Join(", ", helpers.Select(h => $"{h.Name} {h.Status}")) + ")",
				budget.MonthToDateUsd(DateTime.UtcNow), config.MonthlyBudgetUsd);
			return 0;
		}

		/// <summary>`-Provider=Azure`: the same verbs against Azure Resource Manager.</summary>
		async Task<int> ExecuteAzureAsync(ILogger logger)
		{
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, null, BuildHostPlatform.Current.Platform);
			UbaCloudConfig config = UbaCloudConfig.Load(ini, Section);
			config.Provider = "Azure";
			config.Region = Region ?? UbaCloudAzureProvider.Location(config);
			config.InstallId = InstallId ?? config.InstallId;
			config.Endpoint = Endpoint ?? config.Endpoint;
			config.AzureSubscription = Subscription ?? config.AzureSubscription;
			config.AzureResourceGroup = ResourceGroup ?? config.AzureResourceGroup;
			IUbaCloudCredentialStore store = UbaCloudCredentials.DefaultStore();
			using CancellationTokenSource cts = new();
			Console.CancelKeyPress += (_, e) =>
			{
				e.Cancel = true;
				cts.Cancel();
			};

			if (bForgetKey)
			{
				bool deleted = store.Delete(UbaCloudAzureAuth.KeyTarget(config.InstallId));
				logger.LogInformation("UbaCloud: {Result} for install {Install}", deleted ? "stored service principal removed" : "no stored service principal", config.InstallId);
				return 0;
			}
			if (bStoreKey)
			{
				if (IsStoreKeyUnsupported(store, logger))
				{
					return 2;
				}
				// one paste: the JSON `az ad sp create-for-rbac` printed (-KeyFile=), or tenant, client and subscription ids
				// typed in and the client secret at a hidden prompt; it goes to the OS keychain, never to a file
				UbaCloudAzureServicePrincipal? principal;
				if (KeyFile != null)
				{
					if (!FileReference.Exists(KeyFile))
					{
						logger.LogError("UbaCloud: {File} does not exist", KeyFile);
						return 2;
					}
					principal = UbaCloudAzureAuth.ParseServicePrincipalJson(await FileReference.ReadAllTextAsync(KeyFile, cts.Token), config.AzureSubscription);
					if (principal == null)
					{
						logger.LogError("UbaCloud: {File} is not a service principal JSON (appId, password, tenant: the output of `az ad sp create-for-rbac`)", KeyFile);
						return 2;
					}
				}
				else
				{
					if (Console.IsInputRedirected)
					{
						logger.LogError("UbaCloud: -StoreKey needs an interactive console (a secret is never read from a pipe or the command line)");
						return 2;
					}
					Console.Write("Azure tenant (directory) id: ");
					string tenant = Console.ReadLine()?.Trim() ?? String.Empty;
					Console.Write("Application (client) id of the service principal: ");
					string client = Console.ReadLine()?.Trim() ?? String.Empty;
					string subscription = config.AzureSubscription;
					if (String.IsNullOrEmpty(subscription))
					{
						Console.Write("Subscription id: ");
						subscription = Console.ReadLine()?.Trim() ?? String.Empty;
					}
					UbaCloudSecret? secret = UbaCloudCredentials.PromptMasked("Client secret (not shown): ");
					if (!UbaCloudAzureAuth.IsGuid(tenant) || !UbaCloudAzureAuth.IsGuid(client) || secret == null || secret.IsEmpty)
					{
						logger.LogError("UbaCloud: tenant and client ids are GUIDs, and the client secret is required");
						return 2;
					}
					principal = new UbaCloudAzureServicePrincipal(tenant, client, subscription, secret);
				}
				string sub = !String.IsNullOrEmpty(config.AzureSubscription) ? config.AzureSubscription : principal.SubscriptionId;
				if (!UbaCloudAzureAuth.IsGuid(sub))
				{
					logger.LogError("UbaCloud: no subscription id (pass -Subscription=<id>)");
					return 2;
				}
				try
				{
					store.Write(UbaCloudAzureAuth.KeyTarget(config.InstallId), UbaCloudAzureAuth.UserName(principal.TenantId, principal.ClientId, sub), principal.ClientSecret);
				}
				catch (System.IO.IOException ex)
				{
					logger.LogError("UbaCloud: the key was not stored: {Message}", ex.Message);
					return 2;
				}
				logger.LogInformation("UbaCloud: {Principal} (subscription {Subscription}) stored in the OS keychain for install {Install}{Delete}", principal, sub, config.InstallId,
					KeyFile != null ? $"; delete {KeyFile} now" : "");
				return 0;
			}

			UbaCloudConfig probeConfig = new() { Section = config.Section, Provider = "Azure", Region = config.Region, InstallId = config.InstallId, Endpoint = config.Endpoint,
				AzureSubscription = config.AzureSubscription, AzureResourceGroup = config.AzureResourceGroup, LaunchTemplate = "check" };
			await using UbaCloudAzureProvider probe = new(probeConfig, logger);
			(bool ok, string reason) = await probe.InitAsync(cts.Token);
			if (!ok)
			{
				logger.LogError("UbaCloud: {Reason}", reason);
				return 2;
			}
			UbaCloudSecret token;
			string subscriptionId;
			using (System.Net.Http.HttpClient http = new())
			{
				(UbaCloudSecret? t, string _, string s) = await UbaCloudAzureAuth.GetTokenAsync(config, store, logger, http, cancellationToken: cts.Token);
				if (t == null)
				{
					return 2;
				}
				token = t;
				subscriptionId = s;
			}
			config.AzureSubscription = subscriptionId;
			using UbaCloudAzureAdmin admin = new(config, token, subscriptionId, logger);
			string version = UbaVersion();
			if (bSetup)
			{
				string egress = EgressIp ?? await DetectEgressIpAsync(cts.Token) ?? String.Empty;
				if (String.IsNullOrEmpty(egress))
				{
					logger.LogError("UbaCloud setup: could not tell this workstation's public IP; pass -EgressIp=");
					return 2;
				}
				// a bake may follow: check the budget before setup creates anything (pass -ImageId= to skip the bake)
				if (ImageId == null && IsBakeOverBudget(new UbaCloudBudget(config), logger))
				{
					return 2;
				}
				await admin.SetupAsync(egress, cts.Token);
				string? image = ImageId ?? (bBake ? null : await admin.FindImageAsync(version, cts.Token));
				if (image == null)
				{
					if (String.IsNullOrEmpty(version))
					{
						logger.LogError("UbaCloud setup: no UbaAgent.exe in this engine to bake a helper image from (build UnrealBuildAccelerator first), or pass -ImageId=");
						return 2;
					}
					if (IsBakeOverBudget(new UbaCloudBudget(config), logger))
					{
						return 2;
					}
					using UbaCloudAzureBake bake = new(config, token, subscriptionId, logger) { PollSeconds = Math.Max(1, BakePollSeconds) };
					string agentDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", "x64").FullName;
					string imagesDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Extras", "UBACloud", "Images").FullName;
					image = await RecordBakeAsync(new UbaCloudBudget(config), "Azure", () => bake.BakeAsync(agentDir, imagesDir, version, cts.Token), logger);
				}
				else
				{
					logger.LogInformation("UbaCloud setup: using helper image {Image}", image);
				}
				await admin.SetupBudgetAsync(AlertEmail ?? UbaCloudAzureAuth.EmailFromToken(token), cts.Token);
				StringBuilder sb = new();
				sb.Append("[UbaController]\r\n+Providers=").Append(config.Section).Append("\r\n\r\n[").Append(config.Section).Append("]\r\n");
				sb.Append("Provider=Azure\r\nAzureSubscription=").Append(subscriptionId).Append("\r\nRegion=").Append(config.Region);
				if (!String.IsNullOrEmpty(config.AzureResourceGroup))
				{
					sb.Append("\r\nAzureResourceGroup=").Append(config.AzureResourceGroup);
				}
				sb.Append("\r\nInstallId=").Append(config.InstallId).Append("\r\nLaunchTemplate=").Append(image).Append("\r\nVmSizes=").Append(String.Join(",", config.VmSizes));
				if (!String.IsNullOrEmpty(config.Endpoint))
				{
					sb.Append("\r\nEndpoint=").Append(config.Endpoint);
				}
				sb.Append("\r\nMaxCores=").Append(config.MaxCores).Append("\r\nMaxHelpers=").Append(config.MaxHelpers).Append("\r\nMaxSessionMinutes=").Append(config.MaxSessionMinutes);
				sb.Append("\r\nMonthlyBudgetUsd=").Append(config.MonthlyBudgetUsd.ToString(System.Globalization.CultureInfo.InvariantCulture)).Append("\r\n");
				if (WriteConfig != null)
				{
					WriteIniSection(WriteConfig, config.Section, sb.ToString());
					logger.LogInformation("UbaCloud setup: wrote [{Section}] and the provider line to {File}", config.Section, WriteConfig);
				}
				else
				{
					logger.LogInformation("UbaCloud setup: add this to your UserEngine.ini (non-secret):\n{Ini}", sb.ToString());
				}
				return 0;
			}
			if (bTeardown)
			{
				List<string> removed = await admin.TeardownAsync(!bKeepImages, cts.Token);
				logger.LogInformation("UbaCloud teardown: removed {Count} resource(s){List}", removed.Count, removed.Count == 0 ? "" : ": " + String.Join(", ", removed));
				return 0;
			}
			if (bDoctor)
			{
				List<string> findings = await admin.DoctorAsync(version, cts.Token);
				foreach (string finding in findings)
				{
					logger.LogWarning("UbaCloud doctor: {Finding}", finding);
				}
				logger.LogInformation("UbaCloud doctor: {Count} finding(s)", findings.Count);
				return findings.Count == 0 ? 0 : 1;
			}
			List<(string Name, string State, long? Expires)> helpers = await admin.ListHelpersAsync(cts.Token);
			UbaCloudBudget budget = new(config);
			logger.LogInformation("UbaCloud status: install {Install}, subscription {Subscription}, group {Group}: {Count} helper(s){List}; month to date about ${Usd:F2} of ${Budget:F2}",
				config.InstallId, subscriptionId, admin.ResourceGroup, helpers.Count, helpers.Count == 0 ? "" : " (" + String.Join(", ", helpers.Select(h => $"{h.Name} {h.State}")) + ")",
				budget.MonthToDateUsd(DateTime.UtcNow), config.MonthlyBudgetUsd);
			return 0;
		}

		/// <summary>
		/// Whether -StoreKey must stop because this host's credential store keeps nothing after UBT exits (no OS keychain
		/// support yet off Windows).
		/// </summary>
		/// <param name="store">The host's credential store</param>
		/// <param name="logger">Logger for the error</param>
		/// <returns>True when nothing may be stored</returns>
		internal static bool IsStoreKeyUnsupported(IUbaCloudCredentialStore store, ILogger logger)
		{
			if (store.IsPersistent)
			{
				return false;
			}
			logger.LogError("UbaCloud: -StoreKey keeps keys in the OS keychain, which UBT supports only on Windows so far; on this host use the cloud's CLI sign-in or its environment variables");
			return true;
		}

		/// <summary>vCPUs of the default image builders (AWS c6i.large, GCP e2-standard-2, Azure Standard_D2s_v5).</summary>
		const int BakeBuilderCores = 2;

		/// <summary>
		/// Whether the month's estimated spend in the ledger has reached MonthlyBudgetUsd, so no image builder may start.
		/// </summary>
		/// <param name="budget">The install's budget and ledger</param>
		/// <param name="logger">Logger for the refusal</param>
		/// <returns>True when the bake is refused</returns>
		internal static bool IsBakeOverBudget(UbaCloudBudget budget, ILogger logger)
		{
			string? refusal = budget.BudgetRefusal(DateTime.UtcNow);
			if (refusal != null)
			{
				logger.LogError("UbaCloud setup: no helper image baked: {Reason}", refusal);
				return true;
			}
			return false;
		}

		/// <summary>
		/// Runs an image bake and adds its builder's time to the ledger, whether the bake succeeds or not. The whole bake
		/// is counted, an upper bound of the builder's own lifetime.
		/// </summary>
		/// <param name="budget">The install's budget and ledger</param>
		/// <param name="provider">Provider name written to the ledger, such as "Aws"</param>
		/// <param name="bakeAsync">The bake</param>
		/// <param name="logger">Logger for a failed ledger write</param>
		/// <returns>The bake's image id</returns>
		internal static async Task<string> RecordBakeAsync(UbaCloudBudget budget, string provider, Func<Task<string>> bakeAsync, ILogger logger)
		{
			UbaCloudHelper builder = new() { Id = "image-builder", Cores = BakeBuilderCores, Kind = "image builder", LaunchedUtc = DateTime.UtcNow };
			try
			{
				return await bakeAsync();
			}
			finally
			{
				DateTime endedUtc = DateTime.UtcNow;
				builder.EndedUtc = endedUtc;
				builder.State = UbaCloudHelperState.Terminated;
				try
				{
					budget.Record([builder], endedUtc, provider);
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
				{
					logger.LogWarning("UbaCloud setup: could not add the image bake to the cost ledger: {Message}", ex.Message);
				}
			}
		}

		static string ConfigSection(UbaCloudConfig config, string template)
		{
			StringBuilder sb = new();
			sb.Append("[UbaController]\r\n+Providers=").Append(config.Section).Append("\r\n\r\n");
			sb.Append('[').Append(config.Section).Append("]\r\n");
			sb.Append("Provider=Aws\r\nRegion=").Append(config.Region).Append("\r\nInstallId=").Append(config.InstallId);
			sb.Append("\r\nLaunchTemplate=").Append(template);
			if (!String.IsNullOrEmpty(config.Profile))
			{
				sb.Append("\r\nProfile=").Append(config.Profile);
			}
			if (!String.IsNullOrEmpty(config.Endpoint))
			{
				sb.Append("\r\nEndpoint=").Append(config.Endpoint);
			}
			sb.Append("\r\nMaxCores=").Append(config.MaxCores).Append("\r\nMaxHelpers=").Append(config.MaxHelpers);
			sb.Append("\r\nMaxSessionMinutes=").Append(config.MaxSessionMinutes).Append("\r\nMonthlyBudgetUsd=").Append(config.MonthlyBudgetUsd.ToString(System.Globalization.CultureInfo.InvariantCulture)).Append("\r\n");
			return sb.ToString();
		}

		/// <summary>Replace (or append) the UBA Cloud block of an ini file, keeping everything else byte for byte.</summary>
		static void WriteIniSection(FileReference file, string section, string block)
		{
			const string Begin = "; >>> UBA Cloud (written by RunUBT -Mode=UbaCloud -Setup)\r\n";
			const string End = "; <<< UBA Cloud\r\n";
			string text = FileReference.Exists(file) ? FileReference.ReadAllText(file) : String.Empty;
			int start = text.IndexOf(Begin, StringComparison.Ordinal);
			int stop = start < 0 ? -1 : text.IndexOf(End, start, StringComparison.Ordinal);
			string body = Begin + block + End;
			text = start >= 0 && stop > start ? text[..start] + body + text[(stop + End.Length)..] : text + (text.Length > 0 && !text.EndsWith('\n') ? "\r\n" : "") + body;
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference.WriteAllText(file, text);
			_ = section;
		}

		static async Task<string?> DetectEgressIpAsync(CancellationToken cancellationToken)
		{
			try
			{
				using System.Net.Http.HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
				string ip = (await http.GetStringAsync(new Uri("https://checkip.amazonaws.com/"), cancellationToken)).Trim();
				return System.Net.IPAddress.TryParse(ip, out _) ? ip : null;
			}
			catch (Exception)
			{
				return null;
			}
		}

		/// <summary>The engine's UBA version as UbaAgent prints it (v5.8.1-Uba_v1.0.0-56050371): helper images are tagged with it.</summary>
		static string UbaVersion()
		{
			FileReference agent = FileReference.Combine(Unreal.EngineDirectory, "Binaries", "Win64", "UnrealBuildAccelerator", "x64", "UbaAgent.exe");
			if (!FileReference.Exists(agent))
			{
				return String.Empty;
			}
			try
			{
				using System.Diagnostics.Process? process = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(agent.FullName, "-version")
				{
					RedirectStandardOutput = true,
					UseShellExecute = false,
					CreateNoWindow = true,
				});
				if (process == null)
				{
					return String.Empty;
				}
				// R5 (UbaCloudMode.cs:567): read asynchronously, so the 10 s limit applies (ReadToEnd first waited for ever)
				Task<string> read = process.StandardOutput.ReadToEndAsync();
				if (!process.WaitForExit(10000) || !read.Wait(2000))
				{
					try
					{
						process.Kill(true);
					}
					catch (InvalidOperationException)
					{
					}
					return String.Empty;
				}
				return read.Result.Split(' ', StringSplitOptions.RemoveEmptyEntries).FirstOrDefault(w => w.StartsWith('v')) ?? String.Empty;
			}
			catch (System.ComponentModel.Win32Exception)
			{
				return String.Empty;
			}
		}
	}
}
