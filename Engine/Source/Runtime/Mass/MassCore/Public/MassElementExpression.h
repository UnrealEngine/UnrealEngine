// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <atomic>
#include <type_traits>
#include "Concepts/ConvertibleTo.h"
#include "Concepts/DerivedFrom.h"
#include "Concepts/SameAs.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Misc/MemStack.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"
#include "Mass/EntityHandle.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MASSCORE_API

class UScriptStruct;

namespace UE::Mass
{
	/** Token stream encoding for expression evaluation. */
	enum class EMassExpressionToken : uint8
	{
		And,
		Or,
		Not,
		ScopeOpen,
		ScopeClose,
	};

	/**
	 * Abstract stream passed to element Export/Import functions to decouple serialization logic
	 * from the underlying format.
	 */
	class FMassExpressionStream
	{
	public:
		virtual ~FMassExpressionStream() = default;

		/** Called by Export to append a text token to the output. */
		virtual void Append(FStringView Text) = 0;
	};

	/** Satisfied when T derives from one of the listed Types. */
	template<typename T, typename... Types>
	concept CMassOneOf = (UE::CDerivedFrom<T, Types> || ...);

	/** Tag type for domains with no compile-time context. */
	struct FMassNoCompileArguments {};

	/** Tag type for domains with no match-time context. */
	struct FMassNoMatchArguments {};

	/**
	 * Match context for the default Mass expression domain.
	 * Provides the set of struct types that are currently available for evaluation.
	 */
	struct FMassMatchContext
	{
		TConstArrayView<TWeakObjectPtr<const UScriptStruct>> AvailableTypes;
	};

	/** Duck-typing concept for expression stream types. Any type providing Append qualifies. */
	template<typename T>
	concept CMassExpressionStreamType = requires(T& Stream, FStringView Text)
	{
		{ Stream.Append(Text) } -> CSameAs<void>;
	};

	// Forward declarations so TMassExpressionDomain can expose matcher types as associated types.
	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	struct TMassElementExpressionMatcher;
	template<typename CompileArguments, typename MatchArguments, CMassExpressionStreamType StreamArguments, typename Instance>
	struct TMassInstanceExpressionMatcher;

	/** Result returned by a domain element's static Import() when rebuilding an expression through a builder. */
	enum class EImportResult : uint8
	{
		Success,        // token matched and element added to the builder
		MatchFailure,   // not this element's token — try the next candidate
		ImportFailure,  // this element's token, but the data is malformed or unresolvable
	};

	// Forward declaration — full definition is in MassElementExpressionSerializer.h.
	struct FTokenIterator;

	/** Heap-allocated bit mask. Used for external-facing APIs (BatchMatchInstances output, etc.). */
	using FMassExpressionMask = TBitArray<>;

	/**
	 * FMemStack-allocated bit mask. Used by TBatchExpressionTraversal and BatchEvaluate
	 * overrides. Lifetime is scoped to the enclosing FMemMark.
	 */
	using FMassExpressionFrameMask = TBitArray<TMemStackAllocator<>>;

	/** Concept satisfied by compiled expression types produced by FCollector::Compile(). */
	template<typename T>
	concept CMassExpression = requires(const T& Expr, int32 Index)
	{
		{ Expr.GetTokens() };
		{ Expr.NumElements() } -> CConvertibleTo<int32>;
		{ Expr.GetElement(Index) };
		{ Expr.IsEmpty() } -> CConvertibleTo<bool>;
		// Slab and scope-table accessors required by all traversals.
		{ Expr.GetSlabBase() };
		{ Expr.GetElementOffsets() };
		{ Expr.GetScopeTable() };
		typename T::FScopeEntry;
	};

