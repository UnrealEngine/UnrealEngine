// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <memory>
#include <type_traits>

#include "DataStorage/Queries/Conditions.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Misc/EnumClassFlags.h"

namespace UE::Editor::DataStorage::Queries
{

	/**
	 * Tracks which column categories have been accumulated and whether this builder owns
	 * the underlying FColumnOperationState. The single Flags parameter replaces four
	 * separate booleans for more readable template signatures and return types.
	 */
	enum class EColumnOperationFlags : uint8
	{
		None = 0,
		HasData = 1 << 0,
		HasZeroInit = 1 << 1,
		HasRemoves = 1 << 2,
		/** Set only on the initial builder returned by ChangeColumns(). Cleared on every chain step. */
		OwnsState = 1 << 3,
		/**
		 * Marks a builder returned by ChangeColumns(FBuilderScope&). Commit() accumulates into
		 * the scope's shared state but does not dispatch; the scope's destructor dispatches once.
		 * The destructor does not assert if Commit() was not called.
		 */
		ScopedBuilder = 1 << 4,
	};
	ENUM_CLASS_FLAGS(EColumnOperationFlags);

	/**
	 * Accumulated column lists for a single ChangeColumns operation.
	 *
	 * Either owned by value inside the initial TColumnOperationBuilder (OwnsState flag)
	 * returned by ChangeColumns(), or pointed to by a pointer in subsequent chain builders.
	 * No arrays are copied during chaining, only the pointer propagates.
	 */
	struct FColumnOperationState
	{
		TArray<FColumnCreationInfo, TInlineAllocator<8>> DataColumns;
		TArray<const UScriptStruct*, TInlineAllocator<8>> ZeroInitColumns;
		TArray<const UScriptStruct*, TInlineAllocator<8>> RemoveColumns;

#if DO_CHECK
		/**
		 * Set to false in the destructor. DoCommit checks it to catch a stored chain in debug builds. This is best effort, since
		 * reading it after destruction is itself undefined.
		 */
		bool bStateAlive = true;
#endif

		/**
		 * OR'd with the content flags (HasData, HasZeroInit, HasRemoves) of each scoped builder
		 * chain as it completes. Used by TBuilderScopeImpl dispatch to determine which
		 * non-templated overload to call at the final Commit point.
		 */
		EColumnOperationFlags OperationFlags = EColumnOperationFlags::None;

		FColumnOperationState() = default;
		~FColumnOperationState();

#if DO_CHECK
		/**
		 * Asserts that no column type is both added and removed. Mass subtracts removals after applying additions, so the add would
		 * be discarded and any value supplied for it lost without a trace.
		 */
		void CheckNoAddRemoveOverlap() const;
#endif

		FColumnOperationState(FColumnOperationState&&) = default;
		FColumnOperationState& operator=(FColumnOperationState&&) = default;

		FColumnOperationState(const FColumnOperationState&) = delete;
		FColumnOperationState& operator=(const FColumnOperationState&) = delete;
	};

	/** Owns the state as a value member. Used when OwnsState is set. */
	template<bool bOwnsState>
	struct TColumnOperationStateHolder;

	template<>
	struct TColumnOperationStateHolder<true>
	{
		FColumnOperationState State;
		FColumnOperationState* Get();
	};

	/** Holds a non-owning pointer to state owned by the initial builder. */
	template<>
	struct TColumnOperationStateHolder<false>
	{
		FColumnOperationState* StatePointer;
		explicit TColumnOperationStateHolder(FColumnOperationState* InState);
		FColumnOperationState* Get();
	};

