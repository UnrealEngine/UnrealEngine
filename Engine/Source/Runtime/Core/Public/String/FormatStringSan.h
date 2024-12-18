// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include <type_traits>
#include "CoreTypes.h"
#include "Templates/Requires.h"
#include "Templates/Identity.h"
#include "Templates/IsValidVariadicFunctionArg.h"
#include "Containers/ContainersFwd.h"

#define UE_CHECK_FORMAT_STRING(Fmt, ...) do {														\
		typedef ::UE::Core::Private::FormatStringSan::TCheckFormatString<decltype(::UE::Core::Private::FormatStringSan::GetFmtArgTypes(__VA_ARGS__))> UE_FMT_STR_Checker; \
		constexpr ::UE::Core::Private::FormatStringSan::FResult UE_FMT_STR_Result = UE_FMT_STR_Checker::Check(false, 0, Fmt); \
		typedef ::UE::Core::Private::FormatStringSan::TPresentErr<UE_FMT_STR_Result.Status> UE_FMT_STR_ErrorMsg; \
		typedef typename UE_FMT_STR_ErrorMsg::template TValue<UE_FMT_STR_Result.ArgPos> UE_FMT_STR_Status; \
		(void) UE_FMT_STR_Status{};																					\
	} while(false)

#define UE_CHECK_FORMAT_STRING_ERR(Err, Fmt, ...)												\
	(::UE::Core::Private::FormatStringSan::TCheckFormatString<decltype(::UE::Core::Private::FormatStringSan::GetFmtArgTypes(__VA_ARGS__))>::Check(false, 0, Fmt).Status == Err)


#if UE_VALIDATE_FORMAT_STRINGS
	#define UE_VALIDATE_FORMAT_STRING UE_CHECK_FORMAT_STRING
#else
	#define UE_VALIDATE_FORMAT_STRING(Format, ...)
#endif

template <typename T> class TEnumAsByte;

/// implementation
namespace UE::Core::Private
{
	namespace FormatStringSan
	{
		// Returns true when the type is a const char*, const TCHAR*, const char[] or const TCHAR[]
		template<typename T>
		inline constexpr bool bIsAConstString =
			   !(std::is_convertible_v<T, char*> || std::is_convertible_v<T, TCHAR*>)
			&& (std::is_convertible_v<T, const char*> || std::is_convertible_v<T, const TCHAR*>);

		enum EFormatStringSanStatus
		{
			StatusOk,
			StatusSNeedsTCHARPtrArg,
			StatusSNeedsDereferencedFString,
			StatusSNeedsTCharPtrArgButGotTCHAR,
			StatusHSNeedsCharPtrArg,
			StatusIncompleteFormatSpecifierOrUnescapedPercent,
			StatusCNeedsTCHARArg,
			StatusPNeedsPointerArg,
			StatusFNeedsFloatOrDoubleArg,
			StatusCapitalSNeedsCharPtr,
			StatusCapitalSNeedsTCHARPtr,
			StatusInvalidFormatSpec,
			StatusNotEnoughArguments,
			StatusDNeedsIntegerArg,
			StatusZNeedsIntegerSpec,
			StatusZNeedsIntegerArg,
			StatusDynamicLengthSpecNeedsIntegerArg,
			StatusLNeedsIntegerArg,
			StatusHNeedsIntegerArg,
			StatusHHNeedsIntegerSpec,
			StatusHHNeedsIntegerArg,
			StatusLLNeedsIntegerSpec,
			StatusLLNeedsIntegerArg,
			StatusI64BadSpec,
			StatusI64NeedsIntegerArg,
			StatusUTF8NeedsStringCastAndS,
			StatusUTF8NeedsStringCast
		};

		template <int N>
		struct TAtArgPos {};

		template <typename>
		inline constexpr bool bFmtStrErr = false;

		struct FResult
		{
			int Status{};
			int ArgPos{};
		};

