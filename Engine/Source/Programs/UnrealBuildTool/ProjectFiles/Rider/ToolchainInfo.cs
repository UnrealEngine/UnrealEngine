// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;
using EpicGames.Core;
using Generator.Equals;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool;

[Equatable]
internal sealed partial record ToolchainInfo
{
	public CppStandardVersion CppStandard { get; init; }
	public bool bUseRTTI { get; init; }
	public bool bEnableExceptions { get; init; }
	public bool bIsBuildingLibrary { get; init; }
	public bool bIsBuildingDLL { get; init; }
	public string? Architecture { get; init; }
	public string? Configuration { get; init; }
	public bool bOptimizeCode { get; init; }
	public bool bUseInlining { get; init; }
	public bool bUseUnity { get; init; }
	public bool bCreateDebugInfo { get; init; }
	public MinimumCpuArchitectureX64 MinCpuArchX64 { get; init; }
	public bool bUseDebugCRT { get; init; }
	public bool bUseStaticCRT { get; init; }
	public string? PrecompiledHeaderAction { get; init; }
	public string? PrecompiledHeaderFile { get; init; }
	[SetEquality]
	public ImmutableHashSet<string>? ForceIncludeFiles { get; init; }
	public string? Compiler { get; init; }
	public bool bStrictConformanceMode { get; init; }
	public bool bStrictPreprocessorConformanceMode { get; init; }
	public bool bEnableCoroutines { get; init; }
	public bool bEnableAddressSanitizer { get; init; }
	public bool bUpdatedCPPMacro { get; init; }

	public void WriteDiff(ToolchainInfo? other, JsonWriter writer, ILogger logger)
	{
		if (other is null || CppStandard != other.CppStandard)
		{
			WriteField(writer, nameof(CppStandard), CppStandard, logger);
		}

		if (other is null || bUseRTTI != other.bUseRTTI)
		{
			WriteField(writer, nameof(bUseRTTI), bUseRTTI);
		}

		if (other is null || bEnableExceptions != other.bEnableExceptions)
		{
			WriteField(writer, nameof(bEnableExceptions), bEnableExceptions);
		}

		if (other is null || bIsBuildingLibrary != other.bIsBuildingLibrary)
		{
			WriteField(writer, nameof(bIsBuildingLibrary), bIsBuildingLibrary);
		}

		if (other is null || bIsBuildingDLL != other.bIsBuildingDLL)
		{
			WriteField(writer, nameof(bIsBuildingDLL), bIsBuildingDLL);
		}

		if (other is null || Architecture != other.Architecture)
		{
			WriteField(writer, nameof(Architecture), Architecture);
		}

		if (other is null || Configuration != other.Configuration)
		{
			WriteField(writer, nameof(Configuration), Configuration);
		}

		if (other is null || bOptimizeCode != other.bOptimizeCode)
		{
			WriteField(writer, nameof(bOptimizeCode), bOptimizeCode);
		}

		if (other is null || bUseInlining != other.bUseInlining)
		{
			WriteField(writer, nameof(bUseInlining), bUseInlining);
		}

		if (other is null || bUseUnity != other.bUseUnity)
		{
			WriteField(writer, nameof(bUseUnity), bUseUnity);
		}

		if (other is null || bCreateDebugInfo != other.bCreateDebugInfo)
		{
			WriteField(writer, nameof(bCreateDebugInfo), bCreateDebugInfo);
		}

		if (other is null || MinCpuArchX64 != other.MinCpuArchX64)
		{
			WriteField(writer, nameof(MinCpuArchX64), MinCpuArchX64.ToString());
		}

		if (other is null || bUseDebugCRT != other.bUseDebugCRT)
		{
			WriteField(writer, nameof(bUseDebugCRT), bUseDebugCRT);
		}

		if (other is null || bUseStaticCRT != other.bUseStaticCRT)
		{
			WriteField(writer, nameof(bUseStaticCRT), bUseStaticCRT);
		}

		if (other is null || PrecompiledHeaderAction != other.PrecompiledHeaderAction)
		{
			WriteField(writer, nameof(PrecompiledHeaderAction), PrecompiledHeaderAction);
		}

		if (other is null || PrecompiledHeaderFile != other.PrecompiledHeaderFile)
		{
			WriteField(writer, nameof(PrecompiledHeaderFile), PrecompiledHeaderFile);
		}

		if (other is null || !SetEqualityComparer<string>.Default.Equals(ForceIncludeFiles, other.ForceIncludeFiles))
		{
			WriteField(writer, nameof(ForceIncludeFiles), ForceIncludeFiles ?? []);
		}

		if (other is null || Compiler != other.Compiler)
		{
			WriteField(writer, nameof(Compiler), Compiler);
		}

		if (other is null || bStrictConformanceMode != other.bStrictConformanceMode)
		{
			WriteField(writer, nameof(bStrictConformanceMode), bStrictConformanceMode);
		}

		if (other is null || bStrictPreprocessorConformanceMode != other.bStrictPreprocessorConformanceMode)
		{
			WriteField(writer, nameof(bStrictPreprocessorConformanceMode), bStrictPreprocessorConformanceMode);
		}

		if (other is null || bEnableCoroutines != other.bEnableCoroutines)
		{
			WriteField(writer, nameof(bEnableCoroutines), bEnableCoroutines);
		}

		if (other is null || bEnableAddressSanitizer != other.bEnableAddressSanitizer)
		{
			WriteField(writer, nameof(bEnableAddressSanitizer), bEnableAddressSanitizer);
		}

		if (other is null || bUpdatedCPPMacro != other.bUpdatedCPPMacro)
		{
			WriteField(writer, nameof(bUpdatedCPPMacro), bUpdatedCPPMacro);
		}
	}

	public void WriteAllFields(JsonWriter writer, ILogger logger)
	{
		WriteDiff(null, writer, logger);
	}

	private static void WriteField(JsonWriter writer, string fieldName, bool value)
	{
		writer.WriteValue(fieldName, value);
	}

	private static void WriteField(JsonWriter writer, string fieldName, string? value)
	{
		if (!String.IsNullOrEmpty(value))
		{
			writer.WriteValue(fieldName, value);
		}
	}

	private static void WriteField(JsonWriter writer, string fieldName, CppStandardVersion value, ILogger logger)
	{
		// Do not use version.ToString(). See: https://youtrack.jetbrains.com/issue/RIDER-68030
		switch (value)
		{
			case CppStandardVersion.Cpp20:
				writer.WriteValue(fieldName, "Cpp20");
				break;
			case CppStandardVersion.Cpp23:
				writer.WriteValue(fieldName, "Cpp23");
				break;
			case CppStandardVersion.Cpp26:
				writer.WriteValue(fieldName, "Cpp26");
				break;
			case CppStandardVersion.Latest:
				writer.WriteValue(fieldName, "Latest");
				break;
			default:
				logger.LogError("Unsupported C++ standard type: {Type}", value);
				break;
		}
	}

	private static void WriteField(JsonWriter writer, string fieldName, ImmutableHashSet<string> value)
	{
		if (value.Count != 0)
		{
			writer.WriteStringArrayField(fieldName, value);
		}
	}
}
