// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsVerseAccessProviderImpl.h"

#include "Algo/Reverse.h"
#include "Containers/StringFwd.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "Verse/VersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseFields/VerseFieldsRelations.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

DEFINE_LOG_CATEGORY_STATIC(LogTedsVerseAccess, Log, All);

namespace
{
	// Verbose logging of access checks. Off by default; flip to 1 to trace every
	// CanRead/CanWrite/CanConstruct call with the verse paths being compared.
	int32 GTedsVprAccessLogVerbose = 0;
	FAutoConsoleVariableRef CVarTedsVprAccessLogVerbose(
		TEXT("TVPR.AccessSpecifier.LogVerbose"),
		GTedsVprAccessLogVerbose,
		TEXT("If non-zero, IVerseAccessSpecifierProvider access checks log the scope and target verse paths plus the dispatched branch and final result."),
		ECVF_Default);

	// Resolve a TEDS row to its verse path string for logging. Tries the VPR
	// registry handle first (canonical), then falls back to walking
	// VersePathChildOf + FVersePathNameSegmentColumn (covers stub rows). Returns
	// a row-id placeholder when no path can be derived. Output is normalized so
	// it matches the key actually stored in VersePathMappingDomain.
	FString DebugGetVersePathForRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row,
		UE::Editor::DataStorage::RelationTypeHandle ChildOfRelation)
	{
		using namespace UE::Editor::DataStorage;

		if (Row == InvalidRowHandle)
		{
			return FString(TEXT("<invalid>"));
		}

		if (const FVersePathRegistryHandleColumn* HandleCol = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row))
		{
			const UE::VersePathRegistry::FPathHandle Handle{HandleCol->Index, HandleCol->Generation};
			UE::VersePathRegistry::FPathData PathData;
			if (UE::VersePathRegistry::FVersePathRegistry::Get().TryGetPathData(Handle, PathData))
			{
				return FString(PathData.Path.ToString());
			}
		}

		// Stub-row fallback: walk parents and concatenate name segments.
		TArray<RowHandle, TInlineAllocator<16>> Chain;
		Chain.Add(Row);
		for (RowHandle Current = Storage.GetRelationObject(ChildOfRelation, Row);
			Current != InvalidRowHandle;
			Current = Storage.GetRelationObject(ChildOfRelation, Current))
		{
			Chain.Add(Current);
			if (Chain.Num() > 64)
			{
				break;
			}
		}
		Algo::Reverse(Chain);

		TStringBuilder<256> Builder;
		for (RowHandle R : Chain)
		{
			if (const FVersePathNameSegmentColumn* Seg = Storage.GetColumn<FVersePathNameSegmentColumn>(R))
			{
				Builder.AppendChar(TEXT('/'));
				Seg->NameSegment.AppendString(Builder);
			}
			else
			{
				Builder.AppendChar(TEXT('/'));
				Builder.Append(TEXTVIEW("?"));
			}
		}
		if (Builder.Len() == 0)
		{
			Builder.Appendf(TEXT("<row %llu>"), Row);
		}
		return FString(Builder);
	}

	const TCHAR* ResultToString(UE::Editor::DataStorage::EAccessResult Result)
	{
		using namespace UE::Editor::DataStorage;

		switch (Result)
		{
		case EAccessResult::Full: return TEXT("Full");
		case EAccessResult::Partial: return TEXT("Partial");
		case EAccessResult::Hidden: return TEXT("Hidden");
		}
		return TEXT("?");
	}

	// Walk up via GetRelationObject(VersePathChildOf); returns the first row for which Predicate is true.
	template <typename PredicateType>
	UE::Editor::DataStorage::RowHandle FindEnclosingRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RelationTypeHandle ChildOfRelation,
		UE::Editor::DataStorage::RowHandle Row,
		PredicateType&& Predicate)
	{
		using namespace UE::Editor::DataStorage;

		RowHandle Current = Row;
		for (int32 Guard = 0; Current != InvalidRowHandle && Guard < 64; ++Guard)
		{
			if (Predicate(Current))
			{
				return Current;
			}
			Current = Storage.GetRelationObject(ChildOfRelation, Current);
		}
		return InvalidRowHandle;
	}
} // namespace

namespace
{
	// Build a result that presents a TypeInfo row as VisibleTypeRow. VisibleClass mirrors the row's
	// FTypedElementClassTypeInfoColumn and stays null when the row names no UClass.
	UE::Editor::DataStorage::FVerseAccessResult MakeTypedResult(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::EAccessResult AccessResult,
		UE::Editor::DataStorage::RowHandle TypeInfoRow)
	{
		using namespace UE::Editor::DataStorage;
		FVerseAccessResult Out;
		Out.Result = AccessResult;
		Out.VisibleTypeRow = TypeInfoRow;
		if (const FTypedElementClassTypeInfoColumn* Column = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(TypeInfoRow))
		{
			Out.VisibleClass = Column->TypeInfo.Get();
		}
		return Out;
	}
} // namespace

