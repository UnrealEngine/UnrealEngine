// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/VersePath.h"
#include "Misc/VersePathBlob.h"

#include "Algo/Transform.h"
#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/PagedArray.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "Hash/Fnv.h"
#include "Logging/StructuredLog.h"
#include "Misc/Guid.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "Misc/TVariant.h"
#include "Modules/VisualizerDebuggingState.h"
#include "Serialization/Archive.h"
#include "Templates/IsConstructible.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include <type_traits>

DEFINE_LOG_CATEGORY(LogVersePathTable);
LLM_DEFINE_STATIC_TAG(VersePathTable);

static void DumpVersePathTableStats();
static FAutoConsoleCommand StaticVersePathTableDumpStats(
	TEXT("VersePathTable.DumpStats"),
	TEXT("Dumps stats about paths in the Verse Path Table.\n"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			DumpVersePathTableStats();
		}));

using namespace UE::Core;

struct UE::Core::FStrongVersePath::FInternal {};

// The documented minimal grammar for Verse paths is:
// VersePath  = "/" Domain [ "/" Identifier { "/" Identifier } ]
// Domain     = Label [ "@" Label ]
// Label      = LabelStart { LabelStart | "-" | "." }
// LabelStart = letter | digit | "_"
// Identifier = ( letter | "_" ) { letter | digit | "_" }

// The documented full grammar for Verse paths is:
// alpha = 'A'..'Z' | 'a'..'z' | '_'
// alnum = 'A'..'Z' | 'a'..'z' | '_' | '0'..'9'
// ident = alpha {alnum} !alnum ["'" {!('<#'|'#>'|'\'|'{'|'}'|'"'|"'") 0x20-0x7E} "'"]
// label = alnum {alnum|'-'|'.'} !(alnum|'-'|'.')
// path = '/' label ['@' label] {'/' ['(' path ':)'] ident} !('/'|'@')
// Additionally, we accept '/' as the global root path

// The permissive grammar changes the definition of ident as follows:
// ident = (alpha|'$') {alnum|'$'} !(alnum|'$') ["'" {!('<#'|'#>'|'\'|'{'|'}'|'"'|"'") 0x20-0x7E} "'"]

// In order to support selection of any of the three grammars with the same parser, we use a different scanner FSA table for each
// * 'Minimal' scanner does not recognize quoted identifiers or any special characters other than /@-_.
// * 'Permissive' scanner uses different rules for recognizing identifiers

namespace
{
namespace Lex
{
	static constexpr uint32 IDENTIFIER = 256;
	static constexpr uint32 LABEL = 257;
	static constexpr uint32 IDENTIFIER_OR_LABEL = 258;
	static constexpr uint32 END_OF_INPUT = 65536;
	static constexpr uint32 SCAN_FAILED = 65537;

	namespace Internal
	{
		struct FCharRange
		{
			constexpr FCharRange(UTF8CHAR First, UTF8CHAR LastInclusive) noexcept
				: First { First }
				, LastInclusive { LastInclusive }
			{
			}

			constexpr int32 Width() const noexcept { return (First <= LastInclusive) ? (1 + LastInclusive - First) : 0; }

			UTF8CHAR First, LastInclusive;
		};

		// I use PRINTABLE_RANGE to compress FCharSet and FFSAState, purely as a space optimization
		static constexpr FCharRange PRINTABLE_RANGE { 0x20, 0x7E };

		struct FCharSet
		{
			constexpr FCharSet() noexcept = default;

			constexpr FCharSet(UTF8CHAR C) noexcept
			{
				Set(C);
			}

			constexpr FCharSet(FCharRange Range) noexcept
			{
				for (UTF8CHAR C = Range.First; C < Range.LastInclusive; ++C)
				{
					Set(C);
				}
				if (Range.First <= Range.LastInclusive)
				{
					Set(Range.LastInclusive);
				}
			}

			constexpr FCharSet(std::initializer_list<UTF8CHAR> List) noexcept
			{
				for (UTF8CHAR C : List)
				{
					Set(C);
				}
			}

			[[nodiscard]]
			constexpr bool Test(UTF8CHAR C) const noexcept
			{
				if (PRINTABLE_RANGE.First <= C && C <= PRINTABLE_RANGE.LastInclusive)
				{
					C -= PRINTABLE_RANGE.First;
					const uint32 ArrayIndex = (C >> 5);
					const uint32 Mask = uint32(1) << (C & 31);
					return !!(Array[ArrayIndex] & Mask);
				}
				return false;
			}

			constexpr FCharSet& Set(UTF8CHAR C) noexcept
			{
				if (PRINTABLE_RANGE.First <= C && C <= PRINTABLE_RANGE.LastInclusive)
				{
					C -= PRINTABLE_RANGE.First;
					const uint32 ArrayIndex = (C >> 5);
					const uint32 Mask = uint32(1) << (C & 31);
					Array[ArrayIndex] |= Mask;
				}
				return *this;
			}

			constexpr FCharSet& Reset(UTF8CHAR C) noexcept
			{
				if (PRINTABLE_RANGE.First <= C && C <= PRINTABLE_RANGE.LastInclusive)
				{
					C -= PRINTABLE_RANGE.First;
					const uint32 ArrayIndex = (C >> 5);
					const uint32 Mask = uint32(1) << (C & 31);
					Array[ArrayIndex] &= ~Mask;
				}
				return *this;
			}

			constexpr FCharSet& operator |=(const FCharSet& Other)
			{
				for (uint32 i = 0; i < ArraySize; ++i)
				{
					Array[i] |= Other.Array[i];
				}
				return *this;
			}

			constexpr FCharSet& operator &=(const FCharSet& Other)
			{
				for (uint32 i = 0; i < ArraySize; ++i)
				{
					Array[i] &= Other.Array[i];
				}
				return *this;
			}

			[[nodiscard]]
			friend constexpr FCharSet operator |(const FCharSet& LHS, const FCharSet& RHS)
			{
				FCharSet Result = LHS;
				Result |= RHS;
				return Result;
			}

			[[nodiscard]]
			friend constexpr FCharSet operator &(const FCharSet& LHS, const FCharSet& RHS)
			{
				FCharSet Result = LHS;
				Result &= RHS;
				return Result;
			}

			[[nodiscard]]
			friend constexpr FCharSet operator ~(const FCharSet& S)
			{
				FCharSet Result = S;
				for (uint32 i = 0; i < ArraySize; ++i)
				{
					Result.Array[i] = ~Result.Array[i];
				}
				if constexpr (constexpr uint32 Mask = (1u << (PRINTABLE_RANGE.Width() & 31)) - 1)
				{
					Result.Array[ArraySize - 1] &= Mask;
				}
				return Result;
			}

			static constexpr uint32 ArraySize = (PRINTABLE_RANGE.Width() + 31u)/32u;
			uint32 Array[ArraySize] {};
		};

		static constexpr FCharSet UPPER = FCharRange { u8'A', u8'Z' };
		static constexpr FCharSet LOWER = FCharRange { u8'a', u8'z' };
		static constexpr FCharSet NUMERIC = FCharRange { u8'0', u8'9' };
		static constexpr FCharSet ALPHA = UPPER | LOWER;
		static constexpr FCharSet ALNUM = ALPHA | NUMERIC;
		static constexpr FCharSet ALPHA_OR_UNDERSCORE = ALPHA | u8'_';
		static constexpr FCharSet ALNUM_OR_UNDERSCORE = ALNUM | u8'_';
		static constexpr FCharSet PRINTABLE = PRINTABLE_RANGE;

		static constexpr struct FReject {} Reject {};
		struct FNext
		{
			uint32 State;
		};
		static constexpr FNext Next(uint32 State) noexcept { return { State }; }
		struct FAccept
		{
			uint32 Result;
		};
		static constexpr FAccept Accept(uint32 Result) noexcept { return { Result }; }

		struct FFSAAction
		{
			constexpr FFSAAction() noexcept
				: FFSAAction(FReject())
			{
			}

			constexpr FFSAAction(FReject) noexcept
				: Next { 0 }
				, Accept { 0 }
				, Reject { 1 }
				, Result { 0 }
			{
			}

			constexpr FFSAAction(FNext N) noexcept
				: Next { N.State }
				, Accept { 0 }
				, Reject { 0 }
				, Result { 0 }
			{
			}

			constexpr FFSAAction(FNext N, FAccept A) noexcept
				: Next { N.State }
				, Accept { 1 }
				, Reject { 0 }
				, Result { A.Result }
			{
			}

			constexpr FFSAAction(FAccept A, FNext N) noexcept
				: FFSAAction(N, A)
			{
			}

			uint32 Next   : 14;
			uint32 Accept :  1;
			uint32 Reject :  1;
			uint32 Result : 16;
		};

		struct FFSARule
		{
			constexpr FFSARule(const FCharSet& Set, FFSAAction Action) noexcept
				: Set { Set }
				, Action { Action }
			{
			}

			const FCharSet& Set;
			FFSAAction Action;
		};

		struct FFSAState
		{
			constexpr FFSAState(std::initializer_list<FFSARule> Rules) noexcept
			{
				for (const FFSARule& Rule : Rules)
				{
					uint32 Base = 0;
					for (uint32 Word : Rule.Set.Array)
					{
						for (/**/; Word; Word &= Word - 1)
						{
							const uint32 Index = Base + FMath::CountTrailingZeros(Word);
							Action[Index] = Rule.Action;
						}
						Base += 32;
					}
				}
			}

