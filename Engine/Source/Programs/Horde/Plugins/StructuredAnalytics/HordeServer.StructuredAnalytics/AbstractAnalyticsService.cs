// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data.Odbc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.Analytics
{
	/// <summary>
	/// Authentication provider for an analytics service. Generic over the plugin's <typeparamref name="TConfig"/> so DI can bind a distinct instance per plugin — each reading it's own config for its own OAuth endpoint, scope, secret ID, and fragment key.
	/// Without the type parameter, every <see cref="AbstractAnalyticsService{TConfig}"/> would share the same provider and the same config section.
	/// </summary>
	/// <typeparam name="TConfig">The plugin's analytics config type.</typeparam>
	public interface IAuthenticationProvider<TConfig> where TConfig : class, IOAuthClientCredentialsConfig
	{
		/// <summary>
		/// Gets the token.
		/// </summary>
		/// <returns>The token.</returns>
		Task<string?> GetTokenAsync();

		/// <summary>
		/// Gets the connection string authentication fragment.
		/// </summary>
		/// <returns>The connection string auth fragment.</returns>
		/// <remarks>
		///		As an example, https://learn.microsoft.com/en-us/azure/databricks/integrations/odbc/authentication#authentication-pass-through.
		///		In the standard ODBConnection format of Key=Value. Not ';' terminated.
		/// </remarks>
		Task<KeyValuePair<string, string>?> GetConnectionStringAuthenticationFragmentAsync();
	}

	/// <summary>
	/// Service responsible for obtaining analytics data.
	/// </summary>
	/// <typeparam name="TConfig">The configuration type, must implement <see cref="IAnalyticsConnectionConfig"/>.</typeparam>
	public abstract class AbstractAnalyticsService<TConfig> : IDisposable where TConfig : class, IAnalyticsConnectionConfig
	{
		#region -- Members --

		private readonly ILogger _logger;
		private readonly IOptionsMonitor<TConfig> _config;
		private readonly ITableNameFormatter _tableNameFormatter;
		private readonly IAuthenticationProvider<TConfig>? _tokenProvider;
		private bool _isDisposed = false;

		/// <summary>
		/// Default connection string refresh time.
		/// </summary>
		public const int DefaultRefreshTimeMins = 5;

		// Connection string cache
		private DateTime _cacheExpiry = DateTime.MinValue;
		private int _currentDefault = DefaultRefreshTimeMins;
		private int CurrentDefault
		{
			get => _currentDefault;
			set
			{
				_currentDefault = Math.Max(value, 0);
				_cacheDuration = TimeSpan.FromMinutes(_currentDefault);
			}
		}

		private TimeSpan _cacheDuration = TimeSpan.FromMinutes(DefaultRefreshTimeMins);
		private readonly SemaphoreSlim _cachedExpirySemaphore = new SemaphoreSlim(1, 1);
		private string? _cachedConnectionString;

		/// <summary>
		/// The logger.
		/// </summary>
		protected ILogger Logger => _logger;

		/// <summary>
		/// The token provider to use for accessing underlying database.
		/// </summary>
		protected IAuthenticationProvider<TConfig>? TokenProvider => _tokenProvider;

		/// <summary>
		/// 
		/// </summary>
		protected ITableNameFormatter TableNameFormatter => _tableNameFormatter;

		/// <summary>
		/// The config used for options.
		/// </summary>
		protected IOptionsMonitor<TConfig> Config => _config;

		#endregion -- Members --

		#region -- IDisposable Api --

		/// <inheritdoc/>
		public void Dispose()
		{
			Dispose(true);

			GC.SuppressFinalize(this);
		}

		#endregion -- IDisposeable Api --

		#region -- Protected Api --

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="config">Configuration object that instruments the service.</param>
		/// <param name="serviceProvider">Service provider to use in obtaining token provider.</param>
		/// <param name="tableNameFormatter">The table name formatter to apply.</param>
		/// <param name="logger">Logger.</param>
		/// <remarks>TokenProvider is optional, so it must be obtained through the service provider.</remarks>
		protected AbstractAnalyticsService(IOptionsMonitor<TConfig> config, IServiceProvider serviceProvider, ITableNameFormatter tableNameFormatter, ILogger logger)
		{
			_config = config;
			_tokenProvider = serviceProvider.GetService<IAuthenticationProvider<TConfig>>();
			_tableNameFormatter = tableNameFormatter;
			_logger = logger;

			CurrentDefault = _config.CurrentValue.ODBCConnectionStringRefreshTimeMins.HasValue ? _config.CurrentValue.ODBCConnectionStringRefreshTimeMins.Value : DefaultRefreshTimeMins;
		}

		/// <summary>
		/// Gets the connection string for the underlying <see cref="OdbcConnection"/>.
		/// </summary>
		/// <returns>The connection string (if valid), null otherwise.</returns>
		/// <remarks>This uses a cached version of the connection string that is on a <see cref="_cacheDuration"/>.</remarks>
		protected virtual async Task<string?> GetConnectionStringAsync(bool forceRefresh = false)
		{
			forceRefresh |= CheckRefreshConfigChange();

			if (_cachedConnectionString != null && DateTime.UtcNow < _cacheExpiry && !forceRefresh)
			{
				return _cachedConnectionString;
			}

			string baseConnectionString = _config.CurrentValue.ODBCConnectionString;

			if (String.IsNullOrEmpty(baseConnectionString))
			{
				_logger?.LogError("Invalid configuration: missing or empty {PropertyName}. AnalyticsService cannot function.", nameof(IAnalyticsConnectionConfig.ODBCConnectionString));

				return null;
			}

			await _cachedExpirySemaphore.WaitAsync();
			try
			{
				string? completedConnectionString = await BuildConnectionStringAsync(baseConnectionString);

				if (!String.IsNullOrEmpty(completedConnectionString))
				{
					_cachedConnectionString = completedConnectionString;
					_cacheExpiry = DateTime.UtcNow.Add(_cacheDuration);
				}

				return completedConnectionString;
			}
			catch (Exception ex)
			{
				_logger?.LogError("Unable to get connection string: {Exception}", ex.Message);
				return null;
			}
			finally
			{
				_cachedExpirySemaphore.Release();
			}
		}

		/// <summary>
		/// Disposes the instance.
		/// </summary>
		/// <param name="disposing">Whether this is originating from a <see cref="Dispose()"/> call or not.</param>
		protected virtual void Dispose(bool disposing)
		{
			if (_isDisposed)
			{
				return;
			}

			if (disposing)
			{
				_cachedExpirySemaphore.Dispose();
			}

			_isDisposed = true;
		}

		#endregion -- Protected Api --

		private bool CheckRefreshConfigChange()
		{
			int resolvedRefresh = _config.CurrentValue.ODBCConnectionStringRefreshTimeMins ?? DefaultRefreshTimeMins;
			if (CurrentDefault != resolvedRefresh)
			{
				CurrentDefault = resolvedRefresh;
				return true;
			}
			return false;
		}

		private async Task<string?> BuildConnectionStringAsync(string baseConnectionString)
		{
			OdbcConnectionStringBuilder odbcConnectionStringBuilder = new OdbcConnectionStringBuilder(baseConnectionString);

			if (_tokenProvider == null)
			{
				_logger?.LogWarning("No token provider in the Analytics Service. Attempting connection without explicit authentication call.");
				return odbcConnectionStringBuilder.ConnectionString;
			}

			KeyValuePair<string, string>? authFragment = await _tokenProvider.GetConnectionStringAuthenticationFragmentAsync();

			if (!authFragment.HasValue)
			{
				return odbcConnectionStringBuilder.ConnectionString;
			}

			odbcConnectionStringBuilder[authFragment.Value.Key] = authFragment.Value.Value;

			return odbcConnectionStringBuilder.ConnectionString;
		}
	}
}
