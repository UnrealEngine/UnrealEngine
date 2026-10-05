// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtCodeGeneratorEnum
{
	extension (StringBuilder builder)
	{
		public StringBuilder AppendEnumDecl(UhtModule module, UhtEnum enumObj)
		{
#pragma warning disable CA1308 // Normalize strings to uppercase
			string underlyingType = enumObj.UnderlyingType.ToString().ToLowerInvariant();
#pragma warning restore CA1308 // Normalize strings to uppercase

			// Export FOREACH macro
			builder.Append("#define FOREACH_ENUM_").Append(enumObj.EngineName.ToUpperInvariant()).Append("(op) ");
			bool hasExistingMax = EnumHasExistingMax(enumObj);
			long maxEnumValue = hasExistingMax ? GetMaxEnumValue(enumObj) : 0;
			foreach (UhtEnumValue enumValue in enumObj.EnumValues)
			{
				if (!hasExistingMax || enumValue.Value != maxEnumValue)
				{
					builder.Append("\\\r\n\top(").Append(enumValue.Name).Append(") ");
				}
			}
			builder.Append("\r\n");

			if (enumObj.CppForm == UhtEnumCppForm.EnumClass)
			{
				builder.Append("\r\n");
				enumObj.Namespace.AppendSingleLine(builder, builder =>
				{
					builder.Append("enum class ").Append(enumObj.CppType);
					if (enumObj.UnderlyingType != UhtEnumUnderlyingType.Unspecified)
					{
						builder.Append($" : {underlyingType}");
					}
					builder.Append(';');
				});

				// Add TIsUEnumClass type traits
				builder.Append("template<> struct TIsUEnumClass<").Append(enumObj.Namespace.FullSourceName).Append(enumObj.CppType).Append("> { enum { Value = true }; };\r\n");
			}
			else if (enumObj.CppForm == UhtEnumCppForm.Regular && enumObj.UnderlyingType != UhtEnumUnderlyingType.Unspecified)
			{
				builder.Append("\r\n");
				enumObj.Namespace.AppendSingleLine(builder, builder =>
				{
					builder.Append($"enum {enumObj.CppType} : {underlyingType};");
				});
			}
			else if (enumObj.CppForm == UhtEnumCppForm.Namespaced && enumObj.UnderlyingType != UhtEnumUnderlyingType.Unspecified)
			{
				string[] splitName = enumObj.CppType.Split("::");
				builder.Append("\r\n");
				builder.Append("namespace ").Append(enumObj.Namespace.FullSourceName).Append(splitName[0]).Append(" { enum ").Append(splitName[1]);
				builder.Append($" : {underlyingType}");
				builder.Append("; }\r\n");
			}

			if (enumObj.CppForm == UhtEnumCppForm.EnumClass || enumObj.UnderlyingType != UhtEnumUnderlyingType.Unspecified)
			{
				// Forward declare the StaticEnum<> specialization for enum classes
				if (module.Module.AlwaysExportEnums || enumObj.EnumExportFlags.HasAnyFlags(UhtEnumExportFlags.MinimalAPI))
				{
					builder.Append("template<> UE_NODEBUG ").Append(module.NonAttributedApi).Append("UEnum* StaticEnum<").Append(enumObj.Namespace.FullSourceName).Append(enumObj.CppType).Append(">();\r\n");
				}
				else
				{
					builder.Append("template<> UE_NODEBUG ").Append("UEnum* StaticEnum<").Append(enumObj.Namespace.FullSourceName).Append(enumObj.CppType).Append(">();\r\n");
				}
			}

			// Verse declarations
			if (enumObj.IsVerseField)
			{
				builder.Append("V_DECLARE_IMPORTED_ENUM(").Append(module.Api.TrimEnd()).Append(", ").Append(enumObj.SourceName).Append(");\r\n");
			}
			return builder;
		}

		public StringBuilder AppendEnumDef(UhtObjectLinker linker, UhtEnum enumObj)
		{
			string registrationName = $"ZRIE_{enumObj.SourceName}";
			UhtSession session = linker.Session;
			UhtModule module = linker.Module;

			using UhtStaticsEmitter statics = new(builder, enumObj);

			string enumDisplayNameFn = enumObj.MetaData.GetValueOrDefault(UhtNames.EnumDisplayNameFn);
			if (enumDisplayNameFn.Length == 0)
			{
				enumDisplayNameFn = "nullptr";
			}

			// If we don't have a zero 0 then we emit a static assert to verify we have one
			if (!enumObj.IsValidEnumValue(0) && enumObj.MetaData.ContainsKey(UhtNames.BlueprintType))
			{
				bool hasUnparsedValue = enumObj.EnumValues.Exists(x => x.Value == -1);
				if (hasUnparsedValue)
				{
					UhtFirstAppend firstAppend = new(builder);
					builder.Append("static_assert(");
					foreach (UhtEnumValue value in enumObj.EnumValues)
					{
						if (value.Value == -1)
						{
							firstAppend.AppendNotFirst("||");
							builder.Append("!int64(").Append(value.Name).Append(')');
						}
					}
					builder.Append(", \"'").Append(enumObj.SourceName).Append("' does not have a 0 entry!(This is a problem when the enum is initialized by default)\");\r\n");
				}
			}
			if (module.Module.AlwaysExportEnums)
			{
				builder.Append("template<> ").Append(module.NonAttributedApi).Append("UEnum* StaticEnum<").Append(enumObj.Namespace.FullSourceName).Append(enumObj.CppType).Append(">()\r\n");
			}
			else
			{
				builder.Append("template<> ").Append("UEnum* StaticEnum<").Append(enumObj.Namespace.FullSourceName).Append(enumObj.CppType).Append(">()\r\n");
			}
			builder.Append("{\r\n");
			builder.AppendConstInitBlock(session, () =>
			{
				builder.Append($"\treturn {linker.ConstInitSingletonRef(enumObj)};\r\n");
			});

			builder.AppendParamsBlock(session, () =>
			{
				builder.Append($"\treturn {enumObj.RegisteredSingletonName}(ETypeConstructPhase::Outer);\r\n");
			});
			builder.Append("}\r\n");

			if (enumObj.IsVerseField)
			{
				builder.Append($"V_DEFINE_IMPORTED_ENUM({module.Api.TrimEnd()}, \"").AppendVerseUEPackageName(enumObj).Append("\", \"").Append(enumObj.GetVerseScopeAndName(UhtVerseNameMode.UnqualifiedWithSlashes)).Append($"\", {enumObj.SourceName});\r\n");
			}

			// Everything from this point on will be part of the definition hash
			int hashCodeBlockStart = builder.Length;

			// Statics declaration
			string? enumeratorNamesArray = null;
			string? enumeratorValuesArray = null;
			string enumFlags = enumObj.EnumFlags.HasAnyFlags(EEnumFlags.Flags) ? "EEnumFlags::Flags" : "EEnumFlags::None";
			bool hasEnumValues = enumObj.EnumValues.Count != 0 || enumObj.GeneratedMaxName is not null;
			{
				builder.Append("struct UHT_STATICS\r\n");
				builder.Append("{\r\n");
				builder.AppendConditionalMetaData(enumObj, UhtNames.TypeId, null, new(), 1);

				// Enumerators
				if (hasEnumValues)
				{
					enumeratorNamesArray = "EnumeratorNamesUTF8";
					enumeratorValuesArray = "EnumeratorValues";

					if (enumObj.GeneratedMaxValue is not null)
					{
						builder.Append("\tstatic inline constexpr int64 GeneratedMaxValue = ").Append(enumObj.GeneratedMaxValue).Append(";\r\n");
					}
					else if (enumObj.GeneratedMaxName is not null)
					{
						// Use helper function to generate max value if UHT couldn't parse all values
						builder.Append("\tstatic inline constexpr int64 GeneratedMaxValue = UEnum::CalculateMaxEnumValue({\r\n")
							.AppendEach(enumObj.EnumValues, (builder, value) => builder.Append($"\t\t(int64){enumObj.Namespace.FullSourceName}{value.Name},\r\n"))
							.Append("\t\t(int64)0\r\n") // Emit 0 to handle empty enumerations and avoid skipping the last comma in the loop above 
							.Append($"\t}}, {enumFlags});\r\n");
					}

					builder.AppendConstInitBlock(session, () =>
					{
						builder.Append("\tstatic constexpr const UTF8CHAR* EnumeratorNamesUTF8[]= {\r\n");
						int enumIndex = 0;
						foreach (UhtEnumValue value in enumObj.EnumValues)
						{
							string keyName = GetEnumValueName(enumObj, enumIndex, value);
							builder.Append($"\t\tUTF8TEXT({keyName.Utf8Literal}),\r\n");
							++enumIndex;
						}
						if (enumObj.GeneratedMaxName is not null)
						{
							builder.Append($"\t\tUTF8TEXT({enumObj.GeneratedMaxName.Utf8Literal}),\r\n");
						}
						builder.Append("\t};\r\n");

						builder.Append("\tstatic inline UE_CONSTINIT_UOBJECT_DECL int64 EnumeratorValues[]= {\r\n")
							.AppendEach(enumObj.EnumValues, (builder, value) => builder.Append($"\t\t(int64){enumObj.Namespace.FullSourceName}{value.Name},\r\n"));
						if (enumObj.GeneratedMaxName is not null)
						{
							builder.Append("\t\tGeneratedMaxValue,\r\n");
						}
						builder.Append("\t};\r\n");
					});

					builder.AppendParamsBlock(session, () =>
					{
						builder.Append("\tstatic constexpr UECodeGen_Private::FEnumeratorParam Enumerators[] = {\r\n");
						int enumIndex = 0;
						foreach (UhtEnumValue value in enumObj.EnumValues)
						{
							string keyName = GetEnumValueName(enumObj, enumIndex, value);
							builder.Append($"\t\t{{ {keyName.Utf8Literal}, (int64){enumObj.Namespace.FullSourceName}{value.Name} }},\r\n");
							++enumIndex;
						}
						if (enumObj.GeneratedMaxName is not null)
						{
							builder.Append($"\t\t{{ {enumObj.GeneratedMaxName.Utf8Literal}, GeneratedMaxValue }},\r\n");
						}
						builder.Append("\t};\r\n");
					});
				}

				builder.AppendParamsBlock(session, () =>
				{
					builder.Append($"\tstatic const UECodeGen_Private::{enumObj.ParamsType} EnumParams;\r\n");
				});

				if (enumObj.IsVerseField)
				{
					builder.AppendVniTypeDesc(enumObj);
				}

				builder.Append($"}}; // struct UHT_STATICS \r\n");
			}

			// Statics definition
			{
				builder.AppendConstInitBlock(session, () =>
				{
					builder.Append($"UE_CONSTINIT_UOBJECT_DECL TNoDestroy<U{enumObj.EngineClassName}> {enumObj.ConstInitSingletonName}{{NoDestroyConstEval,\r\n");
					builder.AppendConstInitObjectParams(enumObj, linker, 1);
					builder.Append("\tUE::CodeGen::ConstInit::FUFieldParams{},\r\n");
					builder.Append("\tUE::CodeGen::ConstInit::FEnumParams{\r\n");
					// This seems wrong, but at the moment, verse enumerations use the engine name and not the cpp type as the generated cpp type
					builder.Append($"\t\t.CppTypeStaticUTF8 = UTF8TEXT({(enumObj.IsVerseField ? enumObj.EngineName.Utf8Literal : enumObj.CppType.Utf8Literal)}),\r\n");
					builder.Append(enumeratorNamesArray is null ? null : $"\t\t.StaticNamesUTF8 = MakeArrayView(UHT_STATICS::{enumeratorNamesArray}),\r\n");
					builder.Append(enumeratorValuesArray is null ? null : $"\t\t.EnumValues = MakeArrayView(UHT_STATICS::{enumeratorValuesArray}),\r\n");
					builder.Append($"\t\t.CppForm = (uint8)UEnum::ECppForm::{enumObj.CppForm.ToString()},\r\n");
					builder.Append($"\t\t.UnderlyingType = (uint8){GetUEnumEnumUnderlyingType(enumObj.UnderlyingType)},\r\n");
					builder.Append($"\t\t.EnumFlags = {(enumObj.EnumFlags.HasAnyFlags(EEnumFlags.Flags) ? "EEnumFlags::Flags" : "EEnumFlags::None")},\r\n");
					builder.Append($"\t\t.DisplayNameFn = {enumDisplayNameFn},\r\n");
					builder.Append("\t\tIF_WITH_METADATA(.MetaData = ").AppendMetaDataArrayView(enumObj.MetaData, UhtNames.StaticsTypeId, 0, ",)\r\n");
					builder.Append("\t},");
					if (enumObj.IsVerseField)
					{
						builder.Append("\tUE::CodeGen::ConstInit::FVerseEnumParams{\r\n")
							.Append("\t\t.QualifiedName = UTF8TEXT(\"").AppendVerseScopeAndName(enumObj, UhtVerseNameMode.QualifiedWithSlashes).Append("\"),\r\n")
							.Append("\t\t.NativeTypeDesc = &UHT_STATICS::NativeTypeDesc,\r\n")
							.Append("\t},\r\n");
					}
					builder.Append("};\r\n");
				});

				builder.AppendParamsBlock(session, () =>
				{
					builder.Append($"const UECodeGen_Private::{enumObj.ParamsType} UHT_STATICS::EnumParams = {{\r\n");
					if (enumObj.IsVerseField)
					{
						builder.Append("\t{\r\n");
					}
					builder.Append($"\t(FTypeConstructFunc*){enumObj.Package.RegisteredSingletonName},\r\n");
					builder.Append($"\t{enumDisplayNameFn},\r\n");
					builder.Append($"\t{enumObj.EngineName.Utf8Literal},\r\n");
					// This seems wrong, but at the moment, verse enumerations use the engine name and not the cpp type as the generated cpp type
					builder.Append($"\t{(enumObj.IsVerseField ? enumObj.EngineName.Utf8Literal : enumObj.CppType.Utf8Literal)},\r\n");
					if (hasEnumValues)
					{
						builder.Append("\tUHT_STATICS::Enumerators,\r\n");
						builder.Append('\t').Append(enumObj.ObjectFlags).Append(",\r\n");
						builder.Append("\tUE_ARRAY_COUNT(UHT_STATICS::Enumerators),\r\n");
					}
					else
					{
						builder.Append('\t').Append("nullptr,\r\n");
						builder.Append('\t').Append(enumObj.ObjectFlags).Append(",\r\n");
						builder.Append("\t0,\r\n");
					}
					builder.Append('\t').Append(enumObj.EnumFlags.HasAnyFlags(EEnumFlags.Flags) ? "EEnumFlags::Flags" : "EEnumFlags::None").Append(",\r\n");
					builder.Append("\t(uint8)UEnum::ECppForm::").Append(enumObj.CppForm.ToString()).Append(",\r\n");
					builder.Append("\t(uint8)").Append(GetUEnumEnumUnderlyingType(enumObj.UnderlyingType)).Append(",\r\n");
					builder.Append('\t').AppendMetaDataParams(enumObj, UhtNames.StaticsTypeId).Append("\r\n");
					if (enumObj.IsVerseField)
					{
						builder.Append("\t},\r\n");
						builder.Append("\t\"").AppendVerseScopeAndName(enumObj, UhtVerseNameMode.QualifiedWithSlashes).Append("\",\r\n");
						builder.Append("\t&UHT_STATICS::NativeTypeDesc,\r\n");
					}
					builder.Append("};\r\n");
				});
			}

			// Registration singleton
			builder.AppendParamsBlock(session, () =>
			{
				builder.Append("static FEnumRegistrationInfo ").Append(registrationName).Append(";\r\n");
				builder.Append($"UEnum* {enumObj.RegisteredSingletonName}(ETypeConstructPhase Phase)\r\n");
				builder.Append("{\r\n");

				builder.Append("\tif (Phase == ETypeConstructPhase::Outer)\r\n");
				builder.Append("\t{\r\n");
				builder.Append("\t\tif (!").Append(registrationName).Append(".OuterSingleton)\r\n");
				builder.Append("\t\t{\r\n");
				builder.Append($"\t\t\t{registrationName}.OuterSingleton = GetStaticEnum({enumObj.RegisteredSingletonName}, (UObject*){enumObj.Package.RegisteredSingletonName}(ETypeConstructPhase::Outer), TEXT(\"{enumObj.SourceName}\"));\r\n");
				builder.Append("\t\t}\r\n");
				builder.Append("\t\treturn ").Append(registrationName).Append(".OuterSingleton;\r\n");
				builder.Append("\t}\r\n");

				builder.Append("\tif (!").Append(registrationName).Append(".InnerSingleton)\r\n");
				builder.Append("\t{\r\n");
				if (enumObj.IsVerseField)
				{
					builder.Append("\t\tVerse::CodeGen::Private::ConstructUVerseEnum(").Append(registrationName).Append(".InnerSingleton, UHT_STATICS::EnumParams);\r\n");
				}
				else
				{
					builder.Append("\t\tUECodeGen_Private::ConstructUEnum(").Append(registrationName).Append(".InnerSingleton, UHT_STATICS::EnumParams);\r\n");
				}
				builder.Append("\t}\r\n");
				builder.Append("\treturn ").Append(registrationName).Append(".InnerSingleton;\r\n");
				builder.Append("}\r\n");
			});

			{
				using UhtRentedPoolBuffer<char> borrowBuffer = builder.RentPoolBuffer(hashCodeBlockStart, builder.Length - hashCodeBlockStart);
				linker.TypeInfo.Objects[enumObj.ObjectTypeIndex].Hash = IoHash.Compute<char>(borrowBuffer.Buffer.Memory.Span);
			}
			return builder;
		}

		private static string GetEnumValueName(UhtEnum enumObj, int enumIndex, UhtEnumValue enumValue)
		{
			if (!enumObj.MetaData.TryGetValue("OverrideName", enumIndex, out string? keyName))
			{
				if (enumObj.IsVerseField)
				{
					// This seems wrong, but at the moment, verse enumerations use the engine name and not the cpp type as the generated cpp type
					keyName = $"{enumObj.EngineName}{enumValue.Name[enumObj.SourceName.Length..]}";
				}
				else
				{
					keyName = enumValue.Name;
				}
			}
			return keyName;
		}
	}

	#region Enum helper methods
	private static bool IsFullEnumName(string inEnumName)
	{
		return inEnumName.Contains("::", StringComparison.Ordinal);
	}

	private static StringView GenerateEnumPrefix(UhtEnum enumObj)
	{
		StringView prefix = new();
		if (enumObj.EnumValues.Count > 0)
		{
			prefix = enumObj.EnumValues[0].Name;

			// For each item in the enumeration, trim the prefix as much as necessary to keep it a prefix.
			// This ensures that once all items have been processed, a common prefix will have been constructed.
			// This will be the longest common prefix since as little as possible is trimmed at each step.
			for (int nameIdx = 1; nameIdx < enumObj.EnumValues.Count; ++nameIdx)
			{
				StringView enumItemName = enumObj.EnumValues[nameIdx].Name;

				// Find the length of the longest common prefix of Prefix and EnumItemName.
				int prefixIdx = 0;
				while (prefixIdx < prefix.Length && prefixIdx < enumItemName.Length && prefix.Span[prefixIdx] == enumItemName.Span[prefixIdx])
				{
					prefixIdx++;
				}

				// Trim the prefix to the length of the common prefix.
				prefix = new StringView(prefix, 0, prefixIdx);
			}

			// Find the index of the rightmost underscore in the prefix.
			int underscoreIdx = prefix.Span.LastIndexOf('_');

			// If an underscore was found, trim the prefix so only the part before the rightmost underscore is included.
			if (underscoreIdx > 0)
			{
				prefix = new StringView(prefix, 0, underscoreIdx);
			}
			else
			{
				// no underscores in the common prefix - this probably indicates that the names
				// for this enum are not using Epic's notation, so just empty the prefix so that
				// the max item will use the full name of the enum
				prefix = new StringView();
			}
		}

		// If no common prefix was found, or if the enum does not contain any entries,
		// use the name of the enumeration instead.
		if (prefix.Length == 0)
		{
			prefix = enumObj.EngineName;
		}
		return prefix;
	}

	private static string GenerateFullEnumName(UhtEnum enumObj, string inEnumName)
	{
		if (enumObj.CppForm == UhtEnumCppForm.Regular || IsFullEnumName(inEnumName))
		{
			return inEnumName;
		}
		return $"{enumObj.EngineName}::{inEnumName}";
	}

	private static bool EnumHasExistingMax(UhtEnum enumObj)
	{
		if (enumObj.GetIndexByName(GenerateFullEnumName(enumObj, "MAX")) != -1)
		{
			return true;
		}

		string maxEnumItem = GenerateFullEnumName(enumObj, GenerateEnumPrefix(enumObj).ToString() + "_MAX");
		if (enumObj.GetIndexByName(maxEnumItem) != -1)
		{
			return true;
		}
		return false;
	}

	private static long GetMaxEnumValue(UhtEnum enumObj)
	{
		if (enumObj.EnumValues.Count == 0)
		{
			return 0;
		}

		long maxValue = enumObj.EnumValues[0].Value;
		for (int i = 1; i < enumObj.EnumValues.Count; ++i)
		{
			long currentValue = enumObj.EnumValues[i].Value;
			if (currentValue > maxValue)
			{
				maxValue = currentValue;
			}
		}

		return maxValue;
	}
	private static string GetUEnumEnumUnderlyingType(UhtEnumUnderlyingType underlyingType)
	{
		switch (underlyingType)
		{
			case UhtEnumUnderlyingType.Int8:
				return "UEnum::EUnderlyingType::int8";
			case UhtEnumUnderlyingType.Int16:
				return "UEnum::EUnderlyingType::int16";
			case UhtEnumUnderlyingType.Int32:
			case UhtEnumUnderlyingType.Int:
			case UhtEnumUnderlyingType.Unspecified:
				return "UEnum::EUnderlyingType::int32";
			case UhtEnumUnderlyingType.Int64:
				return "UEnum::EUnderlyingType::int64";
			case UhtEnumUnderlyingType.Uint8:
				return "UEnum::EUnderlyingType::uint8";
			case UhtEnumUnderlyingType.Uint16:
				return "UEnum::EUnderlyingType::uint16";
			case UhtEnumUnderlyingType.Uint32:
				return "UEnum::EUnderlyingType::uint32";
			case UhtEnumUnderlyingType.Uint64:
				return "UEnum::EUnderlyingType::uint64";
			default:
				throw new UhtIceException("1PH Unexpected underlying enum type: " + underlyingType.ToString());
		}
	}
	#endregion
}
