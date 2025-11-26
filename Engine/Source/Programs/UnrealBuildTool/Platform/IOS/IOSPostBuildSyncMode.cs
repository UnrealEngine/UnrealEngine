// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class IOSPostBuildSyncTarget
	{
		public UnrealTargetPlatform Platform;
		public required UnrealArchitectures Architectures;
		public UnrealTargetConfiguration Configuration;
		public FileReference? ProjectFile;
		public required string TargetName;
		public TargetType TargetType;
		public required FileReference OutputPath;
		public required List<string> UPLScripts;
		public required VersionNumber SdkVersion;
		public bool bCreateStubIPA;
		public bool bSkipCrashlytics;
		public required DirectoryReference ProjectDirectory;
		public DirectoryReference? ProjectIntermediateDirectory;
		public string? ImportProvision;
		public string? ImportCertificate;
		public string? ImportCertificatePassword;
		public required Dictionary<string, DirectoryReference> FrameworkNameToSourceDir;
		public bool bForDistribution = false;
		public bool bBuildAsFramework = false;

		[SetsRequiredMembers]
		public IOSPostBuildSyncTarget(ReadOnlyTargetRules Target, FileReference OutputPath, DirectoryReference? ProjectIntermediateDirectory, List<string> UPLScripts, VersionNumber SdkVersion, Dictionary<string, DirectoryReference> FrameworkNameToSourceDir)
		{
			Platform = Target.Platform;
			Architectures = Target.Architectures;
			Configuration = Target.Configuration;
			ProjectFile = Target.ProjectFile;
			TargetName = Target.Name;
			TargetType = Target.Type;
			this.OutputPath = OutputPath;
			this.UPLScripts = UPLScripts;
			this.SdkVersion = SdkVersion;
			bCreateStubIPA = Target.IOSPlatform.bCreateStubIPA;
			bSkipCrashlytics = Target.IOSPlatform.bSkipCrashlytics;
			ProjectDirectory = DirectoryReference.FromFile(Target.ProjectFile) ?? Unreal.EngineDirectory;
			this.ProjectIntermediateDirectory = ProjectIntermediateDirectory;
			ImportProvision = Target.IOSPlatform.ImportProvision;
			ImportCertificate = Target.IOSPlatform.ImportCertificate;
			ImportCertificatePassword = Target.IOSPlatform.ImportCertificatePassword;
			this.FrameworkNameToSourceDir = FrameworkNameToSourceDir;
			bForDistribution = Target.IOSPlatform.bForDistribution;
			bBuildAsFramework = Target.bShouldCompileAsDLL;
		}

		/// <summary>
		/// Constructor required for JSON serialization.
		/// </summary>
		[JsonConstructor]
		private IOSPostBuildSyncTarget()
		{
		}
	}

	[ToolMode("IOSPostBuildSync", ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms)]
	class IOSPostBuildSyncMode : ToolMode
	{
		[CommandLine("-Input=", Required = true)]
		public FileReference? InputFile = null;

		[CommandLine("-XmlConfigCache=")]
		public FileReference? XmlConfigCache = null;

		// this isn't actually used, but is helpful to pass -legacyxcode along in CreatePostBuildSyncAction, and UBT won't
		// complain that nothing is using it, because where we _do_ use it is outside the normal cmdline parsing functionality
		[Obsolete("Legacy Xcode is no longer supported")]
		[CommandLine("-LegacyXcode")]
		public bool bLegacyXcode;

		public override Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			Arguments.ApplyTo(this);
			Arguments.CheckAllArgumentsUsed();

			// Run the PostBuildSync command
			IOSPostBuildSyncTarget Target;
			using (FileStream FileStream = FileReference.Open(InputFile!, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				IOSPostBuildSyncTarget? MaybeTarget = JsonSerializer.Deserialize<IOSPostBuildSyncTarget>(FileStream, AppleToolChain.SerializerOptions);
				Target = MaybeTarget ?? throw new BuildLogEventException("Post-build sync target file '{FilePath}' was invalid", InputFile!);
			}

			IOSToolChain.PostBuildSync(Target, Logger);

			return Task.FromResult(0);
		}
	}
}