	/**
	 * Parameterized expression domain.
	 * CompileArguments is the type passed to Compile() so element constructors can resolve runtime data (e.g. a context or provider pointer).
	 * Defaults to FMassNoCompileArguments for domains with no compile-time context.
	 * MatchArguments is the type passed to FElementBase::Match() at evaluation time.
	 * Instance is the per-instance discriminator passed to FElementBase::MatchInstance() at evaluation time.
	 * Defaults to FMassEntityHandle for the Mass entity domain.
	 * StreamType is the concrete stream type passed to FElementBase::Export and Import.
	 * Defaults to FMassExpressionStream. Custom domains may use a richer stream that carries domain-specific
	 * context (e.g. a provider pointer), exposed directly to element implementations without casting.
	 */
	template<
		typename CompileArguments = FMassNoCompileArguments,
		typename MatchArguments = FMassNoMatchArguments,
		CMassExpressionStreamType StreamArguments = FMassExpressionStream,
		typename Instance = FMassEntityHandle>
	struct TMassExpressionDomain
	{
		using FStream = StreamArguments;

		/** Polymorphic base for all compiled elements. Lives inside the expression slab. */
		class FElementBase
		{
		public:
			virtual ~FElementBase() = default;

			/** Evaluate this element against the provided context. Returns true if the element matches. */
			virtual bool Match(MatchArguments& Context) const = 0;

			/**
			 * Per-instance refinement pass. Called only for elements whose builder descriptor (FElement)
			 * sets PerInstanceNarrowing to EPerInstanceNarrowing::Enabled. The evaluation infrastructure
			 * guarantees that a valid instance is present when this is called. Implementations do not need
			 * to check for validity. Default delegates to Match() for elements with no per-instance logic.
			 */
			virtual bool MatchInstance(MatchArguments& Context, const Instance& Handle) const;

			/**
			 * Batch per-instance evaluation. For each instance i where WorkMask bit i is set, evaluates
			 * the element and writes 1 (passes) or 0 (fails) into ElemResult bit i.
			 * ElemResult bits for instances not in WorkMask are unspecified and must not be read by the caller.
			 * The default implementation calls MatchInstance for each WorkMask instance.
			 * Overrides may call batch-capable backends and skip WorkMask==0 instances entirely.
			 */
			virtual void BatchEvaluate(FMassExpressionFrameMask& ElemResult, const FMassExpressionFrameMask& WorkMask,
				MatchArguments& Context, TConstArrayView<Instance> Instances) const;

#if WITH_MASS_EXPRESSION_SERIALIZATION
			/** Serialize this element to a text stream. */
			virtual void Export(StreamArguments& Stream) const = 0;
#endif

		protected:
			/**
			 * Tests whether the bit for Index is set in MaskData.
			 * Returns true if the bit is set (instance is active in the mask).
			 */
			template<typename TAllocator>
			static bool IsBitSet(const TBitArray<TAllocator>& MaskData, int32 Index);
		};

		// Forward-declared before FExpression so the friend declaration below refers to this member
		// template. Without it, the friend line is the first mention of FCollector, which per
		// [namespace.memdef]/3 attaches the name to the enclosing namespace (a phantom FCollector),
		// leaving the real member template un-befriended. MSVC accepted the friend-first form by
		// non-conformingly resolving the name into the class scope; Clang conformingly does not.
		template<typename... ValidElements>
		class FCollector;

		/**
		 * Compiled expression. All elements live in a single contiguous slab allocation.
		 *
		 * The slab is ref-counted: the first sizeof(FRefCount) bytes of the slab hold the ref count.
		 * ElementOffsets are relative to ElementSlab (i.e. they already include the ref count prefix).
		 * Copy increments the count; destruction decrements it and frees at zero.
		 *
		 * Elements are immutable after Compile(). Copies share the same slab, so mutating an element
		 * through one copy would silently affect all others, including those matched concurrently on
		 * other threads. Only const access is provided externally for this reason.
		 */
		struct FExpression
		{
			using FCompileArguments = CompileArguments;
			using FMatchArguments = MatchArguments;
			using FInstance = Instance;
			using FStream = StreamArguments;

			/** Compile-time scope boundary. Maps scope IDs to their ScopeOpen/ScopeClose token positions. */
			struct FScopeEntry
			{
				uint8 OpenTokenPos;
				uint8 CloseTokenPos;
				uint8 ElementCount;
			};

			FExpression() = default;
			FExpression(FExpression&& Other);
			FExpression& operator=(FExpression&& Other);
			FExpression(const FExpression& Other);
			FExpression& operator=(const FExpression& Other);
			~FExpression();

