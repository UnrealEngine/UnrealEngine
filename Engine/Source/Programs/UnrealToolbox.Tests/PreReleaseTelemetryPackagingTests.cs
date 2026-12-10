// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using System.Xml.Linq;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class PreReleaseTelemetryPackagingTests
	{
		static readonly JsonSerializerOptions s_jsonSerializerOptions = new JsonSerializerOptions
		{
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			PropertyNameCaseInsensitive = true,
			AllowTrailingCommas = true,
		};

		[Fact]
		public void InternalPreReleaseDeployProfileConfiguresDataRouterTelemetry()
		{
			FileInfo? deployProfile = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", "Deploy.PreRelease.json");
			if (deployProfile == null)
			{
				return;
			}

			string content = File.ReadAllText(deployProfile.FullName);
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, s_jsonSerializerOptions)!;

			Assert.True(settings.Telemetry.Enabled);
			Assert.False(settings.Telemetry.DryRun);
			Assert.Equal("internal", settings.Telemetry.Audience);
			bool hasAbsoluteEndpoint = Uri.TryCreate(settings.Telemetry.EndpointUrl, UriKind.Absolute, out Uri? endpoint);
			Assert.True(hasAbsoluteEndpoint);
			Uri endpointUri = Assert.IsType<Uri>(endpoint);
			Assert.Equal(Uri.UriSchemeHttps, endpointUri.Scheme);
			Assert.Equal("pre-release", settings.Telemetry.BuildChannel);
		}

		[Fact]
		public void HordeBuildPackagesBuildVersionForReleaseAndPreReleaseTelemetry()
		{
			FileInfo? buildGraph = TryFindRepositoryFile("Engine", "Source", "Programs", "Horde", "BuildHorde.xml");
			Assert.NotNull(buildGraph);

			string content = File.ReadAllText(buildGraph!.FullName);

			Assert.Contains("<Copy From=\"$(RootDir)/Engine/Build/Build.version\" To=\"$(ServerToolsStagingDir_UnrealToolbox)/Build/Build.version\" Overwrite=\"true\" ErrorIfNotFound=\"true\"/>", content, StringComparison.Ordinal);
			Assert.Contains("<Copy From=\"$(ServerToolsStagingDir_UnrealToolbox)/...\" To=\"$(ServerToolsStagingDir_UnrealToolboxPreRelease)/...\"/>", content, StringComparison.Ordinal);
			Assert.DoesNotContain("<Copy From=\"$(RootDir)/Engine/Build/Build.version\" To=\"$(ServerToolsStagingDir_UnrealToolboxPreRelease)/Build/Build.version\" Overwrite=\"true\" ErrorIfNotFound=\"true\"/>", content, StringComparison.Ordinal);
		}

		[Fact]
		public void HordeBuildIncludesRestrictedToolboxSourcesOnlyForInternalBuilds()
		{
			FileInfo? publicBuildGraph = TryFindRepositoryFile("Engine", "Source", "Programs", "Horde", "BuildHorde.xml");
			Assert.NotNull(publicBuildGraph);

			string publicContent = File.ReadAllText(publicBuildGraph!.FullName);
			Assert.Contains("<Agent Name=\"UnrealToolbox\" Type=\"Win64_Licensee\">", publicContent, StringComparison.Ordinal);
			Assert.DoesNotContain("InternalUnrealToolboxProjectProps", publicContent, StringComparison.Ordinal);
			Assert.DoesNotContain("InternalUnrealToolboxSourceDir", publicContent, StringComparison.Ordinal);

			FileInfo? internalBuildGraph = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "Horde", "BuildHorde.xml");
			if (internalBuildGraph == null)
			{
				return;
			}

			string internalContent = File.ReadAllText(internalBuildGraph.FullName);
			Assert.Contains("<Property Name=\"InternalUnrealToolboxProjectProps\" Value=\"$(InternalUnrealToolboxSourceDir)/UnrealToolbox.Restricted.props\"/>", internalContent, StringComparison.Ordinal);
			Assert.Contains("<Error Message=\"Missing internal Unreal Toolbox project props: $(InternalUnrealToolboxProjectProps)\" If=\"!Exists('$(InternalUnrealToolboxProjectProps)')\"/>", internalContent, StringComparison.Ordinal);
			Assert.Contains("<Tag Files=\"$(InternalUnrealToolboxSourceDir)/...\" With=\"#InternalUnrealToolboxSource\"/>", internalContent, StringComparison.Ordinal);
		}

		[Fact]
		public void RestrictedSentryAuthorizationIsIndependentOfOptionalFeatures()
		{
			FileInfo? projectProps = TryFindRepositoryFile("Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", "UnrealToolbox.Restricted.props");
			if (projectProps == null)
			{
				return;
			}

			XDocument project = XDocument.Load(projectProps.FullName);
			XElement authorization = Assert.Single(project.Descendants("Compile"), element =>
				String.Equals((string?)element.Attribute("Include"), "$(MSBuildThisFileDirectory)Sentry\\ToolboxSentry.Restricted.cs", StringComparison.Ordinal));

			Assert.Null(authorization.Attribute("Condition"));
			Assert.All(authorization.Ancestors(), ancestor => Assert.Null(ancestor.Attribute("Condition")));
		}

		static FileInfo? TryFindRepositoryFile(params string[] pathParts)
		{
			DirectoryInfo? directory = new DirectoryInfo(AppContext.BaseDirectory);
			while (directory != null)
			{
				string[] candidateParts = new string[pathParts.Length + 1];
				candidateParts[0] = directory.FullName;
				Array.Copy(pathParts, 0, candidateParts, 1, pathParts.Length);

				string candidate = Path.Combine(candidateParts);
				if (File.Exists(candidate))
				{
					return new FileInfo(candidate);
				}
				directory = directory.Parent;
			}
			return null;
		}
	}
}
