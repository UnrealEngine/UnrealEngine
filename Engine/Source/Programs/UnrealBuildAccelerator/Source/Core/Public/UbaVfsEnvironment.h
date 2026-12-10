// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UbaStringBuffer.h"

namespace uba
{
	// Reads <vfsLen>:<vfs>:<localLen>:<local>; and returns views into input.
	// Advances input only on success. Mapping policy belongs to the caller.
	inline bool ReadVfsEntry(StringView& input, StringView& vfs, StringView& local)
	{
		u32 pos = 0;
		auto readPath = [&](StringView& path, tchar terminator)
		{
			u64 length = 0;
			u32 begin = pos;
			while (pos < input.count && input[pos] >= '0' && input[pos] <= '9')
			{
				length = length * 10 + u32(input[pos++] - '0');
				if (length > input.count)
					return false;
			}
			if (begin == pos || pos == input.count || input[pos++] != ':' || length >= input.count - pos)
				return false;
			path = input.SubStr(pos, u32(length));
			pos += u32(length);
			return input[pos++] == terminator;
		};

		StringView parsedVfs, parsedLocal;
		if (!readPath(parsedVfs, ':') || !readPath(parsedLocal, ';'))
			return false;
		vfs = parsedVfs;
		local = parsedLocal;
		input = input.Skip(pos);
		return true;
	}
}
