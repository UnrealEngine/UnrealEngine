// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildTool.Configuration.CompileWarnings;

namespace UnrealBuildTool
{
	/// <summary>
	/// EpicClang-only C++ warning settings
	/// </summary>
	public partial class CppCompileWarnings
	{
		/// <summary>
		/// All EpicClang Unreal Engine convention warnings (EpicClang -Wunreal-engine).
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[WarningsEpicClangToolChain(null, ["-Wunreal-engine", "-Wno-error=unreal-engine"], ["-Wunreal-engine"])]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel UnrealEngineWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.UnrealEngineWarningLevel, _unrealEngineWarningLevel);
			set => _unrealEngineWarningLevel = value;
		}
		private WarningLevel _unrealEngineWarningLevel;

		/// <summary>
		/// Over-broad module exports: whole-type export, or a member exported needlessly (EpicClang -Wunreal-engine-symbol-export).
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[WarningsEpicClangToolChain(null, ["-Wunreal-engine-symbol-export", "-Wno-error=unreal-engine-symbol-export"], ["-Wunreal-engine-symbol-export"])]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel SymbolExportWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.SymbolExportWarningLevel, _symbolExportWarningLevel);
			set => _symbolExportWarningLevel = value;
		}
		private WarningLevel _symbolExportWarningLevel;

		/// <summary>
		/// Exported reflected type (UCLASS / USTRUCT / UINTERFACE) missing MinimalAPI (EpicClang -Wunreal-engine-minimal-api).
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[WarningsEpicClangToolChain(null, ["-Wunreal-engine-minimal-api", "-Wno-error=unreal-engine-minimal-api"], ["-Wunreal-engine-minimal-api"])]
		[BasicWarningLevelDefault(WarningLevel.Off)]
		public WarningLevel MinimalApiWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.MinimalApiWarningLevel, _minimalApiWarningLevel);
			set => _minimalApiWarningLevel = value;
		}
		private WarningLevel _minimalApiWarningLevel;
	}
}
