// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	sealed class PreReleaseSettings
	{
		public bool IntroductionShown { get; set; }
	}

	sealed class PreReleaseViewModel
	{
		readonly JsonConfig<PreReleaseSettings> _settings;
		readonly ILogger<PreReleaseViewModel> _logger;
		bool _introductionShown;

		public bool IsPreRelease { get; }
		public bool ShouldShowIntroduction => IsPreRelease && !_introductionShown;
		public string WindowTitle => GetWindowTitle("Unreal Toolbox");
		public string SourceNote { get; }
		public bool HasSourceNote => !String.IsNullOrWhiteSpace(SourceNote);
		public Uri? SupportUri { get; }
		public bool HasSupportLink => SupportUri != null;
		public string ReleaseGuidance { get; }

		public PreReleaseViewModel(SelfUpdateDeploySettings selfUpdate, TelemetryDeploySettings telemetry, FileReference settingsFile, ILogger<PreReleaseViewModel> logger, PreReleaseDeploySettings? deploySettings = null)
		{
			_settings = new JsonConfig<PreReleaseSettings>(settingsFile);
			_logger = logger;
			SourceNote = deploySettings?.SourceNote ?? String.Empty;
			SupportUri = Uri.TryCreate(deploySettings?.SupportUrl, UriKind.Absolute, out Uri? supportUri)
				&& (((supportUri.Scheme == Uri.UriSchemeHttp || supportUri.Scheme == Uri.UriSchemeHttps) && !String.IsNullOrWhiteSpace(supportUri.Host))
					|| (supportUri.Scheme == Uri.UriSchemeMailto && !String.IsNullOrWhiteSpace(supportUri.UserInfo) && !String.IsNullOrWhiteSpace(supportUri.Host)))
				? supportUri : null;
			ReleaseGuidance = !String.IsNullOrWhiteSpace(deploySettings?.ReleaseGuidance)
				? deploySettings.ReleaseGuidance
				: HasSupportLink
					? "Use Report an issue to get help switching to the current Release package."
					: "Ask the team that provided Toolbox for the current Release package.";
			IsPreRelease = String.Equals(telemetry.BuildChannel, "pre-release", StringComparison.OrdinalIgnoreCase)
				|| (String.IsNullOrWhiteSpace(telemetry.BuildChannel)
					&& (String.Equals(selfUpdate.ToolId, "unreal-toolbox-prerelease", StringComparison.OrdinalIgnoreCase)
						|| String.Equals(selfUpdate.ToolId, "unreal-toolbox-prerelease-mac", StringComparison.OrdinalIgnoreCase)));
			try
			{
				_settings.LoadSettings(throwOnError: true);
				_introductionShown = _settings.Current.IntroductionShown;
				if (!IsPreRelease && _introductionShown && (String.Equals(telemetry.BuildChannel, "release", StringComparison.OrdinalIgnoreCase)
					|| (String.IsNullOrWhiteSpace(telemetry.BuildChannel) && String.Equals(selfUpdate.ToolId, "unreal-toolbox", StringComparison.OrdinalIgnoreCase))))
				{
					_settings.UpdateSettings(new PreReleaseSettings());
				}
			}
			catch (JsonException exception)
			{
				_logger.LogWarning(exception, "Pre-Release introduction settings contain invalid JSON");
				try
				{
					FileReference backupFile = new FileReference(settingsFile.FullName + ".corrupt-" + Guid.NewGuid().ToString("N"));
					FileReference.Move(settingsFile, backupFile, false);
					_settings.LoadSettings(throwOnError: true);
					_settings.UpdateSettings(new PreReleaseSettings());
				}
				catch (Exception recoveryException)
				{
					_introductionShown = true;
					_logger.LogWarning(recoveryException, "Unable to recover Pre-Release introduction settings. The explanation remains available from the badge");
				}
			}
			catch (Exception exception)
			{
				_introductionShown = true;
				_logger.LogWarning(exception, "Unable to load Pre-Release introduction settings");
			}
		}

		public string GetWindowTitle(string title) => IsPreRelease ? $"{title} (Pre-Release)" : title;

		public void MarkIntroductionShown()
		{
			if (!ShouldShowIntroduction)
			{
				return;
			}
			_introductionShown = true;
			try
			{
				_settings.UpdateSettings(new PreReleaseSettings { IntroductionShown = true });
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to save Pre-Release introduction settings");
			}
		}
	}
}