	/**
	 * Scope object for accumulating ChangeColumns ops across multiple statements.
	 *
	 * Use when a callback needs to issue conditional or data-dependent column changes that cannot
	 * be expressed as a single fluent chain. Target row(s) are captured at construction; any number
	 * of ChangeColumns(Scope) chains can then append ops to the same shared state. All ops are
	 * dispatched as a single table transition when the scope destructs.
	 *
	 * The timing of that transition depends on which factory created the scope:
	 *   CreateBuilderScope:       dispatches on scope destruction the same way a single ChangeColumns() chain does,
	 *                             so it applies immediately from a direct call and through the command buffer
	 *                             from a processor.
	 *   CreateStagedBuilderScope: defers to the stage's flush point and merges with ops that other callbacks staged
	 *                             on the same rows, so each row moves once.
	 *                             Data columns may be constructed in parallel during the flush, so
	 *                             their copy, move and destructor must be safe off the game thread.
	 *
	 * Example:
	 *   FBuilderScope Scope = Context.CreateBuilderScope(Row);
	 *   Context.ChangeColumns(Scope).AddZeroed<FIsMoving>();
	 *   if (bNeedsBigColumn)
	 *       Context.ChangeColumns(Scope).AddData(FLargeColumn{...});
	 *   // Scope destructs, applying all accumulated changes as one transition.
	 *
	 * Performance: both scope types copy data column values into local storage to guarantee
	 * their lifetime across statement boundaries, making them slightly more expensive than a
	 * single-expression ChangeColumns() chain when no branching is needed.
	 * CreateStagedBuilderScope additionally batches rows at the phase-end flush: rows are
	 * grouped by their composition change and moved together, which is significantly cheaper
	 * than per-row table moves when many processor invocations apply the same column change but
	 * add some bookkeeping cost.
	 */
	template<typename TTarget>
	class TBuilderScopeImpl
	{
		template<typename> friend struct IColumnManagement;
		friend class FColumnManagementContextCapability;
		template<EColumnOperationFlags, typename, typename> friend class TColumnOperationBuilder;

	public:
		/**
		 * No-op default constructor: satisfies UE::MakeDefault<FBuilderScope>() in generated
		 * error branches and enables construction of test/mock scopes. DispatchFn is null; the
		 * destructor does nothing. GetSharedState() asserts non-null before any use.
		 */
		TBuilderScopeImpl() = default;

		/**
		 * Null-clearing move: the moved-from scope has DispatchFn = nullptr and does nothing on
		 * destruction. The moved-to scope retains the valid ContextPtr and moving a live scope past its
		 * creation frame is a programmer error (dangling ContextPtr on dispatch). GetSharedState()
		 * asserts non-null DispatchFn.
		 */
		TBuilderScopeImpl(TBuilderScopeImpl&& Other);

		/** Calls the stored dispatch function on destruction. */
		~TBuilderScopeImpl();

		TBuilderScopeImpl(const TBuilderScopeImpl&) = delete;
		TBuilderScopeImpl& operator=(const TBuilderScopeImpl&) = delete;
		TBuilderScopeImpl& operator=(TBuilderScopeImpl&&) = delete;

		/** Returns false for a default-constructed or moved-from scope, which targets no row and can't be used with ChangeColumns. */
		bool IsValid() const;

	private:
		/**
		 * Type of the dispatch function stored at construction by Context.CreateBuilderScope().
		 * The void* receives the same pointer that was passed to the constructor; each dispatch
		 * instantiation casts it back to the exact TContext* it was stored as, making the cast safe.
		 */
		using FDispatchFn = void(*)(void* ContextPtr, const TTarget& Target, FColumnOperationState& State);
		/** Invokes SecureFn(ContextPtr, State) if set. Called by scoped TColumnOperationBuilder
		 *  destructors with bHasData to copy unsecured ColumnData pointers into stable storage
		 *  while caller temporaries are still alive at the statement boundary. */
		using FSecureFn = void(*)(void* ContextPtr, FColumnOperationState& State);

		/**
		 * Constructs a scope with a context pointer, dispatch function, and target row(s).
		 * Uses mandatory copy elision, so it is constructed directly in the caller's variable.
		 * Only callable via Context.CreateBuilderScope / Context.CreateStagedBuilderScope etc.
		 */
		TBuilderScopeImpl(void* InContextPtr, FDispatchFn InDispatch, TTarget InTarget, FSecureFn InSecure = nullptr);

		/**
		 * Returns the single shared FColumnOperationState for this scope.
		 * All ChangeColumns(Scope) builders point at this same state.
		 */
		FColumnOperationState& GetSharedState();

		/** Calls SecureFn(ContextPtr, State) if set. Called by scoped TColumnOperationBuilder
		 *  destructors when data was committed to the shared state, while the caller's
		 *  expression temporaries are still alive at the statement boundary. */
		void SecureDataColumns(FColumnOperationState& State);

