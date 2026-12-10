// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"
#include "uLang/Common/Text/Unicode.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseString.h"

namespace verse
{
	namespace Verse
	{
		verse::string Join(TArray<verse::string> const& Strings, verse::string const& Separator)
		{
			verse::string CompoundStr;
			if (Strings.Num() > 0)
			{
				uint64 TotalLength = (uint64)Strings[0].Len() + (Strings.Num() - 1) * (uint64)Separator.Len();
				for (int StrIndex = 1; StrIndex < Strings.Num(); ++StrIndex)
				{
					TotalLength += Strings[StrIndex].Len();
				}
				if (TotalLength > INT32_MAX)
				{
					// The resulting array size would have overflowed an int32 causing a fatal-log in 
					// UE::Core which kills everything. Instead, we'll shunt this to the VM as a runtime 
					// error.
					RAISE_VERSE_RUNTIME_ERROR_CODE(::Verse::ERuntimeDiagnostic::ErrRuntime_InvalidArrayLength);
				}
				CompoundStr.Reset((int32)TotalLength);
				CompoundStr += Strings[0];
				for (int StrIndex = 1; StrIndex < Strings.Num(); ++StrIndex)
				{
					CompoundStr += Separator;
					CompoundStr += Strings[StrIndex];
				}
			}
			return CompoundStr;
		}

		verse::string ToString(verse::char8 Char)
		{
			return verse::string(FUtf8StringView(&Char, 1));
		}

		verse::string ToString(verse::char32 Char)
		{
			return verse::string(StrCast<UTF8CHAR, 4>(&Char, 1));
		}

	} // end namespace Core
}
