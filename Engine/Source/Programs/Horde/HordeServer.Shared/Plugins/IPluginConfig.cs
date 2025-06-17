// Copyright Epic Games, Inc. All Rights Reserved.

using HordeServer.Acls;

namespace HordeServer.Plugins
{
	/// <summary>
	/// Interface for plugin extensions to the global config object
	/// </summary>
	public interface IPluginConfig
	{
		/// <summary>
		/// Called to fixup a plugin's configuration after deserialization
		/// </summary>
		/// <param name="configOptions">Options for configuring the plugin</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		Task PostLoadAsync(PluginConfigOptions configOptions, CancellationToken cancellationToken = default);
	}

	/// <summary>
	/// Options passed to <see cref="IPluginConfig.PostLoadAsync(PluginConfigOptions,CancellationToken)"/>
	/// </summary>
	public record class PluginConfigOptions(ConfigVersion Version, IEnumerable<IPluginConfig> Plugins, AclConfig ParentAcl, IServiceProvider? ServiceProvider = null);

	/// <summary>
	/// Empty implementation of <see cref="IPluginConfig"/>
	/// </summary>
	public sealed class EmptyPluginConfig : IPluginConfig
	{
		/// <inheritdoc/>
		public Task PostLoadAsync(PluginConfigOptions configOptions, CancellationToken cancellationToken = default)
		{
			return Task.CompletedTask;
		}
	}
}