			const FElementBase& GetElement(int32 Index) const;

			int32 NumElements() const;
			bool IsEmpty() const;
			int32 GetSize() const;

			TConstArrayView<EMassExpressionToken> GetTokens() const;
			TConstArrayView<FScopeEntry> GetScopeTable() const;

			/** Raw byte offsets of each element within the slab. Element n is at slab_base + GetElementOffsets()[n]. */
			TConstArrayView<uint16> GetElementOffsets() const;

			/** Raw base address of the element slab. Use with GetElementOffsets() for direct pointer arithmetic. */
			const uint8* GetSlabBase() const;

			/**
			 * True if any element in this expression supports per-instance narrowing — i.e. it can
			 * refine its archetype-level match further when a specific instance is provided.
			 * Callers may still evaluate the expression without an instance; elements will then return a
			 * coarser (potentially over-matching) archetype-level result.
			 */
			bool HasPerInstanceNarrowing() const;

			/** Bitmask: bit i set if element i supports per-instance narrowing. */
			uint64 GetPerInstanceNarrowingMask() const;

			/** Bitmask: bit i set if scope i contains no per-instance elements (result cacheable across instances). */
			uint64 GetPureArchetypeScopeMask() const;

			/** Returns the current reference count of the shared slab. Zero when no slab is allocated. */
			uint32 GetRefCount() const;

		private:
			// FExpression is copyable and shares its slab across copies via this ref count. Mass processing
			// tasks run on worker threads and can copy or destroy expressions concurrently, so increment
			// (copy) and decrement-and-test (destroy) must both be atomic to prevent data races.
			using FRefCount = std::atomic<uint32>;

			// ElementOffsets stores byte offsets for elements [0..N-1] relative to ElementSlab,
			// plus the total slab size as a final sentinel entry.
			TArray<uint16> ElementOffsets;
			TArray<EMassExpressionToken> Tokens;
			TArray<FScopeEntry> ScopeTable;
			void* ElementSlab = nullptr;
			uint64 PerInstanceNarrowingMask = 0;
			uint64 PureArchetypeScopeMask = 0;

			void DestructElements();

			// FCollector::Compile() writes these private slab fields. FCollector is forward-declared above
			// FExpression so this friend refers to that member template, not a phantom namespace-scope one.
			// Unconstrained to match the forward declaration and definition.
			template<typename... ValidElements>
			friend class FCollector;
		};

		using FExpressionMatcher = TMassElementExpressionMatcher<CompileArguments, MatchArguments, StreamArguments, Instance>;
		using FInstanceExpressionMatcher = TMassInstanceExpressionMatcher<CompileArguments, MatchArguments, StreamArguments, Instance>;

		/**
		 * Builder-time descriptor for one element. Carries the size, alignment, and constructor
		 * needed to placement-new the concrete FElementBase subclass into the slab.
		 */
		struct FElement
		{
			/** The builder type for this domain. Inherited by all concrete element types. */
			using FDomainCollector = FCollector<>;

			/** Indicates whether the element's compiled counterpart supports per-instance narrowing. */
			enum class EPerInstanceNarrowing : uint8
			{
				Disabled,
				Enabled,
			};

			/**
			 * Constructs the concrete element via placement-new at Address.
			 * "Inline" refers to TFunction's small-buffer optimisation: all current element types
			 * capture at most one pointer, which fits in the SBO and avoids heap allocation.
			 */
			TFunction<void(void* Address, const CompileArguments&)> InlineHandlerConstructor;
			/** Byte size of the concrete FElementBase subclass. */
			uint32 HandlerSize = 0;
			/** Alignment requirement of the concrete FElementBase subclass. */
			uint32 HandlerAlignment = 0;
			/**
			 * Whether this element can narrow its match further when a specific instance is available.
			 * Leave Disabled for elements that match purely at the archetype level.
			 */
			EPerInstanceNarrowing PerInstanceNarrowing = EPerInstanceNarrowing::Disabled;

