// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using UnrealToolbox.Plugins.Artifacts;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ArtifactUrlsTests
	{
		[Theory]
		[InlineData("https://horde.example.com/job/6abf0703f51803bfa0a1f82c")]
		[InlineData("http://horde.example.com/job/6abf0703f51803bfa0a1f82c?label=17")]
		[InlineData("HTTPS://horde.example.com:13340/job/6abf0703f51803bfa0a1f82c")]
		public void AllowsHttpAndHttpsUrls(string url)
		{
			Uri uri = new Uri(url);
			Assert.Same(uri, ArtifactUrls.SanitizeJobUrl(uri));
		}

		[Theory]
		[InlineData("C:/Windows/System32/calc.exe")]
		[InlineData("C:\\Windows\\System32\\calc.exe")]
		[InlineData("\\\\attacker\\share\\payload.exe")]
		[InlineData("//attacker/share/payload.exe")]
		[InlineData("file:///C:/Windows/System32/calc.exe")]
		[InlineData("file://attacker/share/payload.exe")]
		[InlineData("ftp://attacker/payload.exe")]
		[InlineData("ms-msdt:/id PCWDiagnostic")]
		[InlineData("unreal-toolbox://anything")]
		[InlineData("javascript:alert(1)")]
		public void RejectsNonHttpUrls(string url)
		{
			Uri uri = new Uri(url, UriKind.RelativeOrAbsolute);
			Assert.Null(ArtifactUrls.SanitizeJobUrl(uri));
		}

		[Theory]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/0123456789abcdef01234567", "https://horde.example.com/", "https://horde.example.com/api/v2/artifacts/0123456789abcdef01234567")]
		[InlineData("HORDE-ARTIFACT://horde.example.com/api/v2/artifacts/abc", "https://horde.example.com/", "https://horde.example.com/api/v2/artifacts/abc")]
		[InlineData("horde-artifact://localhost:13340/api/v2/artifacts/abc", "http://localhost:13340/", "http://localhost:13340/api/v2/artifacts/abc")]
		public void ProtocolLinkTakesConfiguredServerScheme(string link, string server, string expected)
		{
			Uri normalized = ArtifactUrls.NormalizeArtifactUrl(new Uri(link), new Uri(server));
			Assert.Equal(expected, normalized.AbsoluteUri);
			Assert.True(EpicGames.Horde.HordeOptions.IsSameServer(normalized, new Uri(server)));
		}

		[Theory]
		[InlineData("horde-artifact://evil.example.com/api/v2/artifacts/abc", "https://horde.example.com/")]
		[InlineData("horde-artifact://horde.example.com:8443/api/v2/artifacts/abc", "https://horde.example.com/")]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/abc", "https://horde.example.com:8443/")]
		public void ProtocolLinkToOtherServerIsStillRejected(string link, string server)
		{
			Uri normalized = ArtifactUrls.NormalizeArtifactUrl(new Uri(link), new Uri(server));
			Assert.False(EpicGames.Horde.HordeOptions.IsSameServer(normalized, new Uri(server)));
		}

		[Fact]
		public void NonProtocolLinksAreNotRewritten()
		{
			Uri http = new Uri("http://horde.example.com/api/v2/artifacts/abc");
			Uri server = new Uri("https://horde.example.com/");
			Assert.Same(http, ArtifactUrls.NormalizeArtifactUrl(http, server));
			Assert.False(EpicGames.Horde.HordeOptions.IsSameServer(http, server));
		}

		[Theory]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/0123456789abcdef01234567", "https://horde.example.com/", "https://horde.example.com/api/v2/artifacts/0123456789abcdef01234567")]
		[InlineData("horde-artifact://horde.example.com:/api/v2/artifacts/0123456789abcdef01234567", "https://horde.example.com/", "https://horde.example.com/api/v2/artifacts/0123456789abcdef01234567")]
		[InlineData("horde-artifact://localhost:13340/api/v2/artifacts/abc", "http://localhost:13340/", "http://localhost:13340/api/v2/artifacts/abc")]
		public void DashboardLinkResolvesToArtifactOnServer(string link, string server, string expected)
		{
			Uri serverUrl = new Uri(server);
			Uri normalized = ArtifactUrls.NormalizeArtifactUrl(new Uri(link), serverUrl);
			Assert.True(ArtifactUrls.IsArtifactLinkPath(normalized));
			Assert.Equal(expected, ArtifactUrls.ResolveOnServer(normalized, serverUrl)?.AbsoluteUri);
		}

		[Theory]
		[InlineData("horde-artifact://horde.example.com//evil.example/x")]
		[InlineData("horde-artifact://horde.example.com//evil.example/api/v2/artifacts/abc")]
		[InlineData("horde-artifact://horde.example.com/api/../..//evil.example/x")]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/abc?x=1")]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/../../v1/secrets")]
		[InlineData("horde-artifact://horde.example.com/api/v1/secrets")]
		[InlineData("horde-artifact://horde.example.com/api/v2/artifacts/%2F%2Fevil.example")]
		public void ProtocolLinkToOtherEndpointsIsRejected(string link)
		{
			Uri normalized = ArtifactUrls.NormalizeArtifactUrl(new Uri(link), new Uri("https://horde.example.com/"));
			Assert.False(ArtifactUrls.IsArtifactLinkPath(normalized));
		}

		[Theory]
		[InlineData("https://horde.example.com//evil.example/x")]
		[InlineData("https://horde.example.com/\\evil.example/x")]
		[InlineData("https://horde.example.com/api/../..//evil.example/x")]
		[InlineData("horde-artifact://horde.example.com//evil.example/x")]
		public void NetworkPathOnSameHostDoesNotResolve(string url)
		{
			Uri serverUrl = new Uri("https://horde.example.com/");
			Uri normalized = ArtifactUrls.NormalizeArtifactUrl(new Uri(url), serverUrl);
			Assert.True(EpicGames.Horde.HordeOptions.IsSameServer(normalized, serverUrl));
			Assert.Null(ArtifactUrls.ResolveOnServer(normalized, serverUrl));
		}

		[Fact]
		public void DescriptorBasePathOnServerResolves()
		{
			Uri serverUrl = new Uri("https://horde.example.com/");
			Uri baseUrl = new Uri("https://horde.example.com/api/v2/artifacts/0123456789abcdef01234567");
			Assert.Equal(baseUrl, ArtifactUrls.ResolveOnServer(baseUrl, serverUrl));
		}

		static readonly Uri s_server = new Uri("https://horde.example.com/");

		[Theory]
		[InlineData("https://horde.example.com/api/v2/artifacts/abc", "https://horde.example.com/api/v2/artifacts/abc")]
		[InlineData("horde-artifact://horde.example.com:/api/v2/artifacts/0123456789abcdef01234567", "https://horde.example.com/api/v2/artifacts/0123456789abcdef01234567")]
		public void ArtifactRequestUrlStaysOnServer(string url, string expected)
		{
			Uri? requestUrl = ArtifactUrls.GetArtifactRequestUrl(new Uri(url), s_server, out string errorMessage);
			Assert.Equal(expected, requestUrl?.AbsoluteUri);
			Assert.Empty(errorMessage);
		}

		[Theory]
		[InlineData("https://evil.example/api/v2/artifacts/abc", "targets server https://evil.example rather than configured server")]
		[InlineData("horde-artifact://evil.example/api/v2/artifacts/abc", "targets server horde-artifact://evil.example rather than configured server")]
		[InlineData("horde-artifact://horde.example.com/api/v1/secrets", "is not a Horde artifact link")]
		[InlineData("horde-artifact://horde.example.com//evil.example/x", "is not a Horde artifact link")]
		[InlineData("https://horde.example.com//evil.example/x", "has a path that leaves the configured server")]
		public void ArtifactRequestUrlRejectsOtherTargets(string url, string expectedError)
		{
			Assert.Null(ArtifactUrls.GetArtifactRequestUrl(new Uri(url), s_server, out string errorMessage));
			Assert.Contains(expectedError, errorMessage, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("https://horde.example.com/api/v2/artifacts/abc", null)]
		[InlineData("https://evil.example/api/v2/artifacts/abc", "refers to https://evil.example rather than the configured server")]
		[InlineData("https://horde.example.com//evil.example/x", "has a server path that leaves the configured server")]
		public void DescriptorBaseUrlMustStayOnServer(string baseUrl, string? expectedError)
		{
			string? errorMessage = ArtifactUrls.GetDescriptorBaseUrlError(new Uri(baseUrl), s_server);
			if (expectedError == null)
			{
				Assert.Null(errorMessage);
			}
			else
			{
				Assert.Contains(expectedError, errorMessage, StringComparison.Ordinal);
			}
		}

		[Fact]
		public void RejectsRelativeAndNullUrls()
		{
			Assert.Null(ArtifactUrls.SanitizeJobUrl(null));
			Assert.Null(ArtifactUrls.SanitizeJobUrl(new Uri("job/abc", UriKind.Relative)));
		}
	}
}
