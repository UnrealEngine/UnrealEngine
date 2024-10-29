// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBinaryReaderWriter.h"
#include "UbaPlatform.h"
#include "UbaStringBuffer.h"
#include <oodle2.h>

namespace uba
{
	// func is void(const CharType* arg, u32 strArg)
	template<typename CharType, typename Func>
	bool ParseArguments(const CharType* arguments, u64 argumentsLen, const Func& argumentFunc)
	{
		if (argumentsLen == 0)
			return true;

		const CharType* argStart = arguments;
		bool isInArg = false;
		bool isInQuotes = false;
		bool isEnd = *arguments == 0;
		CharType currentChar = 0;
		CharType lastChar = 0;
		bool isBackslashOwned = false;
		for (const CharType* it = arguments; !isEnd; lastChar = currentChar, ++it)
		{
			bool pastEnd = u64(it - arguments) == argumentsLen;
			if (!pastEnd)
				currentChar = *it;
			isEnd = pastEnd || currentChar == 0;
			if (isEnd || currentChar == ' ' || currentChar == '\t' || currentChar == '\n')
			{
				if (isInQuotes || !isInArg)
					continue;

				const CharType* argIt = argStart;
				const CharType* argEnd = it;

				if ((pastEnd || *argEnd == '\n') && argStart != argEnd && *(argEnd-1) == '\r')
					--argEnd;

				CharType arg[16*1024];
				CharType* argWrite = arg;
				CharType lastChar2 = 0;
				isBackslashOwned = false;
				while (argIt != argEnd)
				{
					if (*argIt == '\"')
					{
						if (lastChar2 == '\\' && !isBackslashOwned)
							argWrite[-1] = '\"';
						lastChar2 = 0;
						++argIt;
						continue;
					}

					if (*argIt == '\\' && lastChar2 == '\\')
						isBackslashOwned = !isBackslashOwned;
					else
						isBackslashOwned = false;

					*argWrite++ = *argIt;
					lastChar2 = *argIt;
					++argIt;
				}

				if (arg != argWrite)
				{
					*argWrite = 0;
					argumentFunc(arg, u32(argWrite - arg));
				}
				isInArg = false;
				isBackslashOwned = false;
				continue;
			}

			if (!isInArg)
			{
				isInArg = true;
				argStart = it;
				if (currentChar == '\"')
					isInQuotes = true;
				continue;
			}

			if (*it == '\"')
			{
				if (isInQuotes && lastChar == '\\' && !isBackslashOwned)
					continue;

				isInQuotes = !isInQuotes;
			}

			if (*it == '\\' && lastChar == '\\')
				isBackslashOwned = !isBackslashOwned;
			else
				isBackslashOwned = false;
		}
		return true;
	}

	template<typename Func>
	bool ParseArguments(const tchar* arguments, const Func& argumentFunc)
	{
		return ParseArguments(arguments, TStrlen(arguments), argumentFunc);
	}

	inline void WriteLongString(BinaryWriter& writer, const StringView& str)
	{
		if (str.count < 10000)
		{
			writer.WriteBool(true);
			writer.WriteString(str);
			return;
		}
			
		writer.WriteBool(false);
		u32 uncompressedSize = str.count * sizeof(tchar);
		u64 needed = (u64)OodleLZ_GetCompressedBufferSizeNeeded(OodleLZ_Compressor_Kraken, uncompressedSize);
		Vector<u8> mem;
		mem.resize(needed);
		u64 compressedSize = OodleLZ_Compress(OodleLZ_Compressor_Kraken, str.data, (OO_SINTa)uncompressedSize, mem.data(), OodleLZ_CompressionLevel_Normal);
		UBA_ASSERT(compressedSize != OODLELZ_FAILED);
		writer.Write7BitEncoded(str.count);
		writer.Write7BitEncoded(compressedSize);
		writer.WriteBytes(mem.data(), compressedSize);
	}

	inline TString ReadLongString(BinaryReader& reader)
	{
		if (reader.ReadBool())
			return reader.ReadString();

		u64 stringLength = reader.Read7BitEncoded();
		u64 uncompressedSize = stringLength * sizeof(tchar);
		u64 compressedSize = reader.Read7BitEncoded();
		TString str;
		str.resize(stringLength);
		OO_SINTa decompLen = OodleLZ_Decompress(reader.GetPositionData(), (OO_SINTa)compressedSize, str.data(), (OO_SINTa)uncompressedSize);
		UBA_ASSERT(decompLen == (OO_SINTa)uncompressedSize);(void)decompLen;
		reader.Skip(compressedSize);
		return str;
	}
}
