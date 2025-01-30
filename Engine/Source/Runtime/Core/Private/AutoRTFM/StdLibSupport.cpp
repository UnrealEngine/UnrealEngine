// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/AutoRTFM.h"
#include "ContextInlines.h"
#include "Utils.h"

#include <charconv>
#include <functional> // note: introduces additional math overloads
#include "Memcpy.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <float.h>

#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

#if PLATFORM_HAS_ASAN_INCLUDE
#	if defined(__SANITIZE_ADDRESS__)
#		define AUTORTFM_ASAN_ENABLED 1
#	elif defined(__has_feature)
#		if __has_feature(address_sanitizer)
#			define AUTORTFM_ASAN_ENABLED 1
#		endif
#	endif
#endif

#ifndef AUTORTFM_ASAN_ENABLED
#define AUTORTFM_ASAN_ENABLED 0
#endif

#if AUTORTFM_ASAN_ENABLED
#include <sanitizer/asan_interface.h>
#endif

namespace AutoRTFM
{

namespace
{

// A helper that opens a FILE to "/dev/null" on first call to Get()
// and automatically closes the file on static destruction.
class FNullFile
{
public:
    static FILE* Get()
    {
        static FNullFile Instance;
        return Instance.File;
    }

private:
    FNullFile() : File(fopen("/dev/null", "wb")) {}
    ~FNullFile() { fclose(File); }
    FILE* const File;
};

void ThrowErrorFormatContainsPercentN()
{
    UE_LOG(LogAutoRTFM, Warning, TEXT("AutoRTFM does not support format strings containing '%%n'"));
    FContext* Context = FContext::Get();
    Context->AbortByLanguageAndThrow();
}

// Throws an error if the format string contains a '%n'.
static void ThrowIfFormatContainsPercentN(const char* Format)
{
    for (const char* P = Format; *P != '\0'; ++P)
    {
        if (*P == '%')
        {
            switch (*++P)
            {
                case 'n':
                    ThrowErrorFormatContainsPercentN();
                    break;
                case '\0':
                    return;
            }
        }
    }
}

// Throws an error if the format string contains a '%n'.
static void ThrowIfFormatContainsPercentN(const wchar_t* Format)
{
    for (const wchar_t* P = Format; *P != L'\0'; ++P)
    {
        if (*P == L'%')
        {
            switch (*++P)
            {
                case L'n':
                    ThrowErrorFormatContainsPercentN();
                    break;
                case L'\0':
                    return;
            }
        }
    }
}

}

#if AUTORTFM_ASAN_ENABLED
UE_AUTORTFM_REGISTER_SELF_FUNCTION(__asan_addr_is_in_fake_stack);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(__asan_get_current_fake_stack);
#endif

void* RTFM_memcpy(void* Dst, const void* Src, size_t Size) throw()
{
    return Memcpy(Dst, Src, Size, FContext::Get());
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(memcpy);

void* RTFM_memmove(void* Dst, const void* Src, size_t Size) throw()
{
    return Memmove(Dst, Src, Size, FContext::Get());
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(memmove);

void* RTFM_memset(void* Dst, int Value, size_t Size) throw()
{
    return Memset(Dst, Value, Size, FContext::Get());
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(memset);

void* RTFM_malloc(size_t Size) throw()
{
    void* Result = malloc(Size);
	FContext* Context = FContext::Get();
    Context->GetCurrentTransaction()->DeferUntilAbort([Result]
    {
        free(Result);
    });
    Context->DidAllocate(Result, Size);
    return Result;
}

UE_AUTORTFM_REGISTER_OPEN_FUNCTION(malloc);

void* RTFM_calloc(size_t Count, size_t Size) throw()
{
    void* Result = calloc(Count, Size);
	FContext* Context = FContext::Get();
    Context->GetCurrentTransaction()->DeferUntilAbort([Result]
    {
        free(Result);
    });
    Context->DidAllocate(Result, Count * Size);
    return Result;
}

UE_AUTORTFM_REGISTER_OPEN_FUNCTION(calloc);

void RTFM_free(void* Ptr) throw()
{
    if (Ptr)
    {
		FContext* Context = FContext::Get();
        Context->GetCurrentTransaction()->DeferUntilCommit([Ptr]
        {
            free(Ptr);
        });
    }
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(free);

void* RTFM_realloc(void* Ptr, size_t Size) throw()
{
    void* NewObject = RTFM_malloc(Size);
    if (Ptr)
    {
#if defined(__APPLE__)
		const size_t OldSize = malloc_size(Ptr);
#elif defined(_WIN32)
		const size_t OldSize = _msize(Ptr);
#else
		const size_t OldSize = malloc_usable_size(Ptr);
#endif
		FContext* Context = FContext::Get();
        MemcpyToNew(NewObject, Ptr,  FMath::Min(OldSize, Size), Context);
        RTFM_free(Ptr);
    }
    return NewObject;
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(realloc);

char* RTFM_strcpy(char* const Dst, const char* const Src) throw()
{
    const size_t SrcLen = strlen(Src);

	FContext* Context = FContext::Get();
    Context->RecordWrite(Dst, SrcLen + sizeof(char));
    return strcpy(Dst, Src);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(strcpy);

char* RTFM_strncpy(char* const Dst, const char* const Src, const size_t Num) throw()
{
	FContext* Context = FContext::Get();
    Context->RecordWrite(Dst, Num);
    return strncpy(Dst, Src, Num);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(strncpy);

char* RTFM_strcat(char* const Dst, const char* const Src) throw()
{
    const size_t DstLen = strlen(Dst);
    const size_t SrcLen = strlen(Src);

	FContext* Context = FContext::Get();
    Context->RecordWrite(Dst + DstLen, SrcLen + 1);
    return strcat(Dst, Src);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(strcat);

char* RTFM_strncat(char* const Dst, const char* const Src, const size_t Num) throw()
{
    const size_t DstLen = strlen(Dst);

	FContext* Context = FContext::Get();
    Context->RecordWrite(Dst + DstLen, Num + 1);
    return strncat(Dst, Src, Num);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(strncat);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(memcmp);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(strcmp);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(strncmp);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const char* (const char*, int), strchr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const char* (const char*, int), strrchr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const char* (const char*, const char*), strstr);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(strlen);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(atof);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(atoi);

UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const wchar_t* (const wchar_t*, wchar_t), wcschr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(wchar_t* (wchar_t*, wchar_t), wcschr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(wchar_t* (wchar_t*, const wchar_t*), wcsstr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const wchar_t*(const wchar_t*, const wchar_t*), wcsstr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(wchar_t*(wchar_t*, wchar_t), wcsrchr);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(const wchar_t*(const wchar_t*, wchar_t), wcsrchr);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(wcscmp);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(wcslen);

template<typename RETURN, typename CHAR, RETURN FN(const CHAR*, CHAR**)>
RETURN RTFM_StringToFloat(const CHAR* String, CHAR** EndPtr) throw()
{
    if (nullptr != EndPtr)
    {
        AutoRTFM::RecordOpenWrite(EndPtr);
    }
    return FN(String, EndPtr);
}

template<typename RETURN, typename CHAR, RETURN FN(const CHAR*, CHAR**, int)>
RETURN RTFM_StringToInt(const CHAR* String, CHAR** EndPtr, int Radix) throw()
{
    if (nullptr != EndPtr)
    {
        AutoRTFM::RecordOpenWrite(EndPtr);
    }
    return FN(String, EndPtr, Radix);
}

UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtol, (RTFM_StringToInt<long, char, strtol>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtoll, (RTFM_StringToInt<long long, char, strtoll>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtoul, (RTFM_StringToInt<unsigned long, char, strtoul>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtoull, (RTFM_StringToInt<unsigned long long, char, strtoull>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtof, (RTFM_StringToFloat<float, char, strtof>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtod, (RTFM_StringToFloat<double, char, strtod>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstod, (RTFM_StringToFloat<double, wchar_t, wcstod>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstof, (RTFM_StringToFloat<float, wchar_t, wcstof>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstold, (RTFM_StringToFloat<long double, wchar_t, wcstold>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstol, (RTFM_StringToInt<long, wchar_t, wcstol>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstoll, (RTFM_StringToInt<long long, wchar_t, wcstoll>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstoul, (RTFM_StringToInt<unsigned long, wchar_t, wcstoul>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(wcstoull, (RTFM_StringToInt<unsigned long long, wchar_t, wcstoull>));

template<typename T, std::to_chars_result FN(char*, char*, T)>
std::to_chars_result RTFM_ToChars(char* First, char* Last, T Value)
{
    AutoRTFM::RecordOpenWrite(First, Last - First);
    return FN(First, Last, Value);
}

template<typename T, std::to_chars_result FN(char*, char*, T, int)>
std::to_chars_result RTFM_ToChars(char* First, char* Last, T Value, int Base)
{
    AutoRTFM::RecordOpenWrite(First, Last - First);
    return FN(First, Last, Value, Base);
}

template<typename T, std::to_chars_result FN(char*, char*, T, std::chars_format)>
std::to_chars_result RTFM_ToChars(char* First, char* Last, T Value, std::chars_format Format)
{
    AutoRTFM::RecordOpenWrite(First, Last - First);
    return FN(First, Last, Value, Format);
}

template<typename T, std::to_chars_result FN(char*, char*, T, std::chars_format, int Precision)>
std::to_chars_result RTFM_ToChars(char* First, char* Last, T Value, std::chars_format Format, int Precision)
{
    AutoRTFM::RecordOpenWrite(First, Last - First);
    return FN(First, Last, Value, Format, Precision);
}

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, int Value, int Base),
    std::to_chars,
    (RTFM_ToChars<int, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, unsigned int Value, int Base),
    std::to_chars,
    (RTFM_ToChars<unsigned int, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, int8_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<int8_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, uint8_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<uint8_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, int16_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<int16_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, uint16_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<uint16_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, int32_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<int32_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, uint32_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<uint32_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, int64_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<int64_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, uint64_t Value, int Base),
    std::to_chars,
    (RTFM_ToChars<uint64_t, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, float Value),
    std::to_chars,
    (RTFM_ToChars<float, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, float Value, std::chars_format Format),
    std::to_chars,
    (RTFM_ToChars<float, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, float Value, std::chars_format Format, int Precision),
    std::to_chars,
    (RTFM_ToChars<float, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, double Value),
    std::to_chars,
    (RTFM_ToChars<double, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, double Value, std::chars_format Format),
    std::to_chars,
    (RTFM_ToChars<double, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, double Value, std::chars_format Format, int Precision),
    std::to_chars,
    (RTFM_ToChars<double, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, long double Value),
    std::to_chars,
    (RTFM_ToChars<long double, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, long double Value, std::chars_format Format),
    std::to_chars,
    (RTFM_ToChars<long double, std::to_chars>));

UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    std::to_chars_result(char* First, char* Last, long double Value, std::chars_format Format, int Precision),
    std::to_chars,
    (RTFM_ToChars<long double, std::to_chars>));

#if PLATFORM_WINDOWS
template<typename RETURN, typename CHAR, RETURN FN(const CHAR*, CHAR**, _locale_t)>
RETURN RTFM_StringToFloat(const CHAR* String, CHAR** EndPtr, _locale_t Locale)
{
    if (nullptr != EndPtr)
    {
        AutoRTFM::RecordOpenWrite(EndPtr);
    }
    return FN(String, EndPtr, Locale);
}

template<typename RETURN, typename CHAR, RETURN FN(const CHAR*, CHAR**, int)>
RETURN RTFM_StringToIntNoLocale(const CHAR* String, CHAR** EndPtr, int Radix)
{
    if (nullptr != EndPtr)
    {
        AutoRTFM::RecordOpenWrite(EndPtr);
    }
    return FN(String, EndPtr, Radix);
}

template<typename RETURN, typename CHAR, RETURN FN(const CHAR*, CHAR**, int, _locale_t)>
RETURN RTFM_StringToInt(const CHAR* String, CHAR** EndPtr, int Radix, _locale_t Locale)
{
    if (nullptr != EndPtr)
    {
        AutoRTFM::RecordOpenWrite(EndPtr);
    }
    return FN(String, EndPtr, Radix, Locale);
}

UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_strtoi64, (RTFM_StringToIntNoLocale<long long, char, _strtoi64>));

UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoi64, (RTFM_StringToInt<long long, wchar_t, _wcstoi64>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoui64, (RTFM_StringToInt<unsigned long long, wchar_t, _wcstoui64>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstod_l, (RTFM_StringToFloat<double, wchar_t, _wcstod_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstof_l, (RTFM_StringToFloat<float, wchar_t, _wcstof_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstold_l, (RTFM_StringToFloat<long double, wchar_t, _wcstold_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstol_l, (RTFM_StringToInt<long, wchar_t, _wcstol_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoll_l, (RTFM_StringToInt<long long, wchar_t, _wcstoll_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoul_l, (RTFM_StringToInt<unsigned long, wchar_t, _wcstoul_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoull_l, (RTFM_StringToInt<unsigned long long, wchar_t, _wcstoull_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoi64_l, (RTFM_StringToInt<long long, wchar_t, _wcstoi64_l>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(_wcstoui64_l, (RTFM_StringToInt<unsigned long long, wchar_t, _wcstoui64_l>));

UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtof);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtof);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtol);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoll);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoi);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoi64);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtof_l);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtol_l);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoll_l);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoi_l);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_wtoi64_l);
#endif

UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswupper);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswlower);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswalpha);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswgraph);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswprint);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswpunct);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswalnum);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswdigit);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswxdigit);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswspace);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(iswcntrl);

UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), sqrt);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), sqrt);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), sqrt);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), sin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), sin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), sin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), cos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), cos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), cos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), tan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), tan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), tan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), asin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), asin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), asin);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), acos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), acos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), acos);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), atan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), atan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), atan);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float, float), atan2);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double, double), atan2);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double, long double), atan2);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), sinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), sinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), sinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), cosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), cosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), cosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), tanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), tanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), tanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), asinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), asinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), asinh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), acosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), acosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), acosh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), atanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), atanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), atanh);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), exp);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), exp);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), exp);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float), log);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double), log);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double), log);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float, float), pow);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double, double), pow);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double, long double), pow);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long long (float), llrint);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long long (double), llrint);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long long (long double), llrint);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float, float), fmod);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double, double), fmod);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double, long double), fmod);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float, float*), modf);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double, double*), modf);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(long double (long double, long double*), modf);