		protected:
			FElement() = default;
			FElement(uint32 InSize, uint32 InAlignment, EPerInstanceNarrowing InNarrowing,
				TFunction<void(void* Address, const CompileArguments&)> InConstructor);
		};

		// PerInstanceNarrowingMask and PureArchetypeScopeMask are uint64 (64 bits).
		// Raising MaxElementCount above 64 would cause 1ULL << index to shift past the mask width (UB).
		/** Maximum number of operands in a single expression (enforced at Compile time). */
		static constexpr int32 MaxElementCount = 64;
		/** Maximum number of tokens in a compiled expression. Token positions are stored as uint8. */
		static constexpr int32 MaxTokenCount = 255;
		/** Maximum per-element handler size. ElementOffsets is uint16; the total slab must fit within
		 *  the uint16 max. Conservative: does not subtract the FRefCount prefix (negligible at 4 bytes). */
		static constexpr int32 MaxElementSize = std::numeric_limits<uint16>::max() / MaxElementCount;

		static_assert(MaxTokenCount <= 255 && MaxElementCount <= 255, //-V590
			"FScopeEntry stores token positions and element counts as uint8. Raising MaxTokenCount or "
			"MaxElementCount past 255 would silently truncate at the static_cast<uint8> sites in Compile(). "
			"Widen FScopeEntry's fields to uint16 before increasing either limit.");

		/**
		 * Expression builder. Call Compile() to resolve all elements and produce an immutable FExpression.
		 * All ValidElements must derive from FElementBase; only FElement-derived types may be added.
		 *
		 * Member implementations are inline rather than in the .inl file: MSVC (C3864) cannot match
		 * requires clauses on out-of-line definitions of class template members when the constraint
		 * references class-scope dependent types such as FElementBase and FElement.
		 */
		template<typename... ValidElements>
		class FCollector
		{
			// The ValidElements constraint is enforced here rather than as a requires-clause on the
			// template-head. A constrained friend declaration is not reliably matched to a constrained
			// definition across Clang versions (LLVM #58859 and the related #61763/#110231 family),
			// silently dropping friendship; keeping the friend, forward declaration, and definition all
			// unconstrained and identical avoids that entirely.
			static_assert((std::is_base_of_v<FElementBase, ValidElements> && ...),
				"TMassExpressionDomain::FCollector: all ValidElements must derive from FElementBase.");

		public:
			FCollector() = default;

			// Inline: see class-level note on MSVC C3864.
			template<typename T> requires UE::CDerivedFrom<std::decay_t<T>, FElement>
			FCollector(T&& InElement)
			{
				Elements.Add(FElement(Forward<T>(InElement)));
			}

			// Inline: see class-level note on MSVC C3864.
			bool IsEmpty() const
			{
				return Elements.IsEmpty();
			}

			// Inline: see class-level note on MSVC C3864.
			int32 NumElements() const
			{
				return Elements.Num();
			}

			// Inline: see class-level note on MSVC C3864.
			int32 NumTokens() const
			{
				return Tokens.Num();
			}

