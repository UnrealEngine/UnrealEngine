// Copyright Epic Games, Inc. All Rights Reserved.
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Text;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class for platform-specific project generators
	/// </summary>
	class WasmProjectGenerator : PlatformProjectGenerator
	{
		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="arguments">Command line arguments passed to the project generator</param>
		/// <param name="logger">Logger for output</param>
#pragma warning disable IDE0060 // Remove unused parameter - constructor is found by reflection in GenerateProjectFilesMode.ExecuteAsync
		public WasmProjectGenerator(CommandLineArguments arguments, ILogger logger)
			: base(logger)
#pragma warning restore IDE0060
		{
		}

		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms()
		{
			yield return UnrealTargetPlatform.Wasm;
		}

		/// <inheritdoc/>
		public override string GetVisualStudioPlatformName(VSSettings inVSSettings)
		{
			if (inVSSettings.Platform == UnrealTargetPlatform.Wasm)
			{
				return "Wasm";
			}

			return base.GetVisualStudioPlatformName(inVSSettings);
		}

		/// <inheritdoc/>
		public override bool HasVisualStudioSupport(VSSettings inVSSettings)
		{
			// Wasm is not supported in VisualStudio
			return false;
		}

		public override void GetVisualStudioPlatformToolsetString(VSSettings inVSSettings, StringBuilder projectFileBuilder)
		{
			base.GetVisualStudioPlatformToolsetString(inVSSettings, projectFileBuilder);
		}

		/// <inheritdoc/>
		public override void GetVisualStudioPathsEntries(VSSettings inVSSettings, TargetType targetType, FileReference targetRulesPath, FileReference projectFilePath, FileReference nmakeOutputPath, StringBuilder projectFileBuilder)
		{
			IList<string> paths = WasmPlatformSDK.GetSystemIncludePaths();
			if (paths.Count > 0)
			{
				projectFileBuilder.AppendLine($"    <IncludePath>{String.Join(';', paths.Select(MSBuildEscaping.EscapeLiteralText))};$(UEModuleIncludePaths)</IncludePath>");
			}
			
			base.GetVisualStudioPathsEntries(inVSSettings, targetType, targetRulesPath, projectFilePath, nmakeOutputPath, projectFileBuilder);
		}

		/// <inheritdoc/>
		public override IList<string> GetSystemIncludePaths(UEBuildTarget inTarget)
		{
			if (!DirectoryReference.Exists(new DirectoryReference(WasmSDKInfo.SDKBasePath)))
			{
				Logger.LogWarning("Unable to find base directory for WASM include paths");
				return base.GetSystemIncludePaths(inTarget);
			}

			IList<string> paths = WasmPlatformSDK.GetSystemIncludePaths();
			return paths.Count > 0 ? paths : base.GetSystemIncludePaths(inTarget);
		}
	}
}