UTedsVersePathRegistryFactory::FAccessProviderImpl::FAccessProviderImpl(const FInit& Init)
	: VersePathChildOfRelation(Init.VersePathChildOfRelation)
	, VersePathSubClassRelation(Init.VersePathSubClassRelation)
	, VersePathImplementsRelation(Init.VersePathImplementsRelation)
	, VersePathGrantsReadAccessRelation(Init.VersePathGrantsReadAccessRelation)
	, VersePathGrantsWriteAccessRelation(Init.VersePathGrantsWriteAccessRelation)
	, VersePathGrantsConstructionAccessRelation(Init.VersePathGrantsConstructionAccessRelation)
{
}

UE::Editor::DataStorage::RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::FindEnclosingModule(ICoreProvider& Storage, RowHandle Row) const
{
	return FindEnclosingRow(Storage, VersePathChildOfRelation, Row, [&Storage](RowHandle Candidate)
		{
			return Storage.HasColumns<FVersePathKindModuleTag>(Candidate);
		});
}

UE::Editor::DataStorage::RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::FindEnclosingScopeClass(ICoreProvider& Storage, RowHandle Row) const
{
	return FindEnclosingRow(Storage, VersePathChildOfRelation, Row, [&Storage](RowHandle Candidate)
		{
			return Storage.HasColumns<FVersePathKindClassTag>(Candidate)
				|| Storage.HasColumns<FVersePathKindInterfaceTag>(Candidate);
		});
}

UE::Editor::DataStorage::RelationTypeHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::SelectGrantsRelation(EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	switch (Verb)
	{
	case EAccessVerb::Read: return VersePathGrantsReadAccessRelation;
	case EAccessVerb::Write: return VersePathGrantsWriteAccessRelation;
	case EAccessVerb::Construct: return VersePathGrantsConstructionAccessRelation;
	}
	return InvalidRelationTypeHandle;
}

bool UTedsVersePathRegistryFactory::FAccessProviderImpl::ResolveScopedAccess(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle SubjectRow,
	EVerseAccessLevel Level,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	const bool bLog = GTedsVprAccessLogVerbose != 0;
	const TCHAR* VerbStr = TEXT("?");
	FString ScopeRowPath, TargetRowPath;
	if (bLog)
	{
		switch (Verb)
		{
		case EAccessVerb::Read: VerbStr = TEXT("Read"); break;
		case EAccessVerb::Write: VerbStr = TEXT("Write"); break;
		case EAccessVerb::Construct: VerbStr = TEXT("Construct"); break;
		}

		ScopeRowPath = DebugGetVersePathForRow(Storage, ScopeRow, VersePathChildOfRelation);
		TargetRowPath = DebugGetVersePathForRow(Storage, SubjectRow, VersePathChildOfRelation);
	}

	auto DoResolve = [&, this]()
		{
			switch (Level)
			{
			case EVerseAccessLevel::Public:
				return true;

			case EVerseAccessLevel::EpicInternal:
				// Granted if the scope row sits under a Domain row tagged FVersePathEpicInternalTag
				return FindEnclosingRow(Storage, VersePathChildOfRelation, ScopeRow,
					[&Storage](RowHandle Candidate)
					{
						return Storage.HasColumns<FVersePathEpicInternalTag>(Candidate);
					}) != InvalidRowHandle;

			case EVerseAccessLevel::Internal:
				{
					RowHandle ContextModule = FindEnclosingModule(Storage, ScopeRow);
					RowHandle TargetModule = FindEnclosingModule(Storage, SubjectRow);

					if (ContextModule == TargetModule && ContextModule != InvalidRowHandle)
					{
						return true;
					}
					if (Storage.IsDescendantOf(VersePathChildOfRelation, ContextModule, TargetModule))
					{
						return true;
					}
					return false;
				}

			case EVerseAccessLevel::Scoped:
				{
					// Scoped access is strictly the explicit grants list. Unlike Internal, the
					// enclosing module does not get implicit access; a field declared
					// `<scoped{X}>` in module Y means only X (and modules nested inside X) can
					// read it, not Y itself.
					RowHandle ContextModule = FindEnclosingModule(Storage, ScopeRow);
					const RelationTypeHandle GrantsRelation = SelectGrantsRelation(Verb);
					TArray<RowHandle> SubjectAncestors;
					SubjectAncestors.Add(SubjectRow);
					for (RowHandle Current = Storage.GetRelationObject(VersePathChildOfRelation, SubjectRow);
						Current != InvalidRowHandle;
						Current = Storage.GetRelationObject(VersePathChildOfRelation, Current))
					{
						SubjectAncestors.Add(Current);
					}

					bool bGrantedScoped = false;
					for (RowHandle Ancestor : SubjectAncestors)
					{
						Storage.ForEachRelationObject(GrantsRelation, Ancestor, [this, ContextModule, &Storage, &bGrantedScoped](RowHandle GrantedModule)
						{
							if (ContextModule == GrantedModule)
							{
								bGrantedScoped = true;
							}
							if (Storage.IsDescendantOf(VersePathChildOfRelation, ContextModule, GrantedModule))
							{
								bGrantedScoped = true;
							}
							// TODO: ForEachRelationObject has no mechanism to early out
							// Fortunately it isn't expected that there are a lot of granted modules typically
						});
						if (bGrantedScoped)
						{
							break;
						}
					}
					return bGrantedScoped;
				}

			case EVerseAccessLevel::Protected:
				{
					RowHandle ContextClass = FindEnclosingScopeClass(Storage, ScopeRow);
					RowHandle TargetClass = FindEnclosingScopeClass(Storage, SubjectRow);
					if (ContextClass == InvalidRowHandle || TargetClass == InvalidRowHandle)
					{
						return false;
					}

					if (Storage.IsDescendantOf(VersePathSubClassRelation, ContextClass, TargetClass) || ContextClass == TargetClass)
					{
						return true;
					}

					if (Storage.HasColumns<FVersePathKindInterfaceTag>(TargetClass))
					{
						bool bImplementsTarget = false;
						Storage.ForEachRelationObject(VersePathImplementsRelation, ContextClass,
							[TargetClass, &bImplementsTarget](RowHandle Iface)
							{
								if (Iface == TargetClass)
								{
									bImplementsTarget = true;
								}
								// TODO: ForEachRelationObject has no mechanism to early out
							});
						if (bImplementsTarget)
						{
							return true;
						}
					}
					return false;
				}

			case EVerseAccessLevel::Private:
				{
					RowHandle ContextClass = FindEnclosingScopeClass(Storage, ScopeRow);
					RowHandle TargetClass = FindEnclosingScopeClass(Storage, SubjectRow);
					return ContextClass != InvalidRowHandle && ContextClass == TargetClass;
				}

			default:
				return false;
			}
		};

	const bool bGranted = DoResolve();

	if (bLog)
	{
		UE_LOGF(LogTedsVerseAccess, Log,
			"ResolveScopedAccess verb=%ls level=%ls scope='%ls' subject='%ls' -> %s",
			VerbStr,
			*LexToString(Level),
			*ScopeRowPath,
			*TargetRowPath,
			bGranted ? "true" : "false");
	}

	return bGranted;
}

