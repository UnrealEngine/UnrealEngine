// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// HEADER_UNIT_SKIP - Included through other header

#include "Misc/Char.h"
#if PLATFORM_USE_GENERIC_STRING_IMPLEMENTATION
	#include "GenericPlatform/GenericWidePlatformString.h"
#else
	#include "GenericPlatform/GenericPlatformString.h"
#endif
#include "GenericPlatform/GenericPlatformStricmp.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tchar.h>

/**
* Microsoft specific implementation 
**/

#pragma warning(push)
#pragma warning(disable : 4996) // 'function' was declared deprecated  (needed for the secure string functions)
#pragma warning(disable : 4995) // 'function' was declared deprecated  (needed for the secure string functions)

struct FMicrosoftPlatformString :
#if PLATFORM_USE_GENERIC_STRING_IMPLEMENTATION
	public FGenericWidePlatformString
#else
	public FGenericPlatformString
#endif
{
#if PLATFORM_USE_GENERIC_STRING_IMPLEMENTATION
	using Super = FGenericWidePlatformString;
#else
	using Super = FGenericPlatformString;
#endif

	using FGenericPlatformString::Stricmp;
	using FGenericPlatformString::Strncmp;
	using FGenericPlatformString::Strnicmp;

#if !PLATFORM_USE_GENERIC_STRING_IMPLEMENTATION
	template <typename CharType>
	static CharType* Strupr(CharType* Dest, SIZE_T DestCount)
	{
		for (CharType* Char = Dest; *Char && DestCount > 0; Char++, DestCount--)
		{
			*Char = TChar<CharType>::ToUpper(*Char);
		}
		return Dest;
	}
#endif

	/**
	 * Wide character implementation 
	 **/
	UE_REWRITE static WIDECHAR* Strcpy(WIDECHAR* Dest, const WIDECHAR* Src)
	{
		return (WIDECHAR*)_tcscpy(Dest, Src);
	}

	static inline WIDECHAR* Strncpy(WIDECHAR* Dest, const WIDECHAR* Src, SIZE_T MaxLen)
	{
#if DO_CHECK
		if (UNLIKELY(MaxLen == 0))
		{
			ReportZeroStrncpySize();
		}
#endif

		_tcsncpy(Dest, Src, MaxLen-1);
		Dest[MaxLen-1] = 0;
		return Dest;
	}

	UE_REWRITE static WIDECHAR* Strcat(WIDECHAR* Dest, const WIDECHAR* Src)
	{
		return (WIDECHAR*)_tcscat(Dest, Src);
	}

	static inline WIDECHAR* Strncat(WIDECHAR* Dest, const WIDECHAR* Src, SIZE_T SrcLen)
	{
		// The Microsoft library has _tcscat_s but not a strncat equivalent. strncat takes SrcLen
		// but tcscat_s takes size of the destination string buffer (which must also contain null terminator).
		// We therefore provide our own implementation.
		if (!SrcLen || !*Src)
		{
			return Dest;
		}
		WIDECHAR* NewDest = Dest + Strlen(Dest);
		SIZE_T AppendedCount = 0;
		do
		{
			*NewDest++ = *Src++;
			++AppendedCount;
		} while (AppendedCount < SrcLen && *Src);
		*NewDest = 0;
		return Dest;
	}

	UE_REWRITE static int32 Strcmp( const WIDECHAR* String1, const WIDECHAR* String2 )
	{
		return _tcscmp(String1, String2);
	}

	UE_REWRITE static int32 Strncmp( const WIDECHAR* String1, const WIDECHAR* String2, SIZE_T Count )
	{
		return _tcsncmp( String1, String2, Count );
	}

	UE_REWRITE static int32 Strlen( const WIDECHAR* String )
	{
		return _tcslen( String );
	}

	UE_REWRITE static int32 Strnlen( const WIDECHAR* String, SIZE_T StringSize )
	{
		return _tcsnlen( String, StringSize );
	}

	UE_REWRITE static const WIDECHAR* Strstr( const WIDECHAR* String, const WIDECHAR* Find)
	{
		return _tcsstr( String, Find );
	}

	UE_REWRITE static const WIDECHAR* Strchr( const WIDECHAR* String, WIDECHAR C)
	{
		return _tcschr( String, C ); 
	}

	UE_REWRITE static const WIDECHAR* Strrchr( const WIDECHAR* String, WIDECHAR C)
	{
		return _tcsrchr( String, C ); 
	}

	UE_REWRITE static int32 Atoi(const WIDECHAR* String)
	{
		return _tstoi( String ); 
	}

	UE_REWRITE static int64 Atoi64(const WIDECHAR* String)
	{
		return _tstoi64( String ); 
	}

	UE_REWRITE static float Atof(const WIDECHAR* String)
	{
		return (float)_tstof( String );
	}

	UE_REWRITE static double Atod(const WIDECHAR* String)
	{
		return _tcstod( String, NULL ); 
	}

	UE_REWRITE static int32 Strtoi( const WIDECHAR* Start, WIDECHAR** End, int32 Base ) 
	{
		return _tcstoul( Start, End, Base );
	}

	UE_REWRITE static int64 Strtoi64( const WIDECHAR* Start, WIDECHAR** End, int32 Base ) 
	{
		return _tcstoi64( Start, End, Base ); 
	}

	UE_REWRITE static uint64 Strtoui64( const WIDECHAR* Start, WIDECHAR** End, int32 Base ) 
	{
		return _tcstoui64( Start, End, Base ); 
	}

	UE_REWRITE static WIDECHAR* Strtok(WIDECHAR* StrToken, const WIDECHAR* Delim, WIDECHAR** Context)
	{
		return _tcstok_s(StrToken, Delim, Context);
	}

	/** 
	 * Ansi implementation 
	 **/
	UE_REWRITE static ANSICHAR* Strcpy(ANSICHAR* Dest, const ANSICHAR* Src)
	{
		return (ANSICHAR*)strcpy(Dest, Src);
	}

	static inline ANSICHAR* Strncpy(ANSICHAR* Dest, const ANSICHAR* Src, SIZE_T MaxLen)
	{
#if DO_CHECK
		if (UNLIKELY(MaxLen == 0))
		{
			ReportZeroStrncpySize();
		}
#endif

		strncpy(Dest, Src, MaxLen);
		Dest[MaxLen-1] = 0;
		return Dest;
	}

	UE_REWRITE static ANSICHAR* Strcat(ANSICHAR* Dest, const ANSICHAR* Src)
	{
		return (ANSICHAR*)strcat( Dest, Src );
	}

	UE_REWRITE static ANSICHAR* Strncat(ANSICHAR* Dest, const ANSICHAR* Src, SIZE_T SrcLen)
	{
		return (ANSICHAR*)strncat(Dest, Src, SrcLen);
	}

	UE_REWRITE static int32 Strcmp( const ANSICHAR* String1, const ANSICHAR* String2 )
	{
		return strcmp(String1, String2);
	}

	UE_REWRITE static int32 Strncmp( const ANSICHAR* String1, const ANSICHAR* String2, SIZE_T Count )
	{
		return strncmp( String1, String2, Count );
	}
	
	UE_REWRITE static int32 Strlen( const ANSICHAR* String )
	{
		return strlen( String ); 
	}

	UE_REWRITE static int32 Strnlen( const ANSICHAR* String, SIZE_T StringSize )
	{
		return strnlen( String, StringSize );
	}

	UE_REWRITE static const ANSICHAR* Strstr( const ANSICHAR* String, const ANSICHAR* Find)
	{
		return strstr(String, Find);
	}

	UE_REWRITE static const ANSICHAR* Strchr( const ANSICHAR* String, ANSICHAR C)
	{
		return strchr(String, C);
	}

	UE_REWRITE static const ANSICHAR* Strrchr( const ANSICHAR* String, ANSICHAR C)
	{
		return strrchr(String, C);
	}

	UE_REWRITE static int32 Atoi(const ANSICHAR* String)
	{
		return atoi( String ); 
	}

	UE_REWRITE static int64 Atoi64(const ANSICHAR* String)
	{
		return _strtoi64( String, NULL, 10 ); 
	}

	UE_REWRITE static float Atof(const ANSICHAR* String)
	{
		return (float)atof( String ); 
	}

	UE_REWRITE static double Atod(const ANSICHAR* String)
	{
		return atof( String ); 
	}

	UE_REWRITE static int32 Strtoi( const ANSICHAR* Start, ANSICHAR** End, int32 Base ) 
	{
		return strtol( Start, End, Base ); 
	}

	UE_REWRITE static int64 Strtoi64( const ANSICHAR* Start, ANSICHAR** End, int32 Base ) 
	{
		return _strtoi64( Start, End, Base ); 
	}

	UE_REWRITE static uint64 Strtoui64( const ANSICHAR* Start, ANSICHAR** End, int32 Base ) 
	{
		return _strtoui64( Start, End, Base ); 
	}

	UE_REWRITE static ANSICHAR* Strtok(ANSICHAR* StrToken, const ANSICHAR* Delim, ANSICHAR** Context)
	{
		return strtok_s(StrToken, Delim, Context);
	}

	/**
	 * UCS2CHAR implementation - this is identical to WIDECHAR for Windows platforms
	 */

	UE_REWRITE static int32 Strlen( const UCS2CHAR* String )
	{
		return _tcslen( (const WIDECHAR*)String );
	}

	UE_REWRITE static int32 Strnlen( const UCS2CHAR* String, SIZE_T StringSize )
	{
		return _tcsnlen( (const WIDECHAR*)String, StringSize );
	}

	/**
	 * UTF8CHAR implementation.
	 */
	UE_REWRITE static UTF8CHAR* Strcpy(UTF8CHAR* Dest, const UTF8CHAR* Src)
	{
		return (UTF8CHAR*)Strcpy((ANSICHAR*)Dest, (const ANSICHAR*)Src);
	}

	UE_REWRITE static UTF8CHAR* Strncpy(UTF8CHAR* Dest, const UTF8CHAR* Src, SIZE_T MaxLen)
	{
		return (UTF8CHAR*)Strncpy((ANSICHAR*)Dest, (const ANSICHAR*)Src, MaxLen);
	}

	UE_REWRITE static UTF8CHAR* Strcat(UTF8CHAR* Dest, const UTF8CHAR* Src)
	{
		return (UTF8CHAR*)Strcat((ANSICHAR*)Dest, (const ANSICHAR*)Src);
	}

	UE_REWRITE static UTF8CHAR* Strncat(UTF8CHAR* Dest, const UTF8CHAR* Src, SIZE_T SrcLen)
	{
		return (UTF8CHAR*)Strncat((ANSICHAR*)Dest, (const ANSICHAR*)Src, SrcLen);
	}

	UE_REWRITE static int32 Strcmp(const UTF8CHAR* String1, const UTF8CHAR* String2)
	{
		return Strcmp((const ANSICHAR*)String1, (const ANSICHAR*)String2);
	}

	UE_REWRITE static int32 Strncmp(const UTF8CHAR* String1, const UTF8CHAR* String2, SIZE_T Count)
	{
		return Strncmp((const ANSICHAR*)String1, (const ANSICHAR*)String2, Count);
	}
	
	UE_REWRITE static int32 Strlen(const UTF8CHAR* String)
	{
		return Strlen((const ANSICHAR*)String); 
	}

	UE_REWRITE static int32 Strnlen(const UTF8CHAR* String, SIZE_T StringSize)
	{
		return Strnlen((const ANSICHAR*)String, StringSize);
	}

	UE_REWRITE static const UTF8CHAR* Strstr(const UTF8CHAR* String, const UTF8CHAR* Find)
	{
		return (const UTF8CHAR*)Strstr((const ANSICHAR*)String, (const ANSICHAR*)Find);
	}

	UE_REWRITE static const UTF8CHAR* Strchr(const UTF8CHAR* String, UTF8CHAR C)
	{
		return (const UTF8CHAR*)Strchr((const ANSICHAR*)String, (ANSICHAR)C);
	}

	UE_REWRITE static const UTF8CHAR* Strrchr(const UTF8CHAR* String, UTF8CHAR C)
	{
		return (const UTF8CHAR*)Strrchr((const ANSICHAR*)String, (ANSICHAR)C);
	}

	UE_REWRITE static int32 Atoi(const UTF8CHAR* String)
	{
		return Atoi((const ANSICHAR*)String);
	}

	UE_REWRITE static int64 Atoi64(const UTF8CHAR* String)
	{
		return Atoi64((const ANSICHAR*)String);
	}

	UE_REWRITE static float Atof(const UTF8CHAR* String)
	{
		return Atof((const ANSICHAR*)String);
	}

	UE_REWRITE static double Atod(const UTF8CHAR* String)
	{
		return Atod((const ANSICHAR*)String);
	}

	UE_REWRITE static int32 Strtoi(const UTF8CHAR* Start, UTF8CHAR** End, int32 Base)
	{
		return Strtoi((const ANSICHAR*)Start, (ANSICHAR**)End, Base);
	}

	UE_REWRITE static int64 Strtoi64(const UTF8CHAR* Start, UTF8CHAR** End, int32 Base)
	{
		return Strtoi64((const ANSICHAR*)Start, (ANSICHAR**)End, Base);
	}

	UE_REWRITE static uint64 Strtoui64(const UTF8CHAR* Start, UTF8CHAR** End, int32 Base)
	{
		return Strtoui64((const ANSICHAR*)Start, (ANSICHAR**)End, Base);
	}

	UE_REWRITE static UTF8CHAR* Strtok(UTF8CHAR* StrToken, const UTF8CHAR* Delim, UTF8CHAR** Context)
	{
		return (UTF8CHAR*)Strtok((ANSICHAR*)StrToken, (const ANSICHAR*)Delim, (ANSICHAR**)Context);
	}
};

#pragma warning(pop) // 'function' was was declared deprecated  (needed for the secure string functions)