			constexpr FFSAAction operator [](UTF8CHAR C) const noexcept
			{
				if (PRINTABLE_RANGE.First <= C && C <= PRINTABLE_RANGE.LastInclusive)
				{
					return Action[C - PRINTABLE_RANGE.First];
				}
				else
				{
					return Reject;
				}
			}

			static constexpr uint32 ArraySize = PRINTABLE_RANGE.Width();
			FFSAAction Action[ArraySize];
		};

		static constexpr FFSAState TheMinimalGrammarScannerStateArray[] =
		{
			// 0 Initial state
			{
				{ u8'/', { Next(1), Accept(u8'/') } },
				{ u8'@', { Next(1), Accept(u8'@') } },
				{ ALPHA_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ NUMERIC, { Next(3), Accept(LABEL) } },
			},
			// 1 Terminal state; reject all further input
			{
			},
			// 2 Identifier or label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
			},
			// 3 Label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(3), Accept(LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
			},
		};

		static constexpr FFSAState TheFullGrammarScannerStateArray[] =
		{
			// 0 Initial state
			{
				{ u8'/', { Next(1), Accept(u8'/') } },
				{ u8'@', { Next(1), Accept(u8'@') } },
				{ u8'(', { Next(1), Accept(u8'(') } },
				{ u8')', { Next(1), Accept(u8')') } },
				{ u8':', { Next(1), Accept(u8':') } },
				{ ALPHA_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ NUMERIC, { Next(3), Accept(LABEL) } },
			},
			// 1 Terminal state; reject all further input
			{
			},
			// 2 Identifier or label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
				{ u8'\'', Next(4) },
			},
			// 3 Label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(3), Accept(LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
			},
			// 4 Identifier with suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'#', Next(6) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
			// 5 Encountered '<' in identifier suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'#', u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
			// 6 Encountered '#' in identifier suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'>', u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'#', Next(6) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
		};

		static constexpr FFSAState ThePermissiveGrammarScannerStateArray[] =
		{
			// 0 Initial state
			{
				{ u8'/', { Next(1), Accept(u8'/') } },
				{ u8'@', { Next(1), Accept(u8'@') } },
				{ u8'(', { Next(1), Accept(u8'(') } },
				{ u8')', { Next(1), Accept(u8')') } },
				{ u8':', { Next(1), Accept(u8':') } },
				{ ALPHA_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ NUMERIC, { Next(3), Accept(LABEL) } },
				{ u8'$', { Next(7), Accept(IDENTIFIER) } },
			},
			// 1 Terminal state; reject all further input
			{
			},
			// 2 Identifier or label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(2), Accept(IDENTIFIER_OR_LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
				{ u8'\'', Next(4) },
				{ u8'$', { Next(7), Accept(IDENTIFIER) } },
			},
			// 3 Label
			{
				{ ALNUM_OR_UNDERSCORE, { Next(3), Accept(LABEL) } },
				{ { u8'-', u8'.' }, { Next(3), Accept(LABEL) } },
			},
			// 4 Identifier with suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'#', Next(6) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
			// 5 Encountered '<' in identifier suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'#', u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
			// 6 Encountered '#' in identifier suffix string
			{
				{ PRINTABLE, Next(4) },
				{ { u8'>', u8'\\', u8'{', u8'}', u8'"' }, Reject },
				{ u8'<', Next(5) },
				{ u8'#', Next(6) },
				{ u8'\'', { Next(1), Accept(IDENTIFIER) } },
			},
			// 7 Identifier prefix
			{
				{ ALNUM_OR_UNDERSCORE, { Next(7), Accept(IDENTIFIER) } },
				{ u8'\'', Next(4) },
				{ u8'$', { Next(7), Accept(IDENTIFIER) } },
			},
		};

		constexpr const FFSAState* const TheFSAStateArrays[] =
		{
			TheMinimalGrammarScannerStateArray,
			TheFullGrammarScannerStateArray,
			ThePermissiveGrammarScannerStateArray,
		};
	} // namespace Internal

	struct FScanResult
	{
		uint32 Code;
		int32 Pos;
		FUtf8StringView Token;
	};

	class FScanner
	{
	public:
		FScanner() noexcept = default;
		FScanner(FUtf8StringView String, UE::Core::FVersePathGrammar Grammar) noexcept;
		FScanResult Next() noexcept;
		void PutBack(FScanResult PreviousResult) noexcept;

	private:
		const Internal::FFSAState* TheFSAStateArray = nullptr;
		const UTF8CHAR* First = nullptr;
		const UTF8CHAR* Last = nullptr;
		const UTF8CHAR* Pos = nullptr;
	};

	FScanner::FScanner(FUtf8StringView String, UE::Core::FVersePathGrammar Grammar) noexcept
		: TheFSAStateArray { Internal::TheFSAStateArrays[int(Grammar)] }
		, First { String.GetData() }
		, Last { String.GetData() + String.Len() }
		, Pos { String.GetData() }
	{
		check(UE::Core::FVersePathGrammar() <= Grammar && Grammar < UE::Core::FVersePathGrammar::MaxEnum);
	}

	FScanResult FScanner::Next() noexcept
	{
		using namespace Internal;
		if (Pos == Last)
		{
			return { END_OF_INPUT, int32(Pos - First) };
		}
		uint32 StateIndex = 0;
		uint32 ResultCode = SCAN_FAILED;
		const UTF8CHAR *ReadPos = Pos, *AcceptPos = Pos;
		while (ReadPos != Last)
		{
			const FFSAAction Action = TheFSAStateArray[StateIndex][*ReadPos++];
			if (Action.Reject) break;
			if (Action.Accept)
			{
				ResultCode = Action.Result;
				AcceptPos = ReadPos;
			}
			StateIndex = Action.Next;
		}
		if (ResultCode == SCAN_FAILED)
		{
			return { SCAN_FAILED, int32(Pos - First), { Pos, int32(ReadPos - Pos) } };
		}
		else
		{
			FScanResult Result = { ResultCode, int32(Pos - First), { Pos, int32(AcceptPos - Pos) } };
			Pos = AcceptPos;
			return Result;
		}
	}

	void FScanner::PutBack(FScanResult PreviousResult) noexcept
	{
		if (const UTF8CHAR* ResetPos = PreviousResult.Token.GetData();
			First <= ResetPos && ResetPos < Pos)
		{
			Pos = ResetPos;
		}
	}
} // namespace Lex

namespace Parse
{
	struct FPath;
	struct FSubpathElement
	{
		FPath* RefPath;
		FUtf8StringView Identifier;
		FSubpathElement* Next;
	};

	struct FDomainElement
	{
		FUtf8StringView User;
		FUtf8StringView Domain;
		FSubpathElement* Next;
	};

	struct FPath
	{
		FDomainElement* Domain;
	};

	struct FParseError
	{
		const FUtf8StringView Message;
	};

	template<typename T UE_REQUIRES(!TIsConstructible<T, FParseError>::Value)>
	class TExpected
	{
	public:
		template<typename... Args UE_REQUIRES(TIsConstructible<T, Args...>::Value)>
		TExpected(Args&&... ActualParams) : Storage { TInPlaceType<T>(), Forward<Args>(ActualParams)... } {}
		TExpected(const FParseError& E) : Storage { TInPlaceType<FParseError>(), E } {}
		TExpected(FParseError&& E) : Storage { TInPlaceType<FParseError>(), MoveTemp(E) } {}

		explicit operator bool() const { return Storage.template IsType<T>(); }
		bool IsError() const { return Storage.template IsType<FParseError>(); }

		T& Get() & { return Storage.template Get<T>(); }
		T&& Get() && { return MoveTemp(Storage.template Get<T>()); }
		const T& Get() const& { return Storage.template Get<T>(); }
		const T&& Get() const&& { return MoveTemp(Storage.template Get<T>()); }

		FParseError& GetError() & { return Storage.template Get<FParseError>(); }
		FParseError&& GetError() && { return MoveTemp(Storage.template Get<FParseError>()); }
		const FParseError& GetError() const& { return Storage.template Get<FParseError>(); }
		const FParseError&& GetError() const&& { return MoveTemp(Storage.template Get<FParseError>()); }

	private:
		TVariant<T, FParseError> Storage;
	};

	class FPagedAllocator
	{
		static constexpr uint32 DefaultPageSize = 16384;
	public:
		FPagedAllocator() : FPagedAllocator { DefaultPageSize } {};
		FPagedAllocator(uint32 PageSize) : PageSize { PageSize } {}
		template<int32 ExternalSize>
		FPagedAllocator(char (&ExternalStorage)[ExternalSize])
			: FPagedAllocator { DefaultPageSize, ExternalStorage }
		{
		}
		template<int32 ExternalSize>
		FPagedAllocator(uint32 PageSize, char(&ExternalStorage)[ExternalSize])
			: PageSize { PageSize }
			, CurrentPage { ExternalStorage, ExternalStorage + ExternalSize, ExternalStorage }
		{
		}

		FPagedAllocator(const FPagedAllocator&) = delete;
		FPagedAllocator(FPagedAllocator&&) = default;
		FPagedAllocator& operator =(const FPagedAllocator&) = delete;
		FPagedAllocator& operator =(FPagedAllocator&&) = default;

		void* Allocate(uint32 Size, uint32 Align);

		template<typename T, typename... ArgsT UE_REQUIRES(TIsConstructible<T, ArgsT...>::Value && std::is_trivially_destructible_v<T>)>
		T* New(ArgsT&&... Args)
		{
			void* Mem = Allocate(sizeof(T), alignof(T));
			return Mem ? ::new (Mem) T(Forward<ArgsT>(Args)...) : nullptr;
		}