bool UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckVprRowAccess(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TargetRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	if (ScopeRow == InvalidRowHandle || TargetRow == InvalidRowHandle)
	{
		return false;
	}

	// Read visibility caps every verb
	if (Verb != EAccessVerb::Read && !CheckVprRowAccess(Storage, ScopeRow, TargetRow, EAccessVerb::Read))
	{
		return false;
	}

	EVerseAccessLevel Level;

	switch (Verb)
	{
	case EAccessVerb::Read:
		{
			const FVersePathReadAccessColumn* Access = Storage.GetColumn<FVersePathReadAccessColumn>(TargetRow);
			if (!Access)
			{
				return false;
			}
			Level = Access->ReadAccess;
			break;
		}
	case EAccessVerb::Write:
		{
			if (!Storage.HasColumns<FVersePathIsVarTag>(TargetRow))
			{
				return false;
			}
			const FVersePathWriteAccessColumn* Access = Storage.GetColumn<FVersePathWriteAccessColumn>(TargetRow);
			if (!Access)
			{
				return false;
			}
			Level = Access->WriteAccess;
			break;
		}
	case EAccessVerb::Construct:
		{
			if (!Storage.HasColumns<FVersePathKindClassTag>(TargetRow))
			{
				return false;
			}
			if (Storage.HasColumns<FVersePathIsAbstractTag>(TargetRow))
			{
				return false;
			}
			const FVersePathConstructorAccessColumn* Access = Storage.GetColumn<FVersePathConstructorAccessColumn>(TargetRow);
			if (!Access)
			{
				return false;
			}
			Level = Access->ConstructorAccess;
			break;
		}
	default:
		return false;
	}

	return ResolveScopedAccess(Storage, ScopeRow, TargetRow, Level, Verb);
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckField(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	// Three-phase access model: a field's effective access is the conjunction of
	//   Phase 1 -- access to the field itself (per-field specifier on the Field row),
	//   Phase 2 -- access to the field's declared type,
	//   Phase 3 -- access to the type of the value the field currently points to.
	// Phase 1 is binary; if it denies the field is unconditionally hidden. Phases 2 and 3 are
	// tri-state (Hidden / Partial / Full) and merge under Combine() -- i.e. min() under the
	// ordering Hidden < Partial < Full. Any Hidden anywhere short-circuits the whole result.
	const EAccessResult Phase1Field = CheckFieldAccess(Storage, ScopeRow, FieldRow, Verb);
	if (Phase1Field == EAccessResult::Hidden)
	{
		return FVerseAccessResult{};
	}

	const EAccessResult Phase2Declared = CheckDeclaredType(Storage, ScopeRow, FieldRow, Verb);
	if (Phase2Declared == EAccessResult::Hidden)
	{
		return FVerseAccessResult{};
	}

	const FVerseAccessResult Phase3Value = CheckValueType(Storage, ScopeRow, FieldRow, Verb);
	return Combine(Phase2Declared, Phase3Value);
}

bool UTedsVersePathRegistryFactory::FAccessProviderImpl::HasFieldAccessColumnForVerb(
	const ICoreProvider& Storage,
	RowHandle Row,
	EAccessVerb Verb)
{
	switch (Verb)
	{
	case EAccessVerb::Read: return Storage.HasColumns<FVerseReadAccessColumn>(Row);
	case EAccessVerb::Write: return Storage.HasColumns<FVerseWriteAccessColumn>(Row);
	case EAccessVerb::Construct: return Storage.HasColumns<FVerseConstructorAccessColumn>(Row);
	}
	return false;
}

TOptional<EVerseAccessLevel> UTedsVersePathRegistryFactory::FAccessProviderImpl::ReadLevelFromSource(
	ICoreProvider& Storage,
	const FFieldAccessSource& Source,
	EAccessVerb Verb)
{
	using namespace UE::Editor::DataStorage;

	if (Source.Row != InvalidRowHandle)
	{
		switch (Verb)
		{
		case EAccessVerb::Read:
			if (const FVerseReadAccessColumn* Column = Storage.GetColumn<FVerseReadAccessColumn>(Source.Row))
			{
				return Column->ReadAccess;
			}
			break;

		case EAccessVerb::Write:
			if (const FVerseWriteAccessColumn* Column = Storage.GetColumn<FVerseWriteAccessColumn>(Source.Row))
			{
				return Column->WriteAccess;
			}
			break;

		case EAccessVerb::Construct:
			if (const FVerseConstructorAccessColumn* Column = Storage.GetColumn<FVerseConstructorAccessColumn>(Source.Row))
			{
				return Column->ConstructorAccess;
			}
			break;
		}
		return TOptional<EVerseAccessLevel>{};
	}

	// FindFieldAccessSource only sets Object when the specifier's access is set, so this is set too.
	if (Source.Object != nullptr)
	{
		return Source.ObjectSpecifier.GetAccess();
	}
	return TOptional<EVerseAccessLevel>{};
}

TOptional<EVerseAccessLevel> UTedsVersePathRegistryFactory::FAccessProviderImpl::GetFieldAccessLevel(
	ICoreProvider& Storage,
	RowHandle FieldRow,
	EVerseAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	if (!Storage.IsRowAssigned(FieldRow))
	{
		return TOptional<EVerseAccessLevel>{};
	}
	// Write is meaningless on a let-bound field; same gate CheckFieldAccess applies before resolving.
	if (Verb == EAccessVerb::Write && !Storage.HasColumns<FVerseIsVarTag>(FieldRow))
	{
		return TOptional<EVerseAccessLevel>{};
	}
	return ReadLevelFromSource(Storage, FindFieldAccessSource(Storage, FieldRow, Verb), Verb);
}

UTedsVersePathRegistryFactory::FAccessProviderImpl::FFieldAccessSource
UTedsVersePathRegistryFactory::FAccessProviderImpl::FindFieldAccessSource(
	ICoreProvider& Storage,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	if (HasFieldAccessColumnForVerb(Storage, FieldRow, Verb))
	{
		return FFieldAccessSource{ FieldRow };
	}

	const RelationTypeHandle ValueRelation =
		Storage.FindRelationType(UE::EntityEditor::VerseFields::VerseFieldValueOfRelationName);
	if (ValueRelation == InvalidRelationTypeHandle)
	{
		return FFieldAccessSource{};
	}
	const ICompatibilityProvider* Compatibility =
		GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (Compatibility == nullptr)
	{
		return FFieldAccessSource{};
	}

	// VerseFieldValueOf direction: Value=Subject, Field=Object
	const RowHandle ValueRow = Storage.GetRelationSubject(ValueRelation, FieldRow);
	if (ValueRow == InvalidRowHandle)
	{
		return FFieldAccessSource{};
	}
	const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(ValueRow);
	UObject* Current = ObjectColumn != nullptr ? ObjectColumn->Object.Get() : nullptr;
	if (Current == nullptr)
	{
		return FFieldAccessSource{};
	}

	// The walk is over objects rather than over Field rows for now due to potentially incomplete archetype replication to TEDS.
	// This should be addressed in the future where the archetype is modelled as a relationship that can be followed up.
	for (int32 Depth = 0; Depth < VersePathMaxAncestorDepth; ++Depth)
	{
		// GetArchetype provides a ClassDefaultObject (CDO) when the object is not instanced from a
		// template, and a ClassDefaultObject's archetype is its parent class's default object, so
		// the chain ends at the root CDO whose GetArchetypeForCDO is null.
		UObject* Archetype = Current->GetArchetype();
		if (Archetype == nullptr || Archetype == Current)
		{
			return FFieldAccessSource{};
		}

		const RowHandle ArchetypeValueRow = Compatibility->FindRowWithCompatibleObject(Archetype);
		const RowHandle ArchetypeFieldRow = ArchetypeValueRow != InvalidRowHandle
			? UE::EntityEditor::VerseFields::FindFieldRowForValue(Storage, ArchetypeValueRow)
			: InvalidRowHandle;

		if (ArchetypeFieldRow != InvalidRowHandle)
		{
			// The archetype is live in TEDS, so its Field row is the authority: a column means it is the
			// declaration site, no column means nothing was authored there and the walk continues past it.
			if (HasFieldAccessColumnForVerb(Storage, ArchetypeFieldRow, Verb))
			{
				return FFieldAccessSource{ ArchetypeFieldRow };
			}
		}
		else if (Verb == EAccessVerb::Read)
		{
			// Nothing registered this archetype with the compatibility layer, so it has no
			// Field row and the serialized mirror on the object is the only surviving record of an
			// authored value. 
			// Fallback is to use UBaseVerseSubobject - it holds the Read specifier for an object field
			if (const UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(Archetype))
			{
				const FVerseAccessSpecifier Specifier =
					UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject);
				if (Specifier.GetAccess().IsSet())
				{
					return FFieldAccessSource{ InvalidRowHandle, Archetype, Specifier };
				}
			}
		}

		Current = Archetype;
	}

	UE_LOGF(LogTedsVerseAccess, Warning,
		"FindFieldAccessSource: archetype chain from Field row %" UINT64_FMT " exceeded %d links; treating the verb as undeclared.",
		FieldRow, VersePathMaxAncestorDepth);
	return FFieldAccessSource{};
}