			/** Creates a final immutable expression from the collected elements and operator tokens. */
			// Inline: see class-level note on MSVC C3864.
			FExpression Compile(const CompileArguments& Arguments) const
			{
				FExpression Result;

				if (Elements.IsEmpty())
				{
					return Result;
				}

				checkf(Elements.Num() <= MaxElementCount,
					TEXT("TMassExpressionDomain::FCollector: expression has %d operands, maximum is %d. "
						"Reduce the number of operands or increase MaxElementCount."),
					Elements.Num(), MaxElementCount);
				checkf(Tokens.Num() <= MaxTokenCount,
					TEXT("TMassExpressionDomain::FCollector: expression has %d tokens; the maximum is %d. "
					     "Reduce operand count or nesting depth to stay within the uint8 token position limit."),
					Tokens.Num(), MaxTokenCount);

				// Pass 1: compute per-element byte offsets (relative to ElementSlab) and total slab size.
				// SlabSize starts at sizeof(FRefCount) so element offsets skip the ref count prefix.
				uint32 SlabSize = sizeof(typename FExpression::FRefCount);
				uint32 MaxAlignment = 1;
				Result.ElementOffsets.Reserve(Elements.Num() + 1);

				for (int32 Index = 0; Index < Elements.Num(); ++Index)
				{
					const FElement& Element = Elements[Index];
					const uint32 Alignment = Element.HandlerAlignment;
					checkSlow(Alignment > 0);
					SlabSize = Align(SlabSize, Alignment);
					checkSlow(SlabSize <= static_cast<uint32>(std::numeric_limits<uint16>::max()));
					Result.ElementOffsets.Add(static_cast<uint16>(SlabSize));
					SlabSize += Element.HandlerSize;
					MaxAlignment = FMath::Max(MaxAlignment, Alignment);
					if (Element.PerInstanceNarrowing == FElement::EPerInstanceNarrowing::Enabled)
					{
						Result.PerInstanceNarrowingMask |= (1ULL << Index);
					}
				}
				checkSlow(SlabSize <= static_cast<uint32>(std::numeric_limits<uint16>::max()));
				Result.ElementOffsets.Add(static_cast<uint16>(SlabSize));  // total size as sentinel

				Result.ElementSlab = FMemory::Malloc(SlabSize, MaxAlignment);
				new(Result.ElementSlab) typename FExpression::FRefCount(1);

				// Pass 2: construct each element in-place via placement-new.
				for (int32 Index = 0; Index < Elements.Num(); ++Index)
				{
					void* Address = static_cast<uint8*>(Result.ElementSlab) + Result.ElementOffsets[Index];
					Elements[Index].InlineHandlerConstructor(Address, Arguments);
				}

				Result.Tokens.Append(Tokens.GetData(), Tokens.Num());

				// Pass 3: build the scope table and compute PureArchetypeScopeMask.
				// Simulates the ReadNextValue/MatchRange traversal to map token positions to element
				// ranges for each scope. bExpectingValue tracks whether the next non-Not, non-ScopeOpen
				// token position implies a bare element was consumed immediately before it.
				if (!Tokens.IsEmpty())
				{
					struct FScopeFrame
					{
						uint8 ScopeIndex;
						uint8 FirstElementIndex;
						uint8 OpenTokenPos;
					};
					TArray<FScopeFrame, TInlineAllocator<MaxElementCount>> ScopeStack;

					uint8 ElementIndex    = 0;
					uint8 ScopeIndex      = 0;
					bool  bExpectingValue = true;

					const int32 TokenNum = Tokens.Num();
					for (int32 TokenIndex = 0; TokenIndex < TokenNum; ++TokenIndex)
					{
						switch (Tokens[TokenIndex])
						{
						case EMassExpressionToken::And:
							// fall through
						case EMassExpressionToken::Or:
							if (bExpectingValue)
							{
								// A bare element precedes this operator.
								++ElementIndex;
							}
							bExpectingValue = true;
							break;

						case EMassExpressionToken::Not:
							// Value prefix; does not consume an element or advance scope state.
							break;

						case EMassExpressionToken::ScopeOpen:
							// TokenIndex <= MaxTokenCount is guaranteed by the checkf above.
							ScopeStack.Push({ ScopeIndex++, ElementIndex, static_cast<uint8>(TokenIndex) });
							bExpectingValue = true;
							break;

						case EMassExpressionToken::ScopeClose:
							{
								if (bExpectingValue)
								{
									// A bare element precedes this ScopeClose (last value in the scope).
									++ElementIndex;
								}
								const FScopeFrame Frame = ScopeStack.Pop();

								typename FExpression::FScopeEntry Entry;
								Entry.OpenTokenPos  = Frame.OpenTokenPos;
								// TokenIndex <= MaxTokenCount is guaranteed by the checkf above.
								Entry.CloseTokenPos = static_cast<uint8>(TokenIndex);
								Entry.ElementCount  = ElementIndex - Frame.FirstElementIndex;
								Result.ScopeTable.Add(Entry);

								// Verify the element range fits in the 64-bit mask once before the loop.
								// All positions within [FirstElementIndex, ElementIndex) are < ElementIndex,
								// so a single check on ElementIndex is sufficient.
								checkf(ElementIndex <= MaxElementCount,
									TEXT("Scope ends at element index %d, exceeding the 64-bit bitmask capacity. "
									     "Reduce the number of elements in this expression."),
									(int32)ElementIndex);
								uint64 ScopeElementBits = 0;
								for (uint8 ElementBitIndex = Frame.FirstElementIndex; ElementBitIndex < ElementIndex; ++ElementBitIndex)
								{
									ScopeElementBits |= (1ULL << ElementBitIndex);
								}
								if ((Result.PerInstanceNarrowingMask & ScopeElementBits) == 0)
								{
									checkf(Frame.ScopeIndex < MaxElementCount,
										TEXT("Scope index %d exceeds the 64-bit bitmask capacity. Too many nested scopes."),
										(int32)Frame.ScopeIndex);
									Result.PureArchetypeScopeMask |= (1ULL << Frame.ScopeIndex);
								}

								bExpectingValue = false;
							}
							break;

						default:
							checkf(false, TEXT("Unsupported token: %i"), static_cast<int32>(Tokens[TokenIndex]));
						}
					}

					const int32 FinalElementIndex = ElementIndex + (bExpectingValue ? 1 : 0);
					checkf(FinalElementIndex == Elements.Num(),
						TEXT("TMassExpressionDomain::FCollector::Compile: token stream consumed %d element(s) "
						     "but %d were built. Binary operator with no left operand "
						     "(e.g. starting an FCollector accumulation with operator&& or operator||)."),
						FinalElementIndex, Elements.Num());
				}

				// Sort by OpenTokenPos so the traversal can locate scopes with a forward cursor
				// rather than a linear scan. Sorting by open position is equivalent to sorting by
				// ScopeIndex (assigned sequentially at each ScopeOpen left-to-right), so
				// PureArchetypeScopeMask bit i still correctly describes ScopeTable[i].
				Result.ScopeTable.Sort([](const typename FExpression::FScopeEntry& A, const typename FExpression::FScopeEntry& B)
				{
					return A.OpenTokenPos < B.OpenTokenPos;
				});

				return Result;
			}