		template<typename T UE_REQUIRES(TIsConstructible<std::remove_reference_t<T>, T>::Value && std::is_trivially_destructible_v<T>)>
		std::remove_reference_t<T>* Emplace(T&& Obj)
		{
			return this->New<std::remove_reference_t<T>>(Forward<T>(Obj));
		}

		template<typename CharT>
		TStringView<CharT> CopyString(TStringView<CharT> View)
		{
			if (CharT* Buffer = (CharT*)Allocate(View.Len() * sizeof(CharT) + sizeof(CharT), alignof(CharT)))
			{
				FMemory::Memcpy(Buffer, View.GetData(), View.Len() * sizeof(CharT));
				Buffer[View.Len()] = CharT{};
				return { Buffer, View.Len() };
			}
			return {};
		}

	private:
		uint32 PageSize = DefaultPageSize;

		struct FFreeDeleter
		{
			void operator ()(void* Ptr) const
			{
				FMemory::Free(Ptr);
			}
		};
		TArray<TUniquePtr<void, FFreeDeleter>> UsedPages;

		struct
		{
			char* Begin;
			char* End;
			char* Current;
		} CurrentPage {};
	};

	template<int32 BufferSize>
	class FPagedAllocatorWithBuffer : public FPagedAllocator
	{
	public:
		FPagedAllocatorWithBuffer() : FPagedAllocator { Buffer } {}
		FPagedAllocatorWithBuffer(uint32 PageSize) : FPagedAllocator { PageSize, Buffer } {}

		FPagedAllocatorWithBuffer(const FPagedAllocatorWithBuffer&) = delete;
		FPagedAllocatorWithBuffer(FPagedAllocatorWithBuffer&&) = delete;
		void operator =(const FPagedAllocatorWithBuffer&) = delete;
		void operator =(FPagedAllocatorWithBuffer&&) = delete;

	private:
		alignas(std::max_align_t) char Buffer[BufferSize] {};
	};

	class FParser
	{
	public:
		TExpected<FPath*> ParsePath(FUtf8StringView PathString, UE::Core::FVersePathGrammar Grammar);

	private:
		TExpected<FPath*> ParsePath(Lex::FScanner& Scanner);
		TExpected<FPath*> ParsePathRef(Lex::FScanner& Scanner);
		TExpected<FDomainElement*> ParseDomain(Lex::FScanner& Scanner);
		TExpected<FSubpathElement*> ParseSubpath(Lex::FScanner& Scanner);

		FPath* MakePath(FDomainElement* Domain);
		FDomainElement* MakeDomain(FUtf8StringView User, FUtf8StringView Domain, FSubpathElement* Next);
		FSubpathElement* MakeSubpath(FPath* RefPath, FUtf8StringView Identifier, FSubpathElement* Next);

		FParseError ExpectationFailed(uint32 Expected, const Lex::FScanResult& Received);

		// 256B of internal storage should be enough for total path depths up to about 7 levels before touching heap
		FPagedAllocatorWithBuffer<256> Storage { 4096 };
	};

	void* FPagedAllocator::Allocate(uint32 Size, uint32 Alignment)
	{
		if (Size + Alignment > PageSize)
		{
			return nullptr;
		}
		char *Mem = Align(CurrentPage.Current, Alignment), *End = Mem + Size;
		if (CurrentPage.End < End)
		{
			CurrentPage.Begin = static_cast<char*>(UsedPages.Emplace_GetRef(FMemory::Malloc(PageSize)).Get());
			CurrentPage.End = CurrentPage.Begin + PageSize;
			CurrentPage.Current = CurrentPage.Begin;
			Mem = Align(CurrentPage.Current, Alignment);
			End = Mem + Size;
			check(End <= CurrentPage.End);
		}
		CurrentPage.Current = End;
		return Mem;
	}

	TExpected<FPath*> FParser::ParsePath(FUtf8StringView PathString, UE::Core::FVersePathGrammar Grammar)
	{
		Lex::FScanner Scanner { PathString, Grammar };
		TExpected<FPath*> Path = ParsePath(Scanner);
		if (Path && Grammar == UE::Core::FVersePathGrammar::Minimal && !Path.Get()->Domain)
		{
			return FParseError { UTF8TEXT(R"(Minimal grammar does not support parsing bare root path "/")") };
		}
		return Path;
	}

	TExpected<FPath*> FParser::ParsePath(Lex::FScanner& Scanner)
	{
		if (TExpected<FPath*> PathRef = ParsePathRef(Scanner))
		{
			switch (Lex::FScanResult R1 = Scanner.Next(); R1.Code)
			{
			case Lex::END_OF_INPUT:
				return PathRef;
			default:
				Scanner.PutBack(R1);
				return ExpectationFailed(Lex::END_OF_INPUT, R1);
			}
		}
		else
		{
			return MoveTemp(PathRef).GetError();
		}
	}

	TExpected<FPath*> FParser::ParsePathRef(Lex::FScanner& Scanner)
	{
		switch (Lex::FScanResult R1 = Scanner.Next(); R1.Code)
		{
		case u8'/':
			if (TExpected<FDomainElement*> Domain = ParseDomain(Scanner))
			{
				return MakePath(Domain.Get());
			}
			else
			{
				return MoveTemp(Domain).GetError();
			}
		default:
			Scanner.PutBack(R1);
			return ExpectationFailed(u8'/', R1);
		}
	}

	TExpected<FDomainElement*> FParser::ParseDomain(Lex::FScanner& Scanner)
	{
		switch (Lex::FScanResult R1 = Scanner.Next(); R1.Code)
		{
		case Lex::LABEL:
		case Lex::IDENTIFIER_OR_LABEL:
			switch (Lex::FScanResult R2 = Scanner.Next(); R2.Code)
			{
			case u8'/':
				if (TExpected<FSubpathElement*> Subpath = ParseSubpath(Scanner))
				{
					return MakeDomain({}, R1.Token, Subpath.Get());
				}
				else
				{
					return MoveTemp(Subpath).GetError();
				}
			case u8'@':
				switch (Lex::FScanResult R3 = Scanner.Next(); R3.Code)
				{
				case Lex::LABEL:
				case Lex::IDENTIFIER_OR_LABEL:
					switch (Lex::FScanResult R4 = Scanner.Next(); R4.Code)
					{
					case u8'/':
						if (TExpected<FSubpathElement*> Subpath = ParseSubpath(Scanner))
						{
							return MakeDomain(R1.Token, R3.Token, Subpath.Get());
						}
						else
						{
							return MoveTemp(Subpath).GetError();
						}
					default:
						Scanner.PutBack(R4);
						return MakeDomain(R1.Token, R3.Token, nullptr);
					}
				default:
					Scanner.PutBack(R3);
					return ExpectationFailed(Lex::LABEL, R3);
				}
			default:
				Scanner.PutBack(R2);
				return MakeDomain({}, R1.Token, nullptr);
			}
		default:
			Scanner.PutBack(R1);
			return nullptr;
		}
	}

	TExpected<FSubpathElement*> FParser::ParseSubpath(Lex::FScanner& Scanner)
	{
		switch (Lex::FScanResult R1 = Scanner.Next(); R1.Code)
		{
		case u8'(':
			if (TExpected<FPath*> RefPath = ParsePathRef(Scanner))
			{
				if (RefPath.Get()->Domain)
				{
					switch (Lex::FScanResult R2 = Scanner.Next(); R2.Code)
					{
					case u8':':
						switch (Lex::FScanResult R3 = Scanner.Next(); R3.Code)
						{
						case u8')':
							switch (Lex::FScanResult R4 = Scanner.Next(); R4.Code)
							{
							case Lex::IDENTIFIER:
							case Lex::IDENTIFIER_OR_LABEL:
								switch (Lex::FScanResult R5 = Scanner.Next(); R5.Code)
								{
								case u8'/':
									if (TExpected<FSubpathElement*> Subpath = ParseSubpath(Scanner))
									{
										return MakeSubpath(RefPath.Get(), R4.Token, Subpath.Get());
									}
									else
									{
										return MoveTemp(Subpath).GetError();
									}
								default:
									Scanner.PutBack(R5);
									return MakeSubpath(RefPath.Get(), R4.Token, nullptr);
								}
							default:
								Scanner.PutBack(R4);
								return ExpectationFailed(Lex::IDENTIFIER, R4);
							}
						default:
							Scanner.PutBack(R3);
							return ExpectationFailed(u8')', R3);
						}
					default:
						Scanner.PutBack(R2);
						return ExpectationFailed(u8':', R2);
					}
				}
				else
				{
					return FParseError { u8R"~(Reference path "(/:)" is illegal)~" };
				}
			}
			else
			{
				return MoveTemp(RefPath).GetError();
			}
		case Lex::IDENTIFIER:
		case Lex::IDENTIFIER_OR_LABEL:
			switch (Lex::FScanResult R2 = Scanner.Next(); R2.Code)
			{
			case u8'/':
				if (TExpected<FSubpathElement*> Subpath = ParseSubpath(Scanner))
				{
					return MakeSubpath(nullptr, R1.Token, Subpath.Get());
				}
				else
				{
					return MoveTemp(Subpath).GetError();
				}
			default:
				Scanner.PutBack(R2);
				return MakeSubpath(nullptr, R1.Token, nullptr);
			}
		default:
			Scanner.PutBack(R1);
			return ExpectationFailed(Lex::IDENTIFIER, R1);
		}
	}