		template <int>
		struct TPresentErr;
		template <>
		struct TPresentErr<StatusOk>
		{
			template <int> struct TValue {};
		};

#define UE_FORMAT_STRING_ERROR_BEGIN
#define UE_FORMAT_STRING_ERROR_END
#define UE_FORMAT_STRING_ERROR_CASE(N, Description)									\
		template <>																											\
		struct TPresentErr<N>																						\
		{																																\
			template <typename T>																					\
			struct TErrMsg																								\
			{																															\
				static_assert(bFmtStrErr<T>, Description);									\
			};																														\
			template <int ArgN>																						\
			using TValue = TErrMsg<TAtArgPos<ArgN>>;											\
		}

#include "FormatStringSanErrors.h"

#undef UE_FORMAT_STRING_ERROR_BEGIN
#undef UE_FORMAT_STRING_ERROR_END
#undef UE_FORMAT_STRING_ERROR_CASE

		template <typename T, typename V>
		inline constexpr bool bIsPointerTo =
			std::is_pointer_v<T> && std::is_same_v<std::remove_cv_t<std::remove_pointer_t<T>>, V>;
		template <typename T>
		inline constexpr bool bIsCharPtr = bIsPointerTo<T, char>;
		template <typename T>
		inline constexpr bool bIsTCharPtr = bIsPointerTo<T, TCHAR>;
		template <typename T>
		inline constexpr bool bIsFloatOrDouble = std::is_same_v<float, T> || std::is_same_v<double, T>;

		// Returns true only when the type is TEnumAsByte
		template <typename T>
		struct TIsEnumAsByte { static constexpr bool IsEnumAsByte = false; };
		template <typename T>
		struct TIsEnumAsByte<TEnumAsByte<T>> { static constexpr bool IsEnumAsByte = true; };


		template <typename T>
		inline constexpr bool bIsIntegralEnum = std::is_enum_v<T> || TIsEnumAsByte<T>::IsEnumAsByte;

		template <typename... Ts>
		struct TFmtArgTypes {};

		template <typename... Ts>
		constexpr TFmtArgTypes<std::decay_t<Ts>...> GetFmtArgTypes(Ts...)
		{
			return {};
		}

		template <typename>
		struct TCheckFormatString
		{
			static constexpr FResult Check(bool, int, const TCHAR*);
		};

		template <typename Arg, typename... Args>
		struct TCheckFormatString<TFmtArgTypes<Arg, Args...>>
		{
			static constexpr bool CharIsDigit(const TCHAR C)
			{
				return C >= TEXT('0') && C <= TEXT('9');
			}

			static constexpr const TCHAR* SkipInteger(const TCHAR* P)
			{
				while (CharIsDigit(*P))
				{
					++P;
				}
				return P;
			}

			static constexpr bool CharIsIntegerFormatSpecifier(const TCHAR C)
			{
				switch (C)
				{
				case TEXT('i'): case TEXT('d'): case TEXT('u'): case TEXT('X'): case TEXT('x'):
					return true;
				default:
					return false;
				}
			}

