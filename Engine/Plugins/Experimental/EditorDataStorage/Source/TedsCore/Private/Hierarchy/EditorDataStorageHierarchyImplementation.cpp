// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorDataStorageHierarchyImplementation.h"

#include "EditorDataStorageHierarchyColumns.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Misc/MemStack.h"
#include "TypedElementDataStorageProfilingMacros.h"

namespace UE::Editor::DataStorage
{
	// ──────────────────────────────────────────────────────────────────────────
	// Concrete hierarchy backend declarations (private to this translation unit)
	// ──────────────────────────────────────────────────────────────────────────

	/**
	 * Adjacency-list (legacy) hierarchy backend.
	 * Stores parent/child data in columns directly on participant rows.
	 */
	class FAdjacencyListBackedHierarchyAccess final : public FTedsHierarchyAccessInterface
	{
	public:
		struct FConstructParams
		{
			const UScriptStruct* ChildTag = nullptr;
			const UScriptStruct* ParentTag = nullptr;
			const UScriptStruct* HierarchyData = nullptr;
			const UScriptStruct* UnresolvedParentColumn = nullptr;
			const UScriptStruct* ParentChangedColumn = nullptr;
		};

		explicit FAdjacencyListBackedHierarchyAccess(const FConstructParams& Params);

		const UScriptStruct* GetChildTagType() const override;
		const UScriptStruct* GetParentTagType() const override;
		const UScriptStruct* GetHierarchyDataColumnType() const override;
		const UScriptStruct* GetUnresolvedParentColumnType() const override;
		const UScriptStruct* GetParentChangedColumnType() const override;

		void SetParentRow(ICoreProvider* CoreProvider, RowHandle Target, RowHandle Parent) const override;
		void SetUnresolvedParent(ICoreProvider* CoreProvider, RowHandle Target, FMapKey ParentId, FName MappingDomain) const override;
		RowHandle GetParentRow(const ICoreProvider* CoreProvider, RowHandle Target) const override;

		bool HasChildren(const ICoreProvider& Context, RowHandle Row) const override;
		void WalkDepthFirst(
			const ICoreProvider& Context,
			RowHandle Row,
			TFunction<void(const ICoreProvider& Context, RowHandle Owner, RowHandle Target)> OnVisitedFn,
			ICoreProvider::ETraversalOrder TraversalOrder) const override;
		bool IterateChildren(
			const ICoreProvider& Context,
			RowHandle Row,
			TFunctionRef<bool(const ICoreProvider& Context, RowHandle Child)> OnVisitedFn) const override;

		TFunction<RowHandle(const void*, const UScriptStruct*)> CreateParentExtractionFunction() const override;

	protected:
		RowHandle GetParent(const ICommonQueryContext& Context, RowHandle Target) const override;

	private:
		const UScriptStruct* ChildTag = nullptr;
		const UScriptStruct* ParentTag = nullptr;
		const UScriptStruct* HierarchyDataColumnType = nullptr;
		const UScriptStruct* UnresolvedParentColumnType = nullptr;
		const UScriptStruct* ParentChangedColumn = nullptr;
	};

	/**
	 * Relations-backed hierarchy backend.
	 * Stores hierarchy data on dedicated relation rows, using interval encoding for O(1) descent queries.
	 */
	class FTedsRelationBackedHierarchyAccess final : public FTedsHierarchyAccessInterface
	{
	public:
		FTedsRelationBackedHierarchyAccess(ICoreProvider& InCoreProvider,
			RelationTypeHandle InRelationType,
			const UScriptStruct* InUnresolvedParentColumnType,
			const UScriptStruct* InPendingParentColumnType,
			const UScriptStruct* InParentChangedColumn = nullptr);

		// Relations backend doesn't use tag/data columns on participant rows.
		const UScriptStruct* GetChildTagType() const override { return nullptr; }
		const UScriptStruct* GetParentTagType() const override { return nullptr; }
		const UScriptStruct* GetHierarchyDataColumnType() const override { return nullptr; }
		const UScriptStruct* GetUnresolvedParentColumnType() const override { return UnresolvedParentColumnType; }
		const UScriptStruct* GetParentChangedColumnType() const override { return ParentChangedColumnType; }

		void SetParentRow(ICoreProvider* CoreProvider, RowHandle Target, RowHandle Parent) const override;
		void SetUnresolvedParent(ICoreProvider* CoreProvider, RowHandle Target, FMapKey ParentId, FName MappingDomain) const override;
		RowHandle GetParentRow(const ICoreProvider* CoreProvider, RowHandle Target) const override;

		bool HasChildren(const ICoreProvider& Context, RowHandle Row) const override;
		void WalkDepthFirst(
			const ICoreProvider& Context,
			RowHandle Row,
			TFunction<void(const ICoreProvider& Context, RowHandle Owner, RowHandle Target)> OnVisitedFn,
			ICoreProvider::ETraversalOrder TraversalOrder) const override;
		bool IterateChildren(
			const ICoreProvider& Context,
			RowHandle Row,
			TFunctionRef<bool(const ICoreProvider& Context, RowHandle Child)> OnVisitedFn) const override;

		TFunction<RowHandle(const void*, const UScriptStruct*)> CreateParentExtractionFunction() const override;

		void ExecuteDeferredSetParent(ICoreProvider* CoreProvider, RowHandle Target, RowHandle Parent) const override;

	protected:
		RowHandle GetParent(const ICommonQueryContext& Context, RowHandle Target) const override;

	private:
		/** Returns the parent from the relation, or the pending parent if the relation is waiting for a reserved row to be built. */
		RowHandle FindParent(const ICoreProvider& CoreProvider, RowHandle Target) const;
		// Only used for read access from query contexts, which don't expose the relation API.
		ICoreProvider* CoreProvider = nullptr;
		RelationTypeHandle HierarchyRelationType;
		const UScriptStruct* UnresolvedParentColumnType = nullptr;
		const UScriptStruct* PendingParentColumnType = nullptr;
		const UScriptStruct* ParentChangedColumnType = nullptr;
	};

	// ──────────────────────────────────────────────────────────────────────────

	// Interpretation for the opaque FHierarchyHandle.
	// Backend field distinguishes Legacy (column-on-row) from Relations (relation-row) handles.
	struct FHierarchyHandleInterpretation
	{
		int32 Index;
		bool IsSet;
		uint8 Backend;
	};

	static int32 GetHandleIndex(const FHierarchyHandle& Handle)
	{
		const FHierarchyHandleInterpretation& Interp = reinterpret_cast<const FHierarchyHandleInterpretation&>(Handle);
		return Interp.IsSet ? Interp.Index : INDEX_NONE;
	}

	static EHierarchyBackend GetHandleBackend(const FHierarchyHandle& Handle)
	{
		const FHierarchyHandleInterpretation& Interp = reinterpret_cast<const FHierarchyHandleInterpretation&>(Handle);
		return Interp.IsSet ? static_cast<EHierarchyBackend>(Interp.Backend) : EHierarchyBackend::Legacy;
	}

	static FHierarchyHandle CreateHandle(int32 Index, EHierarchyBackend Backend = EHierarchyBackend::Legacy)
	{
		FHierarchyHandle Handle;

		FHierarchyHandleInterpretation& Interp = reinterpret_cast<FHierarchyHandleInterpretation&>(Handle);
		new (&Interp) FHierarchyHandleInterpretation();
		Interp.Index = Index;
		Interp.IsSet = true;
		Interp.Backend = static_cast<uint8>(Backend);

		return Handle;
	}

	static_assert(sizeof(FHierarchyHandleInterpretation) <= sizeof(FHierarchyHandle));
	static_assert(alignof(FHierarchyHandleInterpretation) <= alignof(FHierarchyHandle));
	static_assert(std::is_trivially_copyable_v<FHierarchyHandle>);
	static_assert(std::is_trivially_copyable_v<FHierarchyHandleInterpretation>);
	