	FPath* FParser::MakePath(FDomainElement* Domain)
	{
		return Storage.Emplace(FPath { Domain });
	}

	FDomainElement* FParser::MakeDomain(FUtf8StringView User, FUtf8StringView Domain, FSubpathElement* Next)
	{
		return Storage.Emplace(FDomainElement { User, Domain, Next });
	}

	FSubpathElement* FParser::MakeSubpath(FPath* RefPath, FUtf8StringView Identifier, FSubpathElement* Next)
	{
		return Storage.Emplace(FSubpathElement { RefPath, Identifier, Next });
	}

	FParseError FParser::ExpectationFailed(uint32 Expected, const Lex::FScanResult& Received)
	{
		TUtf8StringBuilder<256> Builder;
		Builder.Appendf(u8"At position %d: ", Received.Pos);
		if (Received.Code == Lex::SCAN_FAILED)
		{
			Builder.Append(u8"unrecognized token prefix ");
			Builder.Append(Received.Token);
		}
		else
		{
			Builder.Append(u8"expected ");
			switch (Expected)
			{
			case Lex::IDENTIFIER:
				Builder.Append(u8"identifier");
				break;
			case Lex::LABEL:
				Builder.Append(u8"label");
				break;
			case Lex::IDENTIFIER_OR_LABEL:
				Builder.Append(u8"identifier or label");
				break;
			case Lex::END_OF_INPUT:
				Builder.Append(u8"end of input");
				break;
			default:
				Builder.AppendChar(UTF8CHAR(Expected));
				break;
			}
			Builder.Append(u8"; received ");
			switch (Received.Code)
			{
			case Lex::IDENTIFIER:
				Builder.Append(u8"identifier ");
				Builder.Append(Received.Token);
				break;
			case Lex::LABEL:
				Builder.Append(u8"label ");
				Builder.Append(Received.Token);
				break;
			case Lex::IDENTIFIER_OR_LABEL:
				Builder.Append(u8"identifier or label ");
				Builder.Append(Received.Token);
				break;
			case Lex::END_OF_INPUT:
				Builder.Append(u8"end of input");
				break;
			default:
				Builder.AppendChar(UTF8CHAR(Received.Code));
				break;
			}
		}
		return FParseError { Storage.CopyString(Builder.ToView()) };
	}
} // namespace Parse

static inline uint32& IncrChecked(uint32& RefCount)
{
	++RefCount;
	check(RefCount != 0);
	return RefCount;
}

static inline uint32 IncrChecked(std::atomic<uint32>& RefCount)
{
	uint32 NewCount = RefCount.fetch_add(1, std::memory_order_relaxed) + 1;
	check(NewCount != 0);
	return NewCount;
}

static inline uint32 MaxUint32(uint32 X, uint32 Y) { return (X < Y) ? Y : X; }
static inline uint32 MedianUint32(TArrayView<uint32> Sorted)
{
	if (Sorted.Num() % 2)
	{
		return Sorted[Sorted.Num() / 2];
	}
	else if (!Sorted.IsEmpty())
	{
		uint32 Lo = Sorted[Sorted.Num() / 2 - 1], Hi = Sorted[Sorted.Num() / 2];
		return Lo + (Hi - Lo + 1) / 2;
	}
	else
	{
		return 0;
	}
}

class FPathStringTable
{
public:
	[[nodiscard]]
	const FUtf8String& AddRef(FUtf8StringView String)
	{
		const auto Hash = FKeyFuncs::GetKeyHash(String);
		FSetElementId Id = Map.FindIdByHash(Hash, String);
		if (!Id.IsValidId())
		{
			FStringDataRecord& Record = AllocateRecord();
			Record.StringStorage = String;
			Record.RefCount = 0;

			Map.EmplaceByHash(Hash, Record.StringStorage, &Record);
			Id = Map.FindIdByHash(Hash, String);
			check(Id.IsValidId());
		}
		FStringDataRecord* Record = Map.Get(Id).Value;
		IncrChecked(Record->RefCount);
		return Record->StringStorage;
	}

	void Release(FUtf8StringView String)
	{
		const auto Hash = FKeyFuncs::GetKeyHash(String);
		if (FSetElementId Id = Map.FindIdByHash(Hash, String); Id.IsValidId())
		{
			if (FStringDataRecord* Record = Map.Get(Id).Value; --Record->RefCount == 0)
			{
				Map.Remove(Id);
				Record->StringStorage.Empty();
				FreeList.Push(Record);
			}
		}
	}

	struct FHeapStats
	{
		SIZE_T Map;
		SIZE_T StringRecords;
		SIZE_T FreeList;
		SIZE_T StringData;
	};

	struct FStats
	{
		uint32 NumStrings;
		uint32 CumulativeStringLength;
		uint32 MaxStringLength;
		uint32 MedianStringLength;
		uint32 CumulativeReferences;
		uint32 MaxReferences;
		uint32 MedianReferences;
	};

	FHeapStats GetHeapStats() const
	{
		FHeapStats Heap {};
		Heap.Map = Map.GetAllocatedSize();
		Heap.StringRecords = StringData.GetAllocatedSize();
		Heap.FreeList = FreeList.GetAllocatedSize();
		for (const FStringDataRecord& Record : StringData)
		{
			Heap.StringData += Record.StringStorage.GetAllocatedSize();
		}
		return Heap;
	}

	FStats GetStats() const
	{
		FStats Stats {};
		Stats.NumStrings = Map.Num();

		TArray<uint32> Work;
		Work.Reserve(Stats.NumStrings);
		for (const auto& [K, V] : Map)
		{
			Stats.CumulativeStringLength += K.Len();
			Stats.MaxStringLength = MaxUint32(Stats.MaxStringLength, K.Len());
			Work.Push(K.Len());
		}
		Work.Sort();
		Stats.MedianStringLength = MedianUint32(Work);

		Work.Reset();
		for (const auto& [K, V] : Map)
		{
			Stats.CumulativeReferences += V->RefCount;
			Stats.MaxReferences = MaxUint32(Stats.MaxReferences, V->RefCount);
			Work.Push(V->RefCount);
		}
		Work.Sort();
		Stats.MedianReferences = MedianUint32(Work);

		return Stats;
	}

private:
	struct FStringDataRecord
	{
		FUtf8String StringStorage;
		uint32 RefCount = 0;
	};

	FStringDataRecord& AllocateRecord()
	{
		if (FreeList.IsEmpty())
		{
			return StringData.Emplace_GetRef();
		}
		else
		{
			FStringDataRecord* Record = FreeList.Last();
			FreeList.Pop();
			return *Record;
		}
	}

	struct FKeyFuncs : TDefaultMapKeyFuncs<FUtf8StringView, FStringDataRecord*, false>
	{
		[[nodiscard]] static bool Matches(FUtf8StringView A, FUtf8StringView B)
		{
			return A.Equals(B, ESearchCase::CaseSensitive);
		}

		[[nodiscard]] static uint32 GetKeyHash(FUtf8StringView Key)
		{
			return UE::HashStringFNV1a32(Key);
		}
	};
	TMap<FUtf8StringView, FStringDataRecord*, FDefaultSetAllocator, FKeyFuncs> Map;

	TPagedArray<FStringDataRecord> StringData;
	TPagedArray<FStringDataRecord*> FreeList;
};
} // anonymous namespace

// The FVersePathTable needs to be in a namespace so it may be resolvable from natvis
namespace UE::Core::Private
{
class FVersePathTable
{
public:
	FVersePathTable()
	{
		LLM_SCOPE_BYTAG(VersePathTable);
		FPathRecord& GlobalRootRecord = FindOrAddRecord(InvalidVersePathHandle, InvalidVersePathHandle, u8"");
		check(GlobalRootRecord.Handle == GlobalVersePathRootHandle);
		GlobalRootRecord.RefCount.fetch_add(1, std::memory_order_relaxed);
	}

	[[nodiscard]]
	FWeakVersePath AddRef(FUtf8StringView Path, UE::Core::FVersePathGrammar Grammar)
	{
		LLM_SCOPE_BYTAG(VersePathTable);
		if (UE::Core::FVersePathGrammar() <= Grammar && Grammar < UE::Core::FVersePathGrammar::MaxEnum)
		{
			Parse::FParser Parser;
			if (Parse::TExpected<Parse::FPath*> Parsed = Parser.ParsePath(Path, Grammar))
			{
				if (FReadScopeLock ReadLock(Lock); FPathRecord* Record = FindRecord(Parsed.Get()))
				{
					IncrChecked(Record->RefCount);
					return Record->Handle;
				}
				FWriteScopeLock WriteLock(Lock);
				FPathRecord& Record = FindOrAddRecord(Parsed.Get());
				IncrChecked(Record.RefCount);
				return Record.Handle;
			}
			else
			{
				UE_LOGFMT(LogVersePathTable, Log, "While parsing Verse path {Path}:", Path);
				UE_LOGFMT(LogVersePathTable, Log, "{Error}", Parsed.GetError().Message);
			}
		}
		return InvalidVersePathHandle;
	}

