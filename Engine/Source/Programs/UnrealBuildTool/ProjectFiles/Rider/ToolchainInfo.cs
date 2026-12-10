// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using EpicGames.Core;
using Generator.Equals;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool;

[Equatable]
internal sealed partial record ToolchainInfo
{
	public CppStandardVersion CppStandard { get; init; }
	public bool UseRTTI { get; init; }
	public bool EnableExceptions { get; init; }
	public bool IsBuildingLibrary { get; init; }
	public bool IsBuildingDLL { get; init; }
	public string? Architecture { get; init; }
	public string? Configuration { get; init; }
	public bool OptimizeCode { get; init; }
	public bool UseInlining { get; init; }
	public bool UseUnity { get; init; }
	public bool CreateDebugInfo { get; init; }
	public MinimumCpuArchitectureX64 MinCpuArchX64 { get; init; }
	public bool UseDebugCRT { get; init; }
	public bool UseStaticCRT { get; init; }
	public string? PrecompiledHeaderAction { get; init; }
	public string? PrecompiledHeaderFile { get; init; }
	[SetEquality]
	public ImmutableHashSet<string>? ForceIncludeFiles { get; init; }
	public string? Compiler { get; init; }
	public bool StrictConformanceMode { get; init; }
	public bool StrictPreprocessorConformanceMode { get; init; }
	public bool EnableCoroutines { get; init; }
	public bool EnableAddressSanitizer { get; init; }
	public bool UpdatedCPPMacro { get; init; }
	/// <summary>
	/// The definitions that the toolchain adds to the compiler arguments, as NAME or NAME=VALUE, in argument order
	/// </summary>
	[OrderedEquality]
	public IReadOnlyList<string>? Definitions { get; init; }
	/// <summary>
	/// The names that the toolchain undefines in the compiler arguments, in argument order
	/// </summary>
	[OrderedEquality]
	public IReadOnlyList<string>? Undefinitions { get; init; }

	// The field names are the keys Rider reads, so they are fixed strings rather than the property names
	public void WriteDiff(ToolchainInfo? other, JsonWriter writer, ILogger logger)
	{
		if (other is null || CppStandard != other.CppStandard)
		{
			WriteField(writer, "CppStandard", CppStandard, logger);
		}

		if (other is null || UseRTTI != other.UseRTTI)
		{
			WriteField(writer, "bUseRTTI", UseRTTI);
		}

		if (other is null || EnableExceptions != other.EnableExceptions)
		{
			WriteField(writer, "bEnableExceptions", EnableExceptions);
		}

		if (other is null || IsBuildingLibrary != other.IsBuildingLibrary)
		{
			WriteField(writer, "bIsBuildingLibrary", IsBuildingLibrary);
		}

		if (other is null || IsBuildingDLL != other.IsBuildingDLL)
		{
			WriteField(writer, "bIsBuildingDLL", IsBuildingDLL);
		}

		if (other is null || Architecture != other.Architecture)
		{
			WriteField(writer, "Architecture", Architecture);
		}

		if (other is null || Configuration != other.Configuration)
		{
			WriteField(writer, "Configuration", Configuration);
		}

		if (other is null || OptimizeCode != other.OptimizeCode)
		{
			WriteField(writer, "bOptimizeCode", OptimizeCode);
		}

		if (other is null || UseInlining != other.UseInlining)
		{
			WriteField(writer, "bUseInlining", UseInlining);
		}

		if (other is null || UseUnity != other.UseUnity)
		{
			WriteField(writer, "bUseUnity", UseUnity);
		}

		if (other is null || CreateDebugInfo != other.CreateDebugInfo)
		{
			WriteField(writer, "bCreateDebugInfo", CreateDebugInfo);
		}

		if (other is null || MinCpuArchX64 != other.MinCpuArchX64)
		{
			WriteField(writer, "MinCpuArchX64", MinCpuArchX64.ToString());
		}

		if (other is null || UseDebugCRT != other.UseDebugCRT)
		{
			WriteField(writer, "bUseDebugCRT", UseDebugCRT);
		}

		if (other is null || UseStaticCRT != other.UseStaticCRT)
		{
			WriteField(writer, "bUseStaticCRT", UseStaticCRT);
		}

		if (other is null || PrecompiledHeaderAction != other.PrecompiledHeaderAction)
		{
			WriteField(writer, "PrecompiledHeaderAction", PrecompiledHeaderAction);
		}

		if (other is null || PrecompiledHeaderFile != other.PrecompiledHeaderFile)
		{
			WriteField(writer, "PrecompiledHeaderFile", PrecompiledHeaderFile);
		}

		if (other is null || !SetEqualityComparer<string>.Default.Equals(ForceIncludeFiles, other.ForceIncludeFiles))
		{
			WriteField(writer, "ForceIncludeFiles", ForceIncludeFiles ?? []);
		}

		if (other is null || Compiler != other.Compiler)
		{
			WriteField(writer, "Compiler", Compiler);
		}

		if (other is null || StrictConformanceMode != other.StrictConformanceMode)
		{
			WriteField(writer, "bStrictConformanceMode", StrictConformanceMode);
		}

		if (other is null || StrictPreprocessorConformanceMode != other.StrictPreprocessorConformanceMode)
		{
			WriteField(writer, "bStrictPreprocessorConformanceMode", StrictPreprocessorConformanceMode);
		}

		if (other is null || EnableCoroutines != other.EnableCoroutines)
		{
			WriteField(writer, "bEnableCoroutines", EnableCoroutines);
		}

		if (other is null || EnableAddressSanitizer != other.EnableAddressSanitizer)
		{
			WriteField(writer, "bEnableAddressSanitizer", EnableAddressSanitizer);
		}

		if (other is null || UpdatedCPPMacro != other.UpdatedCPPMacro)
		{
			WriteField(writer, "bUpdatedCPPMacro", UpdatedCPPMacro);
		}

		WriteListDiff(writer, "Definitions", Definitions, other is null, other?.Definitions);
		WriteListDiff(writer, "Undefinitions", Undefinitions, other is null, other?.Undefinitions);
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

	/// <summary>
	/// Writes a list field: with no other object only when the list has an entry, else whenever it differs in order or content from the other list, an empty list included
	/// </summary>
	/// <param name="writer">The writer</param>
	/// <param name="fieldName">The key of the field</param>
	/// <param name="value">The list, where null counts as empty</param>
	/// <param name="writeAll">Whether there is no other object to compare with</param>
	/// <param name="otherValue">The list of the other object, where null counts as empty</param>
	private static void WriteListDiff(JsonWriter writer, string fieldName, IReadOnlyList<string>? value, bool writeAll, IReadOnlyList<string>? otherValue)
	{
		IReadOnlyList<string> list = value ?? [];
		if (writeAll ? list.Count != 0 : !OrderedEqualityComparer<string>.Default.Equals(list, otherValue ?? []))
		{
			writer.WriteStringArrayField(fieldName, list);
		}
	}
}
