// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Settings of a UBA Cloud provider section: `[UbaController] +Providers=Uba.Provider.Cloud` names a section
	/// `[Uba.Provider.Cloud]` (or `Uba.Provider.Cloud.&lt;Name&gt;`) in the engine ini. Only non-secret settings live here; the
	/// credentials come from UbaCloudCredentials (profile/SSO, environment, OS keychain), never from ini or command line.
	/// </summary>
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE1006:Naming Styles", Justification = "UnrealBuildTool naming style")]
	sealed class UbaCloudConfig
	{
		/// <summary>Provider names start with this.</summary>
		public const string ProviderPrefix = "Uba.Provider.Cloud";

		/// <summary>The ini section this config came from.</summary>
		public string Section { get; set; } = ProviderPrefix;

		/// <summary>Aws, Gcp, Azure or Loopback (helpers on this machine, for tests).</summary>
		public string Provider { get; set; } = "Aws";

		/// <summary>False turns the section off.</summary>
		public bool Enabled { get; set; } = true;

		/// <summary>Cloud region, e.g. us-east-1 (AWS), us-central1 (GCP) or eastus (an Azure location).</summary>
		public string Region { get; set; } = "us-east-1";

		/// <summary>AWS profile (or SSO profile) to use; empty uses AWS_PROFILE, then the environment, then the keychain.</summary>
		public string Profile { get; set; } = String.Empty;

		/// <summary>The install id `-Mode=UbaCloud -Setup` created (resource tag uba-cloud:install).</summary>
		public string InstallId { get; set; } = "default";

		/// <summary>API endpoint override (an API fake for tests); empty uses the provider's public endpoints.</summary>
		public string Endpoint { get; set; } = String.Empty;

		/// <summary>Launch template name or id that setup created (AWS).</summary>
		public string LaunchTemplate { get; set; } = String.Empty;

		/// <summary>GCP project id (Provider=Gcp).</summary>
		public string GcpProject { get; set; } = String.Empty;

		/// <summary>GCP zone (Provider=Gcp); empty uses &lt;Region&gt;-a.</summary>
		public string Zone { get; set; } = String.Empty;

		/// <summary>GCP machine type of a helper (Provider=Gcp).</summary>
		public string MachineType { get; set; } = "n2-standard-32";

		/// <summary>Azure subscription id (Provider=Azure); empty uses AZURE_SUBSCRIPTION_ID, the stored service principal's, or the Azure CLI's.</summary>
		public string AzureSubscription { get; set; } = String.Empty;

		/// <summary>Azure resource group of the install (Provider=Azure); empty uses uba-cloud-&lt;install&gt;.</summary>
		public string AzureResourceGroup { get; set; } = String.Empty;

		/// <summary>Azure VM sizes to try in order when Spot capacity is short (Provider=Azure; comma-separated in the ini).</summary>
		public string[] VmSizes { get; set; } = ["Standard_F32s_v2", "Standard_D32as_v5", "Standard_D32s_v5", "Standard_F32as_v6"];

		/// <summary>AWS instance types to try in order when spot capacity is short (comma-separated in the ini).</summary>
		public string[] InstanceTypes { get; set; } = ["c7i.8xlarge", "c6i.8xlarge", "c7a.8xlarge", "m7i.8xlarge"];

		/// <summary>Cap on helper cores in one session.</summary>
		public int MaxCores { get; set; } = 256;

		/// <summary>Cap on helpers in one session.</summary>
		public int MaxHelpers { get; set; } = 8;

		/// <summary>vCPUs per helper the fleet asks for (min; attribute-based instance selection may give more).</summary>
		public int CoresPerHelper { get; set; } = 32;

		/// <summary>Helpers end themselves after this long (cloud-init dead-man timer and the coordinator).</summary>
		public int MaxSessionMinutes { get; set; } = 120;

		/// <summary>Monthly spend cap in US dollars, estimated from instance-seconds. 0 = no cap.</summary>
		public double MonthlyBudgetUsd { get; set; } = 1000;

		/// <summary>Estimated price per vCPU-hour used for the cost estimate when the provider does not report one.</summary>
		public double PricePerCoreHourUsd { get; set; } = 0.025;

		/// <summary>Spot only unless this is true.</summary>
		public bool AllowOnDemand { get; set; } = false;

		/// <summary>TCP port the helper agents listen on.</summary>
		public int HelperPort { get; set; } = 7001;

		/// <summary>Seconds a helper may idle before its agent exits.</summary>
		public int MaxIdleSeconds { get; set; } = 120;

		/// <summary>Remote-able queue weight above which helpers are requested (below it, local cores keep up).</summary>
		public double QueueThreshold { get; set; } = 5;

		/// <summary>Loopback only: helpers to start on this machine.</summary>
		public int LoopbackHelpers { get; set; } = 1;

		/// <summary>Loopback only: cores each loopback helper offers.</summary>
		public int LoopbackCores { get; set; } = 8;

		/// <summary>
		/// Read a provider section from the engine ini hierarchy, then the BuildConfiguration.xml category UbaCloud and the
		/// -UBACloud* command-line switches (for tests).
		/// </summary>
		public static UbaCloudConfig Load(ConfigHierarchy ini, string section, CommandLineArguments? arguments = null)
		{
			UbaCloudConfig config = new() { Section = section };
			if (ini.TryGetValue(section, "Provider", out string? provider) && !String.IsNullOrEmpty(provider))
			{
				config.Provider = provider;
			}
			if (ini.TryGetValue(section, "Enabled", out bool enabled))
			{
				config.Enabled = enabled;
			}
			if (ini.TryGetValue(section, "Region", out string? region) && !String.IsNullOrEmpty(region))
			{
				config.Region = region;
			}
			if (ini.TryGetValue(section, "Profile", out string? profile) && profile != null)
			{
				config.Profile = profile;
			}
			if (ini.TryGetValue(section, "InstallId", out string? installId) && !String.IsNullOrEmpty(installId))
			{
				config.InstallId = installId;
			}
			if (ini.TryGetValue(section, "Endpoint", out string? endpoint) && endpoint != null)
			{
				config.Endpoint = endpoint;
			}
			if (ini.TryGetValue(section, "LaunchTemplate", out string? template) && template != null)
			{
				config.LaunchTemplate = template;
			}
			if (ini.TryGetValue(section, "GcpProject", out string? gcpProject) && gcpProject != null)
			{
				config.GcpProject = gcpProject;
			}
			if (ini.TryGetValue(section, "Zone", out string? zone) && zone != null)
			{
				config.Zone = zone;
			}
			if (ini.TryGetValue(section, "MachineType", out string? machineType) && !String.IsNullOrEmpty(machineType))
			{
				config.MachineType = machineType;
			}
			if (ini.TryGetValue(section, "AzureSubscription", out string? azureSubscription) && azureSubscription != null)
			{
				config.AzureSubscription = azureSubscription;
			}
			if (ini.TryGetValue(section, "AzureResourceGroup", out string? azureGroup) && azureGroup != null)
			{
				config.AzureResourceGroup = azureGroup;
			}
			if (ini.TryGetValue(section, "VmSizes", out string? vmSizes) && !String.IsNullOrWhiteSpace(vmSizes))
			{
				config.VmSizes = vmSizes.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
			}
			if (ini.TryGetValue(section, "InstanceTypes", out string? types) && !String.IsNullOrWhiteSpace(types))
			{
				config.InstanceTypes = types.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
			}
			if (ini.TryGetValue(section, "MaxCores", out int maxCores))
			{
				config.MaxCores = maxCores;
			}
			if (ini.TryGetValue(section, "MaxHelpers", out int maxHelpers))
			{
				config.MaxHelpers = maxHelpers;
			}
			if (ini.TryGetValue(section, "CoresPerHelper", out int coresPerHelper))
			{
				config.CoresPerHelper = coresPerHelper;
			}
			if (ini.TryGetValue(section, "MaxSessionMinutes", out int maxMinutes))
			{
				config.MaxSessionMinutes = maxMinutes;
			}
			if (ini.TryGetValue(section, "MonthlyBudgetUsd", out double budget))
			{
				config.MonthlyBudgetUsd = budget;
			}
			if (ini.TryGetValue(section, "PricePerCoreHourUsd", out double price))
			{
				config.PricePerCoreHourUsd = price;
			}
			if (ini.TryGetValue(section, "AllowOnDemand", out bool onDemand))
			{
				config.AllowOnDemand = onDemand;
			}
			if (ini.TryGetValue(section, "HelperPort", out int port))
			{
				config.HelperPort = port;
			}
			if (ini.TryGetValue(section, "MaxIdleSeconds", out int idle))
			{
				config.MaxIdleSeconds = idle;
			}
			if (ini.TryGetValue(section, "LoopbackHelpers", out int loopbackHelpers))
			{
				config.LoopbackHelpers = loopbackHelpers;
			}
			if (ini.TryGetValue(section, "LoopbackCores", out int loopbackCores))
			{
				config.LoopbackCores = loopbackCores;
			}
			if (arguments != null)
			{
				config.Provider = arguments.GetStringOrDefault("-UBACloudProvider=", config.Provider) ?? config.Provider;
				config.LoopbackHelpers = arguments.GetIntegerOrDefault("-UBACloudLoopbackHelpers=", config.LoopbackHelpers);
				config.MaxHelpers = arguments.GetIntegerOrDefault("-UBACloudMaxHelpers=", config.MaxHelpers);
				// a tighter dead-man limit for one build (the sandbox smoke); Clamp() keeps it within 5-720
				config.MaxSessionMinutes = arguments.GetIntegerOrDefault("-UBACloudMaxSessionMinutes=", config.MaxSessionMinutes);
				// a smaller helper for one build: a new sandbox account's default Spot vCPU quota often has no room for a
				// 32-vCPU helper (comma-separated lists, as in the ini; on AWS the type must be in the IAM policy's allowlist)
				string? argTypes = arguments.GetStringOrDefault("-UBACloudInstanceTypes=", null);
				if (!String.IsNullOrWhiteSpace(argTypes))
				{
					config.InstanceTypes = argTypes.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
				}
				string? argSizes = arguments.GetStringOrDefault("-UBACloudVmSizes=", null);
				if (!String.IsNullOrWhiteSpace(argSizes))
				{
					config.VmSizes = argSizes.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
				}
				config.MachineType = arguments.GetStringOrDefault("-UBACloudMachineType=", config.MachineType) ?? config.MachineType;
				config.CoresPerHelper = arguments.GetIntegerOrDefault("-UBACloudCoresPerHelper=", config.CoresPerHelper);
				// tests against an API fake: endpoint, template and port on the command line; never a credential
				config.Endpoint = arguments.GetStringOrDefault("-UBACloudEndpoint=", config.Endpoint) ?? config.Endpoint;
				config.LaunchTemplate = arguments.GetStringOrDefault("-UBACloudLaunchTemplate=", config.LaunchTemplate) ?? config.LaunchTemplate;
				config.HelperPort = arguments.GetIntegerOrDefault("-UBACloudHelperPort=", config.HelperPort);
				config.InstallId = arguments.GetStringOrDefault("-UBACloudInstallId=", config.InstallId) ?? config.InstallId;
				config.GcpProject = arguments.GetStringOrDefault("-UBACloudGcpProject=", config.GcpProject) ?? config.GcpProject;
				config.Zone = arguments.GetStringOrDefault("-UBACloudZone=", config.Zone) ?? config.Zone;
				config.AzureSubscription = arguments.GetStringOrDefault("-UBACloudAzureSubscription=", config.AzureSubscription) ?? config.AzureSubscription;
				config.AzureResourceGroup = arguments.GetStringOrDefault("-UBACloudAzureResourceGroup=", config.AzureResourceGroup) ?? config.AzureResourceGroup;
				config.Region = arguments.GetStringOrDefault("-UBACloudRegion=", config.Region) ?? config.Region;
			}
			config.Clamp();
			// R5 (UbaCloudGcpProvider.cs:270, UbaCloudAwsBake.cs:170): the install id goes into GCP instance names and labels,
			// Azure resource names and S3 bucket names; `_`, capitals or a long id made those calls fail with 400 (and
			// truncation removed the random suffix)
			if (!IsValidInstallId(config.InstallId))
			{
				throw new FormatException($"InstallId '{config.InstallId}' in [{section}]: use 1-20 lowercase letters, digits and dashes, starting with a letter or digit");
			}
			return config;
		}

		/// <summary>An install id every provider accepts in names, labels and tags.</summary>
		public static bool IsValidInstallId(string id)
			=> !String.IsNullOrEmpty(id) && id.Length <= 20 && id[0] != '-' && System.Linq.Enumerable.All(id, c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '-');

		/// <summary>Keep every cap inside sane bounds (a typo must not start 1,000 helpers).</summary>
		public void Clamp()
		{
			MaxHelpers = Math.Clamp(MaxHelpers, 0, 64);
			MaxCores = Math.Clamp(MaxCores, 0, 4096);
			CoresPerHelper = Math.Clamp(CoresPerHelper, 2, 192);
			MaxSessionMinutes = Math.Clamp(MaxSessionMinutes, 5, 720);
			MaxIdleSeconds = Math.Clamp(MaxIdleSeconds, 15, 3600);
			LoopbackHelpers = Math.Clamp(LoopbackHelpers, 0, 8);
			LoopbackCores = Math.Clamp(LoopbackCores, 1, 64);
		}
	}
}