	[[nodiscard]]
	FWeakVersePath AddRef(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement, UE::Core::FVersePathGrammar Grammar)
	{
		LLM_SCOPE_BYTAG(VersePathTable);
		if (ValidatePathComponents(Parent, Nested, TerminalElement, Grammar))
		{
			FUtf8StringView ElementID = TerminalElement;
			TUtf8StringBuilder<128> Canonicalized;
			if (Parent == GlobalVersePathRootHandle)
			{
				ElementID = ToLower(Canonicalized, TerminalElement).ToView();
			}
			if (FReadScopeLock ReadLock(Lock); GetRecord(Parent) && (!Nested || GetRecord(Nested)))
			{
				if (FPathRecord* Record = FindRecord(Parent, Nested, ElementID))
				{
					IncrChecked(Record->RefCount);
					return Record->Handle;
				}
			}
			if (FWriteScopeLock WriteLock(Lock); GetRecord(Parent) && (!Nested || GetRecord(Nested)))
			{
				FPathRecord& Record = FindOrAddRecord(Parent, Nested, ElementID);
				IncrChecked(Record.RefCount);
				return Record.Handle;
			}
		}
		return InvalidVersePathHandle;
	}

	[[nodiscard]]
	FWeakVersePath AddRef(FWeakVersePath Handle)
	{
		LLM_SCOPE_BYTAG(VersePathTable);
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (FPathRecord* Record = GetRecord(Handle))
			{
				IncrChecked(Record->RefCount);
				return Record->Handle;
			}
		}
		return InvalidVersePathHandle;
	}

	void Release(FWeakVersePath Handle)
	{
		if (Handle)
		{
			if (FReadScopeLock ReadLock(Lock); FPathRecord* Record = GetRecord(Handle))
			{
				if (Record->RefCount.fetch_sub(1, std::memory_order_acq_rel) - 1 != 0)
				{
					return;
				}
				Record->RefCount.fetch_add(1, std::memory_order_relaxed);
			}
			FWriteScopeLock WriteLock(Lock);
			ReleaseInternal(Handle);
		}
	}

	[[nodiscard]]
	FUtf8String ToString(FWeakVersePath Handle) const
	{
		FUtf8String Result;
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (const FPathRecord* Record = GetRecord(Handle))
			{
				const int32 Length = Record->Length;
				auto& Data = Result.GetCharArray();
				Data.SetNumUninitialized(Length + 1); // +1 for null terminator
				TExternalStringBuilder<UTF8CHAR> Builder(Data.GetData(), Length);
				ToStringInternal(*Record, Builder);
				check(Builder.Len() == Length);
				Data[Length] = u8'\0';
			}
		}
		return Result;
	}

	FUtf8StringBuilderBase& ToString(FWeakVersePath Handle, FUtf8StringBuilderBase& Builder) const
	{
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (const FPathRecord* Record = GetRecord(Handle))
			{
				return ToStringInternal(*Record, Builder);
			}
		}
		return Builder;
	}

	[[nodiscard]]
	FWeakVersePath GetParent(FWeakVersePath Handle) const
	{
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (const FPathRecord* Record = GetRecord(Handle))
			{
				return Record->Parent;
			}
		}
		return InvalidVersePathHandle;
	}

	[[nodiscard]]
	FWeakVersePath GetNested(FWeakVersePath Handle) const
	{
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (const FPathRecord* Record = GetRecord(Handle))
			{
				return Record->Nested;
			}
		}
		return InvalidVersePathHandle;
	}

	[[nodiscard]]
	FUtf8StringView GetElementID(FWeakVersePath Handle) const
	{
		if (Handle)
		{
			FReadScopeLock ReadLock(Lock);
			if (const FPathRecord* Record = GetRecord(Handle))
			{
				return *Record->TerminalElement;
			}
		}
		return {};
	}

	[[nodiscard]]
	FVersePathBlob::FData BuildBlob(TArrayView<const FStrongVersePath> Paths) const
	{
		using FBlobData = FVersePathBlob::FData;

		if (Paths.IsEmpty())
		{
			return FBlobData {};
		}

		struct FHelper : FBlobData
		{
			FRange AddString(FUtf8StringView String)
			{
				const FRange& Range = StringMap.FindOrAdd(String, FRange { StringDataSize, String.Len() });
				if (Range.Index == StringDataSize)
				{
					StringDataSize += String.Len();
				}
				return Range;
			}

			int32 AddPath(const FVersePathTable& Table, FWeakVersePath Path)
			{
				if (Path == GlobalVersePathRootHandle)
				{
					return -1;
				}
				const uint32 Hash = GetTypeHash(Path);
				if (const FMapEntry* pEntry = HierarchyMap.FindByHash(Hash, Path))
				{
					return pEntry->Index;
				}
				else
				{
					const FPathRecord* PathRecord = Table.GetRecord(Path);
					check(PathRecord); // FVersePathBlob::FBuilder should not allow stale or invalid handles into its Paths array
					const int32 ParentIndex = AddPath(Table, PathRecord->Parent);
					const FWeakVersePath NestedPath = PathRecord->Nested;
					const int32 NestedIndex = NestedPath ? AddPath(Table, NestedPath) : -1;
					const FRange ElementID = AddString(*PathRecord->TerminalElement);
					const FMapEntry Entry = { HierarchyMap.Num(), { ParentIndex, NestedIndex, ElementID } };
					return HierarchyMap.AddByHash(Hash, Path, Entry).Index;
				}
			}

			FBlobData& Finalize()
			{
				HierarchyArray.SetNum(HierarchyMap.Num());
				for (const auto& [Path, MapEntry] : HierarchyMap)
				{
					HierarchyArray[MapEntry.Index] = MapEntry.Entry;
				}

				StringData.SetNumZeroed(StringDataSize);
				for (const auto& [String, Range] : StringMap)
				{
					check(String.Len() == Range.Length);
					check(Range.Index >= 0 && Range.Length >= 0 && Range.Index + Range.Length <= StringData.Num());
					FMemory::Memcpy(StringData.GetData() + Range.Index, String.GetData(), Range.Length * sizeof(UTF8CHAR));
				}

				return *this;
			}

			// Strings are already deduplicated by FPathStringTable so it's sufficient to directly compare data pointer & length
			struct FKeyFuncs : TDefaultMapKeyFuncs<FUtf8StringView, const FRange, false>
			{
				[[nodiscard]] static bool Matches(FUtf8StringView A, FUtf8StringView B)
				{
					return A.GetData() == B.GetData() && A.Len() == B.Len();
				}

				[[nodiscard]] static uint32 GetKeyHash(FUtf8StringView Key)
				{
					return HashCombineFast(GetTypeHashHelper(Key.GetData()), GetTypeHashHelper(Key.Len()));
				}
			};

			struct FMapEntry
			{
				int32 Index;
				FHierarchyEntry Entry;
			};

			TMap<FUtf8StringView, const FRange, FDefaultSetAllocator, FKeyFuncs> StringMap;
			TMap<FWeakVersePath, const FMapEntry> HierarchyMap;
			int32 StringDataSize = 0;
		} Helper;

		Helper.PublicToInternal.Reserve(Paths.Num());
		for (FReadScopeLock ReadLock(Lock); FWeakVersePath Path : Paths)
		{
			int32 Index = Helper.AddPath(*this, Path);
			check((Index < 0) == (Path == GlobalVersePathRootHandle));
			Helper.PublicToInternal.Add(Index);
		}
		return MoveTemp(Helper.Finalize());
	}

	[[nodiscard]]
	TArray<FStrongVersePath> CommitBlob(const FVersePathBlob::FData& Blob)
	{
		using FBlobData = FVersePathBlob::FData;

		TArray<FStrongVersePath> Result;
		Result.Reserve(Blob.PublicToInternal.Num());

		if (Blob.PublicToInternal.IsEmpty())
		{
			return Result;
		}

		LLM_SCOPE_BYTAG(VersePathTable);

		// We could take certain shortcuts for blob data that results from BuildBlob, which I call "conformant data." However, a corrupt, arbitrary,
		// or even maliciously constructed blob should not crash the engine or, worse, create an inconsitent state in the path table. Some of the
		// cases that should never arise from conformant data are guarded by 'ensure'. Other places where we must guard against nonconformant data are
		// commented with 'Pedantic'.

		const auto GetString = [&Blob](const FBlobData::FRange& Range) -> FUtf8StringView
			{
				if (ensureMsgf(Range.Index >= 0 && Range.Length >= 0 && Range.Index + Range.Length <= Blob.StringData.Num(),
					TEXT("Likely corrupt FVersePathBlob. Index = %d, Length = %d, DataSize = %d"),
					Range.Index, Range.Length, Blob.StringData.Num()))
				{
					return { Blob.StringData.GetData() + Range.Index, Range.Length };
				}
				return {};
			};

		TArray<FWeakVersePath> Internal;
		Internal.Reserve(Blob.HierarchyArray.Num());

		TUtf8StringBuilder<128> Canonicalized;

		FWriteScopeLock WriteLock(Lock);
		for (const FBlobData::FHierarchyEntry& Entry : Blob.HierarchyArray)
		{
			FWeakVersePath Handle = InvalidVersePathHandle;
			if (ensureMsgf(Entry.Parent < Internal.Num() && Entry.Nested < Internal.Num(),
				TEXT("Likely corrupt FVersePathBlob. Parent = %d, Nested = %d, ArraySize = %d"),
				Entry.Parent, Entry.Nested, Internal.Num()))
			{
				const FWeakVersePath Parent = (Entry.Parent < 0) ? GlobalVersePathRootHandle : Internal[Entry.Parent];
				const FWeakVersePath Nested = (Entry.Nested < 0) ? InvalidVersePathHandle : Internal[Entry.Nested];
				FUtf8StringView ElementID = GetString(Entry.ElementID);
				// Compiler-generated paths can be serialized into blobs, so always use permissive grammar when committing blobs
				if (ensureMsgf(ValidatePathComponents(Parent, Nested, ElementID, UE::Core::FVersePathGrammar::Permissive), TEXT("Likely corrupt FVersePathBlob.")))
				{
					const FPathRecord* ParentRecord = GetRecord(Parent);
					check(ParentRecord && (!Nested || GetRecord(Nested)));
					if (!ParentRecord->Parent)
					{
						// Pedantic: conformant data will already be canonicalized.
						Canonicalized.Reset();
						ElementID = ToLower(Canonicalized, ElementID).ToView();
					}
					FPathRecord& Record = FindOrAddRecord(Parent, Nested, ElementID);
					Handle = Record.Handle;
					// Pedantic: for conformant data, every path in the HierarchyArray will be referenced either directly or indirectly in the Result
					// array, making this increment and the following Release pass mutually redundant.
					IncrChecked(Record.RefCount);
				}
			}
			Internal.Emplace(Handle);
		}

		constexpr FStrongVersePath::FInternal NoLock {};
		for (const int32 FromIndex : Blob.PublicToInternal)
		{
			const FWeakVersePath Handle = (FromIndex < 0)
				? GlobalVersePathRootHandle
				: ensureMsgf(FromIndex < Internal.Num(),
							 TEXT("Likely corrupt FVersePathBlob. Index = %d, ArraySize = %d"),
							 FromIndex, Internal.Num())
					? Internal[FromIndex]
					: InvalidVersePathHandle;
			if (FPathRecord* Record = GetRecord(Handle))
			{
				IncrChecked(Record->RefCount);
			}
			else
			{
				check(!Handle);
			}
			Result.Emplace(NoLock, Handle);
		}

		// Pedantic: for conformant data, every path in the HierarchyArray will be referenced either directly or indirectly in the Result array,
		// making this Release pass and the preceding increment mutually redundant.
		for (const FWeakVersePath& Handle : Internal)
		{
			ReleaseInternal(Handle);
		}
		return Result;
	}

	struct FHeapStats
	{
		SIZE_T PathTable;
		SIZE_T FreeList;
		SIZE_T PathMap;
		FPathStringTable::FHeapStats StringTable;
	};

	struct FStats
	{
		uint32 NumPaths;
		uint32 CumulativePathLength;
		uint32 MaxPathLength;
		uint32 MedianPathLength;
		uint32 CumulativePathDepth;
		uint32 MaxPathDepth;
		uint32 MedianPathDepth;
		uint32 CumulativeReferences;
		uint32 MaxReferences;
		uint32 MedianReferences;
		uint32 CumulativeInternalReferences;
		FPathStringTable::FStats StringTable;
	};

	FHeapStats GetHeapStats() const
	{
		FHeapStats Heap {};
		const FReadScopeLock ReadLock(Lock);
		Heap.PathTable = PathTable.GetAllocatedSize();
		Heap.FreeList = FreeList.GetAllocatedSize();
		Heap.PathMap = PathMap.GetAllocatedSize();
		Heap.StringTable = StringTable.GetHeapStats();
		return Heap;
	}

	FStats GetStats() const
	{
		const auto GetDepth = [this](const FPathRecord* Record)
			{
				uint32 Depth = 0;
				while ((Record = GetRecord(Record->Parent)))
				{
					++Depth;
				}
				return Depth;
			};

		FStats Stats {};
		const FReadScopeLock ReadLock(Lock);
		Stats.NumPaths = PathMap.Num();

		TArray<uint32> Work;
		Work.Reserve(Stats.NumPaths);
		for (const auto& [K, V] : PathMap)
		{
			const uint32 Length = GetRecord(V)->Length;
			Stats.CumulativePathLength += Length;
			Stats.MaxPathLength = MaxUint32(Stats.MaxPathLength, Length);
			Work.Push(Length);
		}
		Work.Sort();
		Stats.MedianPathLength = MedianUint32(Work);

		Work.Reset();
		for (const auto& [K, V] : PathMap)
		{
			const uint32 Depth = GetDepth(GetRecord(V));
			Stats.CumulativePathDepth += Depth;
			Stats.MaxPathDepth = MaxUint32(Stats.MaxPathDepth, Depth);
			Work.Push(Depth);
		}
		Work.Sort();
		Stats.MedianPathDepth = MedianUint32(Work);

		Work.Reset();
		Stats.CumulativeInternalReferences = 1; // hardcoded reference to global root
		for (const auto& [K, V] : PathMap)
		{
			const FPathRecord* const Record = GetRecord(V);
			const uint32 RefCount = Record->RefCount.load(std::memory_order_relaxed);
			Stats.CumulativeReferences += RefCount;
			Stats.MaxReferences = MaxUint32(Stats.MaxReferences, RefCount);
			Work.Push(RefCount);
			Stats.CumulativeInternalReferences += !!Record->Parent + !!Record->Nested;
		}
		Work.Sort();
		Stats.MedianReferences = MedianUint32(Work);

		Work.Empty();
		Stats.StringTable = StringTable.GetStats();

		return Stats;
	}

