// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	class HordeMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class GitHubMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
		public string DefaultServerUrl { get; set; } = String.Empty;
	}

	class UnrealGameSyncMarketplaceDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class HordeAgentDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class HordeProxyDeploySettings
	{
		public bool Enabled { get; set; } = false;
	}

	class DeploySettings
	{
		public HordeAgentDeploySettings HordeAgent { get; set; } = new HordeAgentDeploySettings();
		public HordeProxyDeploySettings HordeProxy { get; set; } = new HordeProxyDeploySettings();
		public HordeMarketplaceDeploySettings HordeMarketplace { get; set; } = new HordeMarketplaceDeploySettings();
		public GitHubMarketplaceDeploySettings GitHubMarketplace { get; set; } = new GitHubMarketplaceDeploySettings();
		public UnrealGameSyncMarketplaceDeploySettings UnrealGameSyncMarketplace { get; set; } = new UnrealGameSyncMarketplaceDeploySettings();
	}
}
