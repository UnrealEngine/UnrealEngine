// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using EpicGames.Horde.Tools;
using EpicGames.Horde.Utilities;
using HordeServer.Acls;
using HordeServer.Plugins;
using HordeServer.Tools;
using Microsoft.AspNetCore.Builder;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer
{
	/// <summary>
	/// Entry point for the storage plugin
	/// </summary>
	[Plugin("Tools", GlobalConfigType = typeof(ToolsConfig), ServerConfigType = typeof(ToolsServerConfig))]
	public class ToolsPlugin : IPluginStartup
	{
		readonly IServerInfo _serverInfo;

		/// <summary>
		/// Constructor
		/// </summary>
		public ToolsPlugin(IServerInfo serverInfo)
		{
			_serverInfo = serverInfo;
		}

		/// <inheritdoc/>
		public void Configure(IApplicationBuilder app)
		{ }

		/// <inheritdoc/>
		public void ConfigureServices(IServiceCollection services)
		{
			services.AddSingleton<IDefaultAclModifier, ToolsAclModifier>();

			// Registered as the concrete type as well, since ToolService needs the server-internal parts of the
			// collection rather than the interface used by controllers
			services.AddSingleton<ToolCollection>();
			services.AddSingleton<IToolCollection>(sp => sp.GetRequiredService<ToolCollection>());

			services.AddSingleton<ToolMetrics>();
			services.AddSingleton<ToolService>();
			services.AddCommandsFromAssembly(Assembly.GetExecutingAssembly());

			// Building archives is background work, so it belongs on worker processes rather than the ones
			// serving requests
			if (_serverInfo.IsRunModeActive(RunMode.Worker) && !_serverInfo.ReadOnlyMode)
			{
				services.AddHostedService(provider => provider.GetRequiredService<ToolService>());
			}
		}
	}

	/// <summary>
	/// Helper methods for tools config
	/// </summary>
	public static class ToolsPluginExtensions
	{
		/// <summary>
		/// Configures the tools plugin
		/// </summary>
		public static void AddToolsConfig(this IDictionary<PluginName, IPluginConfig> dictionary, ToolsConfig toolsConfig)
			=> dictionary[new PluginName("Tools")] = toolsConfig;
	}
}
