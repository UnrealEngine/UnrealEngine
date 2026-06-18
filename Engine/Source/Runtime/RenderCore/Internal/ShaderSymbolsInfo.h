// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UnrealTemplate.h"

// Parsing for the ShaderSymbols.info manifest written by FShaderSymbolExport.
//
// Each line is "<FileName> <DebugInfo>", where FileName is the symbol file name (including its
// extension) and DebugInfo is the shader's debug group path. FileName is exactly the name used to
// build the symbol's DDC cache key (see ShaderSymbolsCache.h), so consumers can re-derive the key
// from the manifest alone.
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

	/**
	 * Split a single manifest line into its file name and debug info at the first space.
	 * Returns false (and leaves Out untouched) for lines with no space, so blank and malformed lines are skipped.
	 */
	inline bool SplitShaderSymbolInfoLine(FStringView Line, FShaderSymbolInfoEntry& Out)
	{
		int32 SpaceIndex = INDEX_NONE;
		if (!Line.FindChar(TEXT(' '), SpaceIndex))
		{
			return false;
		}

		Out.FileName = FString(Line.Left(SpaceIndex));
		Out.DebugInfo = FString(Line.RightChop(SpaceIndex + 1));
		return true;
	}

	/** Parse the full contents of a ShaderSymbols.info manifest into entries, skipping unparseable lines. */
	inline void ParseShaderSymbolsInfo(FStringView Contents, TArray<FShaderSymbolInfoEntry>& Out)
	{
		const int32 Length = Contents.Len();
		int32 LineStart = 0;
		for (int32 Index = 0; Index <= Length; ++Index)
		{
			if (Index == Length || Contents[Index] == TEXT('\n'))
			{
				FStringView Line = Contents.Mid(LineStart, Index - LineStart);

				// Tolerate Windows CRLF endings.
				if (!Line.IsEmpty() && Line[Line.Len() - 1] == TEXT('\r'))
				{
					Line.LeftChopInline(1);
				}

				FShaderSymbolInfoEntry Entry;
				if (SplitShaderSymbolInfoLine(Line, Entry))
				{
					Out.Add(MoveTemp(Entry));
				}

				LineStart = Index + 1;
			}
		}
	}
}
