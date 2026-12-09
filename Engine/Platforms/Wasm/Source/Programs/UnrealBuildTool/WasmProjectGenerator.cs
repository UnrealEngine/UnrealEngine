// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Text;

namespace UnrealBuildTool
{
	/// <summary>
	/// Project files for Wasm: the emsdk's system include paths for code navigation
	/// </summary>
	class WasmProjectGenerator : PlatformProjectGenerator
	{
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
		public override bool HasVisualStudioSupport(VSSettings inVSSettings) => false;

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
			if (!DirectoryReference.Exists(WasmPlatformSDK.GetEmsdkRoot()))
			{
				Logger.LogWarning("No emsdk at {EmsdkRoot}: Wasm projects get no system include paths", WasmPlatformSDK.GetEmsdkRoot());
				return base.GetSystemIncludePaths(inTarget);
			}

			IList<string> paths = WasmPlatformSDK.GetSystemIncludePaths();
			return paths.Count > 0 ? paths : base.GetSystemIncludePaths(inTarget);
		}
	}
}