			template<typename T> requires UE::CDerivedFrom<std::decay_t<T>, FElement>
			friend FCollector operator&&(FCollector Lhs, T Rhs)
			{
				if (!Lhs.Elements.IsEmpty())
				{
					Lhs.Tokens.Add(EMassExpressionToken::And);
				}
				Lhs.Elements.Add(MoveTemp(Rhs));
				return Lhs;
			}

			template<typename T> requires UE::CDerivedFrom<std::decay_t<T>, FElement>
			friend FCollector operator||(FCollector Lhs, T Rhs)
			{
				if (Lhs.Elements.IsEmpty())
				{
					Lhs.Elements.Add(MoveTemp(Rhs));
					return Lhs;
				}
				if (Lhs.Elements.Num() > 1)
				{
					Lhs.Tokens.Insert(EMassExpressionToken::ScopeOpen, 0);
					Lhs.Tokens.Add(EMassExpressionToken::ScopeClose);
				}
				Lhs.Tokens.Add(EMassExpressionToken::Or);
				Lhs.Elements.Add(MoveTemp(Rhs));
				return Lhs;
			}

			friend FCollector operator&&(FCollector Lhs, FCollector Rhs)
			{
				if (Lhs.IsEmpty())
				{
					return Rhs;
				}
				if (Rhs.IsEmpty())
				{
					return Lhs;
				}
				MergeBinary(Lhs, EMassExpressionToken::And, MoveTemp(Rhs));
				return Lhs;
			}

			friend FCollector operator||(FCollector Lhs, FCollector Rhs)
			{
				if (Lhs.IsEmpty())
				{
					return Rhs;
				}
				if (Rhs.IsEmpty())
				{
					return Lhs;
				}
				MergeBinary(Lhs, EMassExpressionToken::Or, MoveTemp(Rhs));
				return Lhs;
			}

			friend FCollector operator!(FCollector Rhs)
			{
				if (!Rhs.IsEmpty())
				{
					Negate(Rhs);
				}
				return Rhs;
			}