private:
	[[nodiscard]]
	static bool CheckElementFormat(FWeakVersePath Parent, FUtf8StringView ElementID, UE::Core::FVersePathGrammar Grammar)
	{
		Lex::FScanner Scanner { ElementID, Grammar };
		// We should check Parent's Parent to see if it's a root, but we need to hold the lock to do that, so do this instead
		if (Parent == GlobalVersePathRootHandle)
		{
			// Top-level element
			switch (Scanner.Next().Code)
			{
			case Lex::LABEL:
			case Lex::IDENTIFIER_OR_LABEL:
				switch (Scanner.Next().Code)
				{
				case u8'@':
					switch (Scanner.Next().Code)
					{
					case Lex::LABEL:
					case Lex::IDENTIFIER_OR_LABEL:
						return Scanner.Next().Code == Lex::END_OF_INPUT;
					default:
						return false;
					}
				case Lex::END_OF_INPUT:
					return true;
				default:
					return false;
				}
			default:
				return false;
			}
		}
		else
		{
			// Other elements
			switch (Scanner.Next().Code)
			{
			case Lex::IDENTIFIER:
			case Lex::IDENTIFIER_OR_LABEL:
				return Scanner.Next().Code == Lex::END_OF_INPUT;
			default:
				return false;
			}
		}
	}

	[[nodiscard]]
	static bool ValidatePathComponents(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView ElementID, UE::Core::FVersePathGrammar Grammar)
	{
		return Parent
			&& (UE::Core::FVersePathGrammar() <= Grammar) && (Grammar < UE::Core::FVersePathGrammar::MaxEnum)
			&& CheckElementFormat(Parent, ElementID, Grammar)
			&& (Parent != GlobalVersePathRootHandle || !Nested)
			&& Nested != GlobalVersePathRootHandle
			&& (Grammar != UE::Core::FVersePathGrammar::Minimal || !Nested);
	}

	static TStringBuilderBase<UTF8CHAR>& ToLower(TStringBuilderBase<UTF8CHAR>& Builder, FUtf8StringView View)
	{
		Algo::Transform(View, AppendChars(Builder), TChar<UTF8CHAR>::ToLower);
		return Builder;
	}

	[[nodiscard]]
	FPathRecord& AllocateRecord()
	{
		FWeakVersePath Handle;
		if (FreeList.IsEmpty())
		{
			check(uint32(PathTable.Num()) < InvalidVersePathHandle.Index);
			Handle = { uint32(PathTable.Num()), 0 };
			FPathRecord& Record = PathTable.Emplace_GetRef();
			Record.Handle = Handle;
			return Record;
		}
		else
		{
			Handle = FreeList.Last();
			FreeList.Pop();
			FPathRecord& Record = PathTable[Handle.Index];
			Record.Handle = Handle;
			return Record;
		}
	}

	[[nodiscard]]
	static uint32 GetHash(const FPathRecord* ParentRecord, const FPathRecord* NestedRecord, FUtf8StringView TerminalElement)
	{
		uint32 Hash = 0;
		if (ParentRecord)
		{
			Hash = HashCombineFast(Hash, ParentRecord->Hash);
		}
		if (NestedRecord)
		{
			Hash = HashCombineFast(Hash, NestedRecord->Hash);
		}
		return HashCombineFast(Hash, UE::HashStringFNV1a32(TerminalElement));
	}

	[[nodiscard]]
	FPathRecord* FindRecord(uint32 Hash, FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement)
	{
		for (auto Iterator = PathMap.CreateConstKeyIterator(Hash); Iterator; ++Iterator)
		{
			if (FPathRecord* Record = GetRecord(Iterator.Value()))
			{
				if (Parent == Record->Parent &&
					Nested == Record->Nested &&
					TerminalElement.Equals(*Record->TerminalElement, ESearchCase::CaseSensitive))
				{
					return Record;
				}
			}
		}
		return nullptr;
	}

	[[nodiscard]]
	FPathRecord* FindRecord(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement)
	{
		const FPathRecord *ParentRecord = GetRecord(Parent), *NestedRecord = GetRecord(Nested);
		uint32 Hash = GetHash(ParentRecord, NestedRecord, TerminalElement);

		return FindRecord(Hash, Parent, Nested, TerminalElement);
	}

	[[nodiscard]]
	FPathRecord& FindOrAddRecord(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement)
	{
		FPathRecord *ParentRecord = GetRecord(Parent), *NestedRecord = GetRecord(Nested);
		uint32 Hash = GetHash(ParentRecord, NestedRecord, TerminalElement);

		if (FPathRecord* Record = FindRecord(Hash, Parent, Nested, TerminalElement))
		{
			return *Record;
		}

		FPathRecord& Record = AllocateRecord();
		Record.RefCount.store(0, std::memory_order_relaxed);
		Record.Hash = Hash;
		Record.Length = TerminalElement.Len() + (Parent ? 0 : 1); // +1 for root elements' terminal "/" (special case)
		Record.Parent = Parent;
		Record.Nested = Nested;
		Record.TerminalElement = &StringTable.AddRef(TerminalElement);
		if (ParentRecord)
		{
			IncrChecked(ParentRecord->RefCount);
			Record.Length += ParentRecord->Length
				+ (ParentRecord->Parent ? 1 : 0); // +1 for interstitial "/" unless parent is a root element which already ends with "/" (special case)
		}
		if (NestedRecord)
		{
			IncrChecked(NestedRecord->RefCount);
			Record.Length += NestedRecord->Length + 3; // +3 for enclosing "(...:)"
		}
		PathMap.Add(Hash, Record.Handle);
		return Record;
	}

	static FUtf8StringBuilderBase& Canonicalize(FUtf8StringBuilderBase& Builder, const Parse::FDomainElement& Domain)
	{
		if (Domain.User.IsEmpty())
		{
			ToLower(Builder, Domain.Domain);
		}
		else
		{
			FUtf8StringView DomainView { Domain.User.GetData(), int32(Domain.Domain.GetData() - Domain.User.GetData()) + Domain.Domain.Len() };
			ToLower(Builder, DomainView);
		}
		return Builder;
	}

	[[nodiscard]]
	FPathRecord* FindRecord(const Parse::FPath* Root)
	{
		if (Root->Domain)
		{
			TUtf8StringBuilder<128> DomainString;
			Canonicalize(DomainString, *Root->Domain);
			FPathRecord* TerminalRecord = FindRecord(GlobalVersePathRootHandle, InvalidVersePathHandle, DomainString.ToView());
			for (const Parse::FSubpathElement* Element = Root->Domain->Next; TerminalRecord && Element; Element = Element->Next)
			{
				FWeakVersePath Parent = TerminalRecord->Handle;
				FWeakVersePath Nested = InvalidVersePathHandle;
				if (Element->RefPath)
				{
					if (const FPathRecord* NestedRecord = FindRecord(Element->RefPath))
					{
						Nested = NestedRecord->Handle;
					}
					else
					{
						return nullptr;
					}
				}
				TerminalRecord = FindRecord(Parent, Nested, Element->Identifier);
			}
			return TerminalRecord;
		}
		else
		{
			return GetRecord(GlobalVersePathRootHandle);
		}
	}

	[[nodiscard]]
	FPathRecord& FindOrAddRecord(const Parse::FPath* Root)
	{
		if (Root->Domain)
		{
			TUtf8StringBuilder<128> DomainString;
			Canonicalize(DomainString, *Root->Domain);
			FPathRecord* TerminalRecord = &FindOrAddRecord(GlobalVersePathRootHandle, InvalidVersePathHandle, DomainString.ToView());
			for (const Parse::FSubpathElement* Element = Root->Domain->Next; Element; Element = Element->Next)
			{
				FWeakVersePath Parent = TerminalRecord->Handle;
				FWeakVersePath Nested = InvalidVersePathHandle;
				if (Element->RefPath)
				{
					Nested = FindOrAddRecord(Element->RefPath).Handle;
				}
				TerminalRecord = &FindOrAddRecord(Parent, Nested, Element->Identifier);
			}
			return *TerminalRecord;
		}
		else
		{
			return *GetRecord(GlobalVersePathRootHandle);
		}
	}

	void ReleaseInternal(FWeakVersePath Handle)
	{
		if (FPathRecord* Record = GetRecord(Handle))
		{
			if (Record->RefCount.fetch_sub(1, std::memory_order_relaxed) - 1 == 0)
			{
				check(Record->Handle != GlobalVersePathRootHandle);
				PathMap.RemoveSingle(Record->Hash, Record->Handle);

				FPathRecord Tmp {};
				Swap(*Record, Tmp);
				FreeList.Add({ Tmp.Handle.Index, Tmp.Handle.Generation + 1u });
				if (ensure(Tmp.TerminalElement))
				{
					StringTable.Release(*Tmp.TerminalElement);
				}
				ReleaseInternal(Tmp.Parent);
				ReleaseInternal(Tmp.Nested);
			}
		}
	}

	FUtf8StringBuilderBase& ToStringInternal(const FPathRecord& Record, FUtf8StringBuilderBase& Builder) const
	{
		ToStringRecursive(Record, Builder);
		if (!Record.Parent)
		{
			// Special case for root path "/" which ends with '/'
			Builder.AppendChar(u8'/');
		}
		return Builder;
	}

	FUtf8StringBuilderBase& ToStringRecursive(const FPathRecord& Record, FUtf8StringBuilderBase& Builder) const
	{
		const FPathRecord* const Parent = GetRecord(Record.Parent);
		const FPathRecord* const Nested = GetRecord(Record.Nested);
		check(!Record.Parent || Parent);
		check(!Record.Nested || Nested);
		if (Parent)
		{
			ToStringRecursive(*Parent, Builder);
			Builder.AppendChar(u8'/');
		}
		if (Nested)
		{
			Builder.AppendChar(u8'(');
			ToStringInternal(*Nested, Builder);
			Builder.Append(u8":)");
		}
		Builder.Append(*Record.TerminalElement);
		return Builder;
	}

	[[nodiscard]]
	FPathRecord* GetRecord(FWeakVersePath Handle)
	{
		if (Handle.Index < uint32(PathTable.Num()))
		{
			if (FPathRecord& Record = PathTable[Handle.Index]; Handle == Record.Handle)
			{
				return &Record;
			}
		}
		return nullptr;
	}

	[[nodiscard]]
	const FPathRecord* GetRecord(FWeakVersePath Handle) const
	{
		if (Handle.Index < uint32(PathTable.Num()))
		{
			if (const FPathRecord& Record = PathTable[Handle.Index]; Handle == Record.Handle)
			{
				return &Record;
			}
		}
		return nullptr;
	}

