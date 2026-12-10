// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using Xunit;

namespace UnrealGameSync.Tests
{
	public class LinkValidatorTests
	{
		const string Horde = "https://horde.example.com:13340";

		static bool Allowed(string? url, params string[] hosts) => LinkValidator.IsAllowed(url, new[] { Horde }, hosts, out _, out _);

		[Fact]
		public void HordeHostIsAlwaysAllowed()
		{
			Assert.True(Allowed("https://horde.example.com/job/abc"));
			Assert.True(Allowed("http://HORDE.example.com:13340/job/abc"));
		}

		[Fact]
		public void OtherHostsNeedAllowlist()
		{
			Assert.False(Allowed("https://unverified.example.net/x"));
			Assert.True(Allowed("https://swarm.example.net/x", "swarm.example.net"));
			Assert.False(Allowed("https://swarm.example.net.unverified.com/x", "swarm.example.net"));
		}

		[Fact]
		public void WildcardMatchesSubdomainsOnly()
		{
			Assert.True(Allowed("https://a.b.example.org/x", "*.example.org"));
			Assert.True(Allowed("https://example.org/x", "*.example.org"));
			Assert.False(Allowed("https://notexample.org/x", "*.example.org"));
		}

		[Theory]
		[InlineData("\\\\192.0.2.1\\share\\payload.exe")]
		[InlineData("//192.0.2.1/share/payload.exe")]
		[InlineData("file://192.0.2.1/share/x.exe")]
		[InlineData("file:///C:/Windows/System32/calc.exe")]
		[InlineData("C:\\Windows\\System32\\calc.exe")]
		[InlineData("calc.exe")]
		[InlineData("ms-msdt:/id PCWDiagnostic")]
		[InlineData("search-ms:query=x&crumb=location:\\\\unverified\\share")]
		[InlineData("ftp://horde.example.com/x")]
		[InlineData("https://horde.example.com@unverified.example.net/x")]
		[InlineData("")]
		[InlineData(null)]
		public void UnsafeLinksAreRefused(string? url)
		{
			Assert.False(Allowed(url, "*.example.com", "horde.example.com", "192.0.2.1"));
		}

		[Fact]
		public void AllowedLinkHostsAreReadFromDeploymentJson()
		{
			JsonSerializerOptions options = new JsonSerializerOptions { PropertyNameCaseInsensitive = true };
			DeploymentSettings settings = JsonSerializer.Deserialize<DeploymentSettings>("{ \"hordeUrl\": \"https://horde.example.com\", \"allowedLinkHosts\": [ \"swarm.example.net\" ] }", options)!;
			Assert.True(LinkValidator.IsAllowed("https://horde.example.com/x", settings, null, out _, out _));
			Assert.True(LinkValidator.IsAllowed("https://swarm.example.net/x", settings, null, out _, out _));
			Assert.False(LinkValidator.IsAllowed("https://other.example.net/x", settings, null, out _, out _));
			Assert.True(new DeploymentSettings().AllowedLinkHosts.Count == 0);
		}

		[Fact]
		public void ConnectedServersAreAllowedWithoutDeploymentHordeUrl()
		{
			DeploymentSettings settings = new DeploymentSettings();
			string?[] serverUrls = { "https://custom-horde.example.net/", "https://metadata.example.net/ugs", null, "" };
			Assert.True(LinkValidator.IsAllowed("https://custom-horde.example.net/job/abc", settings, serverUrls, out _, out _));
			Assert.True(LinkValidator.IsAllowed("https://metadata.example.net/x", settings, serverUrls, out _, out _));
			Assert.False(LinkValidator.IsAllowed("https://other.example.net/x", settings, serverUrls, out _, out _));
			Assert.False(LinkValidator.IsAllowed("https://other.example.net/x", settings, null, out _, out _));
		}

		[Fact]
		public void ParsedLinkEscapesQuotesAndSpaces()
		{
			Assert.True(LinkValidator.IsAllowed("  https://horde.example.com/x\" --flag \"y  ", new[] { Horde }, null, out System.Uri? uri, out _));
			Assert.DoesNotContain("\"", uri.AbsoluteUri, System.StringComparison.Ordinal);
			Assert.DoesNotContain(" ", uri.AbsoluteUri, System.StringComparison.Ordinal);
			Assert.StartsWith("https://horde.example.com/x", uri.AbsoluteUri, System.StringComparison.Ordinal);
		}
	}
}