		private:
			static constexpr int32 ElementInlineCount = 32;
			static constexpr int32 TokenInlineCount = 64;

			TArray<FElement, TInlineAllocator<ElementInlineCount>> Elements;
			TArray<EMassExpressionToken, TInlineAllocator<TokenInlineCount>> Tokens;

			// Inline: see class-level note on MSVC C3864.
			static void MergeBinary(FCollector& Lhs, EMassExpressionToken Operator, FCollector&& Rhs)
			{
				const bool bLhsCompound = Lhs.Elements.Num() > 1;
				const bool bRhsCompound = Rhs.Elements.Num() > 1;

				if (bLhsCompound)
				{
					Lhs.Tokens.Insert(EMassExpressionToken::ScopeOpen, 0);
					Lhs.Tokens.Add(EMassExpressionToken::ScopeClose);
				}

				Lhs.Tokens.Add(Operator);

				if (bRhsCompound)
				{
					Lhs.Tokens.Add(EMassExpressionToken::ScopeOpen);
					Lhs.Tokens.Append(MoveTemp(Rhs.Tokens));
					Lhs.Tokens.Add(EMassExpressionToken::ScopeClose);
				}
				else
				{
					Lhs.Tokens.Append(MoveTemp(Rhs.Tokens));
				}

				Lhs.Elements.Append(MoveTemp(Rhs.Elements));
			}

			// Inline: see class-level note on MSVC C3864.
			static void Negate(FCollector& Rhs)
			{
				if (Rhs.Elements.Num() > 1)
				{
					Rhs.Tokens.Insert(EMassExpressionToken::ScopeOpen, 0);
					Rhs.Tokens.Add(EMassExpressionToken::ScopeClose);
				}
				Rhs.Tokens.Insert(EMassExpressionToken::Not, 0);
			}
		};
	};

	/**
	 * Default expression domain for the Mass element types (TMassElement<T>, TMassElement<void>).
	 * Uses FMassMatchContext so element matching actually evaluates availability of struct types.
	 */
	using TMassDefaultExpressionDomain = TMassExpressionDomain<FMassNoCompileArguments, FMassMatchContext>;

	// ---------------------------------------------------------------------------
	// Generic element operators
	//
	// These allow ElemA() && ElemB() without wrapping the LHS in an explicit
	// FCollector constructor. They work for all domains because all element
	// types (in any namespace) carry FDomainCollector via FElement.
	// ADL finds these operators because element types inherit (transitively)
	// from TMassExpressionDomain<...>::FElement which is in the UE::Mass namespace.
	// ---------------------------------------------------------------------------

	template<typename T, typename U>
		requires (requires { typename std::decay_t<T>::FDomainCollector; } &&
			std::is_same_v<typename std::decay_t<T>::FDomainCollector, typename std::decay_t<U>::FDomainCollector>)
	auto operator&&(T&& Lhs, U&& Rhs)
	{
		using FBuilder = typename std::decay_t<T>::FDomainCollector;
		return FBuilder(Forward<T>(Lhs)) && Forward<U>(Rhs);
	}

	template<typename T, typename U>
		requires (requires { typename std::decay_t<T>::FDomainCollector; } &&
			std::is_same_v<typename std::decay_t<T>::FDomainCollector, typename std::decay_t<U>::FDomainCollector>)
	auto operator||(T&& Lhs, U&& Rhs)
	{
		using FBuilder = typename std::decay_t<T>::FDomainCollector;
		return FBuilder(Forward<T>(Lhs)) || Forward<U>(Rhs);
	}

	template<typename T> requires requires { typename std::decay_t<T>::FDomainCollector; }
	auto operator!(T&& Rhs)
	{
		using FBuilder = typename std::decay_t<T>::FDomainCollector;
		return !FBuilder(Forward<T>(Rhs));
	}

	// ---------------------------------------------------------------------------
	// Convenience aliases for the default (Mass element) domain
	// ---------------------------------------------------------------------------