protected:
	// Address of the paged record storage, published to natvis via GDebuggingState (see Unreal.natvis).
	[[nodiscard]] const void* GetRecordStorageForDebug() const { return &PathTable; }

private:
	FPathStringTable StringTable;
	TPagedArray<FPathRecord> PathTable;
	TPagedArray<FWeakVersePath> FreeList;
	TMultiMap<uint32, FWeakVersePath> PathMap;

	// If these fail, please update the constants in Engine/Extras/VisualStudioDebugging/Unreal.natvis
	static_assert(decltype(PathTable)::MaxPerPage() == 16384 / sizeof(FPathRecord), "Natvis constants out of sync with TPagedArray's page size");
	static_assert(sizeof(TArray<FPathRecord>) == sizeof(void*) + 2 * sizeof(int32), "Natvis constants out of sync with TArray's layout");
	static_assert(FVersePathTableDebugVisualizer::RecordsPerPage == decltype(PathTable)::MaxPerPage(), "FVersePathTableDebugVisualizer::RecordsPerPage out of sync with TPagedArray's page capacity");

	mutable FRWLock Lock;
};
} // namespace UE::Core::Private

namespace
{
static UE::Core::Private::FVersePathTable& GetGlobalVersePathTable()
{
	static struct FNatVisiblePathTable : UE::Core::Private::FVersePathTable
	{
		FNatVisiblePathTable()
		{
			EVisualizerDebuggingStateResult Result = FVisualizerDebuggingState::Assign(FGuid(0xF6AEC67C, 0xE07D4C54, 0xB2632F20, 0x67A97EAF),
				const_cast<void*>(GetRecordStorageForDebug()));
		}
	} PathTable;
	return PathTable;
}

// The path table is shared by every thread, so a transaction can't roll back its reference counts. As TSharedPtr does, a
// reference taken in the closed is taken in the open and given back if the transaction aborts.
template<typename AcquireType>
static UE::Core::FWeakVersePath AcquireTransactionally(const AcquireType& Acquire)
{
	UE::Core::FWeakVersePath Handle = UE::Core::InvalidVersePathHandle;
	UE_AUTORTFM_OPEN
	{
		Handle = Acquire();
	};
	if (Handle && AutoRTFM::IsClosed())
	{
		UE_AUTORTFM_ONABORT(Handle)
		{
			GetGlobalVersePathTable().Release(Handle);
		};
	}
	return Handle;
}

// An abort brings back the strong handle that owned the reference, so a release in the closed waits for the commit.
static void ReleaseTransactionally(UE::Core::FWeakVersePath Handle)
{
	if (!Handle)
	{
		return;
	}
	if (AutoRTFM::IsClosed())
	{
		UE_AUTORTFM_ONCOMMIT(Handle)
		{
			GetGlobalVersePathTable().Release(Handle);
		};
	}
	else
	{
		GetGlobalVersePathTable().Release(Handle);
	}
}

template<typename CharT>
static TUtf8StringBuilder<256> ConvertToUTF8(TStringView<CharT> View)
{
	return TUtf8StringBuilder<256> { InPlace, View };
}
}