	const FTedsHierarchyAccessInterface* FTedsHierarchyRegistrar::GetAccessInterface(FHierarchyHandle Handle) const
	{
		if (int32 Index = GetHandleIndex(Handle); Index != INDEX_NONE)
		{
			return RegisteredHierarchies[Index].AccessInterface.Get();
		}
		return nullptr;
	}

	void FTedsHierarchyRegistrar::ListHierarchyNames(TFunctionRef<void(const FName& HierarchyName)> Callback) const
	{
		for (int32 HierarchyIndex = 0; HierarchyIndex < RegisteredHierarchies.Num(); ++HierarchyIndex)
		{
			Callback(RegisteredHierarchies[HierarchyIndex].Name);
		}
	}

	void FTedsHierarchyRegistrar::ResolveHierarchy(ICoreProvider& CoreProvider, FHierarchyHandle HierarchyHandle)
	{
		using namespace UE::Editor::DataStorage::Queries;
	
		if (int32 Index = GetHandleIndex(HierarchyHandle); Index != INDEX_NONE)
		{
			if (FTedsHierarchyAccessInterface* AccessInterface = RegisteredHierarchies[Index].AccessInterface.Get())
			{
				// Lazily register this query when ResolveHierarchy is called for this hierarchy handle the first time
				if (RegisteredHierarchies[Index].UnresolvedChildRowsQueryHandle == InvalidQueryHandle)
				{
					RegisteredHierarchies[Index].UnresolvedChildRowsQueryHandle = CoreProvider.RegisterQuery(
						Select()
						.Where()
							.All(AccessInterface->GetUnresolvedParentColumnType())
						.Compile());
				}
				
				FRowHandleArray CollectedRows;
				
				CoreProvider.RunQuery(RegisteredHierarchies[Index].UnresolvedChildRowsQueryHandle, CreateDirectQueryCallbackBinding(
					[&CollectedRows](IDirectQueryContext& Context, const RowHandle*)
					{
						CollectedRows.Append(Context.GetRowHandles());
					}));
				
				// Iterate over each row and resolve the hierarchy if the parent is found now
				for (RowHandle UnresolvedChildRow : CollectedRows.GetRows())
				{
					if (const void* UnresolvedParentColumnData = CoreProvider.GetColumnData(UnresolvedChildRow, AccessInterface->GetUnresolvedParentColumnType()))
					{
						const FEditorDataHierarchyUnresolvedParent_Template* UnresolvedParentColumn = 
							static_cast<const FEditorDataHierarchyUnresolvedParent_Template*>(UnresolvedParentColumnData);
						
						RowHandle ParentRow = CoreProvider.LookupMappedRow(UnresolvedParentColumn->MappingDomain, UnresolvedParentColumn->ParentId);
						
						if (CoreProvider.IsRowAvailable(ParentRow))
						{
							AccessInterface->SetParentRow(&CoreProvider, UnresolvedChildRow, ParentRow);
						}
					}
				}
			}
		}
		
	}

