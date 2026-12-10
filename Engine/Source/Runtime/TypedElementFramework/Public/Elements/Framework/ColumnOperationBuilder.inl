// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UE::Editor::DataStorage::Queries
{
	inline FColumnOperationState::~FColumnOperationState()
	{
#if DO_CHECK
		bStateAlive = false;
#endif
	}

#if DO_CHECK
	inline void FColumnOperationState::CheckNoAddRemoveOverlap() const
	{
		for (const UScriptStruct* RemovedType : RemoveColumns)
		{
			for (const FColumnCreationInfo& Info : DataColumns)
			{
				checkf(Info.ColumnType != RemovedType,
					TEXT("'%s' is both added and removed in one column operation. A column type may only appear in one or the other."),
					*RemovedType->GetName());
			}
			for (const UScriptStruct* ZeroInitType : ZeroInitColumns)
			{
				checkf(ZeroInitType != RemovedType,
					TEXT("'%s' is both added and removed in one column operation. A column type may only appear in one or the other."),
					*RemovedType->GetName());
			}
		}
	}
#endif

	inline FColumnOperationState* TColumnOperationStateHolder<true>::Get()
	{
		return &State;
	}

	inline TColumnOperationStateHolder<false>::TColumnOperationStateHolder(FColumnOperationState* InState)
		: StatePointer(InState)
	{
	}

	inline FColumnOperationState* TColumnOperationStateHolder<false>::Get()
	{
		return StatePointer;
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	TColumnOperationBuilder<Flags, TContextType, TTarget>::TColumnOperationBuilder(
		TContextType& InContext, TTarget InTarget)
		: Context(InContext)
		, Target(InTarget)
	{
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	TColumnOperationBuilder<Flags, TContextType, TTarget>::TColumnOperationBuilder(
		TContextType& InContext, TTarget InTarget, FColumnOperationState* InState, TBuilderScopeImpl<TTarget>* InScope)
		: Context(InContext)
		, Target(InTarget)
		, StateHolder(InState)
		, ScopePtr(InScope)
	{
	}

	// AddZeroed

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TConcreteColumnType... Ts>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddZeroed() &&
	{
		(GetState().ZeroInitColumns.Add(Ts::StaticStruct()), ...);
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasZeroInit) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TDynamicColumnTemplate T, TVariantName Id>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddZeroed() &&
		requires TContextSupportsDynamicColumns<TContextType>
	{
		static const FName Name = Id.GetName();
		if (const UScriptStruct* ColumnType = Context.GenerateDynamicColumnType(*T::StaticStruct(), Name))
		{
			GetState().ZeroInitColumns.Add(ColumnType);
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasZeroInit) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TDynamicColumnTemplate T>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddZeroed(FName Identifier) &&
		requires TContextSupportsDynamicColumns<TContextType>
	{
		if (const UScriptStruct* ColumnType = Context.GenerateDynamicColumnType(*T::StaticStruct(), Identifier))
		{
			GetState().ZeroInitColumns.Add(ColumnType);
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasZeroInit) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddZeroed(const UScriptStruct* ColumnType) &&
	{
		checkf(ColumnType, TEXT("AddZeroed was called with a null column type."));
		checkf(ColumnType->IsChildOf(FColumn::StaticStruct()) || ColumnType->IsChildOf(FTag::StaticStruct()),
			TEXT("AddZeroed was given '%s', which is neither a column nor a tag."), ColumnType ? *ColumnType->GetName() : TEXT("<unknown>"));
		GetState().ZeroInitColumns.Add(ColumnType);
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasZeroInit) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	FColumnOperationState& TColumnOperationBuilder<Flags, TContextType, TTarget>::GetState()
	{
		return *StateHolder.Get();
	}

	// MakeDataColumnInfo helper

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<typename T> requires TAnyDataColumnType<std::decay_t<T>>
	FColumnCreationInfo TColumnOperationBuilder<Flags, TContextType, TTarget>::MakeDataColumnInfo(const UScriptStruct* ColumnType, T&& Value)
	{
		using ValueType = std::decay_t<T>;
		FColumnCreationInfo Info
		{
			.ColumnType = ColumnType,
			// Without a move constructor the source is only ever read, so casting away const is safe.
			.ColumnData = const_cast<ValueType*>(std::addressof(Value)),
			.CopyConstructor = [](const UScriptStruct&, void* Destination, void* Source)
			{
				new(Destination) ValueType(*static_cast<const ValueType*>(Source));
			}
		};
		if constexpr (!std::is_lvalue_reference_v<T> && !std::is_const_v<std::remove_reference_t<T>>)
		{
			Info.MoveConstructor = [](const UScriptStruct&, void* Destination, void* Source)
			{
				new(Destination) ValueType(MoveTemp(*static_cast<ValueType*>(Source)));
			};
		}
		return Info;
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	void TColumnOperationBuilder<Flags, TContextType, TTarget>::ReplaceOrAddDataColumn(FColumnCreationInfo&& Info)
	{
		TArray<FColumnCreationInfo, TInlineAllocator<8>>& DataColumns = GetState().DataColumns;
		for (FColumnCreationInfo& Existing : DataColumns)
		{
			if (Existing.ColumnType == Info.ColumnType)
			{
				Existing = MoveTemp(Info);
				return;
			}
		}
		DataColumns.Add(MoveTemp(Info));
	}

	// AddData

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<typename... Ts>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddData(Ts&&... Values) &&
		requires (TAnyDataColumnType<std::decay_t<Ts>> && ...)
	{
		(ReplaceOrAddDataColumn(MakeDataColumnInfo(std::decay_t<Ts>::StaticStruct(), Forward<Ts>(Values))), ...);
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasData) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TVariantName Id, typename T>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddData(T&& Value) &&
		requires TContextSupportsDynamicColumns<TContextType> && TDataDynamicColumnType<std::decay_t<T>>
	{
		static const FName Name = Id.GetName();
		if (const UScriptStruct* ColumnType = Context.GenerateDynamicColumnType(*std::decay_t<T>::StaticStruct(), Name))
		{
			ReplaceOrAddDataColumn(MakeDataColumnInfo(ColumnType, Forward<T>(Value)));
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasData) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<typename T>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddData(const FName& Identifier, T&& Value) &&
		requires TContextSupportsDynamicColumns<TContextType> && TDataDynamicColumnType<std::decay_t<T>>
	{
		if (const UScriptStruct* ColumnType = Context.GenerateDynamicColumnType(*std::decay_t<T>::StaticStruct(), Identifier))
		{
			ReplaceOrAddDataColumn(MakeDataColumnInfo(ColumnType, Forward<T>(Value)));
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasData) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<typename TTemplate>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddData(const UScriptStruct* DynamicColumnType, TTemplate&& TemplateValue) &&
		requires TDataDynamicColumnType<std::decay_t<TTemplate>>
	{
		const UScriptStruct* TemplateType = std::decay_t<TTemplate>::StaticStruct();
		checkf(DynamicColumnType, TEXT("AddData was called with a null dynamic column type."));
		checkf(ColumnUtils::IsDerivedFromDynamicTemplate(DynamicColumnType) && DynamicColumnType->GetSuperStruct() == TemplateType,
			TEXT("AddData was given '%s', which is not a dynamic column type generated from '%s'."),
			DynamicColumnType ? *DynamicColumnType->GetName() : TEXT("<unknown>"), *TemplateType->GetName());
		ReplaceOrAddDataColumn(MakeDataColumnInfo(DynamicColumnType, Forward<TTemplate>(TemplateValue)));
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasData) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::AddStructData(const UScriptStruct* ColumnType, const void* ColumnData) &&
	{
		checkf(ColumnType, TEXT("AddStructData was called with a null column type."));
		checkf(ColumnType->IsChildOf(FColumn::StaticStruct()),
			TEXT("AddStructData was given '%s', which is not a data column."), ColumnType ? *ColumnType->GetName() : TEXT("<unknown>"));
		checkf(ColumnData, TEXT("AddStructData was called without data for column type '%s'."),
			ColumnType ? *ColumnType->GetName() : TEXT("<unknown>"));
		ReplaceOrAddDataColumn(FColumnCreationInfo
		{
			.ColumnType = ColumnType,
			// Without a move constructor the source is only ever read, so casting away const is safe.
			.ColumnData = const_cast<void*>(ColumnData),
			.CopyConstructor = &ColumnUtils::CopyConstructColumn
		});
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasData) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	// Remove

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TConcreteColumnType... Ts>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::Remove() &&
	{
		(GetState().RemoveColumns.Add(Ts::StaticStruct()), ...);
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasRemoves) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TDynamicColumnTemplate T, TVariantName Id>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::Remove() &&
		requires TContextSupportsDynamicColumns<TContextType>
	{
		static const FName Name = Id.GetName();
		if (const UScriptStruct* ColumnType = Context.FindDynamicColumnType(*T::StaticStruct(), Name))
		{
			GetState().RemoveColumns.Add(ColumnType);
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasRemoves) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	template<TDynamicColumnTemplate T>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::Remove(FName Identifier) &&
		requires TContextSupportsDynamicColumns<TContextType>
	{
		if (const UScriptStruct* ColumnType = Context.FindDynamicColumnType(*T::StaticStruct(), Identifier))
		{
			GetState().RemoveColumns.Add(ColumnType);
		}
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasRemoves) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	auto TColumnOperationBuilder<Flags, TContextType, TTarget>::Remove(const UScriptStruct* ColumnType) &&
	{
		checkf(ColumnType, TEXT("Remove was called with a null column type."));
		checkf(ColumnType->IsChildOf(FColumn::StaticStruct()) || ColumnType->IsChildOf(FTag::StaticStruct()),
			TEXT("Remove was given '%s', which is neither a column nor a tag."), ColumnType ? *ColumnType->GetName() : TEXT("<unknown>"));
		GetState().RemoveColumns.Add(ColumnType);
		bCommitted = true;
		return TColumnOperationBuilder<
			(Flags | EColumnOperationFlags::HasRemoves) & ~EColumnOperationFlags::OwnsState,
			TContextType, TTarget>{Context, Target, StateHolder.Get(), ScopePtr};
	}

	// Destructor, Commit, DoCommit

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	TColumnOperationBuilder<Flags, TContextType, TTarget>::~TColumnOperationBuilder()
	{
		if constexpr (!bOwnsState && !bScopedBuilder)
		{
			checkf(bCommitted, TEXT("ChangeColumns chain destroyed without calling Commit(). "
				"End every ChangeColumns chain with .Commit()."));
		}
		else if constexpr (bOwnsState)
		{
			checkf(bCommitted, TEXT("ChangeColumns builder constructed but no chain method was called. "
				"Did you forget to add operations (AddZeroed/AddData/Remove)?"));
		}
		else if constexpr (bScopedBuilder)
		{
			// Record the content flags accumulated by this chain step into the shared state
			// so the scope's dispatch can determine which non-templated overload to call.
			FColumnOperationState& State = GetState();
			constexpr EColumnOperationFlags ContentFlagsMask =
				EColumnOperationFlags::HasData | EColumnOperationFlags::HasZeroInit | EColumnOperationFlags::HasRemoves;
			State.OperationFlags |= (Flags & ContentFlagsMask);
			// Secure any data column pointers while the caller's expression temporaries are still alive.
			if constexpr (bHasData)
			{
				ScopePtr->SecureDataColumns(State);
			}
		}
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	void TColumnOperationBuilder<Flags, TContextType, TTarget>::Commit() &&
	{
		if constexpr (!bScopedBuilder)
		{
			checkf(!bCommitted, TEXT("ChangeColumns Commit() called twice."));
			bCommitted = true;
			DoCommit();
		}
		else
		{
			// Scoped builder: mark the chain done without dispatching.
			// The actual dispatch happens in TBuilderScopeImpl::~TBuilderScopeImpl() via RAII.
			bCommitted = true;
		}
	}

	template<EColumnOperationFlags Flags, typename TContextType, typename TTarget>
	void TColumnOperationBuilder<Flags, TContextType, TTarget>::DoCommit()
	{
#if DO_CHECK
		checkf(GetState().bStateAlive, TEXT("ChangeColumns committed after the owning builder was destroyed. "
			"Do not store the result of a ChangeColumns() chain across statement boundaries."));
		if constexpr (bHasRemoves && (bHasData || bHasZeroInit))
		{
			GetState().CheckNoAddRemoveOverlap();
		}
#endif

		FColumnOperationState& State = GetState();
		if constexpr (bHasRemoves)
		{
			if constexpr (!bHasData && !bHasZeroInit)
			{
				Context.RemoveColumns(Target, State.RemoveColumns);
			}
			else if constexpr (bHasData && bHasZeroInit)
			{
				Context.AddRemoveColumns(Target, State.DataColumns, State.ZeroInitColumns, State.RemoveColumns);
			}
			else if constexpr (bHasData)
			{
				Context.AddRemoveColumns(Target, State.DataColumns, State.RemoveColumns);
			}
			else
			{
				Context.AddRemoveColumns(Target, State.ZeroInitColumns, State.RemoveColumns);
			}
		}
		else
		{
			if constexpr (bHasData && bHasZeroInit)
			{
				Context.AddColumns(Target, State.DataColumns, State.ZeroInitColumns);
			}
			else if constexpr (bHasData)
			{
				Context.AddColumns(Target, State.DataColumns);
			}
			else if constexpr (bHasZeroInit)
			{
				Context.AddColumns(Target, State.ZeroInitColumns);
			}
		}
	}

	template<typename TTarget>
	TBuilderScopeImpl<TTarget>::TBuilderScopeImpl(TBuilderScopeImpl&& Other)
		: StateStorage(MoveTemp(Other.StateStorage))
		, ContextPtr(Other.ContextPtr)
		, DispatchFn(Other.DispatchFn)
		, SecureFn(Other.SecureFn)
		, DispatchTarget(MoveTemp(Other.DispatchTarget))
	{
		Other.ContextPtr = nullptr;
		Other.DispatchFn = nullptr;
		Other.SecureFn = nullptr;
	}

	template<typename TTarget>
	void TBuilderScopeImpl<TTarget>::SecureDataColumns(FColumnOperationState& State)
	{
		if (SecureFn)
		{
			SecureFn(ContextPtr, State);
		}
	}

	template<typename TTarget>
	TBuilderScopeImpl<TTarget>::TBuilderScopeImpl(void* InContextPtr, FDispatchFn InDispatch, TTarget InTarget, FSecureFn InSecure)
		: ContextPtr(InContextPtr)
		, DispatchFn(InDispatch)
		, SecureFn(InSecure)
		, DispatchTarget(MoveTemp(InTarget))
	{
		checkf(DispatchFn != nullptr, TEXT("TBuilderScopeImpl requires a valid dispatch function."));
		checkf(ContextPtr != nullptr, TEXT("TBuilderScopeImpl requires a valid context pointer."));
	}

	template<typename TTarget>
	TBuilderScopeImpl<TTarget>::~TBuilderScopeImpl()
	{
		if (DispatchFn)
		{
#if DO_CHECK
			StateStorage.CheckNoAddRemoveOverlap();
#endif
			DispatchFn(ContextPtr, DispatchTarget, StateStorage);
		}
	}

	template<typename TTarget>
	bool TBuilderScopeImpl<TTarget>::IsValid() const
	{
		// ContextPtr is set and cleared together with DispatchFn, so either identifies a valid scope.
		return DispatchFn != nullptr;
	}

	template<typename TTarget>
	FColumnOperationState& TBuilderScopeImpl<TTarget>::GetSharedState()
	{
		checkf(DispatchFn != nullptr, TEXT("Attempting to use a default-constructed or moved-from TBuilderScopeImpl."));
		return StateStorage;
	}

} // namespace UE::Editor::DataStorage::Queries
