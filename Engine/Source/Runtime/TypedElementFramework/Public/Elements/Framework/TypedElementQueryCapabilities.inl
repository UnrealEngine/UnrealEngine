// Copyright Epic Games, Inc. All Rights Reserved.

// Mechanic to declare TEDS capabilities.
// Do not include #pragma once here or any other guards against repeated inclusion as this file is meant to be included multiple times.
// This file contains the definitions of all available query capabilities. The macros get expended in various ways to generate interfaces,
// function forwarders, contexts, etc.

/**
 * Capability to provide information about the currently active row.
 */
CapabilityStart(SingleRowInfo, EContextCapabilityFlags::SupportsSingle)
	/*
	 * Returns whether a column matches the requested type or not. This version only applies to current row. This version is faster than
	 * querying for an arbitrary row.
	 */
	ConstFunction1(SingleRowInfo, bool, CurrentRowHasColumns, (TConstArrayView<const UScriptStruct*>, Columns))
	/** Returns the currently active row. */
	ConstFunction0(SingleRowInfo, RowHandle, GetCurrentRow)

#if defined(WithWrappers)
	/*
	 * Returns whether a column matches the requested type or not. This version only applies to current row. This version is faster than
	 * querying for an arbitrary row.
	 */
	template<TColumnType... ColumnTypes>
	bool CurrentRowHasColumns() const
	{
		return this->CurrentRowHasColumns(TConstArrayView<const UScriptStruct*>({ ColumnTypes::StaticStruct()... }));
	}
#endif
CapabilityEnd(SingleRowInfo)

/**
 * Capability to provide information about the currently active batch.
 */
CapabilityStart(RowBatchInfo, EContextCapabilityFlags::SupportsBatch)
	/** Returns the number of rows in the current batch. */
	ConstFunction0(RowBatchInfo, uint32, GetBatchRowCount)
	/** Returns an view with the rows used by this batch. */
	ConstFunction0(RowBatchInfo, TConstArrayView<RowHandle>, GetBatchRowHandles)
	/** Checks if the rows in the current batch have the requested columns. */
	ConstFunction1(RowBatchInfo, bool, CurrentBatchTableHasColumns, (TConstArrayView<const UScriptStruct*>, Columns))
	/** Direct access to the const addresses of a column or null if not found in this query. */
	ConstFunction1(RowBatchInfo, const void*, GetColumnBatchAddress, (const UScriptStruct*, ColumnType))
	/** Direct access to the mutable addresses of a column or null if not found in this query. */
	Function1(RowBatchInfo, void*, GetMutableColumnBatchAddress, (const UScriptStruct*, ColumnType))

#if defined(WithWrappers)
	/** Checks if the rows in the current batch have the requested columns. */
	template<TColumnType... ColumnTypes>
	bool CurrentBatchTableHasColumns() const
	{
		return this->CurrentBatchTableHasColumns(TConstArrayView<const UScriptStruct*>({ ColumnTypes::StaticStruct()... }));
	}

	/**
	 * Utility function to iterate over each individual cell in the rows in this batch for the requested columns.
	 * Example: ForEachRow([](const ColumnA&, const ColumnB&), ArgA, ArgB); 
	 *		where ArgA is a TBatch<ColumnA> or TConstBatch<ColumnA> (a.k.a. TBatch<const ColumnA>) and 
	 *		ArgB is a TBatch<ColumnB> or TConstBatch<ColumnB> (a.k.a. TBatch<const ColumnB>) argument in the query callback function.
	 */
	template<typename CallbackType, typename... Args>
	void ForEachRow(CallbackType&& Callback, TBatch<Args>... Batches) const
	{
		TTuple<Args*...> AddressTuple = MakeTuple(Batches.GetData()...);
		for (RowHandle Row : GetBatchRowHandles())
		{
			AddressTuple.ApplyBefore([&](std::add_const_t<Args>*&... Pointers)
				{
					Callback((*Pointers++)...);
				});
		}
	}

	/**
	 * Utility function to iterate over each individual cell in the rows in this batch for the requested columns.
	 * Example: ForEachRow([](ColumnA&, const ColumnB&), ArgA, ArgB);
	 *		where ArgA is a TBatch<ColumnA> and ArgB is a TConstBatch<ColumnB> (a.k.a. TBatch<const ColumnB>) 
	 *		or TBatch<ColumnB> argument in the query callback function.
	 */
	template<typename CallbackType, typename... Args>
	void ForEachRow(CallbackType&& Callback, TBatch<Args>... Batches)
	{
		TTuple<Args*...> AddressTuple = MakeTuple(Batches.GetData()...);
		for (RowHandle Row : GetBatchRowHandles())
		{
			AddressTuple.ApplyBefore([&](Args*&... Pointers)
				{
					Callback((*Pointers++)...);
				});
		}
	}
