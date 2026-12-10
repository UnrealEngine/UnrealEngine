// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		/// <summary>
		/// A file is included that the module's .adm file does not name a default AutoRTFM mode for, and is not a system header.
		/// This usually means a module dependency is missing from a .Build.cs (EpicClang -Wautortfm-undeclared-default-mode).
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine]
		[WarningsEpicClangToolChain(["-Wno-autortfm-undeclared-default-mode"], ["-Wno-error=autortfm-undeclared-default-mode"], null, [nameof(StandardFilters.AutoRTFMInstrumentationFilter)])]
		[BasicWarningLevelDefault(WarningLevel.Error)]
		public WarningLevel AutoRTFMUndeclaredDefaultModeWarningLevel
		{
			get => ResolveWarning(ParentCppCompileWarnings?.AutoRTFMUndeclaredDefaultModeWarningLevel, _autoRTFMUndeclaredDefaultModeWarningLevel);
			set => _autoRTFMUndeclaredDefaultModeWarningLevel = value;
		}
		private WarningLevel _autoRTFMUndeclaredDefaultModeWarningLevel;
	}
}
