// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UnrealTemplate.h"

// Parsing for the ShaderSymbols.info manifest written by FShaderSymbolExport.
//
// The first line is a header recording the shader format, e.g. "!shaderformat PCD3D_SM6". The body groups
// symbol files by their shared debug string: a line with no leading whitespace is a debug group, and the
// tab-indented lines beneath it are the symbol file names that share it. A file name is exactly the name
// used to build the symbol's DDC cache key (see ShaderSymbolsCache.h), so consumers can re-derive the key,
// and the shader format, from the manifest alone. Parsing expands the groups back into flat entries.
//
// Header-only so it's usable by tools that include RenderCore without linking it.

namespace UE::Shaders::Internal
{
	/** One parsed entry from a ShaderSymbols.info manifest. */
	struct FShaderSymbolInfoEntry
	{
		/** Symbol file name including extension; matches the name hashed into the DDC cache key. */
		FString FileName;

		/** Shader debug group path identifying the source shader and permutation. */
		FString DebugInfo;
	};

	/** Leading tag of the header line that records the shader format, e.g. "!shaderformat PCD3D_SM6". */
	inline constexpr FStringView ShaderSymbolsInfoShaderFormatTag = TEXTVIEW("!shaderformat ");

	/** Indentation that prefixes each symbol file name listed under a debug group. */
	inline constexpr FStringView ShaderSymbolsInfoFileIndent = TEXTVIEW("\t");

	/** Formats the manifest header line (with trailing newline) recording the shader format. */
	inline FString MakeShaderSymbolsInfoHeader(FStringView ShaderFormat)
	{
		return FString(ShaderSymbolsInfoShaderFormatTag) + FString(ShaderFormat) + TEXT("\n");
	}

	/**
	 * Parse the full contents of a ShaderSymbols.info manifest into flat (FileName, DebugInfo) entries,
	 * expanding the grouped on-disk form. When OutShaderFormat is provided, it receives the shader format
	 * from the header line (if present).
	 */
	inline void ParseShaderSymbolsInfo(FStringView Contents, TArray<FShaderSymbolInfoEntry>& Out, FString* OutShaderFormat = nullptr)
	{
		FStringView CurrentDebugInfo;
		const int32 Length = Contents.Len();
		int32 LineStart = 0;
		for (int32 Index = 0; Index <= Length; ++Index)
		{
			if (Index == Length || Contents[Index] == TEXT('\n'))
			{
				FStringView Line = Contents.Mid(LineStart, Index - LineStart);
				LineStart = Index + 1;

				// Tolerate Windows CRLF endings.
				if (!Line.IsEmpty() && Line[Line.Len() - 1] == TEXT('\r'))
				{
					Line.LeftChopInline(1);
				}

				if (Line.IsEmpty())
				{
					continue;
				}

				if (Line[0] == TEXT('!'))
				{
					// Header metadata line.
					if (OutShaderFormat && Line.StartsWith(ShaderSymbolsInfoShaderFormatTag))
					{
						*OutShaderFormat = FString(Line.RightChop(ShaderSymbolsInfoShaderFormatTag.Len()));
						OutShaderFormat->TrimStartAndEndInline();
					}
				}
				else if (Line.StartsWith(ShaderSymbolsInfoFileIndent))
				{
					// Symbol file belonging to the current debug group.
					const FStringView FileName = Line.RightChop(ShaderSymbolsInfoFileIndent.Len());
					if (!FileName.IsEmpty() && !CurrentDebugInfo.IsEmpty())
					{
						Out.Add(FShaderSymbolInfoEntry{ FString(FileName), FString(CurrentDebugInfo) });
					}
				}
				else
				{
					// A new debug group; subsequent indented lines belong to it.
					CurrentDebugInfo = Line;
				}
			}
		}
	}
}
