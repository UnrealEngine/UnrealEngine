// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde.Secrets;
using HordeServer.LicenseePromotionCandidate.Analytics;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.Analytics
{
	/// <summary>
	/// Implements an OAuth token provider for Databricks.
	/// </summary>
	/// <remarks>https://learn.microsoft.com/en-us/azure/databricks/integrations/odbc/authentication#authentication-pass-through</remarks>
	public class DatabricksTokenProvider<TConfig> : IAuthenticationProvider where TConfig : class, IAnalyticsConnectionConfig
	{
		private const int DEFAULT_REFRESH_BUFFER = 5;
		private const int DEFAULT_REFRESH_MIN = 5;
		private const string SECRET_ID = "databricks_credentials";
		private const string AUTH_METHOD_PREFIX = "Auth_AccessToken";

		private string? _cachedToken = String.Empty;
		private DateTime _tokenExpiry;

		private readonly IOptionsMonitor<TConfig> _config;
		private readonly IServiceProvider _serviceProvider;
		private readonly IHttpClientFactory _httpClientFactory;
		private readonly ILogger? _logger;

		/// <summary>
		/// Databricks token provider.
		/// </summary>
		/// <param name="config">Config object for underlying Databricks token Api.</param>
		/// <param name="httpClientFactory">HttpClientFactory used to issue requests for authentication.</param>
		/// <param name="serviceProvider">Service provider.</param>
		/// <param name="logger">Logger.</param>
		public DatabricksTokenProvider(IOptionsMonitor<TConfig> config, IHttpClientFactory httpClientFactory, IServiceProvider serviceProvider, ILogger<DatabricksTokenProvider<TConfig>> logger)
		{
			_config = config;
			_httpClientFactory = httpClientFactory;
			_serviceProvider = serviceProvider;
			_logger = logger;

			if (String.IsNullOrEmpty(_config.CurrentValue.DatabricksTokenApi))
			{
				_logger?.LogError($"Invalid configuration provided for build health plugin. AnalyticsService cannot function: provide a valid {nameof(StructuredAnalyticsConfig.DatabricksTokenApi)} configuration.");
				return;
			}
		}

		#region -- Interface API --

		/// <inheritdoc/>
		public async Task<KeyValuePair<string, string>?> GetConnectionStringAuthenticationFragmentAsync()
		{
			string? token = await GetTokenAsync();

			if (token == null)
			{
				return null;
			}

			return new KeyValuePair<string, string>(AUTH_METHOD_PREFIX, token);
		}

		/// <inheritdoc/>
		public async Task<string?> GetTokenAsync()
		{
			if (!String.IsNullOrEmpty(_cachedToken) && DateTime.UtcNow < _tokenExpiry)
			{
				return _cachedToken;
			}

			try
			{
				await using AsyncServiceScope scope = _serviceProvider.CreateAsyncScope();
				ISecretCollection? secretCollection = scope.ServiceProvider.GetService<ISecretCollection>();

				if (secretCollection == null)
				{
					_logger?.LogError("Unable to obtain secret collection.");
					return null;
				}

				ISecret? secret = await secretCollection.GetAsync(new SecretId(SECRET_ID), CancellationToken.None);

				if (secret == null)
				{
					_logger?.LogError("Unable to obtain secret for token retrieval.");
					return null;
				}

				string clientId = secret.Data["client_id"];
				string clientSecret = secret.Data["client_secret"];

				using (HttpClient http = _httpClientFactory.CreateClient())
				{
					Uri? tokenEndpoint;
					if (!Uri.TryCreate(_config.CurrentValue.DatabricksTokenApi, UriKind.Absolute, out tokenEndpoint))
					{
						_logger?.LogError("Unable to create Uri from provided Databricks token API - check configuration.");
						return null;
					}

					if (!tokenEndpoint.Scheme.Equals(Uri.UriSchemeHttps, StringComparison.OrdinalIgnoreCase))
					{
						throw new InvalidOperationException($"Insecure URI scheme detected for Databricks token API. HTTPS is required.");
					}

					using (FormUrlEncodedContent content = new FormUrlEncodedContent(new List<KeyValuePair<string, string>>([
						new KeyValuePair<string, string>("client_id", clientId),
						new KeyValuePair<string, string>("client_secret", clientSecret),
						new KeyValuePair<string, string>("scope", "all-apis"),
						new KeyValuePair<string, string>("grant_type", "client_credentials")
					])))
					{

						using (HttpResponseMessage response = await http.PostAsync(tokenEndpoint, content))
						{
							response.EnsureSuccessStatusCode();
							string json = await response.Content.ReadAsStringAsync();

							using (JsonDocument result = JsonDocument.Parse(json))
							{
								if (!result.RootElement.TryGetProperty("access_token", out JsonElement tokenElement))
								{
									throw new InvalidOperationException("access_token not found in JSON response.");
								}

								string? retrievedToken = tokenElement.GetString();

								if (String.IsNullOrEmpty(retrievedToken))
								{
									throw new InvalidOperationException("access_token value is null or empty.");
								}

								_cachedToken = retrievedToken!;
								int refreshMinCount = 0;

								if (!result.RootElement.TryGetProperty("expires_in", out JsonElement expiryElement))
								{
									_logger?.LogWarning("Could not retrieve an expiry time; defaulting to {DefaultRefresh} minutes.", DEFAULT_REFRESH_MIN);
									refreshMinCount = DEFAULT_REFRESH_MIN;
								}
								else
								{
									// Expiry is reported in seconds: https://learn.microsoft.com/en-us/entra/identity-platform/v2-oauth2-auth-code-flow
									// Give a buffer, but make sure our expiry is at least as big as before subtracting.
									int bufferedRefresh = (expiryElement.GetInt32() / (60));
									refreshMinCount = bufferedRefresh > DEFAULT_REFRESH_BUFFER ? bufferedRefresh - DEFAULT_REFRESH_BUFFER : bufferedRefresh;
								}

								_tokenExpiry = DateTime.UtcNow.AddMinutes(refreshMinCount);
							}
						}
					}
				}
			}
			catch (Exception ex)
			{
				_logger?.LogError("Unable to obtain secret from underlying service: {Exception}", ex.Message);
				_tokenExpiry = DateTime.UtcNow;
				_cachedToken = null;
			}

			return _cachedToken;
		}

		#endregion -- Interface API --
	}
}
