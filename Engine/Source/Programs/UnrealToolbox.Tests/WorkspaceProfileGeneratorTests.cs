// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnrealToolbox;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class WorkspaceProfileGeneratorTests
	{
		[Fact]
		public void AvailableContextExpandsProviderPropertiesWithoutChangingExecutable()
		{
			ProjectContext context = CreateContext(
				"provider",
				"workspace-a",
				ProjectContextAvailability.Available,
				new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
					["DisplayName"] = "Sample Game",
					["ProjectFile"] = @"D:\Samples\SampleGame.uproject",
					["ProjectDir"] = @"D:\Samples",
					["SourceControlLine"] = "main"
				});
			ToolCommand template = new ToolCommand
			{
				WorkspaceTool = true,
				Name = "$(DisplayName) - $(SourceControlLine)",
				FileName = "LauncherTool.exe",
				Arguments = new List<string> { "$(ProjectFile)", "--line=$(SourceControlLine)", "literal value" },
				WorkingDirectory = "$(ProjectDir)"
			};

			WorkspaceToolProfile profile = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context }));

			Assert.Equal(context.Id, profile.ContextId);
			Assert.Equal("Sample Game - main", profile.Command.Name);
			Assert.Equal("LauncherTool.exe", profile.Command.FileName);
			Assert.Equal(new[] { @"D:\Samples\SampleGame.uproject", "--line=main", "literal value" }, profile.Command.Arguments);
			Assert.Equal(@"D:\Samples", profile.Command.WorkingDirectory);
			Assert.False(profile.Command.WorkspaceTool);
			Assert.Equal("LauncherTool.exe", template.FileName);
		}

		[Fact]
		public void UnavailableAndAmbiguousContextsDoNotCreateRunnableProfiles()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			ProjectContext available = CreateContext("provider", "available", ProjectContextAvailability.Available, CreateProperties("Available"));
			ProjectContext unavailable = CreateContext("provider", "unavailable", ProjectContextAvailability.Unavailable, CreateProperties("Unavailable"));
			ProjectContext ambiguous = CreateContext("provider", "ambiguous", ProjectContextAvailability.Ambiguous, CreateProperties("Ambiguous"));

			WorkspaceToolProfile profile = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { unavailable, available, ambiguous }));

			Assert.Equal(available.Id, profile.ContextId);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void MissingOrUnresolvedPropertiesDoNotCreateRunnableProfiles(bool propertyContainsToken)
		{
			Dictionary<string, string> properties = CreateProperties("Sample");
			if (propertyContainsToken)
			{
				properties["RequiredValue"] = "$(StillMissing)";
			}
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(RequiredValue)");
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, properties);

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

			Assert.Empty(profiles);
		}

		[Fact]
		public void ExecutablePlaceholderIsRejectedInsteadOfExpanded()
		{
			Dictionary<string, string> properties = CreateProperties("Sample");
			properties["Executable"] = "LauncherTool.exe";
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.FileName = "$(Executable)";
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, properties);

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

			Assert.Empty(profiles);
		}

		[Fact]
		public void ResolvabilityPrecheckRejectsExecutablePlaceholder()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.FileName = "$(Executable)";
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			Assert.False(WorkspaceProfileGenerator.HasResolvableContextProperties(template, context));
		}

		[Fact]
		public void RequiredProjectPathsExcludeProjectsMissingAnyPath()
		{
			string rootDir = Path.Combine(Path.GetTempPath(), $"UnrealToolbox-{Guid.NewGuid():N}");
			string incompatibleProjectDir = Path.Combine(rootDir, "EngineTest");
			string compatibleProjectDir = Path.Combine(rootDir, "SampleGame");
			Directory.CreateDirectory(Path.Combine(incompatibleProjectDir, "Build", "LauncherTool"));
			Directory.CreateDirectory(Path.Combine(compatibleProjectDir, "Build", "LauncherTool"));
			Directory.CreateDirectory(Path.Combine(compatibleProjectDir, "Config"));
			File.WriteAllText(Path.Combine(compatibleProjectDir, "Config", "ToolConfig.json"), String.Empty);

			try
			{
				ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
				template.RequiredProjectPaths = new List<string> { "Build/LauncherTool", "Config/ToolConfig.json" };
				ProjectContext incompatible = CreateContext(
					"provider",
					"workspace",
					ProjectContextAvailability.Available,
					CreateProperties("EngineTest", Path.Combine(incompatibleProjectDir, "EngineTest.uproject")));
				ProjectContext compatible = CreateContext(
					"provider",
					"workspace",
					ProjectContextAvailability.Available,
					CreateProperties("SampleGame", Path.Combine(compatibleProjectDir, "SampleGame.uproject")));

				WorkspaceToolProfile profile = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { incompatible, compatible }));

				Assert.Equal(compatible.Id, profile.ContextId);
			}
			finally
			{
				Directory.Delete(rootDir, recursive: true);
			}
		}

		[Fact]
		public void RequiredProjectPathsRejectAbsolutePathsInsideProjectDirectory()
		{
			string rootDir = Path.Combine(Path.GetTempPath(), $"UnrealToolbox-{Guid.NewGuid():N}");
			string projectDir = Path.Combine(rootDir, "SampleGame");
			string requiredFile = Path.Combine(projectDir, "Config", "ToolConfig.json");
			Directory.CreateDirectory(Path.GetDirectoryName(requiredFile)!);
			File.WriteAllText(requiredFile, String.Empty);

			try
			{
				ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
				template.RequiredProjectPaths = new List<string> { requiredFile };
				ProjectContext context = CreateContext(
					"provider",
					"workspace",
					ProjectContextAvailability.Available,
					CreateProperties("SampleGame", Path.Combine(projectDir, "SampleGame.uproject")));

				IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

				Assert.Empty(profiles);
			}
			finally
			{
				Directory.Delete(rootDir, recursive: true);
			}
		}

		[Fact]
		public void RequiredProjectPathsRequireForwardSlashSeparators()
		{
			string rootDir = Path.Combine(Path.GetTempPath(), $"UnrealToolbox-{Guid.NewGuid():N}");
			string projectDir = Path.Combine(rootDir, "SampleGame");
			string requiredPath = @"Build\LauncherTool";
			Directory.CreateDirectory(Path.Combine(projectDir, requiredPath));

			try
			{
				ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
				template.RequiredProjectPaths = new List<string> { requiredPath };
				ProjectContext context = CreateContext(
					"provider",
					"workspace",
					ProjectContextAvailability.Available,
					CreateProperties("SampleGame", Path.Combine(projectDir, "SampleGame.uproject")));

				IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

				Assert.Empty(profiles);
			}
			finally
			{
				Directory.Delete(rootDir, recursive: true);
			}
		}

		[Fact]
		public void EmptyRequiredProjectPathsPreserveExistingBehavior()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.RequiredProjectPaths = new List<string>();
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			WorkspaceToolProfile profile = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context }));

			Assert.Equal(context.Id, profile.ContextId);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void RequiredProjectPathsCannotEscapeProjectDirectory(bool useRootedPath)
		{
			string rootDir = Path.Combine(Path.GetTempPath(), $"UnrealToolbox-{Guid.NewGuid():N}");
			string projectDir = Path.Combine(rootDir, "SampleGame");
			string outsidePath = Path.Combine(rootDir, "outside.txt");
			Directory.CreateDirectory(projectDir);
			File.WriteAllText(outsidePath, String.Empty);

			try
			{
				ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
				template.RequiredProjectPaths = new List<string>
				{
					useRootedPath ? outsidePath : "../outside.txt"
				};
				ProjectContext context = CreateContext(
					"provider",
					"workspace",
					ProjectContextAvailability.Available,
					CreateProperties("SampleGame", Path.Combine(projectDir, "SampleGame.uproject")));

				IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

				Assert.Empty(profiles);
				Assert.False(ProjectContextPath.TryGetRelativePath(projectDir, outsidePath, out _));
			}
			finally
			{
				Directory.Delete(rootDir, recursive: true);
			}
		}

		[Fact]
		public void MalformedRequiredProjectPathDoesNotCreateProfile()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.RequiredProjectPaths = new List<string> { "invalid\0path" };
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

			Assert.Empty(profiles);
		}

		[Fact]
		public void NullWorkspaceTemplateArgumentDoesNotCreateRunnableProfile()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.Arguments = new List<string> { null! };
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

			Assert.Empty(profiles);
		}

		[Fact]
		public void ResolvabilityPrecheckRejectsNullWorkspaceTemplateArgument()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.Arguments = new List<string> { null! };
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			Assert.False(WorkspaceProfileGenerator.HasResolvableContextProperties(template, context));
		}

		[Fact]
		public void NullWorkspaceTemplateFileNameDoesNotCreateProfile()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			template.FileName = null!;
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, CreateProperties("Sample"));

			Assert.False(WorkspaceProfileGenerator.HasResolvableContextProperties(template, context));
			Assert.Empty(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context }));
		}

		[Fact]
		public void CaseCollidingProviderPropertiesDoNotCreateAmbiguousProfile()
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.Ordinal)
			{
				["DisplayName"] = "Sample",
				["ProjectFile"] = Path.Combine(Path.GetTempPath(), "Sample.uproject"),
				["Stream"] = "main",
				["stream"] = "release"
			};
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(Stream)");
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, properties);

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context });

			Assert.Empty(profiles);
		}

		[Fact]
		public void UnreferencedCaseCollidingProviderPropertiesDoNotSuppressProfile()
		{
			Dictionary<string, string> properties = new Dictionary<string, string>(StringComparer.Ordinal)
			{
				["DisplayName"] = "Sample",
				["ProjectFile"] = Path.Combine(Path.GetTempPath(), "Sample.uproject"),
				["Stream"] = "main",
				["stream"] = "release"
			};
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			ProjectContext context = CreateContext("provider", "workspace", ProjectContextAvailability.Available, properties);

			WorkspaceToolProfile profile = Assert.Single(new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { context }));

			Assert.Equal(context.Id, profile.ContextId);
		}

		[Fact]
		public void DuplicateNamesAreDeduplicatedCaseInsensitivelyInContextOrder()
		{
			ToolCommand template = CreateTemplate("$(DisplayName)", "$(ProjectFile)");
			ProjectContext first = CreateContext("provider", "first", ProjectContextAvailability.Available, CreateProperties("Sample"));
			ProjectContext second = CreateContext("provider", "second", ProjectContextAvailability.Available, CreateProperties("sample"));
			ProjectContext third = CreateContext("provider", "third", ProjectContextAvailability.Available, CreateProperties("Sample"));

			IReadOnlyList<WorkspaceToolProfile> profiles = new WorkspaceProfileGenerator().GenerateProfiles(template, new[] { first, second, third });

			Assert.Equal(new[] { "Sample", "sample (2)", "Sample (3)" }, profiles.Select(x => x.Command.Name));
			Assert.Equal(new[] { first.Id, second.Id, third.Id }, profiles.Select(x => x.ContextId));
		}

		static ToolCommand CreateTemplate(string name, string argument)
		{
			return new ToolCommand
			{
				WorkspaceTool = true,
				Name = name,
				FileName = "LauncherTool.exe",
				Arguments = new List<string> { argument }
			};
		}

		static Dictionary<string, string> CreateProperties(string displayName)
			=> CreateProperties(displayName, Path.Combine(Path.GetTempPath(), $"{displayName}.uproject"));

		static Dictionary<string, string> CreateProperties(string displayName, string projectFile)
		{
			return new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
			{
				["DisplayName"] = displayName,
				["ProjectFile"] = projectFile
			};
		}

		static ProjectContext CreateContext(
			string providerId,
			string workspaceKey,
			ProjectContextAvailability availability,
			IReadOnlyDictionary<string, string> properties)
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId
			{
				ProviderId = providerId,
				WorkspaceKey = workspaceKey
			};
			string projectFile = properties.TryGetValue("ProjectFile", out string? value)
				? value
				: Path.Combine(Path.GetTempPath(), $"{workspaceKey}.uproject");
			return new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = Path.GetFileName(projectFile) },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = Path.GetTempPath(),
					DisplayName = workspaceKey,
					Properties = properties
				},
				ProjectFile = projectFile,
				Availability = availability,
				Properties = properties
			};
		}
	}
}