	FTedsHierarchyRegistrar::~FTedsHierarchyRegistrar()
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			for (int32 HierarchyIndex = 0; HierarchyIndex < RegisteredHierarchies.Num(); ++HierarchyIndex)
			{
				Storage->UnregisterQuery(RegisteredHierarchies[HierarchyIndex].UnresolvedChildRowsQueryHandle);
			}
		}
	}

	FHierarchyHandle FTedsHierarchyRegistrar::RegisterHierarchy(ICoreProvider* InProvider, const FHierarchyRegistrationParams& RegistrationParams)
	{
		if (RegistrationParams.Backend == FHierarchyRegistrationParams::EBackend::Relations)
		{
			return RegisterHierarchyRelations(InProvider, RegistrationParams);
		}

		return RegisterHierarchyLegacy(InProvider, RegistrationParams);
	}

	FHierarchyHandle FTedsHierarchyRegistrar::RegisterHierarchyLegacy(ICoreProvider* InProvider, const FHierarchyRegistrationParams& RegistrationParams)
	{
		// Generate the tags and HierarchyData column per Hierarchy type
		const UScriptStruct* HierarchyData = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyData_Template::StaticStruct(), RegistrationParams.Name);

		const UScriptStruct* ParentTag = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyParentTag_Template::StaticStruct(), RegistrationParams.Name);

		const UScriptStruct* ChildTag = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyChildTag_Template::StaticStruct(), RegistrationParams.Name);

		const UScriptStruct* UnresolvedParentColumn = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyUnresolvedParent_Template::StaticStruct(), RegistrationParams.Name);

		const UScriptStruct* ParentChangedColumn = nullptr;

		// If the old deprecated ParentChangedColumn arg was provided, keep using it for backwards compatibility
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (RegistrationParams.ParentChangedColumn)
		{
			ParentChangedColumn = RegistrationParams.ParentChangedColumn;
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		else if (RegistrationParams.bEnableParentChangedColumn)
		{
			ParentChangedColumn = InProvider->GenerateDynamicColumnType(
				*FEditorDataHierarchyParentChangedTag_Template::StaticStruct(), RegistrationParams.Name);
		}

		TUniquePtr<FTedsHierarchyAccessInterface> AccessInterface = [&]()
		{
			FAdjacencyListBackedHierarchyAccess::FConstructParams Params
			{
				.ChildTag = ChildTag,
				.ParentTag = ParentTag,
				.HierarchyData = HierarchyData,
				.UnresolvedParentColumn = UnresolvedParentColumn,
				.ParentChangedColumn = ParentChangedColumn
			};
			return MakeUnique<FAdjacencyListBackedHierarchyAccess>(Params);
		}();

		FRegisteredHierarchy RegisteredHierarchy
		{
			.Name = RegistrationParams.Name,
			.ChildTag = ChildTag,
			.ParentTag = ParentTag,
			.HierarchyData = HierarchyData,
			.UnresolvedParentColumn = UnresolvedParentColumn,
			.ParentChangedColumn = ParentChangedColumn,
			.AccessInterface = MoveTemp(AccessInterface),
			.Backend = EHierarchyBackend::Legacy
		};

		int32 Index = RegisteredHierarchies.Num();
		RegisteredHierarchies.Emplace(MoveTemp(RegisteredHierarchy));

		FHierarchyHandle HierarchyHandle = CreateHandle(Index, EHierarchyBackend::Legacy);

		RegisterObservers(*InProvider, HierarchyHandle);
		RegisterProcessors(*InProvider, HierarchyHandle);

		return HierarchyHandle;
	}

	FHierarchyHandle FTedsHierarchyRegistrar::RegisterHierarchyRelations(ICoreProvider* InProvider, const FHierarchyRegistrationParams& RegistrationParams)
	{
		// Register a hierarchical relation type with exclusive Object (one parent per child)
		FRelationRegistrationParams RelationParams;
		RelationParams.Name = RegistrationParams.Name;
		RelationParams.Traits.HierarchyMode = EHierarchyMode::IntervalEncoded;
		RelationParams.Traits.Subject.bExclusive = false; // A child can only have one parent, but this is enforced by Object exclusivity
		RelationParams.Traits.Object.bExclusive = true;   // Each child has at most one parent
		// CleanUp: only the relation row is destroyed when a parent row is removed.
		// Children are NOT cascade-destroyed — they become roots, matching legacy hierarchy behaviour.
		RelationParams.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
		// Propagate the parent-changed column opt-in: Subject = child, so bEnableSubjectChangedColumn
		// is the correct side -- the child row gets stamped when its parent relation changes.
		RelationParams.bEnableSubjectChangedColumn = RegistrationParams.bEnableParentChangedColumn;

		const RelationTypeHandle RelationType = InProvider->RegisterRelationType(RelationParams);
		if (RelationType == InvalidRelationTypeHandle)
		{
			return FHierarchyHandle();
		}

		// If requested, retrieve the generated subject-changed column to use as ParentChangedColumn.
		const UScriptStruct* ParentChangedColumn =
			RegistrationParams.bEnableParentChangedColumn
				? InProvider->GetRelationSubjectChangedColumn(RelationType)
				: nullptr;

		// Generate a dynamic unresolved parent column for deferred relation creation.
		// Same pattern as Legacy — column on Subject row, auto-cleaned on row destruction.
		const UScriptStruct* UnresolvedParentColumn = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyUnresolvedParent_Template::StaticStruct(), RegistrationParams.Name);

		// Holds a parent while the child or the parent is reserved but not built yet, see FEditorDataHierarchyPendingParent_Template.
		const UScriptStruct* PendingParentColumn = InProvider->GenerateDynamicColumnType(
			*FEditorDataHierarchyPendingParent_Template::StaticStruct(), RegistrationParams.Name);

		// Create a Relations-backed access interface, forwarding the ParentChangedColumn.
		TUniquePtr<FTedsHierarchyAccessInterface> AccessInterface =
			MakeUnique<FTedsRelationBackedHierarchyAccess>(*InProvider, RelationType, UnresolvedParentColumn, PendingParentColumn, ParentChangedColumn);

		FRegisteredHierarchy RegisteredHierarchy
		{
			.Name = RegistrationParams.Name,
			.ChildTag = nullptr,
			.ParentTag = nullptr,
			.HierarchyData = nullptr,
			.UnresolvedParentColumn = UnresolvedParentColumn,
			.ParentChangedColumn = ParentChangedColumn,
			.PendingParentColumn = PendingParentColumn,
			.AccessInterface = MoveTemp(AccessInterface),
			.Backend = EHierarchyBackend::Relations,
			.HierarchyRelationType = RelationType
		};

		int32 Index = RegisteredHierarchies.Num();
		RegisteredHierarchies.Emplace(MoveTemp(RegisteredHierarchy));

		FHierarchyHandle HierarchyHandle = CreateHandle(Index, EHierarchyBackend::Relations);

		// Register processors for unresolved parent resolution.
		// No observers needed — the relation system handles lifecycle. Clearing the parent of children whose parent row is destroyed,
		// including stamping their parent-changed column, is done by the relation-destruction observer in the Relations core.
		RegisterProcessors(*InProvider, HierarchyHandle);
		RegisterPendingParentProcessor(*InProvider, HierarchyHandle);

		return HierarchyHandle;
	}

	FHierarchyHandle FTedsHierarchyRegistrar::FindHierarchyByName(const FName& Name) const
	{
		for (int32 HierarchyIndex = 0; HierarchyIndex < RegisteredHierarchies.Num(); ++HierarchyIndex)
		{
			if (RegisteredHierarchies[HierarchyIndex].Name == Name)
			{
				return CreateHandle(HierarchyIndex, RegisteredHierarchies[HierarchyIndex].Backend);
			}
		}
		return FHierarchyHandle();
	}

	auto Hack_FindRowIndexInChunk = [](const ICommonQueryContext& Context, RowHandle Row) -> int32
	{
		int32 RowIndex = INDEX_NONE;
		TConstArrayView<RowHandle> RowHandes = Context.GetRowHandles();
		const int32 RowCount = RowHandes.Num();
		for (int32 CandidateRowIndex = 0; CandidateRowIndex < RowCount; ++CandidateRowIndex)
		{
			if (RowHandes[CandidateRowIndex] == Row)
			{
				RowIndex = CandidateRowIndex;
				break;
			}
		}
		return RowIndex;
	};

	static FEditorDataHierarchyData_Template* GetHierarchyDataComponentInSingleRowSubquery(ISubqueryContext& Context, const UScriptStruct* ColumnType)
	{
		return static_cast<FEditorDataHierarchyData_Template*>(Context.GetMutableColumn(ColumnType));
	};

	/**
	 * Removes the child tag from a row without a parent, the parent tag from a row without children and the hierarchy data from a row
	 * with neither. Observers queue this instead of removing the columns themselves, so the row is checked when the command runs and a
	 * SetParentRow on it in the meantime isn't undone.
	 */
	struct FRemoveStaleHierarchyColumnsCommand
	{
		void operator()()
		{
			const FEditorDataHierarchyData_Template* Data = CoreProvider->IsRowAssigned(Row)
				? static_cast<const FEditorDataHierarchyData_Template*>(CoreProvider->GetColumnData(Row, HierarchyDataType))
				: nullptr;
			if (Data)
			{
				const bool bHasNoParent = Data->Parent == InvalidRowHandle;
				const bool bHasNoChildren = Data->Children.IsEmpty();
				// HierarchyData goes first so the tag removal observers don't match.
				if (bHasNoParent && bHasNoChildren)
				{
					CoreProvider->ChangeColumns(Row).Remove(HierarchyDataType).Commit();
				}

				Queries::FBuilderScope Scope = CoreProvider->CreateBuilderScope(Row);
				if (bHasNoParent)
				{
					CoreProvider->ChangeColumns(Scope).Remove(ChildTagType).Commit();
				}
				if (bHasNoChildren)
				{
					CoreProvider->ChangeColumns(Scope).Remove(ParentTagType).Commit();
				}
			}
		}

		ICoreProvider* CoreProvider = nullptr;
		const UScriptStruct* HierarchyDataType = nullptr;
		const UScriptStruct* ChildTagType = nullptr;
		const UScriptStruct* ParentTagType = nullptr;
		RowHandle Row = InvalidRowHandle;
	};

	void FTedsHierarchyRegistrar::RegisterObservers(ICoreProvider& DataStorage, const FHierarchyHandle& Handle)
	{
		using namespace UE::Editor::DataStorage::Queries;

		const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
		checkf(Hierarchy, TEXT("Couldn't find hierarchy that was just registered, observers for the hierarchy could not be registered successfully"));
		ICoreProvider* CoreProvider = &DataStorage;

		QueryHandle Subquery = DataStorage.RegisterQuery(
				Select()
					.ReadWrite(Hierarchy->HierarchyData)
				.Compile());

		DataStorage.RegisterQuery(
		Select(
			TEXT("Remove child from parent's child array"),
			FObserver(FObserver::EEvent::Remove, Hierarchy->ChildTag),
			[this, Handle, CoreProvider](IQueryContext& Context, const RowHandle* Rows)
			{
				const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
				const int32 ColumnSize = Hierarchy->HierarchyData->GetStructureSize();
				uint8* HierarchyDataIt = static_cast<uint8*>(Context.GetMutableColumn(Hierarchy->HierarchyData));

				for (RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					FEditorDataHierarchyData_Template* ChildHierarchyDataComponent = reinterpret_cast<FEditorDataHierarchyData_Template*>(HierarchyDataIt);
					HierarchyDataIt += ColumnSize;

					if (ChildHierarchyDataComponent->Parent == InvalidRowHandle)
					{
						continue;
					}
					bool bParentHasNoChildren = false;

					// Remove the row from the Children set of the parent
					Context.RunSubquery(0, ChildHierarchyDataComponent->Parent, CreateSubqueryCallbackBinding(
						[Row, &bParentHasNoChildren, Hierarchy](ISubqueryContext& SubQueryContext, RowHandle ParentRow)
					{
						FEditorDataHierarchyData_Template* ParentHierarchyDataComponent = GetHierarchyDataComponentInSingleRowSubquery(SubQueryContext, Hierarchy->HierarchyData);

						ParentHierarchyDataComponent->Children.Remove(FTedsRowHandle(Row));
						bParentHasNoChildren = ParentHierarchyDataComponent->Children.IsEmpty();
					}));

					if (bParentHasNoChildren)
					{
						Context.PushCommand(FRemoveStaleHierarchyColumnsCommand
						{
							.CoreProvider = CoreProvider,
							.HierarchyDataType = Hierarchy->HierarchyData,
							.ChildTagType = Hierarchy->ChildTag,
							.ParentTagType = Hierarchy->ParentTag,
							.Row = ChildHierarchyDataComponent->Parent
						});
					}

					ChildHierarchyDataComponent->Parent = InvalidRowHandle;
				}
			}
		)
		.ReadWrite(Hierarchy->HierarchyData)
		.DependsOn().SubQuery(Subquery)
		.Compile());

		DataStorage.RegisterQuery(
		Select(
			TEXT("Remove parent reference from children of destroyed parent"),
			FObserver(FObserver::EEvent::Remove, Hierarchy->ParentTag),
			[this, Handle, CoreProvider](IQueryContext& Context, const RowHandle* Rows)
			{
				const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
				const int32 ColumnSize = Hierarchy->HierarchyData->GetStructureSize();
				uint8* HierarchyDataIt = static_cast<uint8*>(Context.GetMutableColumn(Hierarchy->HierarchyData));

				for (RowHandle ParentRow : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
				{
					FEditorDataHierarchyData_Template* ParentHierarchyDataComponent = reinterpret_cast<FEditorDataHierarchyData_Template*>(HierarchyDataIt);
					HierarchyDataIt += ColumnSize;

					// Clearing Parent marks the child as orphaned. The queued command only removes the child tag and hierarchy data from a row without
					// a parent, and the child-removal observer skips such a row instead of running a subquery on the destroyed parent.
					for (RowHandle ChildRow : ParentHierarchyDataComponent->Children)
					{
						Context.RunSubquery(0, ChildRow, CreateSubqueryCallbackBinding([Hierarchy](ISubqueryContext& SubQueryContext, RowHandle ChildRow)
						{
							FEditorDataHierarchyData_Template* ChildHierarchyDataComponent = GetHierarchyDataComponentInSingleRowSubquery(SubQueryContext, Hierarchy->HierarchyData);
							ChildHierarchyDataComponent->Parent = InvalidRowHandle;
						}));

						Context.PushCommand(FRemoveStaleHierarchyColumnsCommand
						{
							.CoreProvider = CoreProvider,
							.HierarchyDataType = Hierarchy->HierarchyData,
							.ChildTagType = Hierarchy->ChildTag,
							.ParentTagType = Hierarchy->ParentTag,
							.Row = ChildRow
						});

						if (Hierarchy->ParentChangedColumn)
						{
							Context.AddColumns(ChildRow, {Hierarchy->ParentChangedColumn});
						}
					}

					ParentHierarchyDataComponent->Children.Reset();
					if (ParentHierarchyDataComponent->Parent == InvalidRowHandle)
					{
						Context.PushCommand(FRemoveStaleHierarchyColumnsCommand
						{
							.CoreProvider = CoreProvider,
							.HierarchyDataType = Hierarchy->HierarchyData,
							.ChildTagType = Hierarchy->ChildTag,
							.ParentTagType = Hierarchy->ParentTag,
							.Row = ParentRow
						});
					}
				}
			}
		)
		.ReadWrite(Hierarchy->HierarchyData)
		.DependsOn().SubQuery(Subquery)
		.Compile());

		if (Hierarchy->ParentChangedColumn)
		{
			DataStorage.RegisterQuery(
				Select(
					TEXT("Remove Parent Changed Tag at the end of the frame"),
					FPhaseAmble(FPhaseAmble::ELocation::Postamble, EQueryTickPhase::FrameEnd),
					[this, Handle](IQueryContext& Context, const RowHandle* Rows)
					{
						if (const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle))
						{
							Context.RemoveColumns(TConstArrayView<RowHandle>(Rows, Context.GetRowCount()), {Hierarchy->ParentChangedColumn});
						}
					}
				)
				.Where()
					.All(Hierarchy->ParentChangedColumn)
				.Compile());
		}
	}

	void FTedsHierarchyRegistrar::RegisterProcessors(ICoreProvider& CoreProvider, const FHierarchyHandle& Handle)
	{
		using namespace UE::Editor::DataStorage::Queries;

		const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
		checkf(Hierarchy, TEXT("Couldn't find hierarchy that was just registered, processors for the hierarchy could not be registered successfully"));

		// One of these processors is registered per hierarchy.
		auto ProcessorQuery = Select(
			FName(*FString::Printf(TEXT("Resolve hierarchy rows: %s"), *Hierarchy->Name.ToString())),
			FProcessor(EQueryTickPhase::PrePhysics, CoreProvider.GetQueryTickGroupName(EQueryTickGroups::Default))
				.SetExecutionMode(EExecutionMode::ThreadedChunks),
			[this, Handle](IQueryContext& Context)
			{
				const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
				checkf(Hierarchy, TEXT("Unable to find hierarchy with handle %llu"), Handle.Reserved);
				const int32 ColumnSize = Hierarchy->UnresolvedParentColumn->GetStructureSize();
				const uint8* UnresolvedParentIt = static_cast<const uint8*>(Context.GetColumn(Hierarchy->UnresolvedParentColumn));
				checkf(UnresolvedParentIt != nullptr, TEXT("Hierarchy column '%s' is not available in this table."),
					*Hierarchy->Name.ToString());

				// Educated guess, sized to absorb a burst of resolves in one chunk without reallocating.
				static constexpr int32 InlineResolvedRowCount = 1024;
				TArray<RowHandle, TInlineAllocator<InlineResolvedRowCount>> ResolvedRows;

				for (RowHandle Row : Context.GetRowHandles())
				{
					const FEditorDataHierarchyUnresolvedParent_Template* UnresolvedParent =
						reinterpret_cast<const FEditorDataHierarchyUnresolvedParent_Template*>(UnresolvedParentIt);

					RowHandle ParentRow = Context.LookupMappedRow(UnresolvedParent->MappingDomain, UnresolvedParent->ParentId);
					if (Context.IsRowAvailable(ParentRow))
					{
						// Routes through HierarchyAccessInterface -- each backend's SetParentRow
						// handles the correct storage (Legacy: adjacency-list column; Relations: CreateRelation).
						Context.SetParentRow(Row, ParentRow);
						ResolvedRows.Add(Row);
					}
					UnresolvedParentIt += ColumnSize;
				}

				// Relations' SetParentRow doesn't touch this column, so the removal has to happen here.
				Context.RemoveColumns(ResolvedRows, { Hierarchy->UnresolvedParentColumn });
			});

		// AccessesHierarchy wires HierarchyAccessInterface into the query context so
		// Context.SetParentRow dispatches through the correct backend implementation.
		// SetupHierarchyDependencies now skips null HierarchyDataColumnType, so this
		// works for both Legacy and Relations backends without adding invalid requirements.
		ProcessorQuery.AccessesHierarchy(Hierarchy->Name);

		CoreProvider.RegisterQuery(
			ProcessorQuery
			.ReadOnly(Hierarchy->UnresolvedParentColumn)
			.Compile());
	}

	void FTedsHierarchyRegistrar::RegisterPendingParentProcessor(ICoreProvider& CoreProvider, const FHierarchyHandle& Handle)
	{
		using namespace UE::Editor::DataStorage::Queries;

		const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
		checkf(Hierarchy && Hierarchy->PendingParentColumn, TEXT("Pending parents are only used by hierarchies on the Relations backend."));

		// Creates the relations that SetParentRow had to postpone because the child or the parent was reserved but not built yet.
		// The child is assigned by the time this runs, because only built rows are in a table. The parent may still be reserved,
		// in which case the row keeps waiting.
		auto ProcessorQuery = Select(
			FName(*FString::Printf(TEXT("Resolve pending hierarchy parents: %s"), *Hierarchy->Name.ToString())),
			FProcessor(EQueryTickPhase::PrePhysics, CoreProvider.GetQueryTickGroupName(EQueryTickGroups::Default)),
			[this, Handle](IQueryContext& Context)
			{
				const FRegisteredHierarchy* Hierarchy = FindRegisteredHierarchy(Handle);
				checkf(Hierarchy, TEXT("Unable to find hierarchy with handle %llu"), Handle.Reserved);
				const int32 ColumnSize = Hierarchy->PendingParentColumn->GetStructureSize();
				const uint8* PendingParentIt = static_cast<const uint8*>(Context.GetColumn(Hierarchy->PendingParentColumn));
				checkf(PendingParentIt != nullptr, TEXT("Hierarchy column '%s' is not available in this table."), *Hierarchy->Name.ToString());

				FRowHandleArray DroppedRows;
				for (RowHandle Row : Context.GetRowHandles())
				{
					const RowHandle Parent = reinterpret_cast<const FEditorDataHierarchyPendingParent_Template*>(PendingParentIt)->Parent;
					PendingParentIt += ColumnSize;

					if (Context.IsRowAssigned(Parent))
					{
						// SetParentRow removes the pending column once the relation is created.
						Context.SetParentRow(Row, Parent);
					}
					else if (!Context.IsRowAvailable(Parent))
					{
						// The parent was released before it was built, so there's nothing left to attach to.
						DroppedRows.Add(Row, FRowHandleArray::EFlags::IsUnique);
					}
				}

				if (!DroppedRows.IsEmpty())
				{
					// GetParentRow reported the pending parent until now, so these rows lose their parent.
					FBatchBuilderScope Scope = Context.CreateStagedBuilderScope(DroppedRows.GetRows());
					if (Hierarchy->ParentChangedColumn)
					{
						Context.ChangeColumns(Scope).Remove(Hierarchy->PendingParentColumn).AddZeroed(Hierarchy->ParentChangedColumn).Commit();
					}
					else
					{
						Context.ChangeColumns(Scope).Remove(Hierarchy->PendingParentColumn).Commit();
					}
				}
			});
		ProcessorQuery.AccessesHierarchy(Hierarchy->Name);

		CoreProvider.RegisterQuery(
			ProcessorQuery
			.ReadOnly(Hierarchy->PendingParentColumn)
			.Compile());
	}

	const FTedsHierarchyRegistrar::FRegisteredHierarchy* FTedsHierarchyRegistrar::FindRegisteredHierarchy(const FHierarchyHandle& Handle)
	{
		int32 Index = GetHandleIndex(Handle);
		if (Index != INDEX_NONE)
		{
			return &RegisteredHierarchies[Index];
		}
		return nullptr;
	}

	FAdjacencyListBackedHierarchyAccess::FAdjacencyListBackedHierarchyAccess(const FConstructParams& Params)
		: ChildTag(Params.ChildTag)
		, ParentTag(Params.ParentTag)
		, HierarchyDataColumnType(Params.HierarchyData)
		, UnresolvedParentColumnType(Params.UnresolvedParentColumn)
		, ParentChangedColumn(Params.ParentChangedColumn)
	{
		// HierarchyData may be nullptr if GenerateDynamicColumnType fails, so the check below guards against that.
		check(!HierarchyDataColumnType || HierarchyDataColumnType->IsChildOf(FEditorDataHierarchyData_Template::StaticStruct()));
	}

	const UScriptStruct* FAdjacencyListBackedHierarchyAccess::GetChildTagType() const
	{
		return ChildTag;
	}

	const UScriptStruct* FAdjacencyListBackedHierarchyAccess::GetParentTagType() const
	{
		return ParentTag;
	}

	const UScriptStruct* FAdjacencyListBackedHierarchyAccess::GetHierarchyDataColumnType() const
	{
		return HierarchyDataColumnType;
	}

	const UScriptStruct* FAdjacencyListBackedHierarchyAccess::GetUnresolvedParentColumnType() const
	{
		return UnresolvedParentColumnType;
	}

	const UScriptStruct* FAdjacencyListBackedHierarchyAccess::GetParentChangedColumnType() const
	{
		return ParentChangedColumn;
	}

	bool FAdjacencyListBackedHierarchyAccess::HasChildren(const ICoreProvider& Context, RowHandle Row) const
	{
		const FEditorDataHierarchyData_Template* Hierarchy = static_cast<const FEditorDataHierarchyData_Template*>(Context.GetColumnData(Row, HierarchyDataColumnType));
		return Hierarchy && !Hierarchy->Children.IsEmpty();
	}

	void FAdjacencyListBackedHierarchyAccess::WalkDepthFirst(
		const ICoreProvider& Context,
		RowHandle Row,
		TFunction<void(const ICoreProvider& Context, RowHandle Owner,RowHandle Target)> OnVisitedFn,
		ICoreProvider::ETraversalOrder TraversalOrder) const
	{
		if (!Context.IsRowAvailable(Row))
		{
			return;
		}
		// Recursively walk depth first to visit each child
		auto WalkDepthFirstImpl = [this, TraversalOrder](const ICoreProvider& Context_, RowHandle Row, decltype(OnVisitedFn)& OnVisitedFn_, auto& WalkDepthFirstImplRef) -> void
		{
			const FEditorDataHierarchyData_Template* HierarchyData = static_cast<const FEditorDataHierarchyData_Template*>(Context_.GetColumnData(Row, HierarchyDataColumnType));
			if (HierarchyData)
			{
				for (RowHandle ChildRow : HierarchyData->Children)
				{
					if (TraversalOrder == ICoreProvider::ETraversalOrder::PreOrder)
					{
						OnVisitedFn_(Context_, Row, ChildRow);
					}
					
					WalkDepthFirstImplRef(Context_, ChildRow, OnVisitedFn_, WalkDepthFirstImplRef);

					if (TraversalOrder == ICoreProvider::ETraversalOrder::PostOrder)
					{
						OnVisitedFn_(Context_, Row, ChildRow);
					}
				}
			}
		};

		if (TraversalOrder == ICoreProvider::ETraversalOrder::PreOrder)
		{
			// Call the top level object
			OnVisitedFn(Context, InvalidRowHandle /*no parent*/, Row);
		}

		WalkDepthFirstImpl(Context, Row, OnVisitedFn, WalkDepthFirstImpl);

		if (TraversalOrder == ICoreProvider::ETraversalOrder::PostOrder)
		{
			// Call the top level object
			OnVisitedFn(Context, InvalidRowHandle /*no parent*/, Row);
		}
	}

	bool FAdjacencyListBackedHierarchyAccess::IterateChildren(const ICoreProvider& Context, RowHandle Row, 
		TFunctionRef<bool(const ICoreProvider& Context, RowHandle Child)> OnVisitedFn) const
	{
		if (!Context.IsRowAvailable(Row))
		{
			return false;
		}

		const FEditorDataHierarchyData_Template* HierarchyData = static_cast<const FEditorDataHierarchyData_Template*>(Context.GetColumnData(Row, HierarchyDataColumnType));
		if (HierarchyData)
		{
			for (RowHandle ChildRow : HierarchyData->Children)
			{
				if (!OnVisitedFn(Context, ChildRow))
				{
					return false;
				}
			}
		}
		return true;
	}

	void FAdjacencyListBackedHierarchyAccess::SetParentRow(ICoreProvider* CoreProvider, RowHandle Target, RowHandle Parent) const
	{
		TEDS_EVENT_SCOPE("Hierarchy SetParentRow");

		// The target is not assigned (ie. neither assigned to a table nor reserved)
		// It will never be a valid row so appease TEDS philosophy of not crashing with invalid rows
		if (!CoreProvider->IsRowAvailable(Target))
		{
			return;
		}

		RowHandle PreviousParent = InvalidRowHandle;
		const void* ExistingTargetData = CoreProvider->GetColumnData(Target, HierarchyDataColumnType);
		if (ExistingTargetData)
		{
			PreviousParent = static_cast<const FEditorDataHierarchyData_Template*>(ExistingTargetData)->Parent;
		}

		const bool bIsParentAvailable = CoreProvider->IsRowAvailable(Parent);
		// No updates needed if the parent is the same as before
		const bool bIsReparenting = bIsParentAvailable && Parent != PreviousParent;
		if (bIsReparenting)
		{
			FEditorDataHierarchyData_Template* HierarchyDataColumn_PreviousParent = nullptr;
			if (void* PreviousParentHierarchyDataColumnAddress = CoreProvider->GetColumnData(PreviousParent, HierarchyDataColumnType))
			{
				HierarchyDataColumn_PreviousParent = static_cast<FEditorDataHierarchyData_Template*>(PreviousParentHierarchyDataColumnAddress);
			}

			// In the case the parent changed, we have to also update the previous parent right now since any observers will act on the new parent
			if (HierarchyDataColumn_PreviousParent)
			{
				HierarchyDataColumn_PreviousParent->Children.Remove(FTedsRowHandle(Target));

				if (HierarchyDataColumn_PreviousParent->Children.IsEmpty())
				{
					if (HierarchyDataColumn_PreviousParent->Parent == InvalidRowHandle)
					{
						CoreProvider->ChangeColumns(PreviousParent).Remove(HierarchyDataColumnType).Remove(ParentTag).Commit();
					}
					else
					{
						CoreProvider->ChangeColumns(PreviousParent).Remove(ParentTag).Commit();
					}
				}
			}

			// Update the new parent with the new information
			if (void* ParentHierarchyDataColumnAddress = CoreProvider->GetColumnData(Parent, HierarchyDataColumnType))
			{
				FEditorDataHierarchyData_Template* ParentData = static_cast<FEditorDataHierarchyData_Template*>(ParentHierarchyDataColumnAddress);
				ParentData->Children.Add(FTedsRowHandle(Target));
				// The parent tag is removed when the last child leaves, so only the first child needs to add it.
				if (ParentData->Children.Num() == 1)
				{
					CoreProvider->ChangeColumns(Parent).AddZeroed(ParentTag).Commit();
				}
			}
			else
			{
				FEditorDataHierarchyData_Template ParentData;
				ParentData.Children.Add(FTedsRowHandle(Target));
				CoreProvider->ChangeColumns(Parent).AddData(HierarchyDataColumnType, MoveTemp(ParentData)).AddZeroed(ParentTag).Commit();
			}
		}

		// Everything the target needs is collected into one scope so it is applied as a single table transition.
		Queries::FBuilderScope TargetScope = CoreProvider->CreateBuilderScope(Target);
		if (!ExistingTargetData)
		{
			FEditorDataHierarchyData_Template TargetData;
			TargetData.Parent = Parent;
			CoreProvider->ChangeColumns(TargetScope).AddData(HierarchyDataColumnType, MoveTemp(TargetData)).Commit();
		}
		else if (bIsReparenting)
		{
			// Fetched again because the parent updates above can have moved the target within its table.
			FEditorDataHierarchyData_Template* TargetHierarchyData = static_cast<FEditorDataHierarchyData_Template*>(CoreProvider->GetColumnData(Target, HierarchyDataColumnType));
			checkf(TargetHierarchyData, TEXT("Updating the parents can move the target's hierarchy data within its table but not remove it."));
			TargetHierarchyData->Parent = Parent;
		}

		if (CoreProvider->HasColumns(Target, TConstArrayView<const UScriptStruct*>({UnresolvedParentColumnType})))
		{
			CoreProvider->ChangeColumns(TargetScope).Remove(UnresolvedParentColumnType).Commit();
		}

		if (bIsReparenting)
		{
			CoreProvider->ChangeColumns(TargetScope).AddZeroed(ChildTag).Commit();
		}
		else if (!bIsParentAvailable)
		{
			// When the child is removed from a parent (not including when the parent changes to another row), an observer clears
			// the target's parent and removes it from the parent's children.
			CoreProvider->ChangeColumns(TargetScope).Remove(ChildTag).Commit();
		}

		if (ParentChangedColumn && Parent != PreviousParent)
		{
			CoreProvider->ChangeColumns(TargetScope).AddZeroed(ParentChangedColumn).Commit();
		}
	}

	void FAdjacencyListBackedHierarchyAccess::SetUnresolvedParent(ICoreProvider* CoreProvider, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		const UScriptStruct* UnresolvedParentColumn = GetUnresolvedParentColumnType();
		
		CoreProvider->AddColumnData(
				Target,
				UnresolvedParentColumn,
				[ParentId, MappingDomain](void* Dest, const UScriptStruct& ColumnType)
				{
					ColumnType.InitializeStruct(Dest);
					FEditorDataHierarchyUnresolvedParent_Template* UnresolvedParentColumn = static_cast<FEditorDataHierarchyUnresolvedParent_Template*>(Dest);
					UnresolvedParentColumn->ParentId = ParentId;
					UnresolvedParentColumn->MappingDomain = MappingDomain;
				},
				&ColumnUtils::CopyConstructColumn
			);
	}

	RowHandle FAdjacencyListBackedHierarchyAccess::GetParentRow(const ICoreProvider* CoreProvider, RowHandle Target) const
	{
		const UScriptStruct* HierarchyDataColumn = GetHierarchyDataColumnType();
		const void* ColumnData = CoreProvider->GetColumnData(Target, HierarchyDataColumn);
		if (ColumnData != nullptr)
		{
			const FEditorDataHierarchyData_Template* Column = static_cast<const FEditorDataHierarchyData_Template*>(ColumnData);
			return Column->Parent;
		}
		return InvalidRowHandle;
	}

	TFunction<RowHandle(const void*, const UScriptStruct*)> FAdjacencyListBackedHierarchyAccess::CreateParentExtractionFunction() const
	{
		return [this](const void* ColumnData, const UScriptStruct* ColumnType)->RowHandle
		{
			check(ColumnType == GetHierarchyDataColumnType());
			const FEditorDataHierarchyData_Template* HierarchyDataColumn = static_cast<const FEditorDataHierarchyData_Template*>(ColumnData);
			return HierarchyDataColumn->Parent;
		};
	}

	// Deferred command to set the parent of a target row
	// Setting a parent may result in the Target and Parent to change archetypes due to the addition of data and tags
	// to store the relationships if they are not already established
	struct FSetParentCommand
	{
		RowHandle Parent;
		RowHandle Target;
		const FTedsHierarchyAccessInterface* HierarchyAccessInterface = nullptr;
		ICoreProvider* CoreProvider = nullptr;

		void operator()()
		{
			HierarchyAccessInterface->ExecuteDeferredSetParent(CoreProvider, Target, Parent);
		}
	};

	void FTedsHierarchyAccessInterface::ExecuteDeferredSetParent(ICoreProvider* CoreProvider, RowHandle Target, RowHandle Parent) const
	{
		if ((Parent == InvalidRowHandle || CoreProvider->IsRowAssigned(Parent)) && CoreProvider->IsRowAssigned(Target))
		{
			SetParentRow(CoreProvider, Target, Parent);
		}
	}

	// Deferred command to set the unresolved parent of a target row
	struct FSetUnresolvedParentCommand
	{
		RowHandle Target;
		FMapKey ParentId;
		FName MappingDomain;
		const FTedsHierarchyAccessInterface* HierarchyAccessInterface = nullptr;
		ICoreProvider* CoreProvider = nullptr;

		void operator()() const
		{
			HierarchyAccessInterface->SetUnresolvedParent(CoreProvider, Target, ParentId, MappingDomain);
		}
	};

	
	void FTedsHierarchyAccessInterface::SetParent(ICommonQueryContext& Context, RowHandle Target, RowHandle Parent) const
	{
		FSetParentCommand Command;
		Command.Parent = Parent;
		Command.Target = Target;
		Command.HierarchyAccessInterface = this;
		Command.CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		Context.PushCommand(MoveTemp(Command));
	}
	

	void FTedsHierarchyAccessInterface::SetUnresolvedParent(ICommonQueryContext& Context, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		FSetUnresolvedParentCommand Command;
		Command.ParentId = ParentId;
		Command.Target = Target;
		Command.MappingDomain = MappingDomain;
		Command.HierarchyAccessInterface = this;
		Command.CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		Context.PushCommand(MoveTemp(Command));	
	}

	RowHandle FTedsHierarchyAccessInterface::GetParent(const ICommonQueryContext& /*Context*/, RowHandle /*Target*/) const
	{
		return InvalidRowHandle;
	}

	RowHandle FAdjacencyListBackedHierarchyAccess::GetParent(const ICommonQueryContext& Context, RowHandle Target) const
	{
		// NOTE: It is not clear to the user that they will need to have registered the HierarchyDataColumnType as at least ReadOnly
		// for this function to return the Parent.
		// This can be improved with a function on the the context (and other contexts) to check for the access requirements of a
		// query and warn or ensure about a missing requirement - though this does not currently exist at time of writing.
		const FEditorDataHierarchyData_Template* ParentHierarchyDataComponent;
		{
			const int RowIndexInChunk = Hack_FindRowIndexInChunk(Context, Target);
			if (RowIndexInChunk == INDEX_NONE)
			{
				return InvalidRowHandle;
			}
			const void* HierarchyDataComponentArrayStart = Context.GetColumn(HierarchyDataColumnType);
			if (HierarchyDataComponentArrayStart == nullptr)
			{
				return InvalidRowHandle;
			}
			const uint8* HierarchyDataComponentObjectAddress = static_cast<const uint8*>(HierarchyDataComponentArrayStart) + (RowIndexInChunk * HierarchyDataColumnType->GetStructureSize());
			ParentHierarchyDataComponent = reinterpret_cast<const FEditorDataHierarchyData_Template*>(HierarchyDataComponentObjectAddress);
		}

		return ParentHierarchyDataComponent->Parent;
	}

	void FTedsHierarchyAccessInterface::SetParentRow(IQueryContext& Context, RowHandle Target, RowHandle Parent) const
	{
		SetParent(static_cast<ICommonQueryContext&>(Context), Target, Parent);
	}

	void FTedsHierarchyAccessInterface::SetUnresolvedParent(IQueryContext& Context, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		SetUnresolvedParent(static_cast<ICommonQueryContext&>(Context), Target, ParentId, MappingDomain);
	}

	RowHandle FTedsHierarchyAccessInterface::GetParentRow(const IQueryContext& Context, RowHandle Target) const
	{
		return GetParent(static_cast<const ICommonQueryContext&>(Context), Target);
	}

	void FTedsHierarchyAccessInterface::SetParentRow(ISubqueryContext& Context, RowHandle Target, RowHandle Parent) const
	{
		SetParent(static_cast<ICommonQueryContext&>(Context), Target, Parent);
	}

	void FTedsHierarchyAccessInterface::SetUnresolvedParent(ISubqueryContext& Context, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		SetUnresolvedParent(static_cast<ICommonQueryContext&>(Context), Target, ParentId, MappingDomain);
	}

	RowHandle FTedsHierarchyAccessInterface::GetParentRow(const ISubqueryContext& Context, RowHandle Target) const
	{
		return GetParent(static_cast<const ICommonQueryContext&>(Context), Target);
	}

	void FTedsHierarchyAccessInterface::SetParentRow(IDirectQueryContext& Context, RowHandle Target, RowHandle Parent) const
	{
		SetParent(static_cast<ICommonQueryContext&>(Context), Target, Parent);
	}

	void FTedsHierarchyAccessInterface::SetUnresolvedParent(IDirectQueryContext& Context, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		SetUnresolvedParent(static_cast<ICommonQueryContext&>(Context), Target, ParentId, MappingDomain);
	}

	RowHandle FTedsHierarchyAccessInterface::GetParentRow(const IDirectQueryContext& Context, RowHandle Target) const
	{
		return GetParent(static_cast<const ICommonQueryContext&>(Context), Target);
	}

	//
	// FTedsRelationBackedHierarchyAccess
	//

	FTedsRelationBackedHierarchyAccess::FTedsRelationBackedHierarchyAccess(
		ICoreProvider& InCoreProvider,
		RelationTypeHandle InRelationType,
		const UScriptStruct* InUnresolvedParentColumnType,
		const UScriptStruct* InPendingParentColumnType,
		const UScriptStruct* InParentChangedColumn)
		: CoreProvider(&InCoreProvider)
		, HierarchyRelationType(InRelationType)
		, UnresolvedParentColumnType(InUnresolvedParentColumnType)
		, PendingParentColumnType(InPendingParentColumnType)
		, ParentChangedColumnType(InParentChangedColumn)
	{
	}

	RowHandle FTedsRelationBackedHierarchyAccess::FindParent(const ICoreProvider& Provider, RowHandle Target) const
	{
		RowHandle Parent = Provider.GetRelationObject(HierarchyRelationType, Target);
		if (Parent == InvalidRowHandle && PendingParentColumnType)
		{
			// Matches Legacy, which reports a parent set on a reserved row straight away through the queued hierarchy column.
			if (const FEditorDataHierarchyPendingParent_Template* Pending =
				static_cast<const FEditorDataHierarchyPendingParent_Template*>(Provider.GetColumnData(Target, PendingParentColumnType)))
			{
				Parent = Pending->Parent;
			}
		}
		return Parent;
	}

	void FTedsRelationBackedHierarchyAccess::SetParentRow(ICoreProvider* InCoreProvider, RowHandle Target, RowHandle Parent) const
	{
		check(InCoreProvider != nullptr);

		// Same guard as Legacy: a row that isn't in use will never be valid. A row can't be its own parent and a relation can't be
		// created for it, so that request is ignored instead of hitting the self-relation ensure in CreateRelation.
		if (!InCoreProvider->IsRowAvailable(Target) || Target == Parent)
		{
			return;
		}

		const bool bIsParentAvailable = InCoreProvider->IsRowAvailable(Parent);
		// A relation needs both rows in a table. If either one is only reserved, the parent is kept on the target until both are
		// built, which is when the pending-parent processor creates the relation.
		const bool bDeferUntilBuilt = bIsParentAvailable && (!InCoreProvider->IsRowAssigned(Target) || !InCoreProvider->IsRowAssigned(Parent));

		// Legacy removes the unresolved parent on every SetParentRow, so a later resolve can't undo this call.
		if (InCoreProvider->GetColumnData(Target, UnresolvedParentColumnType))
		{
			InCoreProvider->RemoveColumn(Target, UnresolvedParentColumnType);
		}

		FEditorDataHierarchyPendingParent_Template* Pending =
			static_cast<FEditorDataHierarchyPendingParent_Template*>(InCoreProvider->GetColumnData(Target, PendingParentColumnType));
		const RowHandle PendingParent = Pending ? static_cast<RowHandle>(Pending->Parent) : InvalidRowHandle;
		const RowHandle CurrentParent = InCoreProvider->GetRelationObject(HierarchyRelationType, Target);
		const RowHandle PreviousParent = CurrentParent != InvalidRowHandle ? CurrentParent : PendingParent;
		const RowHandle NewParent = bIsParentAvailable ? Parent : InvalidRowHandle;

		if (bDeferUntilBuilt)
		{
			if (Pending)
			{
				Pending->Parent = Parent;
			}
			else
			{
				InCoreProvider->AddColumnData(Target, PendingParentColumnType,
					[Parent](void* Dest, const UScriptStruct& ColumnType)
					{
						ColumnType.InitializeStruct(Dest);
						static_cast<FEditorDataHierarchyPendingParent_Template*>(Dest)->Parent = Parent;
					},
					&ColumnUtils::CopyConstructColumn);
			}

			bool bStamped = false;
			if (CurrentParent != InvalidRowHandle && CurrentParent != Parent)
			{
				// Stamps the parent-changed column if it's enabled.
				bStamped = InCoreProvider->DestroyRelation(HierarchyRelationType, Target, CurrentParent);
			}
			if (!bStamped && ParentChangedColumnType && PreviousParent != Parent)
			{
				InCoreProvider->AddColumn(Target, ParentChangedColumnType);
			}
			return;
		}

		if (Pending)
		{
			InCoreProvider->RemoveColumn(Target, PendingParentColumnType);
		}

		if (CurrentParent == NewParent && CurrentParent != InvalidRowHandle)
		{
			// Already parented to this row. Legacy makes no change and doesn't stamp the parent-changed column, so don't recreate the
			// relation.
			return;
		}

		bool bStamped = false;
		if (CurrentParent != InvalidRowHandle)
		{
			// The Object role is exclusive, so the old relation has to go before the new one can be created.
			bStamped = InCoreProvider->DestroyRelation(HierarchyRelationType, Target, CurrentParent);
		}
		if (NewParent != InvalidRowHandle)
		{
			bStamped = (InCoreProvider->CreateRelation(HierarchyRelationType, Target, NewParent) != InvalidRowHandle) || bStamped;
		}
		// Covers clearing a parent that was still pending, which has no relation to destroy.
		if (!bStamped && ParentChangedColumnType && PreviousParent != NewParent)
		{
			InCoreProvider->AddColumn(Target, ParentChangedColumnType);
		}
	}

	void FTedsRelationBackedHierarchyAccess::SetUnresolvedParent(
		ICoreProvider* InCoreProvider, RowHandle Target, FMapKey ParentId, FName MappingDomain) const
	{
		check(InCoreProvider != nullptr);

		// Like Legacy, only records the unresolved parent and keeps the current parent, even if the parent is already mapped. The resolve
		// processor applies it on a later frame. Reserved rows get the column once they're built.
		InCoreProvider->AddColumnData(
			Target,
			UnresolvedParentColumnType,
			[ParentId, MappingDomain](void* Dest, const UScriptStruct& ColumnType)
			{
				ColumnType.InitializeStruct(Dest);
				FEditorDataHierarchyUnresolvedParent_Template* Unresolved = static_cast<FEditorDataHierarchyUnresolvedParent_Template*>(Dest);
				Unresolved->ParentId = ParentId;
				Unresolved->MappingDomain = MappingDomain;
			},
			&ColumnUtils::CopyConstructColumn);
	}

	RowHandle FTedsRelationBackedHierarchyAccess::GetParentRow(const ICoreProvider* InCoreProvider, RowHandle Target) const
	{
		check(InCoreProvider != nullptr);
		return FindParent(*InCoreProvider, Target);
	}

	RowHandle FTedsRelationBackedHierarchyAccess::GetParent(const ICommonQueryContext& /*Context*/, RowHandle Target) const
	{
		// Relations live outside the participant rows, so unlike Legacy this doesn't need the target to be in the chunk being processed
		// or the query to select any hierarchy column. Only reads relation data, which is safe from worker threads while commands are
		// deferred.
		return FindParent(*CoreProvider, Target);
	}

	bool FTedsRelationBackedHierarchyAccess::HasChildren(const ICoreProvider& Context, RowHandle Row) const
	{
		return Context.HasRelationSubject(HierarchyRelationType, Row);
	}

	void FTedsRelationBackedHierarchyAccess::WalkDepthFirst(
		const ICoreProvider& Context,
		RowHandle Row,
		TFunction<void(const ICoreProvider& Context, RowHandle Owner, RowHandle Target)> OnVisitedFn,
		ICoreProvider::ETraversalOrder TraversalOrder) const
	{
		if (!OnVisitedFn || !Context.IsRowAvailable(Row))
		{
			return;
		}

		// Walks the tree in the same order as the recursive Legacy walk: children are visited in the order they're stored on their
		// parent, and every child is reported with its parent as the owner. The relations TraverseDescendants isn't used because its
		// stack visits children in reverse order and it allocates a visited set on every call.
		struct FEntry
		{
			RowHandle Owner;
			RowHandle Row;
			bool bChildrenPushed;
		};

		FMemMark Mark(FMemStack::Get());
		TArray<FEntry, TMemStackAllocator<>> Stack;
		TArray<RowHandle, TInlineAllocator<32>> Children;

		auto PushChildren = [this, &Context, &Stack, &Children](RowHandle Parent)
		{
			Children.Reset();
			Context.ForEachRelationSubject(HierarchyRelationType, Parent, [&Children](RowHandle Child) { Children.Add(Child); });
			// Pushed in reverse so the first child is popped first.
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Stack.Add(FEntry{ .Owner = Parent, .Row = Children[Index], .bChildrenPushed = false });
			}
		};

		// The object role is exclusive, so a row can only be reached twice through a cycle. Legacy would recurse forever on one; this
		// stops after visiting more rows than any tree can hold.
		constexpr int32 MaxVisitCount = 1 << 26;
		int32 VisitCount = 0;

		if (TraversalOrder == ICoreProvider::ETraversalOrder::PreOrder)
		{
			OnVisitedFn(Context, InvalidRowHandle /*no parent*/, Row);
			PushChildren(Row);
			while (!Stack.IsEmpty())
			{
				const FEntry Entry = Stack.Pop(EAllowShrinking::No);
				OnVisitedFn(Context, Entry.Owner, Entry.Row);
				if (!ensureMsgf(++VisitCount < MaxVisitCount, TEXT("WalkDepthFirst: cycle detected in hierarchy")))
				{
					break;
				}
				PushChildren(Entry.Row);
			}
		}
		else
		{
			PushChildren(Row);
			while (!Stack.IsEmpty())
			{
				FEntry& Top = Stack.Last();
				if (Top.bChildrenPushed)
				{
					const FEntry Entry = Stack.Pop(EAllowShrinking::No);
					OnVisitedFn(Context, Entry.Owner, Entry.Row);
				}
				else
				{
					Top.bChildrenPushed = true;
					const RowHandle Current = Top.Row;
					if (!ensureMsgf(++VisitCount < MaxVisitCount, TEXT("WalkDepthFirst: cycle detected in hierarchy")))
					{
						break;
					}
					PushChildren(Current);
				}
			}
			OnVisitedFn(Context, InvalidRowHandle /*no parent*/, Row);
		}
	}

	bool FTedsRelationBackedHierarchyAccess::IterateChildren(
		const ICoreProvider& Context,
		RowHandle Row,
		TFunctionRef<bool(const ICoreProvider& Context, RowHandle Child)> OnVisitedFn) const
	{
		if (!Context.IsRowAvailable(Row))
		{
			return false;
		}

		TArray<RowHandle> Children;
		Context.GetRelationSubjects(HierarchyRelationType, Row, Children);
		for (RowHandle Child : Children)
		{
			if (!OnVisitedFn(Context, Child))
			{
				return false;
			}
		}
		return true;
	}

	TFunction<RowHandle(const void*, const UScriptStruct*)> FTedsRelationBackedHierarchyAccess::CreateParentExtractionFunction() const
	{
		// Relations backend doesn't store parent data in a column on the participant row.
		// Return a no-op function that always returns InvalidRowHandle.
		return [](const void*, const UScriptStruct*) -> RowHandle
		{
			return InvalidRowHandle;
		};
	}

	void FTedsRelationBackedHierarchyAccess::ExecuteDeferredSetParent(ICoreProvider* InCoreProvider, RowHandle Target, RowHandle Parent) const
	{
		// Unlike Legacy, which drops the request, a reserved child or parent is handled by SetParentRow through the pending-parent
		// column. A parent row that was released in the meantime is still dropped, as on Legacy.
		if (InCoreProvider->IsRowAvailable(Target) && (Parent == InvalidRowHandle || InCoreProvider->IsRowAvailable(Parent)))
		{
			SetParentRow(InCoreProvider, Target, Parent);
		}
	}
}
