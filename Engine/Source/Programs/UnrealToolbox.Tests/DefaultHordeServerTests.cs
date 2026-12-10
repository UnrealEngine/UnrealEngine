// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class DefaultHordeServerTests
	{
		const string DeploymentServer = "https://horde.example.com/";

		[Fact]
		public void DeploymentServerIsUsedWhenNoneIsSet()
		{
			Uri? recorded = null;

			Uri? applied = App.ApplyDefaultHordeServer(DeploymentServer, () => false, url => recorded = url, NullLogger.Instance);

			Assert.Equal(new Uri(DeploymentServer), applied);
			Assert.Equal(new Uri(DeploymentServer), recorded);
		}

		[Fact]
		public void SetServerIsKept()
		{
			Uri? applied = App.ApplyDefaultHordeServer(DeploymentServer, () => true, url => Assert.Fail("The user's setting was replaced."), NullLogger.Instance);

			Assert.Null(applied);
		}

		[Theory]
		[InlineData("")]
		[InlineData("horde.example.com")]
		[InlineData("file:///etc/passwd")]
		public void MissingOrUnusableDeploymentServerDoesNotReadTheSetting(string defaultServerUrl)
		{
			Uri? applied = App.ApplyDefaultHordeServer(defaultServerUrl, () => throw new InvalidOperationException("The setting was read."), url => Assert.Fail("A server was recorded."), NullLogger.Instance);

			Assert.Null(applied);
		}

		public static TheoryData<Exception> UnreadableSettings => new TheoryData<Exception>
		{
			new IOException("Unreadable configuration"),
			new UnauthorizedAccessException("No access to the configuration"),
			new System.Security.SecurityException("No access to the registry"),
		};

		[Theory]
		[MemberData(nameof(UnreadableSettings))]
		public void UnreadableSettingDoesNotStopStartupOrGetReplaced(Exception failure)
		{
			Uri? applied = App.ApplyDefaultHordeServer(DeploymentServer, () => throw failure, url => Assert.Fail("The user's setting was replaced."), NullLogger.Instance);

			Assert.Null(applied);
		}

		[Theory]
		[InlineData("{}", false)]
		[InlineData("{\"other\":1}", false)]
		[InlineData("{\"server\":null}", false)]
		[InlineData("{\"server\":\"\"}", false)]
		[InlineData("{\"server\":\"https://horde.example.com/\"}", true)]
		[InlineData("{\"Server\":\"https://horde.example.com/\"}", true)]
		[InlineData("{\"server\":\"https://horde.example.com/\",}", true)]
		// Values HordeOptions cannot use still count as set, so they are not replaced.
		[InlineData("{\"server\":\"not-a-uri\"}", true)]
		[InlineData("{\"server\":123}", true)]
		[InlineData("{\"server\":{}}", true)]
		[InlineData("[\"https://horde.example.com/\"]", true)]
		[InlineData("\"https://horde.example.com/\"", true)]
		[InlineData("null", true)]
		[InlineData("not json", true)]
		[InlineData("", true)]
		public void ConfigFileServerIsSetUnlessMissingOrEmpty(string config, bool expected)
		{
			Assert.Equal(expected, HordeServerSetting.IsSetInConfig(Encoding.UTF8.GetBytes(config)));
		}
	}
}
