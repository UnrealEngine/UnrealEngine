// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// The IP-specific ticket setting defaults to the deployment's choice until the user explicitly overrides it.
	/// </summary>
	public sealed class LoginOptionsTests : IDisposable
	{
		readonly DirectoryReference _settingsDir;

		public LoginOptionsTests()
		{
			_settingsDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UgsLoginOptionsTests-" + Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(_settingsDir);
		}

		public void Dispose()
		{
			DirectoryReference.Delete(_settingsDir, true);
		}

		[Fact]
		public void DeploymentDefaultsToPlainLogin()
		{
			Assert.False(new DeploymentSettings().LoginAllHosts);
		}

		[Fact]
		public void DeploymentReadsLoginAllHosts()
		{
			JsonSerializerOptions options = new JsonSerializerOptions { AllowTrailingCommas = true, PropertyNameCaseInsensitive = true, ReadCommentHandling = JsonCommentHandling.Skip };
			options.Converters.Add(new JsonStringEnumConverter());

			DeploymentSettings? settings = JsonSerializer.Deserialize<DeploymentSettings>("{ \"loginAllHosts\": true }", options);
			Assert.True(settings!.LoginAllHosts);
		}

		[Fact]
		public void UnsetFollowsDeploymentDefault()
		{
			UserSettings settings = UserSettings.Create(_settingsDir, NullLogger.Instance);

			Assert.Null(settings.UseIpSpecificTickets);
			Assert.Equal(!DeploymentSettings.Instance.LoginAllHosts, settings.EffectiveUseIpSpecificTickets);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void ExplicitChoiceOverridesDeploymentAndPersists(bool useIpSpecificTickets)
		{
			UserSettings settings = UserSettings.Create(_settingsDir, NullLogger.Instance);
			settings.UseIpSpecificTickets = useIpSpecificTickets;
			Assert.Equal(useIpSpecificTickets, settings.EffectiveUseIpSpecificTickets);
			Assert.True(settings.Save(NullLogger.Instance));

			UserSettings reloaded = UserSettings.Create(_settingsDir, NullLogger.Instance);
			Assert.Equal(useIpSpecificTickets, reloaded.UseIpSpecificTickets);
			Assert.Equal(useIpSpecificTickets, reloaded.EffectiveUseIpSpecificTickets);
		}

		[Fact]
		public void UnsetIsNotWrittenToIni()
		{
			UserSettings settings = UserSettings.Create(_settingsDir, NullLogger.Instance);
			Assert.True(settings.Save(NullLogger.Instance));

			Assert.Null(UserSettings.Create(_settingsDir, NullLogger.Instance).UseIpSpecificTickets);
		}
	}
}