			static constexpr FResult HandleDynamicLengthSpecifier(int CurArgPos, const TCHAR* P)
			{
					if constexpr (!(std::is_integral_v<Arg> || bIsIntegralEnum<Arg>))
					{
						return {StatusDynamicLengthSpecNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(true, CurArgPos + 1, P + 1);
					}
				};

			static constexpr FResult Check(bool bInsideFormatSpec, int CurArgPos, const TCHAR* Fmt)
			{
				const TCHAR* P = Fmt;
				if (!P[0] && !bInsideFormatSpec)
				{
					return {StatusOk, 0};
				}

				if (!bInsideFormatSpec)
				{
					while (*P && *P != TEXT('%'))
					{
						++P;
					}
					if (*P == TEXT('%'))
					{
						++P;
					}
				}

				if (!*P)
				{
					if (P[-1] == TEXT('%') || bInsideFormatSpec) // nb: P[-1] is safe here because zero-length fmt strings are addressed above
					{
						return {StatusIncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
					}
					else
					{
						return {StatusOk, 0};
					}
				}

				while (*P == TEXT('+') || *P == TEXT('#') || *P == TEXT(' ') || *P == TEXT('0'))
				{
					++P;
				}

				if (*P == TEXT('-'))
				{
					++P;
				}
				if (*P == TEXT('*'))
				{
					return HandleDynamicLengthSpecifier(CurArgPos, P);
				}
				else if (CharIsDigit(*P))
				{
					P = SkipInteger(P);
				}

				if (*P == TEXT('.'))
				{
					++P;
				}
				if (*P == TEXT('*'))
				{
					return HandleDynamicLengthSpecifier(CurArgPos, P);
				}
				else if (CharIsDigit(*P))
				{
					P = SkipInteger(P);
				}

				if (P[0] == TEXT('l') && P[1] == TEXT('s'))
				{
					++P;
				}
				else if (P[0] == TEXT('h') && P[1] == TEXT('s'))
				{
					if constexpr (bIsPointerTo<Arg, UTF8CHAR>)
					{
						return {StatusUTF8NeedsStringCastAndS, CurArgPos};
					}
					else if constexpr (!bIsCharPtr<Arg>)
					{
						return {StatusHSNeedsCharPtrArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 2);
					}
				}

				switch (P[0])
				{
				case TEXT('%'):
					return TCheckFormatString<TFmtArgTypes<Arg, Args...>>::Check(false, CurArgPos, P + 1);
				case TEXT('s'):
					if constexpr (bIsPointerTo<Arg, UTF8CHAR>)
					{
						return {StatusUTF8NeedsStringCast, CurArgPos};
					}
					else if constexpr (std::is_same_v<Arg, FString>)
					{
						return {StatusSNeedsDereferencedFString, CurArgPos};
					}
					else if constexpr (std::is_same_v<Arg, TCHAR>)
					{
						return {StatusSNeedsTCharPtrArgButGotTCHAR, CurArgPos};
					}
					else if constexpr (!bIsTCharPtr<Arg>)
					{
						return {StatusSNeedsTCHARPtrArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}
				case TEXT('c'):
					if constexpr (!(std::is_integral_v<Arg> && sizeof(Arg) <= sizeof(void*)))
					{
						return {StatusCNeedsTCHARArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}
				case TEXT('d'):
				case TEXT('i'):
				case TEXT('X'):
				case TEXT('x'):
				case TEXT('u'):
					if constexpr (bIsTCharPtr<Arg>)
					{
						return {StatusDNeedsIntegerArg, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg> || std::is_pointer_v<Arg>))
					{
						return {StatusDNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}
				case TEXT('z'):
					if (!CharIsIntegerFormatSpecifier(P[1]))
					{
						return {StatusZNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {StatusZNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}
				case TEXT('p'):
					if constexpr (!std::is_pointer_v<Arg>)
					{
						return {StatusPNeedsPointerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}
				case TEXT('I'):
					if (!(P[1] == TEXT('6') && P[2] == TEXT('4')))
					{
						return {StatusI64BadSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(P[3]))
					{
						return {StatusI64BadSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {StatusI64NeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 4);
					}

				case TEXT('l'):
					if (CharIsIntegerFormatSpecifier(P[1]))
					{
						if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
						{
							return {StatusLNeedsIntegerArg, CurArgPos};
						}
						else
						{
							return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 2);
						}
					}
					else if (P[1] == TEXT('f'))
					{
						if constexpr (!bIsFloatOrDouble<Arg>)
						{
							return {StatusFNeedsFloatOrDoubleArg, CurArgPos};
						}
						else
						{
							return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 2);
						}
					}
					else if (P[1] != TEXT('l'))
					{
						return {StatusInvalidFormatSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(P[2]))
					{
						return {StatusLLNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg> || std::is_pointer_v<Arg>))
					{
						return {StatusLLNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 3);
					}

				case TEXT('h'):
					if (CharIsIntegerFormatSpecifier(P[1]))
					{
						if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
						{
							return {StatusHNeedsIntegerArg, CurArgPos};
						}
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 2);
					}
					else if (P[1] != TEXT('h'))
					{
						return {StatusInvalidFormatSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(P[2]))
					{
						return {StatusHHNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {StatusHHNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 3);
					}

				case TEXT('f'):
				case TEXT('e'):
				case TEXT('g'):
					if constexpr (!bIsFloatOrDouble<Arg>)
					{
						return {StatusFNeedsFloatOrDoubleArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}

				case TEXT('S'):
					using OtherCharType = std::conditional_t<std::is_same_v<TCHAR, ANSICHAR>, WIDECHAR, ANSICHAR>;
					if constexpr (!bIsPointerTo<Arg, OtherCharType>)
					{
						if constexpr(std::is_same_v<OtherCharType, ANSICHAR>)
						{
							return {StatusCapitalSNeedsCharPtr, CurArgPos};
						}
						else if constexpr(std::is_same_v<OtherCharType, WIDECHAR>)
						{
							return {StatusCapitalSNeedsTCHARPtr, CurArgPos};
						}
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, P + 1);
					}

				case TEXT(' '):
					return {StatusIncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};

				default:
					return {StatusInvalidFormatSpec, CurArgPos};
				}
			}
		};

		template <>
		struct TCheckFormatString<TFmtArgTypes<>>
		{
			static constexpr FResult Check(bool bInsideFormatSpec, int CurArgPos, const TCHAR* P)
			{
				if (bInsideFormatSpec)
				{
					return {StatusIncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
				}

				while (*P)
				{
					if (P[0] != TEXT('%'))
					{
						++P;
						continue;
					}

					if (P[1] == TEXT('%'))
					{
						P += 2;
						continue;
					}

					if (P[1] == 0)
					{
						return {StatusIncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
					}

					return {StatusNotEnoughArguments, CurArgPos};
				}

				return {StatusOk, 0};
			}
		};

		template <typename CharType, typename... ArgTypes>
		struct TCheckedFormatStringPrivate
		{
			const CharType* FormatString;

#if UE_VALIDATE_FORMAT_STRINGS && defined(__cpp_consteval)
			template <int32 N>
			consteval TCheckedFormatStringPrivate(const CharType (&Fmt)[N]) : FormatString{Fmt}
			{
				if constexpr (std::is_convertible_v<const CharType*, const TCHAR*>)
				{
					typedef TCheckFormatString<TFmtArgTypes<std::decay_t<ArgTypes>...>> Checker;
					FResult Result = Checker::Check(false, 0, Fmt);

#define UE_FORMAT_STRING_ERROR_BEGIN								\
					switch (Result.Status)										\
					{																					\
						case EFormatStringSanStatus::StatusOk:	\
							break;
#define UE_FORMAT_STRING_ERROR_END }
#define UE_FORMAT_STRING_ERROR_CASE(Status, Msg)	\
					case EFormatStringSanStatus::Status:		\
						PRINTF_FORMAT_STRING_ERROR(Msg);			\
						break
#include "String/FormatStringSanErrors.h"
#undef UE_FORMAT_STRING_ERROR_BEGIN
#undef UE_FORMAT_STRING_ERROR_END
#undef UE_FORMAT_STRING_ERROR_CASE
				}
				else
				{
					// not supported yet
				}
			}

			void PRINTF_FORMAT_STRING_ERROR(const char*)
			{
				// this non-consteval function exists to trigger a compiler error when called from a
				// consteval function
			}

#else

			template <int32 N>
			TCheckedFormatStringPrivate(const CharType(&Fmt)[N]) : FormatString{Fmt}
			{
				static_assert((TIsValidVariadicFunctionArg<ArgTypes>::Value && ...), "Invalid argument(s) passed to Printf");
			}

#endif // defined(__cpp_consteval)
		};
	} // namespace FormatStringSan
} // namespace UE::Core::Private

namespace UE::Core
{
	template <typename FmtType, typename... ArgTypes>
	using TCheckedFormatString = ::UE::Core::Private::FormatStringSan::TCheckedFormatStringPrivate<FmtType, TIdentity_T<ArgTypes>...>;
}
