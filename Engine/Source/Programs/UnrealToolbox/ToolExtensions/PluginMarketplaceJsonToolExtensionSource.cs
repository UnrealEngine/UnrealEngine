// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Reads Tool Extension rows from a plugin marketplace JSON endpoint.
	/// </summary>
	class PluginMarketplaceJsonToolExtensionSource : IToolExtensionSource, IToolExtensionSourceRefreshState
	{
		readonly ToolExtensionSourceDeploySettings _settings;
		readonly ToolExtensionHostRegistry _hostRegistry;
		readonly HttpClient _httpClient;
		readonly ILogger _logger;
		readonly FileReference? _cacheFile;
		EntityTagHeaderValue? _entityTag;
		IReadOnlyList<ToolExtensionInfo>? _cachedItems;

		public ToolboxTelemetrySourceKind SourceKind => ToolboxTelemetrySourceKind.External;
		public string ExtensionHost => _settings.Host;
		public bool LastRefreshSucceeded { get; private set; }
		public bool LastRefreshUsedCachedResult { get; private set; }
		public ToolboxTelemetryErrorKind LastRefreshErrorKind { get; private set; }

		public PluginMarketplaceJsonToolExtensionSource(ToolExtensionSourceDeploySettings settings, ToolExtensionHostRegistry hostRegistry, HttpClient httpClient, ILogger<PluginMarketplaceJsonToolExtensionSource> logger, FileReference? cacheFile = null)
		{
			_settings = settings;
			_hostRegistry = hostRegistry;
			_httpClient = httpClient;
			_logger = logger;
			_cacheFile = cacheFile;
		}

		public IReadOnlyList<ToolExtensionInfo> GetCachedToolExtensions()
		{
			if (_cachedItems != null)
			{
				return _cachedItems;
			}
			if (_cacheFile == null)
			{
				return Array.Empty<ToolExtensionInfo>();
			}
			if (!_settings.Enabled || !String.Equals(_settings.Type, "pluginMarketplaceJson", StringComparison.OrdinalIgnoreCase))
			{
				return Array.Empty<ToolExtensionInfo>();
			}
			if (!TryValidateSettings(out _, out ToolExtensionHostInfo? hostInfo))
			{
				return Array.Empty<ToolExtensionInfo>();
			}

			try
			{
				byte[]? data = FileTransaction.ReadAllBytes(_cacheFile);
				if (data == null)
				{
					return Array.Empty<ToolExtensionInfo>();
				}

				string json = Encoding.UTF8.GetString(data);
				IReadOnlyList<ToolExtensionInfo> items = ParseMarketplaceJson(json, hostInfo!);
				_cachedItems = items;
				return items;
			}
			catch (Exception ex) when (ex is JsonException || ex is NotSupportedException || ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Tool Extension source {SourceName} cache could not be read.", _settings.Name);
				return Array.Empty<ToolExtensionInfo>();
			}
		}

		public async Task<IReadOnlyList<ToolExtensionInfo>> GetToolExtensionsAsync(CancellationToken cancellationToken)
		{
			LastRefreshSucceeded = false;
			LastRefreshUsedCachedResult = false;
			LastRefreshErrorKind = ToolboxTelemetryErrorKind.None;
			if (!_settings.Enabled || !String.Equals(_settings.Type, "pluginMarketplaceJson", StringComparison.OrdinalIgnoreCase))
			{
				LastRefreshErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration;
				return Array.Empty<ToolExtensionInfo>();
			}
			if (!TryValidateSettings(out Uri? uri, out ToolExtensionHostInfo? hostInfo))
			{
				LastRefreshErrorKind = ToolboxTelemetryErrorKind.InvalidConfiguration;
				return Array.Empty<ToolExtensionInfo>();
			}

			try
			{
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, uri);
				if (_entityTag != null)
				{
					request.Headers.IfNoneMatch.Add(_entityTag);
				}

				using HttpResponseMessage response = await _httpClient.SendAsync(request, cancellationToken);
				if (response.StatusCode == HttpStatusCode.NotModified && _cachedItems != null)
				{
					LastRefreshSucceeded = true;
					LastRefreshUsedCachedResult = true;
					return _cachedItems;
				}
				if (!response.IsSuccessStatusCode)
				{
					_logger.LogWarning("Tool Extension source {SourceName} returned HTTP {StatusCode}.", _settings.Name, (int)response.StatusCode);
					return GetFailedRefreshResult(response.StatusCode is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden
						? ToolboxTelemetryErrorKind.Auth
						: ToolboxTelemetryErrorKind.Network);
				}

				string json = await response.Content.ReadAsStringAsync(cancellationToken);
				IReadOnlyList<ToolExtensionInfo> items = ParseMarketplaceJson(json, hostInfo!);
				_entityTag = response.Headers.ETag;
				_cachedItems = items;
				await WriteCacheAsync(json, cancellationToken);
				LastRefreshSucceeded = true;
				return items;
			}
			catch (Exception ex) when ((ex is HttpRequestException || ex is TaskCanceledException || ex is JsonException || ex is NotSupportedException)
				&& !cancellationToken.IsCancellationRequested)
			{
				_logger.LogWarning(ex, "Tool Extension source {SourceName} could not be refreshed.", _settings.Name);
				return GetFailedRefreshResult(ex is NotSupportedException
					? ToolboxTelemetryErrorKind.InvalidConfiguration
					: ToolCatalog.ClassifyErrorKind(ex));
			}
		}

		IReadOnlyList<ToolExtensionInfo> GetFailedRefreshResult(ToolboxTelemetryErrorKind errorKind)
		{
			LastRefreshErrorKind = errorKind;
			IReadOnlyList<ToolExtensionInfo> cachedItems = GetCachedToolExtensions();
			LastRefreshUsedCachedResult = _cachedItems != null;
			return cachedItems;
		}

		async Task WriteCacheAsync(string json, CancellationToken cancellationToken)
		{
			if (_cacheFile == null)
			{
				return;
			}

			try
			{
				DirectoryReference.CreateDirectory(_cacheFile.Directory);
				await FileTransaction.WriteAllBytesAsync(_cacheFile, Encoding.UTF8.GetBytes(json), cancellationToken);
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Tool Extension source {SourceName} cache could not be written.", _settings.Name);
			}
		}

		bool TryValidateSettings(out Uri? uri, out ToolExtensionHostInfo? hostInfo)
		{
			uri = null;
			hostInfo = null;
			if (String.IsNullOrWhiteSpace(_settings.Name) || String.IsNullOrWhiteSpace(_settings.Host) || String.IsNullOrWhiteSpace(_settings.Kind))
			{
				_logger.LogWarning("Tool Extension source is missing a required name, host, or kind.");
				return false;
			}
			if (!Uri.TryCreate(_settings.Url, UriKind.Absolute, out uri) || (uri.Scheme != Uri.UriSchemeHttp && uri.Scheme != Uri.UriSchemeHttps))
			{
				_logger.LogWarning("Tool Extension source {SourceName} has an invalid URL.", _settings.Name);
				return false;
			}

			hostInfo = _hostRegistry.Find(_settings.Host);
			if (hostInfo == null)
			{
				_logger.LogWarning("Tool Extension source {SourceName} references unknown host {Host}.", _settings.Name, _settings.Host);
				return false;
			}
			return true;
		}

		IReadOnlyList<ToolExtensionInfo> ParseMarketplaceJson(string json, ToolExtensionHostInfo hostInfo)
		{
			using JsonDocument document = JsonDocument.Parse(json);
			if (document.RootElement.ValueKind != JsonValueKind.Object
				|| !document.RootElement.TryGetProperty("plugins", out JsonElement pluginsElement)
				|| pluginsElement.ValueKind != JsonValueKind.Array)
			{
				throw new JsonException("Tool Extension marketplace response must contain a plugins array.");
			}

			string sourceName = _settings.Name.Trim();
			string sourceDisplayName = String.IsNullOrWhiteSpace(_settings.DisplayName) ? sourceName : _settings.DisplayName!.Trim();
			string policy = String.IsNullOrWhiteSpace(_settings.Policy) ? "optional" : _settings.Policy.Trim();
			string management = String.IsNullOrWhiteSpace(_settings.Management) ? "install" : _settings.Management.Trim();
			string kind = _settings.Kind.Trim();
			bool skillsOnly = String.Equals(kind, GhSkillToolExtensionOperations.Kind, StringComparison.OrdinalIgnoreCase);
			Dictionary<string, string> parameters = CreateParameters();
			List<ToolExtensionInfo> extensions = new List<ToolExtensionInfo>();

			foreach (JsonElement pluginElement in pluginsElement.EnumerateArray())
			{
				if (pluginElement.ValueKind != JsonValueKind.Object)
				{
					continue;
				}

				string? id = GetStringProperty(pluginElement, "name") ?? GetStringProperty(pluginElement, "id");
				if (String.IsNullOrWhiteSpace(id))
				{
					continue;
				}
				string? version = GetStringProperty(pluginElement, "version");
				if (!IsSafeRemoteIdentifier(id!) || (!String.IsNullOrWhiteSpace(version) && !IsSafeRemoteVersion(version!)))
				{
					_logger.LogWarning("Tool Extension source {SourceName} ignored plugin with unsafe id or version.", _settings.Name);
					continue;
				}

				string displayName = GetStringProperty(pluginElement, "displayName")
					?? GetStringProperty(pluginElement, "display_name")
					?? GetStringProperty(pluginElement, "title")
					?? id!;

				extensions.Add(new ToolExtensionInfo
				{
					ToolId = new ToolId(CreateRemoteToolId(sourceName, id!)),
					ToolName = sourceDisplayName,
					SourceName = sourceName,
					Host = hostInfo.Host,
					Kind = kind,
					Id = id!.Trim(),
					DisplayName = displayName.Trim(),
					Description = skillsOnly
						? $"{GetStringProperty(pluginElement, "description")} Installs only if the package has no hooks, MCP configuration, commands, subagents, or plugin dependencies.".Trim()
						: GetStringProperty(pluginElement, "description"),
					AuthorName = GetNestedObjectStringProperty(pluginElement, "author", "name"),
					AuthorEmail = GetNestedObjectStringProperty(pluginElement, "author", "email"),
					PackageSourceUrl = GetNestedObjectStringProperty(pluginElement, "source", "url"),
					PackageSourceRef = GetNestedObjectStringProperty(pluginElement, "source", "ref"),
					Keywords = GetTrimmedStringArrayProperty(pluginElement, "keywords"),
					RepositoryUrl = GetTrimmedStringProperty(pluginElement, "repository") ?? GetTrimmedStringProperty(pluginElement, "repositoryUrl"),
					HomepageUrl = GetTrimmedStringProperty(pluginElement, "homepage") ?? GetTrimmedStringProperty(pluginElement, "homepageUrl"),
					License = GetTrimmedStringProperty(pluginElement, "license"),
					Category = GetTrimmedStringProperty(pluginElement, "category"),
					Policy = policy,
					Management = management,
					Version = version,
					Profile = String.IsNullOrWhiteSpace(_settings.Profile) ? null : _settings.Profile!.Trim(),
					Parameters = parameters,
					SetupUrl = GetTrimmedStringProperty(pluginElement, "homepageUrl") ?? GetTrimmedStringProperty(pluginElement, "homepage"),
					SupportUrl = GetTrimmedStringProperty(pluginElement, "supportUrl") ?? GetTrimmedStringProperty(pluginElement, "repositoryUrl"),
				});
			}

			return extensions;
		}

		static string CreateRemoteToolId(string sourceName, string extensionId)
		{
			const int HashLength = 16;
			const int MaxReadableSuffixLength = 40;
			string textToHash = $"{sourceName}/{extensionId}";
			string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(textToHash))).Substring(0, HashLength);
			string readableSuffix = SanitizeToolId(extensionId);
			if (readableSuffix.Length > MaxReadableSuffixLength)
			{
				readableSuffix = readableSuffix.Substring(0, MaxReadableSuffixLength).Trim('-');
			}
			if (String.IsNullOrWhiteSpace(readableSuffix))
			{
				return $"remote-{hash}";
			}
			return $"remote-{hash}-{readableSuffix}";
		}

		Dictionary<string, string> CreateParameters()
		{
			Dictionary<string, string> parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, string> pair in _settings.Parameters)
			{
				if (!String.IsNullOrWhiteSpace(pair.Key))
				{
					parameters[pair.Key] = pair.Value ?? String.Empty;
				}
			}
			return parameters;
		}

		static string? GetStringProperty(JsonElement element, string propertyName)
		{
			if (!element.TryGetProperty(propertyName, out JsonElement value) || value.ValueKind != JsonValueKind.String)
			{
				return null;
			}

			string? text = value.GetString();
			return String.IsNullOrWhiteSpace(text) ? null : text;
		}

		static string? GetTrimmedStringProperty(JsonElement element, string propertyName)
		{
			string? value = GetStringProperty(element, propertyName);
			return value?.Trim();
		}

		static string? GetNestedObjectStringProperty(JsonElement element, string objectPropertyName, string propertyName)
		{
			if (!element.TryGetProperty(objectPropertyName, out JsonElement objectElement) || objectElement.ValueKind != JsonValueKind.Object)
			{
				return null;
			}

			return GetTrimmedStringProperty(objectElement, propertyName);
		}

		static IReadOnlyList<string> GetTrimmedStringArrayProperty(JsonElement element, string propertyName)
		{
			if (!element.TryGetProperty(propertyName, out JsonElement arrayElement) || arrayElement.ValueKind != JsonValueKind.Array)
			{
				return Array.Empty<string>();
			}

			List<string> values = new List<string>();
			foreach (JsonElement value in arrayElement.EnumerateArray())
			{
				if (value.ValueKind != JsonValueKind.String)
				{
					continue;
				}

				string? text = value.GetString();
				if (!String.IsNullOrWhiteSpace(text))
				{
					values.Add(text.Trim());
				}
			}

			return values.Count == 0 ? Array.Empty<string>() : values;
		}

		static string SanitizeToolId(string value)
		{
			char[] chars = value.Select(x => Char.IsLetterOrDigit(x) || x == '.' || x == '_' || x == '-' ? x : '-').ToArray();
			string sanitized = new string(chars).Trim('-');
			return String.IsNullOrWhiteSpace(sanitized) ? "extension" : sanitized;
		}

		static bool IsSafeRemoteIdentifier(string value)
			=> Regex.IsMatch(value, @"\A[A-Za-z0-9][A-Za-z0-9._/-]*\z", RegexOptions.CultureInvariant);

		static bool IsSafeRemoteVersion(string value)
			=> Regex.IsMatch(value, @"\A[A-Za-z0-9][A-Za-z0-9._+-]*\z", RegexOptions.CultureInvariant);
	}
}