UE::Editor::DataStorage::EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckFieldAccess(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	// Non-var fields are not writable at all. Var-ness describes the field being asked about, so it
	// is read off FieldRow rather than off whatever row supplies the level, and it is checked first
	// so a let-bound field costs no archetype resolution.
	if (Verb == EAccessVerb::Write && !Storage.HasColumns<FVerseIsVarTag>(FieldRow))
	{
		return EAccessResult::Hidden;
	}

	// An absent access column means nothing was authored on this row, which is what sends
	// FindFieldAccessSource up the archetype chain. The fallback below is reached both by a chain with no
	// declaration and by any resolution failure in that walk; see the header for why Public.
	//
	// All three verbs resolve identically, so a prefab edit cannot leave an instance half inherited.
	const FFieldAccessSource Source = FindFieldAccessSource(Storage, FieldRow, Verb);
	const EVerseAccessLevel Level =
		ReadLevelFromSource(Storage, Source, Verb).Get(EVerseAccessLevel::Public);

	if (GTedsVprAccessLogVerbose != 0 && Source.Row != FieldRow)
	{
		if (Source.Row != InvalidRowHandle)
		{
			UE_LOGF(LogTedsVerseAccess, Log,
				"CheckFieldAccess: Field row %" UINT64_FMT " has no access column for this verb; level %ls taken from archetype Field row %" UINT64_FMT ".",
				FieldRow, *LexToString(Level), Source.Row);
		}
		else if (Source.Object != nullptr)
		{
			UE_LOGF(LogTedsVerseAccess, Log,
				"CheckFieldAccess: Field row %" UINT64_FMT " has no access column for this verb and its archetype has no Field row; level %ls taken from the serialized specifier on %ls.",
				FieldRow, *LexToString(Level), *GetPathNameSafe(Source.Object));
		}
		else
		{
			UE_LOGF(LogTedsVerseAccess, Log,
				"CheckFieldAccess: nothing in Field row %" UINT64_FMT "'s archetype chain declared this verb; falling back to %ls.",
				FieldRow, *LexToString(Level));
		}
	}

	// SubjectRow stays FieldRow: the scoped levels resolve module and class scope from the subject,
	// and that scope belongs to the field under test, not to the archetype that supplied the level.
	return ResolveScopedAccess(Storage, ScopeRow, FieldRow, Level, Verb)
		? EAccessResult::Full
		: EAccessResult::Hidden;
}