	// FCollector<> with an empty ValidElements pack accepts any FElement-derived type.
	// This is intentional for the general-purpose default builder. Custom domains that want
	// to restrict which element types are valid should supply a non-empty ValidElements pack.
	using FMassExpressionBuilder = TMassDefaultExpressionDomain::FCollector<>;
	using FMassExpression = TMassDefaultExpressionDomain::FExpression;

	/**
	 * Default domain element that wraps a UScriptStruct*.
	 * Used primarily in tests for the Mass expression serializer.
	 *
	 * Two concrete variants exist:
	 *   FMassTypedElement   — built from TMassElement<T>, exports as TMassElement<FCppName>()
	 *   FMassRuntimeElement — built from TMassElement<void>, exports as TMassElement("FullPath")
	 */
	template<typename T = void>
	struct TMassElement;

	// ---------------------------------------------------------------------------
	// Compiled element types for the default domain
	// ---------------------------------------------------------------------------

	/** Shared base for FMassTypedElement and FMassRuntimeElement. Holds the referenced struct. */
	struct FMassDefaultElementBase : public TMassDefaultExpressionDomain::FElementBase
	{
		TWeakObjectPtr<const UScriptStruct> Type;

		UE_API explicit FMassDefaultElementBase(TWeakObjectPtr<const UScriptStruct> InType);
	};

	/**
	 * Compiled element for typed TMassElement<T> builders.
	 * Exports as TMassElement<FCppName>() and validates the same format on Import.
	 */
	struct FMassTypedElement final : public FMassDefaultElementBase
	{
		UE_API explicit FMassTypedElement(TWeakObjectPtr<const UScriptStruct> InType);

		UE_API bool Match(FMassMatchContext& Context) const override;

#if WITH_MASS_EXPRESSION_SERIALIZATION
		static constexpr FStringView ExportKeyword = TEXTVIEW("TMassElement");

		UE_API void Export(FMassExpressionStream& Stream) const override;
		UE_API static EImportResult Import(
			FMassExpressionBuilder& Builder, FTokenIterator& Iterator, const FMassNoCompileArguments& Args);
#endif
	};

	/**
	 * Compiled element for runtime TMassElement<void> builders.
	 * Exports as TMassElement("FullPath").
	 *
	 * Dispatch note: FMassTypedElement and FMassRuntimeElement share the same ExportKeyword
	 * ("TMassElement"). The serializer tries FMassTypedElement first; it returns MatchFailure
	 * when no '<' follows the keyword, at which point FMassRuntimeElement is tried. This ordering
	 * is load-bearing — do not add a third element type whose ExportKeyword starts with "TMassElement"
	 * without updating the dispatch to account for the new candidate.
	 */
	struct FMassRuntimeElement final : public FMassDefaultElementBase
	{
		UE_API explicit FMassRuntimeElement(TWeakObjectPtr<const UScriptStruct> InType);

		UE_API bool Match(FMassMatchContext& Context) const override;

#if WITH_MASS_EXPRESSION_SERIALIZATION
		static constexpr FStringView ExportKeyword = TEXTVIEW("TMassElement");

		UE_API void Export(FMassExpressionStream& Stream) const override;
		UE_API static EImportResult Import(
			FMassExpressionBuilder& Builder, FTokenIterator& Iterator, const FMassNoCompileArguments& Args);
#endif
	};

	// ---------------------------------------------------------------------------
	// TMassElement builder types
	// ---------------------------------------------------------------------------

	// Typed variant: TMassElement<FMyStruct>() — compiles to FMassTypedElement
	template<typename T>
	struct TMassElement final : public TMassDefaultExpressionDomain::FElement
	{
		TMassElement();
		// Constructs an FMassTypedElement from a runtime struct pointer (e.g. in Import).
		explicit TMassElement(const UScriptStruct* Type);
	};

	// Runtime/void variant: TMassElement(const UScriptStruct*) — compiles to FMassRuntimeElement
	template<>
	struct TMassElement<void> final : public TMassDefaultExpressionDomain::FElement
	{
		UE_API explicit TMassElement(const UScriptStruct* InType);
	};
	TMassElement(const UScriptStruct*) -> TMassElement<void>;

} // namespace UE::Mass

#include "MassElementExpression.inl"

#undef UE_API
