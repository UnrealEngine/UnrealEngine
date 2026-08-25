// Copyright Epic Games, Inc. All Rights Reserved.

using System.Security.Authentication;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// <see cref="IToolMarketplace"/> implementation that discovers tools from a Horde server.
	/// </summary>
	class HordeToolMarketplace : IToolMarketplace, IToolMarketplaceRefreshState
	{
		readonly IHordeClientProvider _hordeClientProvider;
		readonly ILogger _logger;

		Uri? _serverUri;
		bool _interactiveLoginAttempted;

		/// <inheritdoc/>
		public bool LastRefreshWasAuthoritative { get; private set; }

		/// <inheritdoc/>
		public event Action? OnStateChanged;

		/// <inheritdoc/>
		public bool IsConfigured => true;

		public HordeToolMarketplace(IHordeClientProvider hordeClientProvider, ILogger<HordeToolMarketplace> logger)
		{
			_hordeClientProvider = hordeClientProvider;
			_logger = logger;

			_hordeClientProvider.OnStateChanged += OnHordeStateChanged;
		}

		void OnHordeStateChanged()
		{
			_interactiveLoginAttempted = false;
			OnStateChanged?.Invoke();
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
		{
			LastRefreshWasAuthoritative = false;

			using IHordeClientRef? hordeClientRef = _hordeClientProvider.GetClientRef();
			if (hordeClientRef == null)
			{
				return Array.Empty<MarketplaceTool>();
			}

			if (_serverUri != hordeClientRef.Client.ServerUrl)
			{
				bool serverChanged = _serverUri != null;
				_serverUri = hordeClientRef.Client.ServerUrl;
				_interactiveLoginAttempted = false;
				if (serverChanged)
				{
					return Array.Empty<MarketplaceTool>();
				}
			}

			if (!hordeClientRef.Client.HasValidAccessToken())
			{
				await hordeClientRef.Client.GetAccessTokenAsync(false, cancellationToken);
			}

			if (!hordeClientRef.Client.HasValidAccessToken() && !_interactiveLoginAttempted)
			{
				_interactiveLoginAttempted = true;
				await hordeClientRef.Client.GetAccessTokenAsync(true, cancellationToken);
			}

			if (!hordeClientRef.Client.HasValidAccessToken())
			{
				throw new InvalidCredentialException("No access token available. Auth via Toolbox UI is required.");
			}

			IEnumerable<ITool> tools = await hordeClientRef.Client.Tools.GetAllAsync(cancellationToken);
			LastRefreshWasAuthoritative = true;

			List<MarketplaceTool> result = new List<MarketplaceTool>();
			foreach (ITool tool in tools)
			{
				if (ShouldIncludeTool(tool))
				{
					if (!tool.Metadata.TryGetValue("msi-product-id", out string? msiProductId))
					{
						msiProductId = null;
					}

					MarketplaceToolDeployment? latestDeployment = null;
					IToolDeployment? deployment = tool.Deployments.LastOrDefault(x => x.State == ToolDeploymentState.Complete);
					if (deployment != null)
					{
						latestDeployment = new MarketplaceToolDeployment(deployment.Id, deployment.Version)
						{
							ExtractAsync = (dir, ct) => deployment.Content.ExtractAsync(dir, new ExtractOptions(), _logger, ct)
						};
					}

					ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, hordeClientRef.Client.ServerUrl?.Host ?? "Horde");
					result.Add(new MarketplaceTool(tool.Id, tool.Name, tool.Description, msiProductId, latestDeployment, source));
				}
			}

			return result;
		}

		static bool ShouldIncludeTool(ITool tool)
		{
			if (!tool.ShowInToolbox)
			{
				return false;
			}
			if (tool.Platforms != null && !tool.Platforms.Any(x => PlatformRidHelper.HostPlatformRids.Contains(x)))
			{
				return false;
			}
			return true;
		}
	}
}
