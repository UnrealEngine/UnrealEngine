// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include <type_traits>
#include "CoreTypes.h"
#include "Templates/Requires.h"
#include "Templates/Identity.h"
#include "Templates/IsValidVariadicFunctionArg.h"
#include "Containers/ContainersFwd.h"

#define UE_CHECK_FORMAT_STRING(Fmt, ...) \
	do { \
		namespace UCFS = ::UE::Core::Private::FormatStringSan; \
		using UCFS_FArgs = decltype(UCFS::GetFmtArgTypes(__VA_ARGS__)); \
		using UCFS_FChecker = UCFS::TCheckFormatString<UCFS_FArgs>; \
		constexpr UCFS::FResult UCFS_Result = UCFS_FChecker::Check(false, 0, Fmt); \
		(UCFS::AssertFormatStatus<UCFS_Result.Status, UCFS::TAtArgPos<UCFS_Result.ArgPos>>()); \
	} while(false);

#define UE_CHECK_FORMAT_STRING_ERR(Err, Fmt, ...) \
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

		enum class EFormatStringSanStatus
		{
			Ok,

			#define X(Name, Desc) Name,
			#include "FormatStringSanErrors.inl"
			#undef X
		};

		template <EFormatStringSanStatus Err, typename T>
		constexpr void AssertFormatStatus()
		{
			switch (Err)
			{
				case EFormatStringSanStatus::Ok: break;

				#define X(Name, Desc) \
				case EFormatStringSanStatus::Name: static_assert(Err != EFormatStringSanStatus::Name, Desc); break;
				#include "FormatStringSanErrors.inl"
				#undef X
			}
		}

		template <int N>
		struct TAtArgPos {};

		struct FResult
		{
			EFormatStringSanStatus Status{};
			int ArgPos{};
		};

		template <typename T, typename V>
		inline constexpr bool bIsPointerTo =
			std::is_pointer_v<T> && std::is_same_v<std::remove_cv_t<std::remove_pointer_t<T>>, V>;
		template <typename T>
		inline constexpr bool bIsCharPtr = bIsPointerTo<T, char>;
		template <typename T>
		inline constexpr bool bIsTCharPtr = bIsPointerTo<T, TCHAR>;
		template <typename T>
		inline constexpr bool TIsFloatOrDouble_V = std::is_same_v<float, T> || std::is_same_v<double, T>;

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
			static constexpr bool CharIsDigit(const TCHAR Char)
			{
				return Char >= TEXT('0') && Char <= TEXT('9');
			}

			static constexpr const TCHAR* SkipInteger(const TCHAR* Fmt)
			{
				while (CharIsDigit(*Fmt))
				{
					++Fmt;
				}
				return Fmt;
			}

			static constexpr bool CharIsIntegerFormatSpecifier(const TCHAR Char)
			{
				switch (Char)
				{
				case TEXT('i'): case TEXT('d'): case TEXT('u'): case TEXT('X'): case TEXT('x'):
					return true;
				default:
					return false;
				}
			}

			static constexpr FResult HandleDynamicLengthSpecifier(int CurArgPos, const TCHAR* Fmt)
			{
				if constexpr (!(std::is_integral_v<Arg> || bIsIntegralEnum<Arg>))
				{
					return {EFormatStringSanStatus::DynamicLengthSpecNeedsIntegerArg, CurArgPos};
				}
				else
				{
					return TCheckFormatString<TFmtArgTypes<Args...>>::Check(true, CurArgPos + 1, Fmt + 1);
				}
			};

			static constexpr FResult Check(bool bInsideFormatSpec, int CurArgPos, const TCHAR* Fmt)
			{
				if (!Fmt[0] && !bInsideFormatSpec)
				{
					return {EFormatStringSanStatus::Ok, 0};
				}

				if (!bInsideFormatSpec)
				{
					while (*Fmt && *Fmt != TEXT('%'))
					{
						++Fmt;
					}
					if (*Fmt == TEXT('%'))
					{
						++Fmt;
					}
				}

				if (!*Fmt)
				{
					if (Fmt[-1] == TEXT('%') || bInsideFormatSpec) // nb: P[-1] is safe here because zero-length fmt strings are addressed above
					{
						return {EFormatStringSanStatus::IncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
					}
					else
					{
						return {EFormatStringSanStatus::Ok, 0};
					}
				}

				while (*Fmt == TEXT('+') || *Fmt == TEXT('#') || *Fmt == TEXT(' ') || *Fmt == TEXT('0'))
				{
					++Fmt;
				}

				if (*Fmt == TEXT('-'))
				{
					++Fmt;
				}
				if (*Fmt == TEXT('*'))
				{
					return HandleDynamicLengthSpecifier(CurArgPos, Fmt);
				}
				else if (CharIsDigit(*Fmt))
				{
					Fmt = SkipInteger(Fmt);
				}

				if (*Fmt == TEXT('.'))
				{
					++Fmt;
				}
				if (*Fmt == TEXT('*'))
				{
					return HandleDynamicLengthSpecifier(CurArgPos, Fmt);
				}
				else if (CharIsDigit(*Fmt))
				{
					Fmt = SkipInteger(Fmt);
				}

				if (Fmt[0] == TEXT('l') && Fmt[1] == TEXT('s'))
				{
					++Fmt;
				}
				else if (Fmt[0] == TEXT('h') && Fmt[1] == TEXT('s'))
				{
					if constexpr (bIsPointerTo<Arg, UTF8CHAR>)
					{
						return {EFormatStringSanStatus::UTF8NeedsStringCastAndS, CurArgPos};
					}
					else if constexpr (!bIsCharPtr<Arg>)
					{
						return {EFormatStringSanStatus::HSNeedsCharPtrArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 2);
					}
				}

				switch (Fmt[0])
				{
				case TEXT('%'):
					return TCheckFormatString<TFmtArgTypes<Arg, Args...>>::Check(false, CurArgPos, Fmt + 1);
				case TEXT('s'):
					if constexpr (bIsPointerTo<Arg, UTF8CHAR>)
					{
						return {EFormatStringSanStatus::UTF8NeedsStringCast, CurArgPos};
					}
					else if constexpr (std::is_same_v<Arg, FString>)
					{
						return {EFormatStringSanStatus::SNeedsDereferencedFString, CurArgPos};
					}
					else if constexpr (std::is_same_v<Arg, TCHAR>)
					{
						return {EFormatStringSanStatus::SNeedsTCharPtrArgButGotTCHAR, CurArgPos};
					}
					else if constexpr (!bIsTCharPtr<Arg>)
					{
						return {EFormatStringSanStatus::SNeedsTCHARPtrArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}
				case TEXT('c'):
					if constexpr (!(std::is_integral_v<Arg> && sizeof(Arg) <= sizeof(void*)))
					{
						return {EFormatStringSanStatus::CNeedsTCHARArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}
				case TEXT('d'):
				case TEXT('i'):
				case TEXT('X'):
				case TEXT('x'):
				case TEXT('u'):
					if constexpr (bIsTCharPtr<Arg>)
					{
						return {EFormatStringSanStatus::DNeedsIntegerArg, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg> || std::is_pointer_v<Arg>))
					{
						return {EFormatStringSanStatus::DNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}
				case TEXT('z'):
					if (!CharIsIntegerFormatSpecifier(Fmt[1]))
					{
						return {EFormatStringSanStatus::ZNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {EFormatStringSanStatus::ZNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}
				case TEXT('p'):
					if constexpr (!std::is_pointer_v<Arg>)
					{
						return {EFormatStringSanStatus::PNeedsPointerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}
				case TEXT('I'):
					if (!(Fmt[1] == TEXT('6') && Fmt[2] == TEXT('4')))
					{
						return {EFormatStringSanStatus::I64BadSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(Fmt[3]))
					{
						return {EFormatStringSanStatus::I64BadSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {EFormatStringSanStatus::I64NeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 4);
					}

				case TEXT('l'):
					if (CharIsIntegerFormatSpecifier(Fmt[1]))
					{
						if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
						{
							return {EFormatStringSanStatus::LNeedsIntegerArg, CurArgPos};
						}
						else
						{
							return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 2);
						}
					}
					else if (Fmt[1] == TEXT('f'))
					{
						if constexpr (!TIsFloatOrDouble_V<Arg>)
						{
							return {EFormatStringSanStatus::FNeedsFloatOrDoubleArg, CurArgPos};
						}
						else
						{
							return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 2);
						}
					}
					else if (Fmt[1] != TEXT('l'))
					{
						return {EFormatStringSanStatus::InvalidFormatSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(Fmt[2]))
					{
						return {EFormatStringSanStatus::LLNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg> || std::is_pointer_v<Arg>))
					{
						return {EFormatStringSanStatus::LLNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 3);
					}

				case TEXT('h'):
					if (CharIsIntegerFormatSpecifier(Fmt[1]))
					{
						if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
						{
							return {EFormatStringSanStatus::HNeedsIntegerArg, CurArgPos};
						}
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 2);
					}
					else if (Fmt[1] != TEXT('h'))
					{
						return {EFormatStringSanStatus::InvalidFormatSpec, CurArgPos};
					}
					else if (!CharIsIntegerFormatSpecifier(Fmt[2]))
					{
						return {EFormatStringSanStatus::HHNeedsIntegerSpec, CurArgPos};
					}
					else if constexpr (!(bIsIntegralEnum<Arg> || std::is_integral_v<Arg>))
					{
						return {EFormatStringSanStatus::HHNeedsIntegerArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 3);
					}

				case TEXT('f'):
				case TEXT('e'):
				case TEXT('g'):
					if constexpr (!TIsFloatOrDouble_V<Arg>)
					{
						return {EFormatStringSanStatus::FNeedsFloatOrDoubleArg, CurArgPos};
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}

				case TEXT('S'):
					using OtherCharType = std::conditional_t<std::is_same_v<TCHAR, ANSICHAR>, WIDECHAR, ANSICHAR>;
					if constexpr (!bIsPointerTo<Arg, OtherCharType>)
					{
						if constexpr(std::is_same_v<OtherCharType, ANSICHAR>)
						{
							return {EFormatStringSanStatus::CapitalSNeedsCharPtr, CurArgPos};
						}
						else if constexpr(std::is_same_v<OtherCharType, WIDECHAR>)
						{
							return {EFormatStringSanStatus::CapitalSNeedsTCHARPtr, CurArgPos};
						}
					}
					else
					{
						return TCheckFormatString<TFmtArgTypes<Args...>>::Check(false, CurArgPos + 1, Fmt + 1);
					}

				case TEXT(' '):
					return {EFormatStringSanStatus::IncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};

				default:
					return {EFormatStringSanStatus::InvalidFormatSpec, CurArgPos};
				}
			}
		};

		template <>
		struct TCheckFormatString<TFmtArgTypes<>>
		{
			static constexpr FResult Check(bool bInsideFormatSpec, int CurArgPos, const TCHAR* Fmt)
			{
				if (bInsideFormatSpec)
				{
					return {EFormatStringSanStatus::IncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
				}

				while (*Fmt)
				{
					if (Fmt[0] != TEXT('%'))
					{
						++Fmt;
						continue;
					}

					if (Fmt[1] == TEXT('%'))
					{
						Fmt += 2;
						continue;
					}

					if (Fmt[1] == 0)
					{
						return {EFormatStringSanStatus::IncompleteFormatSpecifierOrUnescapedPercent, CurArgPos};
					}

					return {EFormatStringSanStatus::NotEnoughArguments, CurArgPos};
				}

				return {EFormatStringSanStatus::Ok, 0};
			}
		};

		template <typename CharType, typename... ArgTypes>
		struct TCheckedFormatStringPrivate
		{
			const CharType* FormatString;

#if UE_VALIDATE_FORMAT_STRINGS && defined(__cpp_consteval)
			template <int32 N>
			consteval TCheckedFormatStringPrivate(const CharType (&Fmt)[N])
				: FormatString{Fmt}
			{
				if constexpr (std::is_convertible_v<const CharType*, const TCHAR*>)
				{
					using Checker = TCheckFormatString<TFmtArgTypes<std::decay_t<ArgTypes>...>>;
					FResult Result = Checker::Check(false, 0, Fmt);

					switch (Result.Status)
					{
						case EFormatStringSanStatus::Ok: break;

						#define X(Name, Desc) \
						case EFormatStringSanStatus::Name: PRINTF_FORMAT_STRING_ERROR(Desc); break;
						#include "FormatStringSanErrors.inl"
						#undef X
					}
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
			TCheckedFormatStringPrivate(const CharType(&Fmt)[N])
				: FormatString{Fmt}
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
