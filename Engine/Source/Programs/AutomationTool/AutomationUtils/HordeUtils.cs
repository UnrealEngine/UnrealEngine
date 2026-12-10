// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Secrets;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

#nullable enable

namespace AutomationTool
{
	/// <summary>
	/// Helper methods for Horde functionality
	/// </summary>
	public partial class CommandUtils
	{
		static readonly ConcurrentDictionary<SecretId, IReadOnlyDictionary<string, string>> _cachedSecrets = new ConcurrentDictionary<SecretId, IReadOnlyDictionary<string, string>>();

		/// <summary>
		/// Reads a secret from Horde
		/// </summary>
		/// <param name="secretId">Identifier of the secret to retrieve</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Values configured for the given secret</returns>
		public static async Task<IReadOnlyDictionary<string, string>> GetHordeSecretAsync(SecretId secretId, CancellationToken cancellationToken = default)
		{
			IReadOnlyDictionary<string, string>? secret;
			if (!_cachedSecrets.TryGetValue(secretId, out secret))
			{
				IHordeClient hordeClient = ServiceProvider.GetRequiredService<IHordeClient>();

				using HordeHttpClient hordeHttpClient = hordeClient.CreateHttpClient();

				GetSecretResponse response;
				try
				{
					response = await hordeHttpClient.GetSecretAsync(secretId);
				}
				catch (HttpRequestException ex) when (ex.StatusCode == System.Net.HttpStatusCode.NotFound)
				{
					throw new AutomationException(ex, $"Secret '{secretId}' was not found on {hordeClient.ServerUrl}");
				}
				catch (HttpRequestException ex) when (ex.StatusCode == System.Net.HttpStatusCode.Forbidden)
				{
					throw new AutomationException(ex, $"User does not have permissions to read '{secretId}' on {hordeClient.ServerUrl}");
				}

				secret = response.Data;
				_cachedSecrets.TryAdd(secretId, secret);
			}
			return secret;
		}

		/// <summary>
		/// Reads a secret from Horde
		/// </summary>
		/// <param name="secretId">Identifier of the secret to retrieve</param>
		/// <param name="propertyName">Name of the property within the secret</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		/// <returns>Values configured for the given secret</returns>
		public static async Task<string> GetHordeSecretAsync(SecretId secretId, string propertyName, CancellationToken cancellationToken = default)
		{
			IReadOnlyDictionary<string, string> secrets = await GetHordeSecretAsync(secretId, cancellationToken);
			if (!secrets.TryGetValue(propertyName, out string? propertyValue))
			{
				throw new AutomationException($"Secret '{secretId}' does not contain a value for '{propertyName}'");
			}
			return propertyValue;
		}

		/// <summary>
		/// Creates a Horde report, which will be displayed on the dashboard for the job running this step. Writes a
		/// markdown file containing the report text and a .report.json descriptor that Horde picks up from the log folder.
		/// </summary>
		/// <param name="name">Name for the report. Also used as the base filename for the files that are written.</param>
		/// <param name="scope">Where to display the report (for example, Job or Step)</param>
		/// <param name="placement">Where to show the report (for example, Summary)</param>
		/// <param name="text">Markdown text to be displayed</param>
		/// <param name="outputDir">Directory to write the report files to. Defaults to the log folder (<see cref="CommandEnvironment.LogFolder"/>).</param>
		/// <param name="cancellationToken">Cancellation token for the operation</param>
		public static async Task CreateHordeReportAsync(string name, string scope, string placement, string text, DirectoryReference? outputDir = null, CancellationToken cancellationToken = default)
		{
			outputDir ??= new DirectoryReference(CmdEnv.LogFolder);

			FileReference reportTextFile = FileReference.Combine(outputDir, $"{name}.md");
			await FileReference.WriteAllTextAsync(reportTextFile, text, cancellationToken);

			FileReference reportJsonFile = FileReference.Combine(outputDir, $"{name}.report.json");
			await using (FileStream reportJsonStream = FileReference.Open(reportJsonFile, FileMode.Create, FileAccess.Write, FileShare.Read))
			{
				await using (Utf8JsonWriter writer = new Utf8JsonWriter(reportJsonStream))
				{
					writer.WriteStartObject();
					writer.WriteString("scope", scope);
					writer.WriteString("name", name);
					writer.WriteString("placement", placement);
					writer.WriteString("fileName", reportTextFile.GetFileName());
					writer.WriteEndObject();
				}
			}

			Logger.LogInformation("Written report to {TextFile} and {JsonFile}: \"{Text}\"", reportTextFile, reportJsonFile, text);
		}

		public static async Task AddHordeJobMetadata(JobId id, IEnumerable<string>? jobMetaData = null, Dictionary<string, List<string>>? stepMetaData = null, CancellationToken cancellationToken = default)
		{
			IHordeClient hordeClient = ServiceProvider.GetRequiredService<IHordeClient>();

			using HordeHttpClient hordeHttpClient = hordeClient.CreateHttpClient();

			bool bConnected = hordeHttpClient.CheckConnectionAsync(cancellationToken).Result;

			if (!bConnected)
			{
				Logger.LogWarning("No connection to the Horde Server when tagging job metadata");
				return;
			}

			await hordeHttpClient.PutJobMetadataAsync(id, jobMetaData, stepMetaData, cancellationToken);			
		}
	}
}
