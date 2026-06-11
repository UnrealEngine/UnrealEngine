// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsVerseAccessProviderImpl.h"

#include "Algo/Reverse.h"
#include "Containers/StringFwd.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Verse/VersePathRegistry.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseFields/VerseFieldsRelations.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogTedsVerseAccess, Log, All);

using namespace UE::Editor::DataStorage;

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

	// Mirrors UTedsVersePathRegistryFactory::FWriterImpl::NormalizeVersePath in
	// TedsVersePathSyncImpl.cpp. Verse compiler emits "/Module/Class.Field" for
	// data fields where the canonical separator is '/'; force the last separator
	// to '/' so debug paths match the row keys actually stored in TEDS.
	int32 DebugFindLastVersePathSeparator(FStringView Path)
	{
		int32 SlashCount = 0;
		for (TCHAR Ch : Path)
		{
			if (Ch == TEXT('/'))
			{
				++SlashCount;
			}
		}
		for (int32 i = Path.Len() - 1; i >= 0; --i)
		{
			if (Path[i] == TEXT('/'))
			{
				return i;
			}
			if (Path[i] == TEXT('.') && SlashCount >= 2)
			{
				return i;
			}
		}
		return INDEX_NONE;
	}

	FString DebugNormalizeVersePath(const FString& Path)
	{
		const int32 LastSep = DebugFindLastVersePathSeparator(Path);
		if (LastSep == INDEX_NONE || Path[LastSep] == TEXT('/'))
		{
			return Path;
		}
		FString Result = Path;
		Result[LastSep] = TEXT('/');
		return Result;
	}

	// Resolve a TEDS row to its verse path string for logging. Tries the VPR
	// registry handle first (canonical), then falls back to walking
	// VersePathChildOf + FVersePathNameSegmentColumn (covers stub rows). Returns
	// a row-id placeholder when no path can be derived. Output is normalized so
	// it matches the key actually stored in VersePathMappingDomain.
	FString DebugGetVersePathForRow(const ICoreProvider& Storage, RowHandle Row, RelationTypeHandle ChildOfRelation)
	{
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
				return DebugNormalizeVersePath(PathData.Path);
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
			Builder.Appendf(TEXT("<row %" UINT64_FMT ">"), Row);
		}
		return FString(Builder);
	}

	const TCHAR* ResultToString(EAccessResult Result)
	{
		switch (Result)
		{
		case EAccessResult::Full: return TEXT("Full");
		case EAccessResult::Partial: return TEXT("Partial");
		case EAccessResult::Hidden: return TEXT("Hidden");
		}
		return TEXT("?");
	}

	// When non-zero, FAccessProviderImpl::Dispatch bypasses the TEDS-mirrored access logic
	// and delegates to FVersePathRegistry::CanRead / CanWrite / CanConstruct using the
	// FPathHandle reconstructed from FVersePathRegistryHandleColumn on Scope and Target.
	// Rows that lack the column resolve to EAccessResult::Hidden.
	//
	// Note that VPR is missing some functionality. 
	// VPR requires verse paths to fields - inner sub entities and components of those do not
	// have verse paths due to them needing virtual classes.  TEDS tracks this through EntityFieldTag
	// and ComponentFieldTag for now.
	// Additionally, fields + types added to TEDS without serializing back through the verse compiler/asset
	// would not be queriable via VPR until a full roundtrip is made
	int32 GTedsVprAccessDeferToVpr = 0;
	FAutoConsoleVariableRef CVarTedsVprAccessDeferToVpr(
		TEXT("TVPR.AccessSpecifier.DeferToVPR"),
		GTedsVprAccessDeferToVpr,
		TEXT("If non-zero, IVerseAccessSpecifierProvider access checks (CanRead/CanWrite/CanConstruct) "
			 "are forwarded to FVersePathRegistry using FVersePathRegistryHandleColumn on both rows. "
			 "Rows missing the column resolve to Hidden."),
		ECVF_Default);

	// Walk up via GetRelationObject(VersePathChildOf); returns the first row for which Predicate is true.
	template <typename PredicateType>
	RowHandle FindEnclosingRow(
		const ICoreProvider& Storage,
		RelationTypeHandle ChildOfRelation,
		RowHandle Row,
		PredicateType&& Predicate)
	{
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

UTedsVersePathRegistryFactory::FAccessProviderImpl::FAccessProviderImpl(const FInit& Init)
	: VersePathChildOfRelation(Init.VersePathChildOfRelation)
	, VersePathSubClassRelation(Init.VersePathSubClassRelation)
	, VersePathImplementsRelation(Init.VersePathImplementsRelation)
	, VersePathGrantsReadAccessRelation(Init.VersePathGrantsReadAccessRelation)
	, VersePathGrantsWriteAccessRelation(Init.VersePathGrantsWriteAccessRelation)
	, VersePathGrantsConstructionAccessRelation(Init.VersePathGrantsConstructionAccessRelation)
{
}

RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::FindEnclosingModule(ICoreProvider& Storage, RowHandle Row) const
{
	return FindEnclosingRow(Storage, VersePathChildOfRelation, Row, [&Storage](RowHandle Candidate)
		{
			return Storage.HasColumns<FVersePathKindModuleTag>(Candidate);
		});
}

RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::FindEnclosingScopeClass(ICoreProvider& Storage, RowHandle Row) const
{
	return FindEnclosingRow(Storage, VersePathChildOfRelation, Row, [&Storage](RowHandle Candidate)
		{
			return Storage.HasColumns<FVersePathKindClassTag>(Candidate)
				|| Storage.HasColumns<FVersePathKindInterfaceTag>(Candidate);
		});
}

UE::Editor::DataStorage::RelationTypeHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::SelectGrantsRelation(EAccessVerb Verb) const
{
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
	FString ScopeRowPath, TargetRowPath;
	if (GTedsVprAccessLogVerbose != 0)
	{
		const TCHAR* VerbStr = TEXT("?");
		switch (Verb)
		{
		case EAccessVerb::Read: VerbStr = TEXT("Read"); break;
		case EAccessVerb::Write: VerbStr = TEXT("Write"); break;
		case EAccessVerb::Construct: VerbStr = TEXT("Construct"); break;
		}
		
		ScopeRowPath = DebugGetVersePathForRow(Storage, ScopeRow, VersePathChildOfRelation);
		TargetRowPath = DebugGetVersePathForRow(Storage, SubjectRow, VersePathChildOfRelation);
		
		UE_LOG(LogTedsVerseAccess, Log,
			TEXT("ResolveScopedAccess verb=%s level=%s scope='%s' subject='%s'"),
			VerbStr,
			*LexToString(Level),
			*ScopeRowPath,
			*TargetRowPath);
	}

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

			bool bGranted = false;
			for (RowHandle Ancestor : SubjectAncestors)
			{
				Storage.ForEachRelationObject(GrantsRelation, Ancestor, [this, ContextModule, &Storage, &bGranted](RowHandle GrantedModule)
				{
					if (ContextModule == GrantedModule)
					{
						bGranted = true;
					}
					if (Storage.IsDescendantOf(VersePathChildOfRelation, ContextModule, GrantedModule))
					{
						bGranted = true;
					}
					// TODO: ForEachRelationObject has no mechanism to early out
					// Fortunately it isn't expected that there are a lot of granted modules typically
				});
				if (bGranted)
				{
					break;
				}
			}
			return bGranted;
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
}

bool UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckVprRowAccess(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TargetRow,
	EAccessVerb Verb) const
{
	if (ScopeRow == InvalidRowHandle || TargetRow == InvalidRowHandle)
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

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckField(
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
		return EAccessResult::Hidden;
	}

	const EAccessResult Phase2Declared = CheckDeclaredType(Storage, ScopeRow, FieldRow, Verb);
	if (Phase2Declared == EAccessResult::Hidden)
	{
		return EAccessResult::Hidden;
	}

	const EAccessResult Phase3Value = CheckValueType(Storage, ScopeRow, FieldRow, Verb);
	return Combine(Phase2Declared, Phase3Value);
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckFieldAccess(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	// Missing column defaults to Internal (Read/Write) -- load-bearing, do not change. Construct
	// falls back to whatever the column's USTRUCT default is when the column is absent (Public
	// per FVerseConstructorAccessColumn's UPROPERTY default), preserved here verbatim.
	EVerseAccessLevel Level = EVerseAccessLevel::Internal;

	switch (Verb)
	{
	case EAccessVerb::Read:
		if (const FVerseReadAccessColumn* Column = Storage.GetColumn<FVerseReadAccessColumn>(FieldRow))
		{
			Level = Column->ReadAccess;
		}
		break;

	case EAccessVerb::Write:
		if (!Storage.HasColumns<FVerseIsVarTag>(FieldRow))
		{
			// Non-var fields are not writable at all.
			return EAccessResult::Hidden;
		}
		if (const FVerseWriteAccessColumn* Column = Storage.GetColumn<FVerseWriteAccessColumn>(FieldRow))
		{
			Level = Column->WriteAccess;
		}
		break;

	case EAccessVerb::Construct:
		if (const FVerseConstructorAccessColumn* Column = Storage.GetColumn<FVerseConstructorAccessColumn>(FieldRow))
		{
			Level = Column->ConstructorAccess;
		}
		break;
	}

	return ResolveScopedAccess(Storage, ScopeRow, FieldRow, Level, Verb)
		? EAccessResult::Full
		: EAccessResult::Hidden;
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckDeclaredType(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	// TODO: Phase 2 -- declared-type access check .
	// Field rows in VerseEntityFields don't currently carry the declared type (only the per-field
	// access columns, the value-memento, and the kind tag -- see VerseFieldsFactory.cpp).
	// The UClass* is plumbed into FindOrCreate{Entity,Component}FieldRow (EntityClass / KeyClass
	// parameters in VerseFieldsAPI.cpp) but discarded inside FindOrCreateFieldRowInternal.
	(void)Storage; (void)ScopeRow; (void)FieldRow; (void)Verb;
	return EAccessResult::Full;
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckValueType(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle FieldRow,
	EAccessVerb Verb) const
{
	// VerseFieldValueOf direction: Value=Subject, Field=Object.
	const RelationTypeHandle ValueRelation = Storage.FindRelationType(UE::EntityEditor::VerseFields::VerseFieldValueOfRelationName);
	const RowHandle ValueRow = Storage.GetRelationSubject(ValueRelation, FieldRow);
	if (ValueRow == InvalidRowHandle)
	{
		// No value yet -- nothing to gate against on this phase.
		return EAccessResult::Full;
	}

	const FTypedElementClassTypeInfoColumn* ValueClass = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(ValueRow);
	if (!ValueClass || !ValueClass->TypeInfo.IsValid())
	{
		return EAccessResult::Hidden;
	}

	const RowHandle ValueTypeRow = Storage.LookupMappedRow(
		TypeInfo::TypeMappingDomain, FMapKey(ValueClass->TypeInfo.Get()));
	const RowHandle ValueVersePathRow = ResolveVersePathForTypeInfo(Storage, ValueTypeRow, TEXT("CheckValueType"));

	return CheckTypeComposed(Storage, ScopeRow, ValueTypeRow, ValueVersePathRow, Verb);
}

RowHandle UTedsVersePathRegistryFactory::FAccessProviderImpl::ResolveVersePathForTypeInfo(
	ICoreProvider& Storage,
	RowHandle TypeInfoRow,
	const TCHAR* DebugContext) const
{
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
		UE_LOG(LogTedsVerseAccess, Warning,
			TEXT("%s: TypeInfo row %" UINT64_FMT " is missing FTypeInfoVersePathColumn; type-composition will only attempt ancestor walk."),
			DebugContext, TypeInfoRow);
		return InvalidRowHandle;
	}
	if (VersePathColumn->VersePath.IsEmpty())
	{
		UE_LOG(LogTedsVerseAccess, Warning,
			TEXT("%s: TypeInfo row %" UINT64_FMT " has empty FTypeInfoVersePathColumn; type-composition will only attempt ancestor walk."),
			DebugContext, TypeInfoRow);
		return InvalidRowHandle;
	}
	const FString& VersePathStr = VersePathColumn->VersePath.ToString();
	return Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePathStr));
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::Combine(EAccessResult A, EAccessResult B)
{
	// Underlying enum order is Hidden(0) < Partial(1) < Full(2); pick the more restrictive.
	return static_cast<uint8>(A) <= static_cast<uint8>(B) ? A : B;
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

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CheckTypeComposed(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TypeInfoRow,
	RowHandle VersePathRow,
	EAccessVerb Verb) const
{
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
			UE_LOG(LogTedsVerseAccess, Warning,
				TEXT("CheckTypeComposed: %s row %" UINT64_FMT " (verse path '%s') is missing the verb-specific FVersePath*AccessColumn; access check will fail open at this row."),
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
			return EAccessResult::Full;
		}
	}

	// Step 2: walk the TypeInfo class hierarchy for ancestors we might be able to clamp to. For
	// each ancestor, resolve its corresponding VersePath row via FTypeInfoVersePathColumn and run
	// the access check against THAT row.
	if (TypeInfoRow == InvalidRowHandle)
	{
		return EAccessResult::Hidden;
	}

	const FHierarchyHandle Hierarchy = Storage.FindHierarchyByName(TypeInfo::ClassHierarchyName);
	for (RowHandle Ancestor = Storage.GetParentRow(Hierarchy, TypeInfoRow);
		Ancestor != InvalidRowHandle;
		Ancestor = Storage.GetParentRow(Hierarchy, Ancestor))
	{
		const FTypeInfoVersePathColumn* AncestorVersePathColumn = Storage.GetColumn<FTypeInfoVersePathColumn>(Ancestor);
		if (!AncestorVersePathColumn || AncestorVersePathColumn->VersePath.IsEmpty())
		{
			UE_LOG(LogTedsVerseAccess, Warning,
				TEXT("CheckTypeComposed: ancestor TypeInfo row %" UINT64_FMT " is missing FTypeInfoVersePathColumn or has an empty path; cannot resolve VersePath row for ancestor check."),
				Ancestor);
			continue;
		}
		const FString& AncestorVersePathStr = AncestorVersePathColumn->VersePath.ToString();
		const RowHandle AncestorVersePathRow = Storage.LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(AncestorVersePathStr));
		if (AncestorVersePathRow == InvalidRowHandle)
		{
			UE_LOG(LogTedsVerseAccess, Warning,
				TEXT("CheckTypeComposed: ancestor verse path '%s' is not registered in VersePathMappingDomain; cannot perform ancestor access check."),
				*AncestorVersePathStr);
			continue;
		}

		LogMissingExpectedColumn(AncestorVersePathRow, TEXT("ancestor VersePath"));
		if (TypeAccessibleAtRow(Storage, ScopeRow, AncestorVersePathRow, Verb))
		{
			return EAccessResult::Partial;
		}
	}

	return EAccessResult::Hidden;
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::Dispatch(
	ICoreProvider& Storage,
	RowHandle ScopeRow,
	RowHandle TargetRow,
	EAccessVerb Verb) const
{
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
		UE_LOG(LogTedsVerseAccess, Log,
			TEXT("Dispatch verb=%s scope='%s' (row=%" UINT64_FMT ") target='%s' (row=%" UINT64_FMT ")"),
			VerbStr,
			*DebugGetVersePathForRow(Storage, ScopeRow, VersePathChildOfRelation),
			ScopeRow,
			*DebugGetVersePathForRow(Storage, TargetRow, VersePathChildOfRelation),
			TargetRow);
	}

	// Opt-in shim: forward to FVersePathRegistry using the registry handles mirrored on
	// both rows. If either row lacks FVersePathRegistryHandleColumn, the row is not known
	// to VPR and the answer is Hidden by definition.
	if (GTedsVprAccessDeferToVpr != 0)
	{
		const FVersePathRegistryHandleColumn* ScopeHandleCol =
			Storage.GetColumn<FVersePathRegistryHandleColumn>(ScopeRow);
		const FVersePathRegistryHandleColumn* TargetHandleCol =
			Storage.GetColumn<FVersePathRegistryHandleColumn>(TargetRow);
		if (!ScopeHandleCol || !TargetHandleCol)
		{
			if (bLog)
			{
				UE_LOG(LogTedsVerseAccess, Log,
					TEXT("Dispatch defer-to-VPR: missing handle column (scope=%p target=%p) -> Hidden"),
					ScopeHandleCol, TargetHandleCol);
			}
			return EAccessResult::Hidden;
		}

		const UE::VersePathRegistry::FPathHandle ScopeHandle{ScopeHandleCol->Index, ScopeHandleCol->Generation};
		const UE::VersePathRegistry::FPathHandle TargetHandle{TargetHandleCol->Index, TargetHandleCol->Generation};
		const UE::VersePathRegistry::FVersePathRegistry& VPR = UE::VersePathRegistry::FVersePathRegistry::Get();

		bool bGranted = false;
		switch (Verb)
		{
		case EAccessVerb::Read:      bGranted = VPR.CanRead(ScopeHandle, TargetHandle); break;
		case EAccessVerb::Write:     bGranted = VPR.CanWrite(ScopeHandle, TargetHandle); break;
		case EAccessVerb::Construct: bGranted = VPR.CanConstruct(ScopeHandle, TargetHandle); break;
		}
		const EAccessResult Result = bGranted ? EAccessResult::Full : EAccessResult::Hidden;
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch defer-to-VPR -> %s"), ResultToString(Result));
		}
		return Result;
	}

	// Branch 1: entity/component field rows.
	if (Storage.HasColumns<FTedsEntityFieldTag>(TargetRow) ||
		Storage.HasColumns<FTedsComponentFieldTag>(TargetRow))
	{
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch branch=Field"));
		}
		const EAccessResult Result = CheckField(Storage, ScopeRow, TargetRow, Verb);
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch result=%s"), ResultToString(Result));
		}
		return Result;
	}

	// Branch 2: type-info rows.
	if (Storage.HasColumns<FTypeInfoTag>(TargetRow))
	{
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch branch=TypeComposed"));
		}

		const RowHandle VersePathRow = ResolveVersePathForTypeInfo(Storage, TargetRow, TEXT("Dispatch"));
		const EAccessResult Result = CheckTypeComposed(Storage, ScopeRow, TargetRow, VersePathRow, Verb);
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch result=%s"), ResultToString(Result));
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
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch branch=VprRow"));
		}
		const EAccessResult Result = CheckVprRowAccess(Storage, ScopeRow, TargetRow, Verb)
			? EAccessResult::Full
			: EAccessResult::Hidden;
		if (bLog)
		{
			UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch result=%s"), ResultToString(Result));
		}
		return Result;
	}

	if (bLog)
	{
		UE_LOG(LogTedsVerseAccess, Log, TEXT("Dispatch no-matching-branch -> Hidden"));
	}
	return EAccessResult::Hidden;
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CanRead(
	ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const
{
	return Dispatch(Storage, ScopeRow, TargetRow, EAccessVerb::Read);
}

EAccessResult UTedsVersePathRegistryFactory::FAccessProviderImpl::CanConstruct(
	ICoreProvider& Storage, RowHandle ScopeRow, RowHandle TargetRow) const
{
	return Dispatch(Storage, ScopeRow, TargetRow, EAccessVerb::Construct);
}
