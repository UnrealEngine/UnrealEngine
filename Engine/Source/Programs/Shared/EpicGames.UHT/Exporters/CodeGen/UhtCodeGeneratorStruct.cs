// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Exporters.CodeGen;

static class UhtCodeGeneratorStruct
{

	extension(StringBuilder builder)
	{
		public StringBuilder AppendMirrorsForNoExportStructs(UhtStruct structObj, int tabs, bool includeStructSizeCheck)
		{

			List<UhtScriptStruct> noExportStructs = FindNoExportStructs(structObj);
			foreach (UhtScriptStruct noExportStruct in noExportStructs)
			{
				builder.AppendMirrorsForNoExportStruct(noExportStruct, tabs);
				if (includeStructSizeCheck)
				{
					builder.Append("\tstatic_assert(sizeof(").Append(noExportStruct.NamespaceExportName).Append(noExportStruct.SourceName).Append(") < MAX_uint16);\r\n");
					builder.Append("\tstatic_assert(alignof(").Append(noExportStruct.NamespaceExportName).Append(noExportStruct.SourceName).Append(") < MAX_uint8);\r\n");
				}
			}
			return builder;
		}

		private StringBuilder AppendMirrorsForNoExportStruct(UhtScriptStruct noExportStruct, int tabs)
		{
			// The native type of a Verse tuple is a TNativeTuple (verse::tuple), which nests the remaining elements in a
			// Rest member.  A flat mirror wouldn't match its layout, so the native type is used instead.  The offsets of
			// the elements use their paths in the nested tuple (see UhtProperty.OffsetMemberDesignator).
			// The empty tuple (TNativeTuple<>) is an empty structure with a size of one.  Its only property is the struct
			// padding dummy, so the flat mirror below has the same layout.
			if (noExportStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VerseTuple) && !noExportStruct.IsEmptyVerseTuple)
			{
				builder.Append($"{tabs.Tabs}using {noExportStruct.SourceName} = ::Verse::TNativeTuple<");
				bool first = true;
				foreach (UhtProperty property in noExportStruct.Properties)
				{
					if (!first)
					{
						builder.Append(", ");
					}
					first = false;
					builder.AppendPropertyText(property, UhtPropertyTextType.ExportMember);
				}
				builder.Append(">;\r\n");
				builder.Append("\r\n");
				return builder;
			}

			builder.Append($"{tabs.Tabs}struct {noExportStruct.SourceName}");
			if (noExportStruct.SuperScriptStruct != null)
			{
				builder.Append(" : public ").Append(noExportStruct.SuperScriptStruct.SourceName);
			}
			builder.Append("\r\n");
			builder.Append($"{tabs.Tabs}{{\r\n");

			// Export the struct's CPP properties
			AppendExportProperties(builder, noExportStruct, tabs + 1);

			builder.Append($"{tabs.Tabs}}};\r\n");
			builder.Append("\r\n");
			return builder;
		}

		private StringBuilder AppendExportProperties(UhtScriptStruct scriptStruct, int tabs)
		{
			using (UhtPreprocessorConditionalBlock emitter = new(builder, UhtDefineScope.None))
			{
				foreach (UhtProperty property in scriptStruct.Properties)
				{
					emitter.Set(property.DefineScope);
					builder.Append($"{tabs.Tabs}").AppendFullDecl(property, UhtPropertyTextType.ExportMember, false).Append(";\r\n");
				}
			}
			return builder;
		}
	}

	private static void FindNoExportStructsRecursive(UhtStruct structObj, List<UhtScriptStruct> outScriptStructs)
	{
		for (UhtStruct? current = structObj; current != null; current = current.SuperStruct)
		{
			// Is isn't true for noexport structs
			if (current is UhtScriptStruct scriptStruct)
			{
				if (scriptStruct.ScriptStructFlags.HasAnyFlags(EStructFlags.Native))
				{
					break;
				}

				// these are a special cases that already exists and if wrong if exported naively
				if (!scriptStruct.IsAlwaysAccessible)
				{
					outScriptStructs.Remove(scriptStruct);
					outScriptStructs.Add(scriptStruct);
				}
			}

			foreach (UhtProperty property in current.Properties)
			{
				foreach (UhtType referenceType in property.EnumerateReferencedTypes())
				{
					if (referenceType is UhtScriptStruct propertyScriptStruct)
					{
						FindNoExportStructsRecursive(propertyScriptStruct, outScriptStructs);
					}
				}
			}
		}
	}

	/// <summary>
	/// Collect a reversed list of all no export structs
	/// </summary>
	/// <returns>The collection of structs</returns>
	private static List<UhtScriptStruct> FindNoExportStructs(UhtStruct structObj)
	{
		List<UhtScriptStruct> outScriptStructs = [];
		FindNoExportStructsRecursive(structObj, outScriptStructs);
		outScriptStructs.Reverse();
		return outScriptStructs;
	}
}
