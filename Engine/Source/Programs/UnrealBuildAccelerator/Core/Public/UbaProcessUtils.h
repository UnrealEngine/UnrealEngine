// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaPlatform.h"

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
		bool isInSingleQuotes = false;
		bool isInBackslashQuote = false;
		bool isEnd = *arguments == 0;
		CharType currentChar = 0;
		CharType lastChar = 0;
		bool isBackslashOwned = false;

		
		CharType temp[4*1024];

		CharType* argWriteBuffer = temp;
		u64 argBufferSize = sizeof_array(temp);
		auto g = MakeGuard([&]() { if (argWriteBuffer != temp) delete[] argWriteBuffer; });

		for (const CharType* it = arguments; !isEnd; lastChar = currentChar, ++it)
		{
			bool pastEnd = u64(it - arguments) == argumentsLen;
			if (!pastEnd)
				currentChar = *it;
			isEnd = pastEnd || currentChar == 0;
			if (isEnd || currentChar == ' ' || currentChar == '\t' || currentChar == '\n')
			{
				if (isInQuotes || isInSingleQuotes || !isInArg)
					continue;

				const CharType* argIt = argStart;
				const CharType* argEnd = it;

				if ((pastEnd || *argEnd == '\n') && argStart != argEnd && *(argEnd-1) == '\r')
					--argEnd;

				// Check once if this argument might overflow the buffer
				u64 maxArgLen = argEnd - argStart;
				if (maxArgLen + 1 > argBufferSize)
				{
					// This argument is too large for our buffer - allocate exactly what we need
					if (argWriteBuffer != temp)
						delete[] argWriteBuffer;
					argBufferSize = maxArgLen + 16;
					argWriteBuffer = new CharType[argBufferSize];
				}

				CharType* argWriteIt = argWriteBuffer;
				CharType lastChar2 = 0;
				isBackslashOwned = false;
				bool inSingleQ = false;
				bool inDoubleQ = false;
				while (argIt != argEnd)
				{
					// Single quotes: strip markers; content inside is literal (no " or \ processing)
					if (*argIt == '\'' && !inDoubleQ)
					{
						inSingleQ = !inSingleQ;
						lastChar2 = 0;
						++argIt;
						continue;
					}

					// Double quotes: strip markers (with \" escape support); only outside single-quoted regions
					if (*argIt == '\"' && !inSingleQ)
					{
						if (lastChar2 == '\\' && !isBackslashOwned)
							argWriteIt[-1] = '\"';
						lastChar2 = 0;
						inDoubleQ = !inDoubleQ;
						++argIt;
						continue;
					}

					// Backslash pair tracking only outside single-quoted regions
					if (!inSingleQ)
					{
						if (*argIt == '\\' && lastChar2 == '\\')
							isBackslashOwned = !isBackslashOwned;
						else
							isBackslashOwned = false;
					}

					*argWriteIt++ = *argIt;

					lastChar2 = *argIt;
					++argIt;
				}

				if (argWriteBuffer != argWriteIt)
				{
					*argWriteIt = 0;
					argumentFunc(argWriteBuffer, u32(argWriteIt - argWriteBuffer));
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
				else if (currentChar == '\'')
					isInSingleQuotes = true;
				continue;
			}

			// Toggle single-quote mode (only outside double-quoted regions)
			if (*it == '\'' && !isInQuotes)
				isInSingleQuotes = !isInSingleQuotes;

			// Toggle double-quote mode (only outside single-quoted regions)
			if (*it == '\"' && !isInSingleQuotes)
			{
				if (isInQuotes && lastChar == '\\' && (!isBackslashOwned && !isInBackslashQuote))
					continue;

				isInQuotes = !isInQuotes;
				isInBackslashQuote = isInQuotes && lastChar == '\\';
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
}