namespace UE::Core::Private
{
// Defined out-of-line so that merely constructing FVersePathTableDebugVisualizer in another module (through UE_VISUALIZERS_HELPERS) emits FPathRecord's debug info there.
FVersePathTableDebugVisualizer::FVersePathTableDebugVisualizer(FClangKeepDebugInfo) {}
}

static void DumpVersePathTableStats()
{
	const auto LogSize = [](FAnsiStringView Desc, SIZE_T Size)
		{
			FAnsiStringView Unit = "B";
			double SizeF = double(Size);
			if (Size >= (1u << 20))
			{
				SizeF /= (1024.0 * 1024.0);
				Unit = "MiB";
			}
			else if (Size >= (1u << 10))
			{
				SizeF /= 1024.0;
				Unit = "KiB";
			}
			UE_LOGFMT(LogVersePathTable, Log, "{Desc}{SizeF}{Unit}", Desc, SizeF, Unit);
		};

	using FVersePathTable = UE::Core::Private::FVersePathTable;
	const FVersePathTable& PathTable = GetGlobalVersePathTable();
	const FVersePathTable::FHeapStats HeapStats = PathTable.GetHeapStats();
	const FVersePathTable::FStats Stats = PathTable.GetStats();

	const double AveragePathLength = Stats.CumulativePathLength * 1.0 / Stats.NumPaths;
	const double AveragePathDepth = Stats.CumulativePathDepth * 1.0 / Stats.NumPaths;
	const double AveragePathRefCount = Stats.CumulativeReferences * 1.0 / Stats.NumPaths;
	const uint32 ExternalPathRefCount = Stats.CumulativeReferences - Stats.CumulativeInternalReferences;
	const double AverageStringLength = Stats.StringTable.CumulativeStringLength * 1.0 / Stats.StringTable.NumStrings;
	const double AverageStringRefCount = Stats.StringTable.CumulativeReferences * 1.0 / Stats.StringTable.NumStrings;

	const SIZE_T DataStructureSize = HeapStats.PathTable + HeapStats.PathMap + HeapStats.FreeList
		+ HeapStats.StringTable.Map + HeapStats.StringTable.StringRecords + HeapStats.StringTable.FreeList;
	const SIZE_T StringDataSize = HeapStats.StringTable.StringData;

	UE_LOGFMT(LogVersePathTable, Log, "Verse Path Table Stats");
	UE_LOGFMT(LogVersePathTable, Log, "  Known Paths: {NumPaths}", Stats.NumPaths);
	UE_LOGFMT(LogVersePathTable, Log, "  Average Path Length: {Length}", AveragePathLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Maximum Path Length: {Length}", Stats.MaxPathLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Median Path Length:  {Length}", Stats.MedianPathLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Average Path Depth: {Depth}", AveragePathDepth);
	UE_LOGFMT(LogVersePathTable, Log, "  Maximum Path Depth: {Depth}", Stats.MaxPathDepth);
	UE_LOGFMT(LogVersePathTable, Log, "  Median Path Depth:  {Depth}", Stats.MedianPathDepth);
	UE_LOGFMT(LogVersePathTable, Log, "  Average Ref Count: {RefCount}", AveragePathRefCount);
	UE_LOGFMT(LogVersePathTable, Log, "  Maximum Ref Count: {RefCount}", Stats.MaxReferences);
	UE_LOGFMT(LogVersePathTable, Log, "  Median Ref Count:  {RefCount}", Stats.MedianReferences);
	UE_LOGFMT(LogVersePathTable, Log, "  External Ref Count: {RefCount}", ExternalPathRefCount);
	UE_LOGFMT(LogVersePathTable, Log, "  Unique Path Segments: {NumStrings}", Stats.StringTable.NumStrings);
	UE_LOGFMT(LogVersePathTable, Log, "  Average Path Segment Length: {Length}", AverageStringLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Maximum Path Segment Length: {Length}", Stats.StringTable.MaxStringLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Median Path Segment Length:  {Length}", Stats.StringTable.MedianStringLength);
	UE_LOGFMT(LogVersePathTable, Log, "  Average Path Segment Ref Count: {RefCount}", AverageStringRefCount);
	UE_LOGFMT(LogVersePathTable, Log, "  Maximum Path Segment Ref Count: {RefCount}", Stats.StringTable.MaxReferences);
	UE_LOGFMT(LogVersePathTable, Log, "  Median Path Segment Ref Count:  {RefCount}", Stats.StringTable.MedianReferences);
	LogSize("  Data Structure Size: ", DataStructureSize);
	LogSize("  String Data Size: ", StringDataSize);
}

namespace UE::Core
{
// The path table guards itself with a plain lock, which the closed can't take, so queries read it in the open. Transactions
// never write the table, so these reads see only committed state and have nothing to roll back.
FUtf8String FWeakVersePath::ToString() const
{
	// Open() copy-constructs the string in the closed, so an abort frees it.
	return AutoRTFM::Open([Path = *this] { return GetGlobalVersePathTable().ToString(Path); });
}

FUtf8StringBuilderBase& FWeakVersePath::ToString(FUtf8StringBuilderBase& Builder) const
{
	if (AutoRTFM::IsClosed())
	{
		// Filling the builder from an open block would hide those writes from the transaction, so an abort couldn't undo them.
		return Builder.Append(ToString());
	}
	return GetGlobalVersePathTable().ToString(*this, Builder);
}

FWeakVersePath FWeakVersePath::GetParent() const
{
	FWeakVersePath Parent = InvalidVersePathHandle;
	UE_AUTORTFM_OPEN
	{
		Parent = GetGlobalVersePathTable().GetParent(*this);
	};
	return Parent;
}

FWeakVersePath FWeakVersePath::GetNested() const
{
	FWeakVersePath Nested = InvalidVersePathHandle;
	UE_AUTORTFM_OPEN
	{
		Nested = GetGlobalVersePathTable().GetNested(*this);
	};
	return Nested;
}

FUtf8StringView FWeakVersePath::GetElementID() const
{
	FUtf8StringView ElementID;
	UE_AUTORTFM_OPEN
	{
		ElementID = GetGlobalVersePathTable().GetElementID(*this);
	};
	return ElementID;
}

FStrongVersePath::FStrongVersePath(FWeakVersePath Weak)
	: Handle(AcquireTransactionally([Weak] { return GetGlobalVersePathTable().AddRef(Weak); }))
{
}

FStrongVersePath::FStrongVersePath(FUtf8StringView Path, FVersePathGrammar Grammar)
	: Handle(AcquireTransactionally([Path, Grammar] { return GetGlobalVersePathTable().AddRef(Path, Grammar); }))
{
}

FStrongVersePath::FStrongVersePath(FWideStringView Path, FVersePathGrammar Grammar)
	: FStrongVersePath(ConvertToUTF8(Path).ToView(), Grammar)
{
}

FStrongVersePath::FStrongVersePath(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement, FVersePathGrammar Grammar)
	: Handle(AcquireTransactionally([Parent, Nested, TerminalElement, Grammar] { return GetGlobalVersePathTable().AddRef(Parent, Nested, TerminalElement, Grammar); }))
{
}

FStrongVersePath::FStrongVersePath(const FStrongVersePath& Other)
	: FStrongVersePath(Other.Handle)
{
}

FStrongVersePath::FStrongVersePath(FInternal, FWeakVersePath Handle)
	: Handle(Handle)
{
}

FStrongVersePath& FStrongVersePath::operator =(const FStrongVersePath& Other)
{
	if (Handle != Other.Handle)
	{
		Reset(AcquireTransactionally([OtherHandle = Other.Handle] { return GetGlobalVersePathTable().AddRef(OtherHandle); }));
	}
	return *this;
}

void FStrongVersePath::Reset(FWeakVersePath H)
{
	Swap(Handle, H);
	ReleaseTransactionally(H);
}

FVersePathBlob::FVersePathBlob(FData Data)
	: Data { MoveTemp(Data) }
{
}

int32 FVersePathBlob::FBuilder::Add(FStrongVersePath Path)
{
	if (Path)
	{
		const uint32 Hash = GetTypeHash(Path);
		if (const int32* const pIndex = Map.FindByHash(Hash, Path.ToWeak()))
		{
			return *pIndex;
		}
		const int32 Index = Paths.Num();
		Map.EmplaceByHash(Hash, Paths.Emplace_GetRef(MoveTemp(Path)).ToWeak(), Index);
		return Index;
	}
	return INDEX_NONE;
}

FVersePathBlob FVersePathBlob::FBuilder::Build() const
{
	return GetGlobalVersePathTable().BuildBlob(Paths);
}

TArray<FStrongVersePath> FVersePathBlob::Commit() const
{
	return GetGlobalVersePathTable().CommitBlob(Data);
}

static inline FArchive& operator <<(FArchive& Ar, FVersePathBlob::FData::FRange& R)
{
	Ar << R.Index;
	Ar << R.Length;
	return Ar;
}

static inline FArchive& operator <<(FArchive& Ar, FVersePathBlob::FData::FHierarchyEntry& E)
{
	Ar << E.Parent;
	Ar << E.Nested;
	Ar << E.ElementID;
	return Ar;
}

static inline FArchive& operator <<(FArchive& Ar, FVersePathBlob::FData& BlobData)
{
	Ar << BlobData.HierarchyArray;
	Ar << BlobData.PublicToInternal;
	Ar << BlobData.StringData;
	return Ar;
}

FArchive& FVersePathBlob::Serialize(FArchive& Ar)
{
	Ar << Data;
	return Ar;
}

}