		FColumnOperationState StateStorage;
		void* ContextPtr = nullptr;
		FDispatchFn DispatchFn = nullptr;
		FSecureFn SecureFn = nullptr;
		TTarget DispatchTarget;
	};

	/** Scope for single-row multi-statement ChangeColumns. Dispatches on destructor. */
	using FBuilderScope = TBuilderScopeImpl<RowHandle>;
	/**
	 * Scope for batch multi-row multi-statement ChangeColumns. Dispatches on destructor. The scope keeps a view of the rows it was
	 * created with, so they have to outlive it.
	 */
	using FBatchBuilderScope = TBuilderScopeImpl<FRowHandleArrayView>;

	/**
	 * Fluent builder for column operations on rows. Accumulates AddZeroed, AddData and Remove
	 * calls and dispatches to the correct non-templated overload when Commit() is called.
	 *
	 * All chaining methods are &&-qualified, so they can only be called on an rvalue (a temporary in a fluent chain).
	 * A chain has to end in Commit() within the statement that started it. Holding an intermediate builder, for example with auto,
	 * compiles but leaves it pointing at state that was destroyed at the end of that statement.
	 *
	 * The destructor depends on the builder's role:
	 *   OwnsState: returned by ChangeColumns() and holds FColumnOperationState by value. Asserts if no chain method was called.
	 *   Non-owning, unscoped: returned by AddZeroed/AddData/Remove and points at the owner's state. Asserts if Commit() was
	 *     never called.
	 *   Scoped: returned when chaining from ChangeColumns(Scope). Records the chain's content flags into the scope's shared
	 *     state and secures any data column values, leaving dispatch to the scope's destructor.
	 */
	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	class TColumnOperationBuilder
	{
		template<EColumnOperationFlags, typename, typename> friend class TColumnOperationBuilder;

		static constexpr bool bHasData = EnumHasAnyFlags(Flags, EColumnOperationFlags::HasData);
		static constexpr bool bHasZeroInit = EnumHasAnyFlags(Flags, EColumnOperationFlags::HasZeroInit);
		static constexpr bool bHasRemoves = EnumHasAnyFlags(Flags, EColumnOperationFlags::HasRemoves);
		static constexpr bool bOwnsState = EnumHasAnyFlags(Flags, EColumnOperationFlags::OwnsState);
		static constexpr bool bScopedBuilder = EnumHasAnyFlags(Flags, EColumnOperationFlags::ScopedBuilder);

		/** Constructs a non-owning chain builder. Used by chain methods on owning builders. InScope is the
		 *  owning TBuilderScopeImpl for a scoped builder, stored so the destructor can call
		 *  SecureDataColumns when bHasData, and null for an unscoped one. Chain methods pass it on
		 *  unconditionally so every builder in the chain can reach the scope. */
		TColumnOperationBuilder(TContextType& InContext, TTarget InTarget,
			FColumnOperationState* InState, TBuilderScopeImpl<TTarget>* InScope);

		// Capability WithWrappers code that creates scoped builders via {*this, Target, &Scope.GetSharedState(), &Scope}.
		// Targeted friendship so the constructor stays private to general callers.
		template<typename> friend struct IColumnManagement;
		template<typename> friend struct ICurrentRowColumnManagement;
		template<typename> friend struct ICurrentBatchColumnManagement;

	public:
		/**
		 * Constructs the owning (initial) builder with empty state. Used by ChangeColumns().
		 * Public so that the capability's ChangeColumns() factory can construct it without requiring
		 * a complex friend declaration into the macro-generated capability class templates.
		 */
		explicit TColumnOperationBuilder(TContextType& InContext, TTarget InTarget);

		TColumnOperationBuilder(const TColumnOperationBuilder&) = delete;
		TColumnOperationBuilder(TColumnOperationBuilder&&) = delete;
		TColumnOperationBuilder& operator=(const TColumnOperationBuilder&) = delete;
		TColumnOperationBuilder& operator=(TColumnOperationBuilder&&) = delete;

		~TColumnOperationBuilder();

		/** Adds one or more zero-initialized static columns or tags, or unnamed dynamic column templates used as plain columns. */
		template<TConcreteColumnType... Ts>
		[[nodiscard]] auto AddZeroed() &&;

		/** Generates or retrieves the named dynamic column instance and zero-initializes it. */
		template<TDynamicColumnTemplate T, TVariantName Id>
		[[nodiscard]] auto AddZeroed() && requires TContextSupportsDynamicColumns<TContextType>;

		/** Generates or retrieves the named dynamic column instance and zero-initializes it. */
		template<TDynamicColumnTemplate T>
		[[nodiscard]] auto AddZeroed(FName Identifier) && requires TContextSupportsDynamicColumns<TContextType>;

		/** Zero-initializes a column or tag whose type is only known at runtime. */
		[[nodiscard]] auto AddZeroed(const UScriptStruct* ColumnType) &&;

		/**
		 * Adds one or more static or unnamed dynamic data columns initialized from their respective values. Rvalues are moved
		 * from, lvalues are copied and left untouched.
		 */
		template<typename... Ts>
		[[nodiscard]] auto AddData(Ts&&... Values) && requires (TAnyDataColumnType<std::decay_t<Ts>> && ...);

		/** Generates or retrieves the named dynamic data column instance and initializes it from Value. */
		template<TVariantName Id, typename T>
		[[nodiscard]] auto AddData(T&& Value) &&
			requires TContextSupportsDynamicColumns<TContextType> && TDataDynamicColumnType<std::decay_t<T>>;

		/** Generates or retrieves the named dynamic data column instance and initializes it from Value. */
		template<typename T>
		[[nodiscard]] auto AddData(const FName& Identifier, T&& Value) &&
			requires TContextSupportsDynamicColumns<TContextType> && TDataDynamicColumnType<std::decay_t<T>>;

		/**
		 * Adds a dynamic data column whose type is only known at runtime, initialized from TemplateValue. DynamicColumnType is
		 * recorded as the column's type and has to be generated from TTemplate, so it shares the template's layout.
		 */
		template<typename TTemplate>
		[[nodiscard]] auto AddData(const UScriptStruct* DynamicColumnType, TTemplate&& TemplateValue) &&
			requires TDataDynamicColumnType<std::decay_t<TTemplate>>;

		/** Adds a data column whose type is only known at runtime, copied from ColumnData, which has to be a live ColumnType. */
		[[nodiscard]] auto AddStructData(const UScriptStruct* ColumnType, const void* ColumnData) &&;

		/** Removes one or more static columns or tags, or unnamed dynamic column templates used as plain columns. */
		template<TConcreteColumnType... Ts>
		[[nodiscard]] auto Remove() &&;

		/** Looks up and removes the named dynamic column instance. Silent no-op if not found. */
		template<TDynamicColumnTemplate T, TVariantName Id>
		[[nodiscard]] auto Remove() && requires TContextSupportsDynamicColumns<TContextType>;

		/** Looks up and removes the named dynamic column instance. Silent no-op if not found. */
		template<TDynamicColumnTemplate T>
		[[nodiscard]] auto Remove(FName Identifier) && requires TContextSupportsDynamicColumns<TContextType>;

		/** Removes a column or tag whose type is only known at runtime. */
		[[nodiscard]] auto Remove(const UScriptStruct* ColumnType) &&;

		/** Commits the operation. Must be called exactly once on non-owning builders. */
		void Commit() &&;

	private:
		void DoCommit();

		FColumnOperationState& GetState();

		template<typename T> requires TAnyDataColumnType<std::decay_t<T>>
		static FColumnCreationInfo MakeDataColumnInfo(const UScriptStruct* ColumnType, T&& Value);

		/** Replaces an existing entry in DataColumns that has the same ColumnType, or appends if none exists. */
		void ReplaceOrAddDataColumn(FColumnCreationInfo&& Info);

		TContextType& Context;
		TTarget Target;
		TColumnOperationStateHolder<bOwnsState> StateHolder;
		TBuilderScopeImpl<TTarget>* ScopePtr = nullptr;
		bool bCommitted = false;
	};

} // namespace UE::Editor::DataStorage::Queries

#include "Elements/Framework/ColumnOperationBuilder.inl"