UE::Editor::DataStorage::EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckDeclaredType(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	// Phase 2: access to the field's declared type. Contractually binary: Full or Hidden, NEVER
	// Partial, and it never sets VisibleTypeRow or VisibleClass. NOT IMPLEMENTED; stub returns Full.
	// Field rows in VerseEntityFields don't currently hold the declared type. The FieldTable archetype
	// is only the kind tag and the value-memento (see VerseFieldsFactory.cpp); the per-field access
	// columns are added per row, since their presence is what marks the verb's declaration site.
	// The UClass* is plumbed into FindOrCreate{Entity,Component}FieldRow (EntityClass / KeyClass
	// parameters in VerseFieldsAPI.cpp) but discarded inside FindOrCreateFieldRowInternal.
	(void)Storage; (void)ScopeRow; (void)FieldRow; (void)Verb;
	return EAccessResult::Full;
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckValueType(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	// VerseFieldValueOf direction: Value=Subject, Field=Object. Handle checked as in
	// FindFieldAccessSource; the factory that registers it may not have run.
	const RelationTypeHandle ValueRelation = Storage.FindRelationType(UE::EntityEditor::VerseFields::VerseFieldValueOfRelationName);
	if (ValueRelation == InvalidRelationTypeHandle)
	{
		// No relation, so no value to gate against on this phase.
		return FVerseAccessResult{ .Result = EAccessResult::Full };
	}
	const RowHandle ValueRow = Storage.GetRelationSubject(ValueRelation, FieldRow);
	if (ValueRow == InvalidRowHandle)
	{
		// No value yet -- nothing to gate against on this phase.
		return FVerseAccessResult{ .Result = EAccessResult::Full };
	}

	const FTypedElementClassTypeInfoColumn* ValueClass = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(ValueRow);
	if (!ValueClass || !ValueClass->TypeInfo.IsValid())
	{
		return FVerseAccessResult{ .Result = EAccessResult::Hidden };
	}

	const RowHandle ValueTypeRow = Storage.LookupMappedRow(
		TypeInfo::TypeMappingDomain, FMapKey(ValueClass->TypeInfo.Get()));
	const RowHandle ValueVersePathRow = ResolveVersePathForTypeInfo(Storage, ValueTypeRow, TEXT("CheckValueType"));

	return CheckTypeComposed(Storage, ScopeRow, ValueTypeRow, ValueVersePathRow, Verb);
}

UE::Editor::DataStorage::RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::ResolveVersePathForTypeInfo(
	ICoreProvider& Storage,
	RowHandle TypeInfoRow,
	const TCHAR* DebugContext) const
{
	using namespace UE::Editor::DataStorage;

	// TypeInfo type-mapping-domain rows don't carry the FVerse*AccessColumn family -- those live
	// on VPR-mirrored VersePath rows. Bridge via FTypeInfoVersePathColumn (stamped by
	// TedsTypeInfoFactory) VersePathMappingDomain lookup. Returns InvalidRowHandle on any
	// failure so callers can degrade to ancestor-only checks gracefully.
	if (TypeInfoRow == InvalidRowHandle)
	{
		return InvalidRowHandle;
	}
	const FTypeInfoVersePathColumn* VersePathColumn = Storage.GetColumn<FTypeInfoVersePathColumn>(TypeInfoRow);
	if (!VersePathColumn)
	{
		UE_LOGF(LogTedsVerseAccess, Warning,
			"%ls: TypeInfo row %" UINT64_FMT " is missing FTypeInfoVersePathColumn; type-composition will only attempt ancestor walk.",
			DebugContext, TypeInfoRow);
		return InvalidRowHandle;
	}
	if (VersePathColumn->VersePath.IsEmpty())
	{
		UE_LOGF(LogTedsVerseAccess, Warning,
			"%ls: TypeInfo row %" UINT64_FMT " has empty FTypeInfoVersePathColumn; type-composition will only attempt ancestor walk.",
			DebugContext, TypeInfoRow);
		return InvalidRowHandle;
	}
	const FString& VersePathStr = VersePathColumn->VersePath.ToString();
	return Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePathStr));
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::Combine(
	EAccessResult Phase2Declared, const FVerseAccessResult& Phase3Value)
{
	// Underlying enum order is Hidden(0) < Partial(1) < Full(2); pick the more restrictive.
	FVerseAccessResult Out = Phase3Value;
	Out.Result = static_cast<uint8>(Phase2Declared) <= static_cast<uint8>(Phase3Value.Result) ? Phase2Declared : Phase3Value.Result;
	return Out;
}

