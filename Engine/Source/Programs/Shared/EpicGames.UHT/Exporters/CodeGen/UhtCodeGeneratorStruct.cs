// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					builder.Append($"\tstatic_assert(sizeof({noExportStruct.NamespaceExportName}{noExportStruct.SourceName}) < MAX_uint16);\r\n");
					builder.Append($"\tstatic_assert(alignof({noExportStruct.NamespaceExportName}{noExportStruct.SourceName}) < MAX_uint8);\r\n");
				}
			}
			return builder;
		}

		private StringBuilder AppendMirrorsForNoExportStruct(UhtScriptStruct noExportStruct, int tabs)
		{
			builder.Append($"{tabs.Tabs}struct {noExportStruct.SourceName}");
			if (noExportStruct.SuperScriptStruct != null)
			{
				builder.Append($" : public {noExportStruct.SuperScriptStruct.SourceName}");
			}
			builder.Append("\r\n");
			builder.Append($"{tabs.Tabs}{{\r\n");

			// Export the struct's CPP properties
			AppendExportProperties(builder, noExportStruct, tabs + 1);

			builder.Append($"{tabs.Tabs}}};\r\n");

			// The native type of a Verse tuple is a TNativeTuple (verse::tuple), which has the layout of a flat structure of its
			// elements, so the elements (Elem0, Elem1, ...) of the flat mirror have the native offsets.  Since the elements of
			// TNativeTuple aren't named data members, their offsets can't be checked, but its size and alignment are.  The empty
			// tuple (TNativeTuple<>) is an empty structure with a size of one, like the mirror of its struct padding dummy.
			if (noExportStruct.ScriptStructExportFlags.HasAnyFlags(UhtScriptStructExportFlags.VerseTuple) && !noExportStruct.IsEmptyVerseTuple)
			{
				using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
				StringBuilder nativeType = borrow.StringBuilder;
				nativeType.Append("::Verse::TNativeTuple<");
				bool first = true;
				foreach (UhtProperty property in noExportStruct.Properties)
				{
					if (!first)
					{
						nativeType.Append(", ");
					}
					first = false;
					nativeType.Append($"{property.TypeText.ExportMember}");
				}
				nativeType.Append('>');
				builder.Append($"{tabs.Tabs}static_assert(sizeof({noExportStruct.SourceName}) == sizeof({nativeType}), \"The layout of the tuple doesn't match Verse::TNativeTuple\");\r\n");
				builder.Append($"{tabs.Tabs}static_assert(alignof({noExportStruct.SourceName}) == alignof({nativeType}), \"The layout of the tuple doesn't match Verse::TNativeTuple\");\r\n");
			}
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
					builder.Append($"{tabs.Tabs}{property.GetFullDecl(UhtPropertyTextType.ExportMember, false)};\r\n");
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