#endif
CapabilityEnd(RowBatchInfo)

/**
 * Capability to work with dynamic columns
 */
CapabilityStart(DynamicColumnInfo, EContextCapabilityFlags::SupportsSingle | EContextCapabilityFlags::SupportsBatch)
	/**
	 * Finds the type information for a dynamic column.
	 * If the dynamic column has not been generated, then return nullptr
	 * The TemplateType may be a type derived from either FColumn or FTag, anything else will return nullptr
	 */
	ConstFunction2(DynamicColumnInfo, const UScriptStruct*, FindDynamicColumnType, (const UScriptStruct&, TemplateType), (const FName&, Identifier))
	
	/**
	 * Executes the given callback for each known dynamic column that derives from the base template provided.
	 */
	ConstFunction2(DynamicColumnInfo, void, ForEachDynamicColumnType, (const UScriptStruct&, Template), (TFunctionRef<void(const UScriptStruct& Type)>, Callback))

#if defined(WithWrappers)
	/**
	 * Finds the type information for a dynamic column.
	 * If the dynamic column has not been generated, then return nullptr
	 * The DynamicColumnTemplateType may be a type derived from either FColumn or FTag, anything else will result in a compile error.
	 */
	template<TDynamicColumnTemplate DynamicColumnTemplateType>
	const UScriptStruct* FindDynamicColumnType(const FName& Identifier) const
	{
		return this->FindDynamicColumnType(*DynamicColumnTemplateType::StaticStruct(), Identifier);
	}
	
	/**
	 * Finds the type information for a dynamic column.
	 * If the dynamic column has not been generated, then return nullptr
	 * The DynamicColumnTemplateType may be a type derived from either FColumn or FTag, anything else will result in a compile error.
	 */
	template<TDynamicColumnTemplate DynamicColumnTemplateType, TVariantName Identifier>
	const UScriptStruct* FindDynamicColumnType() const
	{
		return this->FindDynamicColumnType(*DynamicColumnTemplateType::StaticStruct(),
			[]()
			{
				static FName Name = Identifier.GetName();
				return Name;
			}());
	}

	/**
	 * Finds the type information for a dynamic column.
	 * If the dynamic column has not been generated, then return nullptr
	 * The ColumnType can be any TColumn but TColumns without a name or dynamic column type will return a nullptr.
	 */
	template<TColumnDescType ColumnType>
	const UScriptStruct* FindDynamicColumnType(const ColumnType& Column) const
	{
		return Column.TypeInfo
			? this->FindDynamicColumnType(*Column.TypeInfo, Column.Identifier)
			: nullptr;
	}

	/**
	 * Executes the given callback for each known dynamic column that derives from the base template provided.
	 * The DynamicColumnTemplateType may be a type derived from either FColumn or FTag, anything else will result in a compile error. 
	 */
	template<TDynamicColumnTemplate DynamicColumnTemplateType>
	void ForEachDynamicColumnType(TFunctionRef<void(const UScriptStruct& Type)> Callback) const
	{
		this->ForEachDynamicColumnType(*DynamicColumnTemplateType::StaticStruct(), Callback);
	}

	UE_DEPRECATED(5.8, "Please one of the new versions of FindDynamicColumnType.")
	const UScriptStruct* FindDynamicColumnType(const FDynamicColumnDescription& Description) const
	{
		return Description.TemplateType ? this->FindDynamicColumnType(*Description.TemplateType, Description.Identifier) : nullptr;
	}
	UE_DEPRECATED(5.8, "Please one of the new versions of FindDynamicColumnType.")
	const UScriptStruct* FindDynamicColumn(const FDynamicColumnDescription& Description) const
	{
		return Description.TemplateType ? this->FindDynamicColumnType(*Description.TemplateType, Description.Identifier) : nullptr;
	}
#endif
CapabilityEnd(DynamicColumnInfo)