// Self register Math functions
UE_AUTORTFM_REGISTER_SELF_FUNCTION(sqrtf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(sinf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(cosf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(tanf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(asinf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(asinhf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(acosf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(acoshf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(atanf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(atanhf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(atan2f);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(sinhf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(coshf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(tanhf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(expf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(logf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(powf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(llrintf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(fmodf);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(fmodl);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(rand);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(modff);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(modfl);

// FIXME: Does not currently support %n format specifiers.
int RTFM_vsnprintf(char* Str, size_t Size, const char* Format, va_list ArgList) throw()
{
    ThrowIfFormatContainsPercentN(Format);

    if (nullptr != Str && 0 != Size)
    {
        va_list ArgList2;
        va_copy(ArgList2, ArgList);
        int Count = vsnprintf(nullptr, 0, Format, ArgList2);
        va_end(ArgList2);

        if (Count >= 0)
        {
            size_t NumBytes = FMath::Min<size_t>(Size, (1 + Count)) * sizeof(char);
            FContext* Context = FContext::Get();
            Context->RecordWrite(Str, NumBytes);
        }

    }

    return vsnprintf(Str, Size, Format, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(vsnprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM_vswprintf(wchar_t* Str, size_t Size, const wchar_t* Format, va_list ArgList)
{
    ThrowIfFormatContainsPercentN(Format);

    if (nullptr != Str && 0 != Size)
    {
        va_list ArgList2;
        va_copy(ArgList2, ArgList);

#if PLATFORM_WINDOWS
        int Count = vswprintf(nullptr, 0, Format, ArgList2);
#else
        // vswprintf(nullptr, 0, ...) will return -1.
        int Count = vfwprintf(FNullFile::Get(), Format, ArgList2);
#endif

        va_end(ArgList2);

        size_t NumChars = FMath::Min<size_t>(Size, (1 + FMath::Max(Count, 0)));
        size_t NumBytes = NumChars * sizeof(wchar_t);
        if (NumBytes >= 0)
        {
            FContext* Context = FContext::Get();
            Context->RecordWrite(Str, NumBytes);
        }
    }

    return vswprintf(Str, Size, Format, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    int (wchar_t*, size_t, const wchar_t*, va_list),
    vswprintf, RTFM_vswprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM_swprintf(wchar_t* Buffer, size_t BufferCount, wchar_t const* Format, ...)
{
    va_list ArgList;

    va_start(ArgList, Format);
    int Count = RTFM_vswprintf(Buffer, BufferCount, Format, ArgList);
    va_end(ArgList);

    return Count;
}
UE_AUTORTFM_REGISTER_OPEN_OVERLOADED_FUNCTION_EXPLICIT(
    int(wchar_t*, size_t, wchar_t const*, ...),
    swprintf, RTFM_swprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM_snprintf(char* Str, size_t Size, const char* Format, ...) throw()
{
    va_list ArgList;

    va_start(ArgList, Format);
    int Count = RTFM_vsnprintf(Str, Size, Format, ArgList);
    va_end(ArgList);

    return Count;
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(snprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM_printf(const char* Format, ...)
{
    ThrowIfFormatContainsPercentN(Format);

    va_list ArgList;
    va_start(ArgList, Format);
    int Result = vprintf(Format, ArgList);
    va_end(ArgList);
    return Result;
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(printf);

// FIXME: Does not currently support %n format specifiers.
int RTFM_wprintf(const wchar_t* Format, ...)
{
    ThrowIfFormatContainsPercentN(Format);

    va_list ArgList;
    va_start(ArgList, Format);
    int Result = vwprintf(Format, ArgList);
    va_end(ArgList);
    return Result;
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(wprintf);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(putchar);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(puts);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(fflush);

#if PLATFORM_WINDOWS

FILE* RTFM___acrt_iob_func(unsigned Index)
{
    switch (Index)
    {
    case 1:
    case 2:
        return __acrt_iob_func(Index);
    default:
	{
		UE_LOG(LogAutoRTFM, Warning, TEXT("Attempt to get file descriptor %d (not 1 or 2) in __acrt_iob_func."), Index);
		FContext* Context = FContext::Get();
        Context->AbortByLanguageAndThrow();
        return NULL;
	}
    }
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__acrt_iob_func);

// FIXME: Does not currently support %n format specifiers.
int RTFM___stdio_common_vfprintf(
        unsigned __int64 Options,
        FILE*            Stream,
        char const*      Format,
        _locale_t        Locale,
        va_list          ArgList)
{
    ThrowIfFormatContainsPercentN(Format);

    return __stdio_common_vfprintf(Options, Stream, Format, Locale, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__stdio_common_vfprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM___stdio_common_vsprintf(
        unsigned __int64 Options,
        char*            Buffer,
        size_t           BufferCount,
        char const*      Format,
        _locale_t        Locale,
        va_list          ArgList)
{
    ThrowIfFormatContainsPercentN(Format);

    if (nullptr != Buffer && 0 != BufferCount)
    {
        va_list ArgList2;
        va_copy(ArgList2, ArgList);
        int Count = __stdio_common_vsprintf(Options, nullptr, 0, Format, Locale, ArgList2);
        va_end(ArgList2);

        if (Count >= 0)
        {
            size_t NumBytes = FMath::Min<size_t>(BufferCount, (1 + Count)) * sizeof(char);
            FContext* Context = FContext::Get();
            Context->RecordWrite(Buffer, NumBytes);
        }
    }

    return __stdio_common_vsprintf(Options, Buffer, BufferCount, Format, Locale, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__stdio_common_vsprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM___stdio_common_vswprintf(
        unsigned __int64 Options,
        wchar_t*         Buffer,
        size_t           BufferCount,
        wchar_t const*   Format,
        _locale_t        Locale,
        va_list          ArgList)
{
    ThrowIfFormatContainsPercentN(Format);

    if (nullptr != Buffer && 0 != BufferCount)
    {
        va_list ArgList2;
        va_copy(ArgList2, ArgList);
        int Count = __stdio_common_vswprintf(Options, nullptr, 0, Format, Locale, ArgList2);
        va_end(ArgList2);

        if (Count >= 0)
        {
            size_t NumBytes = FMath::Min<size_t>(BufferCount, (1 + Count)) * sizeof(wchar_t);
            FContext* Context = FContext::Get();
            Context->RecordWrite(Buffer, NumBytes);
        }
    }

    return __stdio_common_vswprintf(Options, Buffer, BufferCount, Format, Locale, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__stdio_common_vswprintf);

// FIXME: Does not currently support %n format specifiers.
int RTFM___stdio_common_vfwprintf(
        unsigned __int64 Options,
        FILE*            Stream,
        wchar_t const*   Format,
        _locale_t        Locale,
        va_list          ArgList)
{
    ThrowIfFormatContainsPercentN(Format);

    return __stdio_common_vfwprintf(Options, Stream, Format, Locale, ArgList);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__stdio_common_vfwprintf);

#else // PLATFORM_WINDOWS -> so !PLATFORM_WINDOWS
extern "C" size_t _ZNSt3__112__next_primeEm(size_t N) __attribute__((weak));
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_ZNSt3__112__next_primeEm);
#endif // PLATFORM_WINDOWS -> so end of !PLATFORM_WINDOWS

UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(float (float, float), powf);
UE_AUTORTFM_REGISTER_SELF_OVERLOADED_FUNCTION(double (double, double), pow);

#if PLATFORM_WINDOWS
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_tcsncmp);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_tcslen);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_tcsnlen);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_isnan);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_fdtest);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_dtest);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_ldtest);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(_finite);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(IsDebuggerPresent);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(GetSystemTime);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(QueryPerformanceCounter);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(QueryPerformanceFrequency);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(GetCurrentThreadId);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(GetCurrentProcessId);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(TlsGetValue);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(GetLocalTime);

UE_AUTORTFM_REGISTER_SELF_FUNCTION(GetFileAttributesW);

BOOL RTFM_TlsSetValue(DWORD dwTlsIndex, LPVOID lpTlsValue)
{
	LPVOID CurrentValue = TlsGetValue(dwTlsIndex);

	AutoRTFM::OnAbort([dwTlsIndex, CurrentValue]
	{
		TlsSetValue(dwTlsIndex, CurrentValue);
	});

	return TlsSetValue(dwTlsIndex, lpTlsValue);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(TlsSetValue);
#endif // PLATFORM_WINDOWS

#if PLATFORM_LINUX
UE_AUTORTFM_REGISTER_SELF_FUNCTION(getpid);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(clock_gettime);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(gettimeofday);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(gmtime_r);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(localtime_r);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(bcmp);
UE_AUTORTFM_REGISTER_SELF_FUNCTION(pthread_getspecific);
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtof32, (RTFM_StringToFloat<float, char, strtof32>));
UE_AUTORTFM_REGISTER_OPEN_FUNCTION_EXPLICIT(strtof64, (RTFM_StringToFloat<double, char, strtof64>));

int RTFM_stat(const char* Path, struct stat* StatBuf) throw()
{
	FContext* Context = FContext::Get();
	Context->RecordWrite(StatBuf, sizeof(*StatBuf));

	return stat(Path, StatBuf);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(stat);

int RTFM_fstat(int Fd, struct stat* StatBuf) throw()
{
	FContext* Context = FContext::Get();
	Context->RecordWrite(StatBuf, sizeof(*StatBuf));

	return fstat(Fd, StatBuf);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(fstat);

int RTFM___xstat(int Ver, const char* Path, struct stat* StatBuf) throw()
{
	FContext* Context = FContext::Get();
	Context->RecordWrite(StatBuf, sizeof(*StatBuf));

	return __xstat(Ver, Path, StatBuf);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__xstat);

int RTFM___fxstat(int Ver, int Fd, struct stat* StatBuf) throw()
{
	FContext* Context = FContext::Get();
	Context->RecordWrite(StatBuf, sizeof(*StatBuf));

	return __fxstat(Ver, Fd, StatBuf);
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(__fxstat);
#endif // PLATFORM_LINUX

wchar_t* RTFM_wcscpy(wchar_t* Dst, const wchar_t* Src) throw()
{
    const size_t SrcLen = wcslen(Src);

	FContext* Context = FContext::Get();
    Context->RecordWrite(Dst, (SrcLen + 1) * sizeof(wchar_t));
    return wcscpy(Dst, Src);
}

wchar_t* RTFM_wcsncpy(wchar_t* Dst, const wchar_t* Src, size_t Count) throw()
{
	FContext* Context = FContext::Get();
	Context->RecordWrite(Dst, Count * sizeof(wchar_t));
	return wcsncpy(Dst, Src, Count);
}

#ifdef _MSC_VER
/*
   Disable warning about deprecated STD C functions.
*/
#pragma warning(push)
#pragma warning(disable : 4996)
#endif

UE_AUTORTFM_REGISTER_OPEN_FUNCTION(wcscpy);
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(wcsncpy);

#ifdef _MSC_VER
#pragma warning(pop)
#endif

int RTFM_atexit(void(*Callback)(void)) throw()
{
	FContext* Context = FContext::Get();
	Context->GetCurrentTransaction()->DeferUntilCommit([Callback]
		{
			atexit(Callback);
		});

	return 0;
}
UE_AUTORTFM_REGISTER_OPEN_FUNCTION(atexit);

} // namespace AutoRTFM

#endif // defined(__AUTORTFM) && __AUTORTFM