bool UTedsVersePathRegistryFactory::FAccessProviderImpl::TypeAccessibleAtRow(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TypeRow,
	EAccessVerb Verb) const
{
	// TypeRow here is expected to be a VPR-mirrored VersePath row (CheckTypeComposed only ever
	// hands us those). VPR rows carry the FVersePath{Read,Constructor}AccessColumn family -- not
	// the FVerse*AccessColumn family used on VerseEntityFields Field rows. The two are parallel
	// but distinct USTRUCTs.
	bool bHasAnyColumn = false;
	EVerseAccessLevel Level = EVerseAccessLevel::Public;

	switch (Verb)
	{
	case EAccessVerb::Read:
		if (const FVersePathReadAccessColumn* Column = Storage.GetColumn<FVersePathReadAccessColumn>(TypeRow))
		{
			Level = Column->ReadAccess;
			bHasAnyColumn = true;
		}
		break;

	case EAccessVerb::Construct:
		if (const FVersePathConstructorAccessColumn* Column = Storage.GetColumn<FVersePathConstructorAccessColumn>(TypeRow))
		{
			Level = Column->ConstructorAccess;
			bHasAnyColumn = true;
		}
		break;
	default:
		// Asking this with the "Write" verb has no meaning
		return false;
	}

	if (!bHasAnyColumn)
	{
		return true;
	}

	return ResolveScopedAccess(Storage, ScopeRow, TypeRow, Level, Verb);
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckTypeComposed(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TypeInfoRow,
	RowHandle VersePathRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	// TypeInfo rows drive the ancestor walk (TypeInfo::ClassHierarchyName)
	// while VersePath rows carry the FVerse{Read,Write,Constructor}AccessColumn data consulted by
	// TypeAccessibleAtRow. There is no TEDS relation linking the two today, so callers are
	// responsible for resolving the VersePath row via FTypeInfoVersePathColumn before invoking.
	// Each ancestor visited in the hierarchy walk needs its own VersePath resolution.

	// Local helper: log when a row that is expected to carry the verb-specific access column
	// doesn't. This is the symptom of a row-kind mismatch (e.g. passing a TypeInfo row where a
	// VersePath row was expected); fail-open behavior in TypeAccessibleAtRow would otherwise mask
	// the misuse.
	auto LogMissingExpectedColumn = [this, &Storage, Verb](RowHandle Row, const TCHAR* RowDescriptor)
	{
		if (Row == InvalidRowHandle)
		{
			return;
		}
		// VPR rows carry FVersePath*AccessColumn (parallel to but distinct from the
		// FVerse*AccessColumn family used on VerseEntityFields Field rows). Note that VPR
		// class/interface tables don't register a write-access column at all, so a Write probe
		// here will always log when called with a type row -- that's a sign the caller picked the
		// wrong branch, since Write isn't a meaningful verb on types.
		bool bHasExpectedColumn = false;
		switch (Verb)
		{
		case EAccessVerb::Read:
			bHasExpectedColumn = Storage.HasColumns<FVersePathReadAccessColumn>(Row);
			break;
		case EAccessVerb::Write:
			bHasExpectedColumn = Storage.HasColumns<FVersePathWriteAccessColumn>(Row);
			break;
		case EAccessVerb::Construct:
			bHasExpectedColumn = Storage.HasColumns<FVersePathConstructorAccessColumn>(Row);
			break;
		}
		if (!bHasExpectedColumn)
		{
			UE_LOGF(LogTedsVerseAccess, Warning,
				"CheckTypeComposed: %ls row %" UINT64_FMT " (verse path '%ls') is missing the verb-specific FVersePath*AccessColumn; access check will fail open at this row.",
				RowDescriptor,
				Row,
				*DebugGetVersePathForRow(Storage, Row, VersePathChildOfRelation));
		}
	};

	// Step 1: direct access check against the supplied VersePath row.
	if (VersePathRow != InvalidRowHandle)
	{
		LogMissingExpectedColumn(VersePathRow, TEXT("supplied VersePath"));
		if (TypeAccessibleAtRow(Storage, ScopeRow, VersePathRow, Verb))
		{
			return MakeTypedResult(Storage, EAccessResult::Full, TypeInfoRow);
		}
	}

	// Step 2: walk the TypeInfo class hierarchy for ancestors we might be able to clamp to. For
	// each ancestor, resolve its corresponding VersePath row via FTypeInfoVersePathColumn and run
	// the access check against THAT row.
	if (TypeInfoRow == InvalidRowHandle)
	{
		return FVerseAccessResult{};
	}

	const FHierarchyHandle Hierarchy = Storage.FindHierarchyByName(TypeInfo::ClassHierarchyName);
	for (RowHandle Ancestor = Storage.GetParentRow(Hierarchy, TypeInfoRow);
		Ancestor != InvalidRowHandle;
		Ancestor = Storage.GetParentRow(Hierarchy, Ancestor))
	{
		const FTypeInfoVersePathColumn* AncestorVersePathColumn = Storage.GetColumn<FTypeInfoVersePathColumn>(Ancestor);
		if (!AncestorVersePathColumn || AncestorVersePathColumn->VersePath.IsEmpty())
		{
			UE_LOGF(LogTedsVerseAccess, Warning,
				"CheckTypeComposed: ancestor TypeInfo row %" UINT64_FMT " is missing FTypeInfoVersePathColumn or has an empty path; cannot resolve VersePath row for ancestor check.",
				Ancestor);
			continue;
		}
		const FString& AncestorVersePathStr = AncestorVersePathColumn->VersePath.ToString();
		const RowHandle AncestorVersePathRow = Storage.LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(AncestorVersePathStr));
		if (AncestorVersePathRow == InvalidRowHandle)
		{
			UE_LOGF(LogTedsVerseAccess, Warning,
				"CheckTypeComposed: ancestor verse path '%ls' is not registered in VersePathMappingDomain; cannot perform ancestor access check.",
				*AncestorVersePathStr);
			continue;
		}

		LogMissingExpectedColumn(AncestorVersePathRow, TEXT("ancestor VersePath"));
		if (TypeAccessibleAtRow(Storage, ScopeRow, AncestorVersePathRow, Verb))
		{
			return MakeTypedResult(Storage, EAccessResult::Partial, Ancestor);
		}
	}

	return FVerseAccessResult{};
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::Dispatch(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TargetRow,
	EAccessVerb Verb) const
{
	using namespace UE::Editor::DataStorage;

	const bool bLog = GTedsVprAccessLogVerbose != 0;
	if (bLog)
	{
		const TCHAR* VerbStr = TEXT("?");
		switch (Verb)
		{
		case EAccessVerb::Read: VerbStr = TEXT("Read"); break;
		case EAccessVerb::Write: VerbStr = TEXT("Write"); break;
		case EAccessVerb::Construct: VerbStr = TEXT("Construct"); break;
		}
		UE_LOGF(LogTedsVerseAccess, Log,
			"Dispatch verb=%ls scope='%ls' (row=%" UINT64_FMT ") target='%ls' (row=%" UINT64_FMT ")",
			VerbStr,
			*DebugGetVersePathForRow(Storage, ScopeRow, VersePathChildOfRelation),
			ScopeRow,
			*DebugGetVersePathForRow(Storage, TargetRow, VersePathChildOfRelation),
			TargetRow);
	}
	
	// Branch 1: entity/component field rows.
	if (Storage.HasColumns<FTedsEntityFieldTag>(TargetRow) ||
		Storage.HasColumns<FTedsComponentFieldTag>(TargetRow))
	{
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch branch=Field");
		}
		const FVerseAccessResult Result = CheckField(Storage, ScopeRow, TargetRow, Verb);
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch result=%ls", ResultToString(Result.Result));
		}
		return Result;
	}

	// Branch 2: type-info rows.
	if (Storage.HasColumns<FTypeInfoTag>(TargetRow))
	{
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch branch=TypeComposed");
		}

		const RowHandle VersePathRow = ResolveVersePathForTypeInfo(Storage, TargetRow, TEXT("Dispatch"));
		const FVerseAccessResult Result = CheckTypeComposed(Storage, ScopeRow, TargetRow, VersePathRow, Verb);
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch result=%ls", ResultToString(Result.Result));
		}
		return Result;
	}

	// Branch 3: VPR-mirrored rows. Discriminate by the verb-specific access column.
	bool bIsVprRow = false;
	switch (Verb)
	{
	case EAccessVerb::Read: bIsVprRow = Storage.HasColumns<FVersePathReadAccessColumn>(TargetRow);
		break;
	case EAccessVerb::Write: bIsVprRow = Storage.HasColumns<FVersePathWriteAccessColumn>(TargetRow);
		break;
	case EAccessVerb::Construct: bIsVprRow = Storage.HasColumns<FVersePathConstructorAccessColumn>(TargetRow);
		break;
	}

	if (bIsVprRow)
	{
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch branch=VprRow");
		}
		// TargetRow is a VersePath row, not a TypeInfo row 
		// FVerseAccessResult::VisibleTypeRow + VisibleClass are deliberately default here.
		const FVerseAccessResult Result{ CheckVprRowAccess(Storage, ScopeRow, TargetRow, Verb)
			? EAccessResult::Full : EAccessResult::Hidden };
		if (bLog)
		{
			UE_LOGF(LogTedsVerseAccess, Log, "Dispatch result=%ls", ResultToString(Result.Result));
		}
		return Result;
	}

	if (bLog)
	{
		UE_LOGF(LogTedsVerseAccess, Log, "Dispatch no-matching-branch -> Hidden");
	}
	return FVerseAccessResult{};
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CanRead(
	ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const
{
	return Dispatch(Storage, ScopeRow, TargetRow, EAccessVerb::Read);
}

UE::Editor::DataStorage::FVerseAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CanConstruct(
	ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const
{
	return Dispatch(Storage, ScopeRow, TargetRow, EAccessVerb::Construct);
}
