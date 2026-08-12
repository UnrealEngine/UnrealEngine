// Copyright Epic Games, Inc. All Rights Reserved.


#include "UObject/SavePackage/PackageHarvester.h"

#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/PackageName.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/SavePackage/SaveContext.h"
#include "UObject/SavePackage/SavePackageUtilities.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectSerializeContext.h"
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMTupleType.h"
#endif

#if WITH_EDITORONLY_DATA
#include "UObject/Class.h"
#include "UObject/InstanceDataObjectUtils.h"
#endif


// ==========================================================================================================
// Validation scaffolding for the ConditionallyExcludeObjectForRealm refactor.
//
// Legacy_GenerateMarksForObject and Legacy_ConditionallyExcludeObjectForRealm are the verbatim pre-refactor
// (mark-based) implementations. They memoize into their own FHarvestedRealm::Legacy_ExclusionCache so they run
// completely independently of the new implementation. CallAndValidateConditionallyExcludeObjectForRealm
// runs both, ensures they agree, and returns the legacy (known-good) result. Delete this whole block, the
// Legacy_ExclusionCache/Legacy_ marks members, and route callers back to ConditionallyExcludeObjectForRealm once the
// new implementation has verified.
// TODO: remove with the ConditionallyExcludeObjectForRealm validation scaffolding.
// ==========================================================================================================

EObjectMark Legacy_GenerateMarksForObject(const UObject* InObject, FSaveContext& SaveContext)
{
	using namespace UE::SavePackageUtilities;

	EObjectMark Marks = OBJECTMARK_NOMARKS;

	// CDOs must be included if their class are, so do not generate any marks for it here, defer exclusion to their outer and class
	if (InObject->HasAnyFlags(RF_ClassDefaultObject))
	{
		return Marks;
	}

	if (!InObject->NeedsLoadForClient())
	{
		Marks = (EObjectMark)(Marks | OBJECTMARK_NotForClient);
	}

	if (!InObject->NeedsLoadForServer())
	{
		Marks = (EObjectMark)(Marks | OBJECTMARK_NotForServer);
	}
#if WITH_ENGINE
	const ITargetPlatform* TargetPlatform = SaveContext.GetTargetPlatform();
	bool bCheckTargetPlatform = false;
	if (TargetPlatform != nullptr)
	{
		// NotForServer && NotForClient implies EditorOnly
		const bool bIsEditorOnlyObject = (Marks & OBJECTMARK_NotForServer) && (Marks & OBJECTMARK_NotForClient);
		const bool bTargetAllowsEditorObjects = TargetPlatform->AllowsEditorObjects();

		// no need to query the target platform if the object is editoronly and the targetplatform doesn't allow editor objects
		bCheckTargetPlatform = !bIsEditorOnlyObject || bTargetAllowsEditorObjects;
	}
	if (bCheckTargetPlatform && TargetPlatform &&
		(!InObject->NeedsLoadForTargetPlatform(TargetPlatform) || !TargetPlatform->AllowObject(InObject)))
	{
		Marks = (EObjectMark)(Marks | OBJECTMARK_NotForTargetPlatform);
	}
#endif

	EEditorOnlyObjectFlags EditorOnlyObjectFlags = SaveContext.GetEditorOnlyObjectFlags();
	bool bApplyHasNonEditorOnlyReferences = EnumHasAnyFlags(EditorOnlyObjectFlags,
		EEditorOnlyObjectFlags::ApplyHasNonEditorOnlyReferences);
#if WITH_EDITORONLY_DATA
	bool bIsEditorOnlyObject = UE::SavePackageUtilities::IsEditorOnlyObjectInternal(InObject,
		EditorOnlyObjectFlags,
		SaveContext.GetFunctorReadCachedEditorOnlyObject(),
		SaveContext.GetFunctorWriteCachedEditorOnlyObject());
	bool bStrippableEditorOnlyObject = bIsEditorOnlyObject
		&& UE::SavePackageUtilities::CanStripEditorOnlyImportsAndExports();
	if (bStrippableEditorOnlyObject)
	{
		Marks = (EObjectMark)(Marks | OBJECTMARK_EditorOnly);
	}
	else
#endif
	// If NotForClient and NotForServer, it is implicitly editor only
	if ((Marks & OBJECTMARK_NotForClient) && (Marks & OBJECTMARK_NotForServer) &&
		(!bApplyHasNonEditorOnlyReferences || !InObject->HasNonEditorOnlyReferences()))
	{
		Marks = (EObjectMark)(Marks | OBJECTMARK_EditorOnly);
	}

	return Marks;
}

bool Legacy_ConditionallyExcludeObjectForRealm(FSaveContext& SaveContext, TObjectPtr<UObject> ObjPtr,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus, ESaveRealm HarvestingContext)
{
	using namespace UE::SavePackageUtilities;

	if (!ObjPtr || ObjPtr.GetPackage().GetFName() == GLongCoreUObjectPackageName)
	{
		// No object or in CoreUObject, don't exclude
		return false;
	}
	FHarvestedRealm& RealmBeingChecked = SaveContext.GetHarvestedRealm(HarvestingContext);
	if (RealmBeingChecked.Legacy_IsExcluded(ObjPtr))
	{
		return true;
	}
	if (RealmBeingChecked.IsIncluded(ObjPtr))
	{
		return false;
	}
	if (RealmBeingChecked.Legacy_IsNotExcluded(ObjPtr))
	{
		return false;
	}

	const EObjectMark ExcludedObjectMarks = SaveContext.Legacy_GetExcludedObjectMarks(HarvestingContext);

	UObject* Obj = SaveContext.ResolveForSave(ObjPtr, ObjectStatus);

	EObjectMark ObjectMarks = Legacy_GenerateMarksForObject(Obj, SaveContext);
	if (!!(ObjectMarks & ExcludedObjectMarks))
	{
		RealmBeingChecked.Legacy_AddExcluded(Obj);
		return true;
	}

	// If the object class is excluded, the object must be excluded too
	bool bApplyHasNonEditorOnlyReferences = EnumHasAnyFlags(SaveContext.GetEditorOnlyObjectFlags(),
		EEditorOnlyObjectFlags::ApplyHasNonEditorOnlyReferences);
	bool bIgnoreEditorOnlyClass = bApplyHasNonEditorOnlyReferences && Obj->HasNonEditorOnlyReferences();
	if (!bIgnoreEditorOnlyClass)
	{
		TObjectPtr<UObject> Class = Obj->GetClass();
		FObjectStatus& ClassStatus = SaveContext.GetCachedObjectStatus(Class);
		if (Legacy_ConditionallyExcludeObjectForRealm(SaveContext, Class, ClassStatus, HarvestingContext))
		{
			RealmBeingChecked.Legacy_AddExcluded(Obj);
			return true;
		}
	}

	// If the object outer is excluded, the object must be excluded too
	TObjectPtr<UObject> Outer = Obj->GetOuter();
	FObjectStatus& OuterStatus = SaveContext.GetCachedObjectStatus(Outer);
	if (Legacy_ConditionallyExcludeObjectForRealm(SaveContext, Outer, OuterStatus, HarvestingContext))
	{
		RealmBeingChecked.Legacy_AddExcluded(Obj);
		return true;
	}

	if (!bIgnoreEditorOnlyClass)
	{
		// Check parent struct if we have one
		UStruct* ThisStruct = Cast<UStruct>(Obj);
		if (ThisStruct)
		{
			UObject* SuperStruct = ThisStruct->GetSuperStruct();
			if (SuperStruct)
			{
				FObjectStatus& SuperStructStatus = SaveContext.GetCachedObjectStatus(SuperStruct);
				if (Legacy_ConditionallyExcludeObjectForRealm(SaveContext, SuperStruct, SuperStructStatus, HarvestingContext))
				{
					RealmBeingChecked.Legacy_AddExcluded(Obj);
					return true;
				}
			}
		}

		// Check archetype, this may not have been covered in the case of components
		UObject* Archetype = Obj->GetArchetype();
		if (Archetype)
		{
			FObjectStatus& ArchetypeStatus = SaveContext.GetCachedObjectStatus(Archetype);
			if (Legacy_ConditionallyExcludeObjectForRealm(SaveContext, Archetype, ArchetypeStatus, HarvestingContext))
			{
				RealmBeingChecked.Legacy_AddExcluded(Obj);
				return true;
			}
		}
	}

	RealmBeingChecked.Legacy_AddNotExcluded(Obj);
	return false;
}

bool ConditionallyExcludeObjectForRealmRecursive(FSaveContext& SaveContext, TObjectPtr<UObject>& ObjPtr,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus, ESaveRealm HarvestingContext)
{
	using namespace UE::SavePackageUtilities;

	if (!ObjPtr || ObjPtr.GetPackage().GetFName() == GLongCoreUObjectPackageName)
	{
		// No object or in CoreUObject, don't exclude
		return false;
	}
	FHarvestedRealm& RealmBeingChecked = SaveContext.GetHarvestedRealm(HarvestingContext);
	if (RealmBeingChecked.IsExcluded(ObjPtr))
	{
		return true;
	}
	if (RealmBeingChecked.IsIncluded(ObjPtr))
	{
		return false;
	}
	if (RealmBeingChecked.IsNotExcluded(ObjPtr))
	{
		return false;
	}

	UObject* Obj = SaveContext.ResolveForSave(ObjPtr, ObjectStatus);
	if (!SaveContext.RealmIncludesObject_BaseCase(HarvestingContext, Obj))
	{
		RealmBeingChecked.AddExcluded(Obj);
		return true;
	}

	// Check Class, Archetype, and Outer, which can cause an object to be excluded even if the
	// object's basecase is not excluded.

	// If the object outer is excluded, the object must be excluded too.
	TObjectPtr<UObject> Outer = Obj->GetOuter();
	FObjectStatus& OuterStatus = SaveContext.GetCachedObjectStatus(Outer);
	if (ConditionallyExcludeObjectForRealmRecursive(SaveContext, Outer, OuterStatus, HarvestingContext))
	{
		RealmBeingChecked.AddExcluded(Obj);
		return true;
	}

	// Class and Archetype tests are skipped in the HasNonEditorOnlyReferences() case. That virtual function is only
	// considered during the GameRealm of editorsaves, aka whether we should mark imports as UsedInGame or EditorOnly
	// in the editor package's header and the AssetRegistry. If the SaveContext tells us to consider
	// HasNonEditorOnlyReferences, read that flag from the Object, and skip exclusion where appropriate (commented
	// below). Note that RealmIncludesObject_BaseCase also considered this flag, when it read Object->IsEditorOnly().
	bool bHasNonEditorOnlyReferences = SaveContext.ShouldApplyHasNonEditorOnlyReferences(HarvestingContext)
		&& Obj->HasNonEditorOnlyReferences();
	if (!bHasNonEditorOnlyReferences)
	{
		// If the object class is excluded, the object must be excluded too.
		// Exception: HasNonEditorOnlyReferences, we force the object to be included in the realm in that case even
		// if its class is not included.
		{
			TObjectPtr<UObject> Class = Obj->GetClass();
			FObjectStatus& ClassStatus = SaveContext.GetCachedObjectStatus(Class);
			if (ConditionallyExcludeObjectForRealmRecursive(SaveContext, Class, ClassStatus, HarvestingContext))
			{
				RealmBeingChecked.AddExcluded(Obj);
				return true;
			}
		}

		// If this is a struct and the parent struct is excluded, then this class is excluded too.
		// Exception: bHasNonEditorOnlyReferences, but that shouldn't apply for structs and classes so it's a
		// don't-care. We arbitrarily decide to consider it.
		{
			UStruct* ThisStruct = Cast<UStruct>(Obj);
			if (ThisStruct)
			{
				UObject* SuperStruct = ThisStruct->GetSuperStruct();
				if (SuperStruct)
				{
					TObjectPtr<UObject> SuperStructPtr(SuperStruct);
					FObjectStatus& SuperStructStatus = SaveContext.GetCachedObjectStatus(SuperStructPtr);
					if (ConditionallyExcludeObjectForRealmRecursive(SaveContext, SuperStructPtr, SuperStructStatus, HarvestingContext))
					{
						RealmBeingChecked.AddExcluded(Obj);
						return true;
					}
				}
			}
		}

		// If the object archetype is excluded, then this object is excluded too.
		// Exception: bHasNonEditorOnlyReferences, we still need to record the object's references and therefore the
		// object as used-in-game in that case.
		UObject* Archetype = Obj->GetArchetype();
		if (Archetype)
		{
			TObjectPtr<UObject> ArchetypePtr(Archetype);
			FObjectStatus& ArchetypeStatus = SaveContext.GetCachedObjectStatus(ArchetypePtr);
			if (ConditionallyExcludeObjectForRealmRecursive(SaveContext, ArchetypePtr, ArchetypeStatus, HarvestingContext))
			{
				RealmBeingChecked.AddExcluded(Obj);
				return true;
			}
		}
	}

	RealmBeingChecked.AddNotExcluded(Obj);
	return false;
}

bool ConditionallyExcludeObjectForRealm(FSaveContext& SaveContext, TObjectPtr<UObject> ObjPtr,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus, ESaveRealm HarvestingContext)
{
	DECLARE_SCOPE_CYCLE_COUNTER(TEXT("ConditionallyExcludeObjectForRealm"),
		STAT_ConditionallyExcludeObjectForRealm, STATGROUP_LoadTime);
	return ConditionallyExcludeObjectForRealmRecursive(SaveContext, ObjPtr, ObjectStatus, HarvestingContext);
}

bool CallAndValidateConditionallyExcludeObjectForRealm(FSaveContext& SaveContext, TObjectPtr<UObject> ObjPtr,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus, ESaveRealm HarvestingContext)
{
	// New (refactored) implementation. Owns FHarvestedRealm::ExclusionCache.
	const bool bNewResult = ConditionallyExcludeObjectForRealm(SaveContext, ObjPtr, ObjectStatus, HarvestingContext);

	// Legacy (pre-refactor) implementation. Owns FHarvestedRealm::Legacy_ExclusionCache, so it computes
	// independently and cannot be masked by (or mask) the new implementation's memoization.
	const bool bLegacyResult = Legacy_ConditionallyExcludeObjectForRealm(SaveContext, ObjPtr, ObjectStatus, HarvestingContext);

	ensureMsgf(bNewResult == bLegacyResult,
		TEXT("ConditionallyExcludeObjectForRealm refactor mismatch for object '%s' in realm %d: new=%d, legacy=%d. ")
		TEXT("The refactored exclusion logic diverged from the pre-refactor logic; please report with the object path."),
		ObjPtr ? *ObjPtr.GetPathName() : TEXT("null"), (int32)HarvestingContext, (int32)bNewResult, (int32)bLegacyResult);

	// Return the legacy result so behavior stays exactly the pre-refactor behavior during the validation.
	return bLegacyResult;
}

bool DoesObjectNeedLoadForEditorGame(UObject* InObject)
{
	check(InObject);
	bool bNeedsLoadForEditorGame = false;
	// NeedsLoadForEditor game is inherited to child objects, so check outer chain
	UObject* Outer = InObject;
	while (Outer && !bNeedsLoadForEditorGame)
	{
		bNeedsLoadForEditorGame = Outer->NeedsLoadForEditorGame();
		Outer = Outer->GetOuter();
	}

	if (InObject->HasAnyFlags(RF_ClassDefaultObject))
	{
		bNeedsLoadForEditorGame = bNeedsLoadForEditorGame || InObject->GetClass()->NeedsLoadForEditorGame();
	}
	return bNeedsLoadForEditorGame;
}

namespace UE::SavePackageUtilities::Private
{

FArchiveSavePackageCollector::FArchiveSavePackageCollector(FArchiveSavePackageData& InSavePackageData,
	bool bFilterEditorOnly, bool bSaveUnversioned, bool bCooking)
	: FArchiveUObject()
{
	SetArchiveFlags(InSavePackageData, bFilterEditorOnly, bSaveUnversioned, bCooking);
}

void FArchiveSavePackageCollector::SetArchiveFlags(FArchiveSavePackageData& InSavePackageData,
	bool bFilterEditorOnly, bool bSaveUnversioned, bool bCooking)
{
	this->SetIsSaving(true);
	this->SetIsPersistent(true);
	ArIsObjectReferenceCollector = true;
	ArShouldSkipBulkData = true;
	ArIgnoreClassGeneratedByRef = bCooking;

	this->SetPortFlags(GetSavePackagePortFlags());
	this->SetFilterEditorOnly(bFilterEditorOnly);
	this->SetSavePackageData(&InSavePackageData);
	this->SetUseUnversionedPropertySerialization(bSaveUnversioned);
}

uint32 GetSavePackagePortFlags()
{
	return PPF_DeepCompareInstances | PPF_DeepCompareDSOsOnly;
}

} // namespace UE::SavePackageUtilities::Private

FPackageHarvester::FExportScope::FExportScope(FPackageHarvester& InHarvester, const FExportWithContext& InToProcess)
	: Harvester(InHarvester)
	, PreviousExportHarvestingRealms(InHarvester.CurrentExportHarvestingRealms)
	, bPreviousFilterEditorOnly(InHarvester.IsFilterEditorOnly())
	, bPreviousSavingOptionalObject(InHarvester.IsSavingOptionalObject())
{
	check(!Harvester.HasAnyExportHarvestingRealms());
	Harvester.CurrentExportDependencies = { InToProcess.Export, InToProcess.CellExport };
	Harvester.CurrentExportHarvestingRealms = InToProcess.HarvestedFromRealms;

	if (Harvester.CurrentExportHarvestingRealms.Contains(ESaveRealm::Optional))
	{
		// The optional realm has to be harvested individually because we set flags separately for it
		check(Harvester.CurrentExportHarvestingRealms.Num() == 1);

		// if we are auto generating optional package, then do not filter editor properties for that harvest
		if (Harvester.SaveContext.IsSaveAutoOptional())
		{
			Harvester.SetFilterEditorOnly(false);
		}

		// when serializing for the harvester, and it's in the optional realm, mark the archive
		// so serialize functions have the context
		Harvester.SetSavingOptionalObject(true);

		// We cannot serialize for the optional realm at the same time as we serialize for other realms because native
		// serialize functions can change their behavior based on Ar.IsSavingOptionalObject, and the non-optional package 
		// could pull in extra imports or FNames that client builds don't want. Currently we guarantee that the
		// optional realm is serialized alone in FPackageHarvester::TryHarvestExport.
		checkf(Harvester.CurrentExportHarvestingRealms.Num() == 1, TEXT("Expecting only 1 realm when it's optional - if this trips, we will have to manage marking 'AllowedInOptional' object/fname properties to not bloat things"));
	}
}

FPackageHarvester::FExportScope::~FExportScope()
{
	Harvester.AppendCurrentExportDependencies();
	Harvester.CurrentExportHarvestingRealms = PreviousExportHarvestingRealms;
	Harvester.SetFilterEditorOnly(bPreviousFilterEditorOnly);
	Harvester.SetSavingOptionalObject(bPreviousSavingOptionalObject);
}

FPackageHarvester::FIgnoreDependenciesScope::FIgnoreDependenciesScope(FPackageHarvester& InHarvester)
	: Harvester(InHarvester)
	, bPreviousValue(Harvester.CurrentExportDependencies.bIgnoreDependencies)
{
	Harvester.CurrentExportDependencies.bIgnoreDependencies = true;
}

FPackageHarvester::FIgnoreDependenciesScope::~FIgnoreDependenciesScope()
{
	Harvester.CurrentExportDependencies.bIgnoreDependencies = bPreviousValue;
}

FPackageHarvester::FHarvestScope::FHarvestScope(FPackageHarvester& InHarvester)
	: Harvester(InHarvester)
	, PreviousExportHarvestingRealms(InHarvester.CurrentExportHarvestingRealms)
	, bActive(true)
{
}

FPackageHarvester::FHarvestScope::FHarvestScope(FHarvestScope&& Other)
	: Harvester(Other.Harvester)
	, PreviousExportHarvestingRealms(MoveTemp(Other.PreviousExportHarvestingRealms))
	, bActive(Other.bActive)
{
	Other.bActive = false;
}

FPackageHarvester::FHarvestScope::~FHarvestScope()
{
	if (bActive)
	{
		Harvester.CurrentExportHarvestingRealms = PreviousExportHarvestingRealms;
	}
}

bool FPackageHarvester::FHarvestScope::IsEmpty() const
{
	return Harvester.CurrentExportHarvestingRealms.IsEmpty();
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterRootReferencesScope()
{
	check(!HasAnyExportHarvestingRealms());
	FHarvestScope Scope(*this);

	CurrentExportHarvestingRealms.Add(ESaveRealm::Game);
	if (!SaveContext.IsCooking())
	{
		CurrentExportHarvestingRealms.Add(ESaveRealm::Editor);
	}
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterRealmsArrayScope(FExportingRealmsArray& Array)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms = Array;
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterConditionalEditorOnlyScope(bool bIsEditorOnly)
{
	FHarvestScope Scope(*this);
	if (bIsEditorOnly)
	{
		// When saving editor (no targetplatform), editoronly objects are stored in editor realm but not
		// game so that we can mark them as editoronly.
		// When saving cooked, the game realm is all we are saving, and most platforms do not export those
		// editor-only objects so we do not add them to the game realm for those platforms. But some cooked
		// platforms include editor-only objects (CookedEditor platforms) so for those platforms we do allow
		// editor-only objects to be added to the game realm.
		if (!SaveContext.GetTargetPlatform() || !SaveContext.GetTargetPlatform()->AllowsEditorObjects())
		{
			CurrentExportHarvestingRealms.RemoveSwap(ESaveRealm::Game, EAllowShrinking::No);
		}
	}
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterConditionalOptionalObjectScope(TObjectPtr<UObject> Object)
{
	FHarvestScope Scope(*this);
	if (!HasAnyExportHarvestingRealms())
	{
		return Scope;
	}
	bool bIsOptionalObject = ShouldObjectBeHarvestedInOptionalRealm(Object, SaveContext);
	if (!bIsOptionalObject)
	{
		return Scope;
	}

	// It is illegal for a non-optional used-in-game object to reference an optional object
	// Give an error if the referer is not optional and is not editoronly.
	// An example of an editor-only object refererring to an optional object is a UObjectRedirector.
	UObject* Ref = CurrentExportDependencies.CurrentExport;
	if (Ref)
	{
		// TODO: Change IsEditorOnlyObject to also test NeedsLoadForClient and NeedsLoadForServer, 
		// and then change this location to call IsEditorOnlyObject
		bool bEditorOnly = Ref->IsEditorOnly() || (!Ref->NeedsLoadForClient() && !Ref->NeedsLoadForServer());
		if (!bEditorOnly)
		{
			ForEachExportHarvestingRealm([this, Ref, Object](ESaveRealm HarvestingRealm)
			{
				if (HarvestingRealm != ESaveRealm::Optional)
				{
					SaveContext.RecordIllegalReference(Ref, Object, EIllegalRefReason::ReferenceToOptional);
				}
			});
		}
	}

	// No matter the realm referring to it, optional objects are added into the optional realm
	CurrentExportHarvestingRealms.Reset();
	CurrentExportHarvestingRealms.Add(ESaveRealm::Optional);
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterNewExportOnlyScope(UObject* Export)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms.RemoveAllSwap([this, Export](ESaveRealm HarvestingRealm)
		{
			return SaveContext.GetHarvestedRealm(HarvestingRealm).IsExport(Export);
		}, EAllowShrinking::No);
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterNotExcludedScope(TObjectPtr<UObject> Object,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus, bool bValidateEditorOnlyExclusion)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms.RemoveAllSwap(
		[this, Object, &ObjectStatus, bValidateEditorOnlyExclusion](ESaveRealm HarvestingRealm)
		{
			bool bShouldExclude = CallAndValidateConditionallyExcludeObjectForRealm(SaveContext, Object, ObjectStatus, HarvestingRealm);
#if WITH_EDITORONLY_DATA
			if (bValidateEditorOnlyExclusion && HarvestingRealm == ESaveRealm::Game)
			{
				// Validate that exclusion from the game realm is a superset of IsEditorOnly, for non-editor platforms.
				// Validating a superset means we only need to confirm implication:
				// bShouldExcludeDueToEditorOnly -> (implies) -> bShouldExclude.
				// This is already confirmed if (bShouldExclude), so we only need to continue if (!bShouldExclude).
				if (!bShouldExclude &&
					(!SaveContext.GetTargetPlatform() || !SaveContext.GetTargetPlatform()->AllowsEditorObjects()))
				{
					bool bIsEditorOnlyObject = UE::SavePackageUtilities::IsEditorOnlyObjectInternal(Object,
						SaveContext.GetEditorOnlyObjectFlags(),
						SaveContext.GetFunctorReadCachedEditorOnlyObject(),
						SaveContext.GetFunctorWriteCachedEditorOnlyObject());
					bool bShouldExcludeDueToEditorOnly = bIsEditorOnlyObject
						&& !Object->HasNonEditorOnlyReferences()
						&& UE::SavePackageUtilities::CanStripEditorOnlyImportsAndExports();

					ensureMsgf(/* bShouldExclude (already checked above) || */ !bShouldExcludeDueToEditorOnly,
						TEXT("SavePackage logic error: During Save, EnterNotExcludedScope kept an object for the game realm, but EnterConditionalEditorOnlyScope excluded it. Object == %ls."),
						*Object->GetPathName());
				}
			}
#endif
			return bShouldExclude;
		}, EAllowShrinking::No);
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterNotPreviouslyExcludedScope(TObjectPtr<UObject> Object)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms.RemoveAllSwap([this, Object](ESaveRealm HarvestingRealm)
		{
			// Validation scaffolding: read the legacy memo so exclusion behavior stays exactly the pre-refactor
			// behavior during the validation period (CallAndValidateConditionallyExcludeObjectForRealm also
			// returns the legacy result). Revert to IsExcluded when the validation scaffolding is removed.
			return SaveContext.GetHarvestedRealm(HarvestingRealm).Legacy_IsExcluded(Object);
		}, EAllowShrinking::No);
	return Scope;
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterIncludedScope(TObjectPtr<UObject> Object)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms.RemoveAllSwap([this, Object](ESaveRealm HarvestingRealm)
		{
			return !SaveContext.GetHarvestedRealm(HarvestingRealm).IsIncluded(Object);
		}, EAllowShrinking::No);
	return Scope;
}

void FPackageHarvester::GetPreviouslyIncludedRealms(TObjectPtr<UObject> Object,
	FExportingRealmsArray& OutAlreadyIncluded, FExportingRealmsArray& OutNotAlreadyIncluded)
{
	OutAlreadyIncluded.Reset();
	OutNotAlreadyIncluded.Reset();
	for (ESaveRealm Realm : CurrentExportHarvestingRealms)
	{
		if (SaveContext.GetHarvestedRealm(Realm).IsIncluded(Object))
		{
			OutAlreadyIncluded.Add(Realm);
		}
		else
		{
			OutNotAlreadyIncluded.Add(Realm);
		}
	}
}

FPackageHarvester::FHarvestScope FPackageHarvester::EnterIncludedScope(Verse::VCell* Cell)
{
	FHarvestScope Scope(*this);
	CurrentExportHarvestingRealms.RemoveAllSwap([this, Cell](ESaveRealm HarvestingRealm)
		{
			return !SaveContext.GetHarvestedRealm(HarvestingRealm).IsCellIncluded(Cell);
		}, EAllowShrinking::No);
	return Scope;
}

void FPackageHarvester::GetPreviouslyIncludedRealms(Verse::VCell* Cell,
	FExportingRealmsArray& OutAlreadyIncluded, FExportingRealmsArray& OutNotAlreadyIncluded)
{
	OutAlreadyIncluded.Reset();
	OutNotAlreadyIncluded.Reset();
	for (ESaveRealm Realm : CurrentExportHarvestingRealms)
	{
		if (SaveContext.GetHarvestedRealm(Realm).IsCellIncluded(Cell))
		{
			OutAlreadyIncluded.Add(Realm);
		}
		else
		{
			OutNotAlreadyIncluded.Add(Realm);
		}
	}
}

bool FPackageHarvester::IsObjNative(UObject* InObj)
{
	bool bIsNative = InObj->IsNative();
	UObject* Outer = InObj->GetOuter();
	while (!bIsNative && Outer)
	{
		bIsNative |= Cast<UClass>(Outer) != nullptr && Outer->IsNative();
		Outer = Outer->GetOuter();
	}
	return bIsNative;
};

bool FPackageHarvester::ShouldObjectBeHarvestedInOptionalRealm(TObjectPtr<UObject> InObj, FSaveContext& InContext)
{
	if (!InContext.IsCooking())
	{
		return false;
	}
	return InObj.GetClass()->HasAnyClassFlags(CLASS_Optional);
}

template <typename CallbackType>
void FPackageHarvester::ForEachExportHarvestingRealm(CallbackType&& Callback)
{
	for (ESaveRealm HarvestingRealm : CurrentExportHarvestingRealms)
	{
		Callback(HarvestingRealm);
	}
}

bool FPackageHarvester::HasAnyExportHarvestingRealms()
{
	return !CurrentExportHarvestingRealms.IsEmpty();
}

FPackageHarvester::FPackageHarvester(FSaveContext& InContext)
	: UE::SavePackageUtilities::Private::FArchiveSavePackageCollector(InContext.GetArchiveSavePackageData(),
		InContext.IsFilterEditorOnly(), InContext.IsSaveUnversionedProperties(), InContext.IsCooking())
	, SaveContext(InContext)
{
	ResolveOverrides();
	// Clear the SaveContext's Saveable cache. It was used earlier during RoutePreSave, and the PreSave functions
	// may have modified RF_Transient or other flags on UObjects and therefore invalidated the cached result. It
	// can also be invalidated by SaveOverrides with bForceTransient.
	SaveContext.ClearSaveableCache();
}

FPackageHarvester::FExportWithContext FPackageHarvester::PopExportToProcess()
{
	FExportWithContext ExportToProcess;
	ExportsToProcess.Dequeue(ExportToProcess);
	return ExportToProcess;
}

void FPackageHarvester::ProcessExport(const FExportWithContext& InProcessContext)
{
	check(InProcessContext.Export && !InProcessContext.CellExport);

	UObject* Export = InProcessContext.Export;
	FExportScope HarvesterScope(*this, InProcessContext);
	UE::FScopedObjectSerializeContext ObjectSerializeContext(Export, *this);

	// Harvest its class; warn if class is not included
	UClass* Class = Export->GetClass();
	*this << Class;
	ForEachExportHarvestingRealm([this, Class, Export](ESaveRealm HarvestingRealm)
		{
			if (HarvestingRealm == ESaveRealm::Game && !SaveContext.IsCooking())
			{
				// During an EditorSave we mark objects as UsedInGame (!EditorOnly) by adding them to the Game realm.
				// But objects can be marked as UsedInGame even if their class is EditorOnly if they
				// return true from HasNonEditorOnlyReferences. So suppress this error that the class is
				// missing from the realm if the realm is Game and we are doing an editor save.
				return;
			}
			FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
			if (!RealmData.IsIncluded(Class))
			{
				SaveContext.RecordIllegalReference(Export, Class, EIllegalRefReason::UnsaveableClass,
					GetUnsaveableReason(Class, HarvestingRealm));
			}
		});

	// Harvest the export outer
	if (UObject* Outer = Export->GetOuter())
	{
		// Harvest the outer as dependencies if the outer is not in the package or if the outer is a ref from optional to non optional object in an optional context
		auto HarvestOuter = [this, &Outer](bool bShouldHarvestOuterAsDependencies)
		{
			if (bShouldHarvestOuterAsDependencies)
			{
				*this << Outer;
			}
			else
			{
				// Legacy behavior does not add an export outer as a preload dependency if that outer is also an export since those are handled already by the EDL
				FIgnoreDependenciesScope IgnoreDependencies(*this);
				*this << Outer;
			}
		};

		bool bShouldHarvestOuterAsDependencies = !Outer->IsInPackage(SaveContext.GetPackage());
		if (!CurrentExportHarvestingRealms.Contains(ESaveRealm::Optional))
		{
			HarvestOuter(bShouldHarvestOuterAsDependencies);
		}
		else
		{
			// The optional realm has to be harvested individually because we set flags separately for it
			check(CurrentExportHarvestingRealms.Num() == 1);
			bool bShouldHarvestOuterAsDependenciesInOptional = bShouldHarvestOuterAsDependencies ||
				(Export->GetClass()->HasAnyClassFlags(CLASS_Optional) && !Outer->GetClass()->HasAnyClassFlags(CLASS_Optional));
			HarvestOuter(bShouldHarvestOuterAsDependenciesInOptional);
		}

		// Only packages or object having the currently saved package as outer are allowed to have no outer
		ForEachExportHarvestingRealm([this, Outer, Export](ESaveRealm HarvestingRealm)
			{
				FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
				if (!RealmData.IsIncluded(Outer))
				{
					if (!Export->IsA<UPackage>() && Outer != SaveContext.GetPackage())
					{
						SaveContext.RecordIllegalReference(Export, Outer, EIllegalRefReason::UnsaveableOuter,
							GetUnsaveableReason(Outer, HarvestingRealm));
					}
				}
			});
	}

	// Harvest its template, if any
	UObject* Template = Export->GetArchetype();
	if (Template && (Template != Class->GetDefaultObject() || SaveContext.IsCooking()))
	{
		*this << Template;
	}

	// Generate ObjectStatus workaround for `ClassGeneratedBy` property if set as a validation workaround for export archive that don't set `ArIgnoreClassGeneratedByRef`
	if (UClass* ClassExport = Cast<UClass>(Export))
	{
#if WITH_EDITORONLY_DATA
		SaveContext.GetCachedObjectStatus(ClassExport->ClassGeneratedBy);
#endif
	}

	// Serialize the object or CDO
	if (Export->HasAnyFlags(RF_ClassDefaultObject))
	{
		Class->SerializeDefaultObject(Export, *this);
		//@ todo FH: I don't think recursing into the template subobject is necessary, serializing it should catch the necessary sub objects
		// GetCDOSubobjects??
	}

	// In the CDO case the above would serialize most of the references, including transient properties
	// but we still want to serialize the object using the normal path to collect all custom versions it might be using.
	{
		SCOPED_SAVETIMER_TEXT(*WriteToString<128>(GetClassTraceScope(Export), TEXT("_SaveSerialize")));
		Export->Serialize(*this);
	}

	{
		// Register the object for the post save serialization if requested
		FObjectSaveContextData& ObjectSaveContext = SaveContext.GetObjectSaveContext();
		if (ObjectSaveContext.bRequestPostSaveSerialization)
		{
			SaveContext.AddObjectToPostSaveSerialization(Export);
			ObjectSaveContext.bRequestPostSaveSerialization = false;
		}
	}

	// Gather object preload dependencies
	if (SaveContext.IsCooking())
	{
		TArray<UObject*> Deps;
		{
			// We want to tag these as imports, but not as dependencies, here since they are handled separately to the the DependsMap as SerializationBeforeSerializationDependencies instead of CreateBeforeSerializationDependencies 
			FIgnoreDependenciesScope IgnoreDependencies(*this);

			Export->GetPreloadDependencies(Deps);
			for (UObject* Dep : Deps)
			{
				// We assume nothing in coreuobject ever loads assets in a constructor
				if (Dep && Dep->GetOutermost()->GetFName() != GLongCoreUObjectPackageName)
				{
					*this << Dep;
				}
			}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
			// TODO: This may make more sense behind something like GetPreloadCellDependencies. See also SavePreloadDependencies.
			AutoRTFM::UnreachableIfClosed();
			if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(Export))
			{
				if (VerseStruct->IsTuple())
				{
					Verse::FRunningContext Context = Verse::FRunningContextPromise{};
					FUtf8String MangledNameString = VerseStruct->GetFName().ToUtf8String();
					Verse::VUniqueString& MangledName = Verse::VUniqueString::New(Context, MangledNameString);
					Verse::VCell* TupleType = Verse::GlobalProgram->LookupTupleType(Context, MangledName);
					*this << TupleType;
				}
			}
#endif
		}

		if (SaveContext.IsProcessingPrestreamingRequests())
		{
			Deps.Reset();
			Export->GetPrestreamPackages(Deps);
			for (UObject* Dep : Deps)
			{
				if (Dep)
				{
					UPackage* Pkg = Dep->GetOutermost();
					if (ensureAlways(!Pkg->HasAnyPackageFlags(PKG_CompiledIn)))
					{
						SaveContext.AddPrestreamPackages(Pkg);
					}
				}
			}
		}
	}
}

void FPackageHarvester::TryHarvestExport(UObject* InObject, UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	check(!HasAnyExportHarvestingRealms());

	FHarvestScope ScopeSetHarvestingRealms(*this);
	FExportingRealmsArray HarvestingRealms;
	if (ShouldObjectBeHarvestedInOptionalRealm(InObject, SaveContext))
	{
		// if the object is optional and we are cooking, harvest in the Optional context
		HarvestingRealms.Add(ESaveRealm::Optional);
	}
	else if (SaveContext.CurrentHarvestingRealm == ESaveRealm::Optional)
	{
		// If we are automatically generating an optional package then the callsite will harvest all public objects into the optional
		// realm in addition to harvesting them normally. It indicates harvesting into the optional realm by setting CurrentHarvestingRealm.
		HarvestingRealms.Add(ESaveRealm::Optional);
	}
	else
	{
		// For regular objects not in the autoptional special harvest context, exports are added by default to the game realm, and if making
		// an editor save, also to the editor realm
		HarvestingRealms.Add(ESaveRealm::Game);
		if (!SaveContext.IsCooking())
		{
			HarvestingRealms.Add(ESaveRealm::Editor);
		}
	}
	CurrentExportHarvestingRealms = HarvestingRealms;

	TryHarvestExportInternal(InObject, ObjectStatus);
}

void FPackageHarvester::TryHarvestExportInternal(UObject* InObject, UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	using namespace UE::SavePackageUtilities;

	// Those should have been already validated
	check(InObject && ObjectStatus.IsInSavePackage(InObject, SaveContext.GetPackage()));

	// Switch to the Optional Realm if the Object is optional
	FHarvestScope OptionalObjectScope = EnterConditionalOptionalObjectScope(InObject);

	// Remove realms for which we have already harvested the export
	FHarvestScope NewExportOnlyScope = EnterNewExportOnlyScope(InObject);
	if (NewExportOnlyScope.IsEmpty())
	{
		return;
	}

	// Check whether the object is unsaveable and skip adding it as an export to any realm if so
	ObjectStatus.bAttemptedExport = true;
	if (SaveContext.IsUnsaveable(InObject, ObjectStatus))
	{
		return;
	}

	// Filter out any realms in which the export is excluded
	FHarvestScope NotExcludedScope = EnterNotExcludedScope(InObject, ObjectStatus, 
		true /* bValidateEditorOnlyExclusion */);
	if (NotExcludedScope.IsEmpty())
	{
		return;
	}

	HarvestExport(InObject, ObjectStatus);

	// @todo: Remove this code once we know that the SubObjectsShadowSerialization works with SceneGraph and it is tested correctly.
	// Objects that has overridable serialization enabled, needs to separately export their subobject independently of the property serializing it.
	// This is because it needs to make a difference between the pointer that is overridden vs some properties inside the instanced sub object that are overridden.
	if (!FOverridableSerializationLogic::HasCapabilities(FOverridableSerializationLogic::ECapabilities::SubObjectsShadowSerialization) && FOverridableManager::Get().IsEnabled(InObject))
	{
		for (TPropertyValueIterator<FObjectProperty> ObjPropIt(InObject->GetClass(), InObject); ObjPropIt; ++ObjPropIt)
		{
			const FObjectProperty* ObjProp = ObjPropIt.Key();
			if (ShouldSkipProperty(ObjProp))
			{
				continue;
			}

			UObject* ObjValue = ObjProp->GetObjectPropertyValue(ObjPropIt.Value());
			if (!ObjValue || !ObjValue->IsInOuter(InObject))
			{
				continue;
			}
			FObjectStatus& ObjValueStatus = SaveContext.GetCachedObjectStatus(ObjValue);
			if (!ObjValueStatus.IsInSavePackage(ObjValue, SaveContext.GetPackage()))
			{
				continue;
			}

			TryHarvestExportInternal(ObjValue, ObjValueStatus);
		}
	}
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void FPackageHarvester::ProcessCellExport(const FExportWithContext& InProcessContext)
{
	check(!InProcessContext.Export && InProcessContext.CellExport);

	Verse::VCell* Export = InProcessContext.CellExport;
	FExportScope HarvesterScope(*this, InProcessContext);

	Verse::FRunningContext Context = Verse::FRunningContextPromise{};
	FStructuredArchiveFromArchive StructuredArchive(*this);
	Verse::FStructuredArchiveVisitor Visitor(Context, StructuredArchive.GetSlot().EnterRecord());
	Export->GetCppClassInfo()->SerializeLayout(Context, Export, Visitor);
	Export->Serialize(Context, Visitor);
}

void FPackageHarvester::TryHarvestCellExport(Verse::VCell* InCell)
{
	check(!HasAnyExportHarvestingRealms());
	check(SaveContext.IsCooking());

	FHarvestScope ScopeSetHarvestingRealms(*this);
	FExportingRealmsArray HarvestingRealms;
	HarvestingRealms.Add(ESaveRealm::Game);
	CurrentExportHarvestingRealms = HarvestingRealms;

	HarvestCellExport(InCell);
}
#endif

void FPackageHarvester::TryHarvestImport(TObjectPtr<UObject> InObject, UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	UE_COOK_RESULTPROJECTION_SCOPED(UE::Cook::ResultProjection::PackageAndClass);

	// Those should have been already validated
	check(InObject && !ObjectStatus.IsInSavePackage(InObject, SaveContext.GetPackage()))
	if (InObject == nullptr)
	{
		return;
	}

	// Do not add unsaveable imports to any realm
	if (SaveContext.IsUnsaveable(InObject, ObjectStatus))
	{
		return;
	}

	// Do not add imports in packages excluded from cooking to any realm
	if (FCoreUObjectDelegates::ShouldCookPackageForPlatform.IsBound())
	{
		if (!FCoreUObjectDelegates::ShouldCookPackageForPlatform.Execute(InObject.GetPackage(), CookingTarget()))
		{
			return;
		}
	}

	// Filter out any realms in which the import is excluded
	FHarvestScope NotExcludedScope = EnterNotExcludedScope(InObject, ObjectStatus,
		false /* bValidateEditorOnlyExclusion */);
	if (NotExcludedScope.IsEmpty())
	{
		return;
	}

	HarvestImport(InObject, ObjectStatus);
	ProcessImport(InObject, ObjectStatus);
}

void FPackageHarvester::ProcessImport(TObjectPtr<UObject> InObjPtr,
	UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	++CurrentExportDependencies.ProcessImportDepth;
	ON_SCOPE_EXIT{ --CurrentExportDependencies.ProcessImportDepth; };

	UObject* InObject = SaveContext.ResolveForSave(InObjPtr, ObjectStatus);
	bool bIsNative = IsObjNative(InObject);
	TObjectPtr<UObject> ObjOuter = InObject->GetOuter();
	UClass* ObjClass = InObject->GetClass();
	FName ObjName = InObject->GetFName();
	if (SaveContext.IsCooking())
	{
		// The ignore dependencies check is necessary not to have infinite recursive calls
		if (!bIsNative && !CurrentExportDependencies.bIgnoreDependencies)
		{
			UClass* ClassObj = Cast<UClass>(InObject);
			UObject* CDO = ClassObj ? ClassObj->GetDefaultObject() : nullptr;
			if (CDO)
			{
				FIgnoreDependenciesScope IgnoreDependencies(*this);

				// Gets all subobjects defined in a class, including the CDO, CDO components and blueprint-created components
				TArray<UObject*> ObjectTemplates;
				ObjectTemplates.Add(CDO);
				UE::SavePackageUtilities::GetCDOSubobjects(CDO, ObjectTemplates);
				for (UObject* ObjTemplate : ObjectTemplates)
				{
					// Recurse into templates
					if (ObjTemplate->HasAnyFlags(RF_Public))
					{
						*this << ObjTemplate;
					}
					else
					{
						// CDO Subobjects are supposed to be public; we rely on that because otherwise they could be garbage collected by
						// SoftGC during cooking and then not saved out, causing a missing export.
						UE_LOGF(LogSavePackage, Warning,
							"Invalid subobject on a CDO; we will skip importing it. Found when saving package %ls which imported the CDO containing subobject %ls.",
							*SaveContext.GetPackage()->GetName(), *ObjTemplate->GetPathName());
					}
				}
			}
		}
	}

	// Harvest the import name
	HarvestPackageHeaderName(ObjName);

	// Recurse into outer, package override and non native class
	if (ObjOuter)
	{
		*this << ObjOuter;
	}
	UPackage* Package = InObject->GetExternalPackage();
	if (Package && Package != InObject)
	{
		*this << Package;

		// The package needs to be included in the SaveContext's HarvestingRealm, or ValidateImports will log an error:
		// "Missing import package name...". Log it here instead with an explanation for why it's not included.
		// It's possible the package will be marked as editoronly by not including it in the game realm, so don't check
		// all CurrentExportHarvestingRealms, just check the SaveContext's HarvestingRealm.
		if (SaveContext.IsIncluded(InObjPtr) && !SaveContext.IsIncluded(Package))
		{
			SaveContext.RecordIllegalReference(CurrentExportDependencies.CurrentExport, InObjPtr,
				EIllegalRefReason::ExternalPackage, Package->GetName());
		}
	}
	else if (!IsFilterEditorOnly())
	{
		// operator<<(FStructuredArchive::FSlot Slot, FObjectImport& I) will need to write NAME_None for this empty ExternalPackage pointer
		HarvestPackageHeaderName(NAME_None);
	}

	// For things with a BP-created class we need to recurse into that class so the import ClassPackage will load properly
	// We don't do this for native classes to avoid bloating the import table, but we need to harvest their name and outer (package) name
	if (!ObjClass->IsNative())
	{
		*this << ObjClass; 
	}	
	else
	{
		HarvestPackageHeaderName(ObjClass->GetFName());
		HarvestPackageHeaderName(ObjClass->GetOuter()->GetFName());
	}

#if WITH_EDITORONLY_DATA
	if (!SaveContext.IsCooking())
	{
		HarvestImportTypeHierarchyNames(InObject);
	}
#endif
}

FString FPackageHarvester::GetArchiveName() const
{
	return FString::Printf(TEXT("PackageHarvester (%s)"), *SaveContext.GetPackage()->GetName());
}

void FPackageHarvester::MarkSearchableName(const TObjectPtr<const UObject>& TypeObject, const FName& ValueName) const
{
	if (TypeObject == nullptr)
	{
		return;
	}

	// Serialize object to make sure it ends up in import table
	// This is doing a const cast to avoid backward compatibility issues
	TObjectPtr<UObject> TempObject = TObjectPtr<UObject>(FObjectPtr(TypeObject.GetHandle()));
	FPackageHarvester* MutableArchive = const_cast<FPackageHarvester*>(this);
	MutableArchive->HarvestSearchableName(TempObject, ValueName);
}

FArchive& FPackageHarvester::operator<<(UObject*& Obj)
{
	FObjectPtr ObjectPtr(Obj);
	return *this << ObjectPtr;
}

FArchive& FPackageHarvester::operator<<(FObjectPtr& ObjBase)
{
	// if the object is null, skip the harvest
	if (!ObjBase)
	{
		return *this;
	}
	TObjectPtr<UObject> Obj(ObjBase);

#if WITH_EDITORONLY_DATA
	FHarvestScope EditorOnlyScope = EnterConditionalEditorOnlyScope(IsEditorOnlyPropertyOnTheStack());
#endif

	// if the object is already marked excluded, skip the harvest
	FHarvestScope NotPreviouslyExcludedScope = EnterNotPreviouslyExcludedScope(Obj);
	if (NotPreviouslyExcludedScope.IsEmpty())
	{
		return *this;
	}

	// if the referenced object is the package we are saving, just harvest its name
	if (Obj == SaveContext.GetPackage())
	{
		HarvestPackageHeaderName(Obj->GetFName());
		return *this;
	}

	// For realms in which the object has already been included as an import or export,
	// do reduced work - just the work that needs to be done per referencer that references it.
	// This is important for performance, because a full harvest of the object can be expensive.
	// For new realms that have not previously included the object, do a full harvest.
	FExportingRealmsArray PreviouslyIncludedRealms;
	FExportingRealmsArray NewRealms;
	GetPreviouslyIncludedRealms(Obj, PreviouslyIncludedRealms, NewRealms);

	UE::SavePackageUtilities::FObjectStatus& ObjectStatus = SaveContext.GetCachedObjectStatus(Obj);
	if (!NewRealms.IsEmpty())
	{
		// if the object is in the save context package, try to tag it as export for the new realms.
		// Otherwise visit the import for the new realms.
		FHarvestScope NewRealmsScope = EnterRealmsArrayScope(NewRealms);
		if (ObjectStatus.IsInSavePackage(Obj, SaveContext.GetPackage()))
		{
			TryHarvestExportInternal(Obj, ObjectStatus);
		}
		else
		{
			TryHarvestImport(Obj, ObjectStatus);
		}
	}

	// Work that needs to be done per referencing export. This work only needs to be done if Obj is an import or
	// export in any realm.
	FHarvestScope ObjIncludedScope = EnterIncludedScope(Obj);
	if (!ObjIncludedScope.IsEmpty())
	{
		UObject* ResolvedObject = SaveContext.ResolveForSave(Obj, ObjectStatus);

		// Add a dependency from the current referencing export to Obj
		HarvestDependency(Obj, IsObjNative(ResolvedObject));

		// Validate the reference is allowed (this validation is a side-effect of EnterConditionalOptionalObjectScope)
		EnterConditionalOptionalObjectScope(Obj);
	}

	return *this;
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
FArchive& FPackageHarvester::operator<<(Verse::VCell*& Cell)
{
	if (!Cell)
	{
		return *this;
	}

	FExportingRealmsArray PreviouslyIncludedRealms;
	FExportingRealmsArray NewRealms;
	GetPreviouslyIncludedRealms(Cell, PreviouslyIncludedRealms, NewRealms);
	if (!NewRealms.IsEmpty())
	{
		FHarvestScope NewRealmsScope = EnterRealmsArrayScope(NewRealms);

		Verse::FRunningContext Context = Verse::FRunningContextPromise{};
		Verse::VPackage* VersePackage = Context.PackageForCell(Cell);
		if (!Cell->GetCppClassInfo()->SerializeIdentity || VersePackage == nullptr || VersePackage->GetUPackage() == SaveContext.GetPackage())
		{
			HarvestCellExport(Cell);
		}
		else
		{
			// Do not add imports in packages excluded from cooking to any realm
			if (FCoreUObjectDelegates::ShouldCookPackageForPlatform.IsBound())
			{
				if (!FCoreUObjectDelegates::ShouldCookPackageForPlatform.Execute(VersePackage->GetUPackage(), CookingTarget()))
				{
					return *this;
				}
			}

			HarvestCellImport(Cell);

			UPackage* Package = VersePackage->GetUPackage();
			*this << Package;
		}
	}

	FHarvestScope CellIncludedScope = EnterIncludedScope(Cell);
	if (!CellIncludedScope.IsEmpty())
	{
		CurrentExportDependencies.CellReferences.Add(Cell);
	}

	return *this;
}
#endif

FArchive& FPackageHarvester::operator<<(struct FWeakObjectPtr& Value)
{
	UObject* Object = Value.Get(true);

	// If the referenced object share the same outer as the referencer but aren't in the same package, we treat this weak object
	// reference as a hard reference, to make sure they end up in the import table. This guarantee that they can be referenced by objects
	// saved in other packages,  such as different external actors from the same world.
	const UObject* CurrentExport = CurrentExportDependencies.CurrentExport;

	// @todo FH: Should we really force weak import in cooked builds?
	if (IsCooking() || (Object && !Object->IsInPackage(SaveContext.GetPackage()) && (Object->GetOutermostObject() == CurrentExport->GetOutermostObject())))
	{
		*this << Object;
	}
	else
	{
		FArchiveUObject::SerializeWeakObjectPtr(*this, Value);
	}

	return *this;
}

FArchive& FPackageHarvester::operator<<(FLazyObjectPtr& LazyObjectPtr)
{
	// @todo FH: Does this really do anything as far as tagging goes?
	FUniqueObjectGuid ID;
	ID = LazyObjectPtr.GetUniqueID();
	return *this << ID;
}

FArchive& FPackageHarvester::operator<<(FSoftObjectPath& Value)
{
	using namespace UE::SavePackageUtilities;

	// We need to harvest NAME_None even if the path isn't valid
	Value.SerializePath(*this);
	// Add the soft object path to the realm's list. We need to map even invalid and uncollected soft object paths
	// so that they can be mapped to an index when serializing the exports
	{
		FSoftObjectStatus* Status = &SaveContext.FindOrAddSoftObjectStatus(Value);
		ForEachExportHarvestingRealm([this, Status](ESaveRealm HarvestingRealm)
			{
				Status->SetIncludedInRealm(HarvestingRealm, true);
			});
	}
	if (Value.IsValid())
	{
		FSoftObjectPathThreadContext& ThreadContext = FSoftObjectPathThreadContext::Get();
		FName ReferencingPackageName, ReferencingPropertyName;
		ESoftObjectPathCollectType CollectType = ESoftObjectPathCollectType::AlwaysCollect;
		ESoftObjectPathSerializeType SerializeType = ESoftObjectPathSerializeType::AlwaysSerialize;

		bool bRecordedRuntimeDependency = false;

		// Don't track as a soft reference to a package if this is a NeverCollect SoftObjectPath
		ThreadContext.GetSerializationOptions(ReferencingPackageName, ReferencingPropertyName, CollectType,
			SerializeType, this);
		if (UE::SoftObjectPath::IsCollectable(CollectType))
		{
#if WITH_EDITORONLY_DATA
			// Don't track as a used-in-game soft reference to a package if this is an EditorOnly SoftObjectPath
			// CollectType takes into account FSoftObjectPathSerializationScopes and
			// this->FArchiveState::IsEditorOnlyPropertyOnTheStack
			FHarvestScope EditorOnlyScope = EnterConditionalEditorOnlyScope(CollectType == ESoftObjectPathCollectType::EditorOnlyCollect);
#endif

			ForEachExportHarvestingRealm(
				[this, &Value, &bRecordedRuntimeDependency](ESaveRealm HarvestingRealm)
				{
#if WITH_EDITOR
					if (HarvestingRealm == ESaveRealm::Game && SaveContext.IsCooking())
					{
						bool bCurrentRealmRecordedRuntimeDependency = false;
						HarvestSoftObjectPathForCook(Value, bCurrentRealmRecordedRuntimeDependency);
						bRecordedRuntimeDependency |= bCurrentRealmRecordedRuntimeDependency;
					}
					else
#endif // WITH_EDITOR
					{
						FHarvestedRealm& Realm = SaveContext.GetHarvestedRealm(HarvestingRealm);
						FName PackageName = Value.GetLongPackageFName();
						Realm.GetNamesReferencedFromPackageHeader().Add(PackageName.GetDisplayIndex());
						Realm.GetSoftPackageReferenceList().Add(PackageName);
						bRecordedRuntimeDependency = true;
					}
				});
		}

		if (!bRecordedRuntimeDependency)
		{
			// Save the names of packages not recorded in the regular SoftPackageReferenceList in the UntrackedSoftPackageReferenceList.
			// When doing cook saves, redirections on untracked soft packages are added to build dependencies. This way 
			// when the redirection changes, a recook is triggered.
			ForEachExportHarvestingRealm([this, &Value](ESaveRealm HarvestingRealm)
			{
				SaveContext.GetHarvestedRealm(HarvestingRealm)
					.GetUntrackedSoftPackageReferenceList().Add(Value.GetLongPackageFName());
			});
		}
	}
	return *this;
}

#if WITH_EDITOR
void FPackageHarvester::HarvestSoftObjectPathForCook(const FSoftObjectPath& Value,
	bool& bOutRecordedRuntimeDependency)
{
	// We take special steps for harvesting SoftObjectPaths in the GameRealm when cooking.
	// 
	// Why do we need a special case for GameRealm when cooking?
	// The GameRealm is the one that is used to track which objects get cooked when cooking; the editor realm is not
	// used when cooking and the optional realm only creates optional extra data for each cooked package, it does not
	// inform the cooker what to cook. And no other realms exist currently beyond those three.
	// 
	// How are SoftObjectPaths handled differently from Hard imports?
	// Hard imports are already loaded, SoftObjectPaths are not necessarily loaded, and we do not want to have to load
	// them, to improve cook performance.
	// We have a contract for HardImports that improves usability, and we want to extend this as much as possible to
	// SoftObjectPaths. The contract is:
	// For each Import of an object that is not needed for cook on the target platform,
	// (1) Do not report a Content is Missing from Cook issue if the package of the target is not cooked
	// (2) Do not request that the package of the target be cooked
	// (3) Set the path in source package to nullptr, so that the runtime loader does not try to load it (which would
	//     waste time and possibly report errors).
	// Currently for soft object paths we only support (1), we may add support for (2) and (3) later.
	// 
	// We only partially support detection of objects that are not needed for cook on the target platform, because we
	// require that we can calculate NeedsCookForTargetPlatform et al per object class rather than per object, so that
	// we do not have to load the object. And classes can opt out of that requirement, by declaring
	// UCLASS(NeedsCookRequiresInstanceData).
	// 
	// For the classes that opt out, we conservatively keep the path non-nulled (3) and add the target to the cook (2),
	// but do not report a Content is Missing from Cook issue if the target package is suppressed from cooking (1).
	// 
	// For the classes that do not opt out, we do not report a Content is Missing from Cook issue if the target
	// package is suppressed from cooking (1), and in the future may implement (2) and (3) as well.

	using namespace UE::SavePackageUtilities;
	FSoftObjectStatus* TargetStatus = &SaveContext.FindOrAddSoftObjectStatus(Value);
	if (TargetStatus->bCookInclusionDataIsSet)
	{
		// No need to evaluate again; there is per-target-object work but no per-reference-to-target-object work
		// that we need to do for SoftObjectPaths
		bOutRecordedRuntimeDependency = TargetStatus->IsIncludedInRealm(ESaveRealm::Game);
		return;
	}

	if (!TargetStatus->bClassDataIsSet)
	{
		if (UObject* TargetObject = Value.ResolveObject(); TargetObject)
		{
			// The target object is already loaded, read Class from GetClass rather than package on disk.
			TargetStatus->ClassOfTarget = TargetObject->GetClass();
			TargetStatus->bClassDataIsSet = true;
		}
		else
		{
			// The target object is not loaded. Try to find its class from its package header on disk.
			UE::SavePackageUtilities::TryFindClassOfSoftPath(SaveContext, Value, TargetStatus);
			// Note that TargetStatus pointer may have changed, because we may have added other values to
			// to SaveContext's SoftObjectStatus map.
		}
	}

	if (!TargetStatus->ClassOfTarget)
	{
		// If we can't find the class, treat it conservatively as NeedsCook=true, and do not log a Content
		// is Missing from Cook issue about it.

		// We don't currently handle finding the class of SoftObjectPaths from generated packages, and we
		// do not need to report those for Content is Missing from Cook issues. Silently
		// treat those conservatively.
		if (!FPackageName::IsUnderGeneratedPackageSubPath(Value.GetLongPackageName()))
		{
			// For other packages, log a warning about them, because we can not robustly detect whether
			// their missing from cook is a problem. The occurrences of these cases can be indeterministic
			// depending on whether the object was previously loaded.
			UE_LOGF(LogSavePackage, Display,
				"SoftObjectPath possible Content is Missing from Cook Issue: when saving %ls, we can not identify the class of a SoftObjectPath it imports: %ls. "
				"We can not verify whether it is safe to exclude this SoftObjectPath from the cook. We are including it in the cook but suppressing Content is Missing from Cook messages for it.",
				*SaveContext.GetPackage()->GetName(), *Value.ToString());
		}

		TargetStatus->SetIncludedInRealm(ESaveRealm::Game, true);
		TargetStatus->bRequestCookOfTarget = true;
		TargetStatus->bReportToCookImportChecker = false;
	}
	else if (TargetStatus->ClassOfTarget->GetBoolMetaDataHierarchical(UE::Cook::MD_NeedsCookRequiresInstanceData))
	{
		// For a SoftObjectPath to a class that requires instance data, even if we have it loaded, we always mark
		// it conservatively as NeedsCook=true, and do not log a Content is Missing from Cook issue about it.
		// We ignore whether we have it loaded to avoid cook indeterminism. 
		TargetStatus->SetIncludedInRealm(ESaveRealm::Game, true);
		TargetStatus->bRequestCookOfTarget = true;
		TargetStatus->bReportToCookImportChecker = false;
	}
	else
	{
		// Call NeedsLoadForTargetPlatform et al on the Class's default object to decide whether
		// it NeedsCook.
		bool bNeedsCook = UE::SavePackageUtilities::ComputeNeedsCook_BaseCase(
				TargetStatus->ClassOfTarget->GetDefaultObject(), SaveContext.GetTargetCapabilities(),
				SaveContext.GetTargetPlatform());

		// Currently we do not support feature (3): "Set the path in source package to nullptr", we always keep the
		// path in the cooked package. TODO: Remove these requests from the cook by default, with a project setting to
		// opt out, after verifying that the nulling is permissible for all engine classes holding SoftObjectPaths.
		TargetStatus->SetIncludedInRealm(ESaveRealm::Game, true);
		// Currently we do not support feature (2): "Do not request that the package of the target be cooked", we
		// always request the cook. TODO: Remove these requests from the cook by default, with a project setting to
		// opt out.
		TargetStatus->bRequestCookOfTarget = true;
		// We support feature (1): "Suppress Content is Missing from Cook reports" for objects that do not NeedCook.
		TargetStatus->bReportToCookImportChecker = bNeedsCook;
	}
	TargetStatus->bCookInclusionDataIsSet = true;

	// We don't support changing bIncludedInRealm yet; it must always be true for SoftObjectPath stored in the package.
	// We would need to change the reader of bIncludedInRealm in BuildLinker to allow setting it to false, and remove
	// the forced set to true in operator<<(FSoftObjectPath& Value)
	check(TargetStatus->IsIncludedInRealm(ESaveRealm::Game));

	// Make the soft path's target class a Save build dependency so that changing the class's cook
	// behavior (the predicates ComputeNeedsCook derives its verdict from, or its instance-data requirement)
	// and bumping the class's schema retriggers a recook of this package, mirroring the hard-reference handling in
	// FSaveContext::ResolveForSave.
	if (TargetStatus->ClassOfTarget)
	{
		FObjectSaveContextData& ObjectSaveContext = SaveContext.GetObjectSaveContext();
		TArray<UE::Cook::FCookDependency>& SaveDependencies =
			ObjectSaveContext.BuildResultDependencies.FindOrAdd(UE::Cook::BuildResult::NAME_Save);
		SaveDependencies.Add(UE::Cook::FCookDependency::NativeClass(TargetStatus->ClassOfTarget));
	}

	bool bIncludedInRealm = TargetStatus->IsIncludedInRealm(ESaveRealm::Game);
	if (bIncludedInRealm)
	{
		FHarvestedRealm& Realm = SaveContext.GetHarvestedRealm(ESaveRealm::Game);
		FName PackageName = Value.GetLongPackageFName();
		Realm.GetNamesReferencedFromPackageHeader().Add(PackageName.GetDisplayIndex());
		Realm.GetSoftPackageReferenceList().Add(PackageName);
	}
	bOutRecordedRuntimeDependency = bIncludedInRealm;
}
#endif // WITH_EDITOR

FArchive& FPackageHarvester::operator<<(FName& Name)
{
	HarvestExportDataName(Name);
	return *this;
}

bool FPackageHarvester::ShouldSkipProperty(const FProperty* InProperty) const
{
	const TSet<FProperty*>* Props = TransientPropertyOverrides.Find(CurrentExportDependencies.CurrentExport);
	if (Props && Props->Contains(InProperty))
	{
		return true;
	}
	return false;
}

void FPackageHarvester::ResolveOverrides()
{
	for (auto& PairObjectOverrides : SaveContext.GetObjectSaveContext().SaveOverrides)
	{
		TSet<FProperty*> Props;
		for (const FPropertySaveOverride& Override : PairObjectOverrides.Value.PropOverrides)
		{
			if (FProperty* Prop = Override.bMarkTransient ? CastField<FProperty>(Override.PropertyPath.GetTyped(FProperty::StaticClass())) : nullptr)
			{
				FProperty* InnerProp = Prop;
				if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
				{
					InnerProp = ArrayProp->Inner;
					checkf(InnerProp, TEXT("Missing InnerProp for ArrayProperty.Name: %s, Type: %s. Package: %s"), *Prop->GetName(), *Prop->GetClass()->GetName(), *GetNameSafe(SaveContext.GetPackage()));
				}

				// Harvest the name of the property, since it is only made transient for the purpose of the package harvest, it will be needed for the LinkerSave
				HarvestExportDataName(Prop->GetFName());

				Props.Add(Prop);

				if (Prop != InnerProp)
				{
					if (Prop->GetFName() != InnerProp->GetFName())
					{
						// Harvest the name of the inner property as well, since it is only made transient for the purpose of the package harvest, it will be needed for the LinkerSave
						HarvestExportDataName(InnerProp->GetFName());
					}

					Props.Add(InnerProp);
				}
			}
		}
		if (!Props.IsEmpty())
		{
			TransientPropertyOverrides.Add(PairObjectOverrides.Key, MoveTemp(Props));
		}
		if (!PairObjectOverrides.Key->HasAnyFlags(RF_Transient) && PairObjectOverrides.Value.bForceTransient)
		{
			SaveContext.GetCachedObjectStatus(PairObjectOverrides.Key).bSaveOverrideForcedTransient = true;
		}
	}
}

TMap<UObject*, TSet<FProperty*>> FPackageHarvester::ReleaseTransientPropertyOverrides()
{
	return MoveTemp(TransientPropertyOverrides);
}

void FPackageHarvester::HarvestDependency(TObjectPtr<UObject> InObj, bool bIsNative)
{
	if (CurrentExportDependencies.ProcessImportDepth > 0 || // Skip if we are processing a transitive import found inside ProcessImport
		CurrentExportDependencies.bIgnoreDependencies || // Skip in stack-specific cases that put FIgnoreDependenciesScope on the stack
		(InObj.GetOuter() == nullptr && InObj.GetClass()->GetFName() == NAME_Package)) // Skip if object is a package
	{
		return;
	}

	if (CurrentExportDependencies.CurrentExport)
	{
		if (bIsNative)
		{
			CurrentExportDependencies.NativeObjectReferences.Add(InObj);
		}
		else
		{
			CurrentExportDependencies.ObjectReferences.Add(InObj);
		}
	}
	else if (CurrentExportDependencies.CurrentCellExport)
	{
		CurrentExportDependencies.ObjectReferences.Add(InObj);
	}
}

bool FPackageHarvester::CurrentExportHasDependency(TObjectPtr<UObject> InObj, ESaveRealm HarvestingRealm) const
{
	FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
	return RealmData.GetObjectDependencies().Contains(InObj) || RealmData.GetNativeObjectDependencies().Contains(InObj);
}

void FPackageHarvester::HarvestExportDataName(FName Name)
{
	ForEachExportHarvestingRealm([this, Name](ESaveRealm HarvestingRealm)
		{
			SaveContext.GetHarvestedRealm(HarvestingRealm).GetNamesReferencedFromExportData().Add(Name.GetDisplayIndex());
		});
}

void FPackageHarvester::HarvestPackageHeaderName(FName Name)
{
	ForEachExportHarvestingRealm([this, Name](ESaveRealm HarvestingRealm)
		{
			SaveContext.GetHarvestedRealm(HarvestingRealm).GetNamesReferencedFromPackageHeader().Add(Name.GetDisplayIndex());
		});
}

void FPackageHarvester::HarvestSearchableName(TObjectPtr<UObject> TypeObject, FName Name)
{
	// Searchable names are only ever saved into the editor scope, so don't harvest the type object for game saves
	FHarvestScope EditorOnlyScope = EnterConditionalEditorOnlyScope(true);
	
	// Make sure the object is tracked as a dependency
	bool bAlreadyTrackedInAllHarvestingRealms = true;
	ForEachExportHarvestingRealm([this, &bAlreadyTrackedInAllHarvestingRealms, TypeObject](ESaveRealm HarvestingRealm)
		{
			bAlreadyTrackedInAllHarvestingRealms &= CurrentExportHasDependency(TypeObject, HarvestingRealm);
		});
	if (!bAlreadyTrackedInAllHarvestingRealms)
	{
		(*this) << TypeObject;
	}

	HarvestPackageHeaderName(Name);
	ForEachExportHarvestingRealm([this, TypeObject, Name](ESaveRealm HarvestingRealm)
		{
			FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
			RealmData.GetSearchableNamesObjectMap().FindOrAdd(TypeObject).AddUnique(Name);
		});
}

void FPackageHarvester::HarvestExport(UObject* InObject, UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	bool bFromOptionalRef = CurrentExportDependencies.CurrentExport &&
		CurrentExportDependencies.CurrentExport->GetClass()->HasAnyClassFlags(CLASS_Optional);
	FTaggedExport TaggedExport(InObject, !DoesObjectNeedLoadForEditorGame(InObject), bFromOptionalRef);

	ForEachExportHarvestingRealm([this, &TaggedExport, InObject, &ObjectStatus](ESaveRealm HarvestingRealm)
		{
			FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
			RealmData.AddExport(TaggedExport);
			RealmData.GetNamesReferencedFromPackageHeader().Add(InObject->GetFName().GetDisplayIndex());
			SetInstigatorFromProcessingStack(ObjectStatus, HarvestingRealm);
		});
	ExportsToProcess.Enqueue({ InObject, nullptr, CurrentExportHarvestingRealms });
}

void FPackageHarvester::HarvestImport(TObjectPtr<UObject> InObject, UE::SavePackageUtilities::FObjectStatus& ObjectStatus)
{
	ForEachExportHarvestingRealm([this, InObject, &ObjectStatus](ESaveRealm HarvestingRealm)
		{
			SaveContext.GetHarvestedRealm(HarvestingRealm).AddImport(InObject);
			if (CurrentExportDependencies.ProcessImportDepth == 0)
			{
				SaveContext.GetHarvestedRealm(HarvestingRealm).AddDirectImport(InObject);
			}
			SetInstigatorFromProcessingStack(ObjectStatus, HarvestingRealm);
		});
}

void FPackageHarvester::SetInstigatorFromProcessingStack(UE::SavePackageUtilities::FObjectStatus& ObjectStatus,
	ESaveRealm HarvestingRealm)
{
	using namespace UE::SavePackageUtilities;

	FRealmInstigator& Instigator = ObjectStatus.RealmInstigator[(uint32)HarvestingRealm];
	if (Instigator.Object)
	{
		return;
	}

	Instigator.Property = nullptr;
	if (CurrentExportDependencies.CurrentExport)
	{
		Instigator.Object = CurrentExportDependencies.CurrentExport;
		const FArchiveSerializedPropertyChain* PropertyChain = GetSerializedPropertyChain();
		if (PropertyChain && PropertyChain->GetNumProperties() > 0)
		{
			Instigator.Property = PropertyChain->GetPropertyFromRoot(0);
		}
	}
	else
	{
		Instigator.Object = SaveContext.GetPackage();
	}
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void FPackageHarvester::HarvestCellExport(Verse::VCell* InCell)
{
	ForEachExportHarvestingRealm([this, InCell](ESaveRealm HarvestingRealm)
		{
			FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
			RealmData.AddCellExport(InCell);

			FName CppTypeInfo(InCell->GetCppClassInfo()->Name);
			RealmData.GetNamesReferencedFromPackageHeader().Add(CppTypeInfo.GetDisplayIndex());
		});
	ExportsToProcess.Enqueue({ nullptr, InCell, CurrentExportHarvestingRealms });
}

void FPackageHarvester::HarvestCellImport(Verse::VCell* InCell)
{
	ForEachExportHarvestingRealm([this, InCell](ESaveRealm HarvestingRealm)
		{
			SaveContext.GetHarvestedRealm(HarvestingRealm).AddCellImport(InCell);
		});
}
#endif

#if WITH_EDITORONLY_DATA
// Harvests the names of an import Struct object's super type hierarchy (used in: FImportTypeHierarchy).
void FPackageHarvester::HarvestImportTypeHierarchyNames(const UObject* Import)
{
	const UStruct* Struct = Cast<UStruct>(Import);
	if (Struct)
	{
		// Harvest names for types that can be used to create placeholders with, or types from an export with RF_HasDynamicImports
		// See comment in SavePackage2.cpp.
		bool bRequiresNames = UE::CanCreatePropertyBagPlaceholderForType(Struct->GetClass(), Struct) ||
			(CurrentExportDependencies.CurrentExport && CurrentExportDependencies.CurrentExport->HasAnyFlags(RF_HasDynamicImports));
		if (bRequiresNames)
		{
			const UStruct* SuperStruct = Struct->GetSuperStruct();

			while (SuperStruct && (SuperStruct != UObject::StaticClass()))
			{
				const UClass* SuperStructClass = SuperStruct->GetClass();
				const UPackage* SuperStructPackage = SuperStruct->GetPackage();

				FName TypeName = SuperStruct->GetFName();
				FName PackageName = SuperStructPackage ? SuperStructPackage->GetFName() : NAME_None;

				// This is the Class of the Struct, possible values are "Class", "VerseClass", "BlueprintGeneratedClass", "UserDefinedStruct", etc.
				// We need to know the class of the Struct so we can create a placeholder type for it, when it is not available anymore (e.g., the type
				// was removed).
				FName ClassName = SuperStructClass ? SuperStructClass->GetFName() : NAME_None;
				FName ClassPackageName = (SuperStructClass && SuperStructClass->GetPackage()) ? SuperStructClass->GetPackage()->GetFName() : NAME_None;

				HarvestPackageHeaderName(TypeName);
				HarvestPackageHeaderName(PackageName);
				HarvestPackageHeaderName(ClassName);
				HarvestPackageHeaderName(ClassPackageName);

				SuperStruct = SuperStruct->GetSuperStruct();
			}
		}
	}
}
#endif

void FPackageHarvester::AppendCurrentExportDependencies()
{
	check(CurrentExportDependencies.CurrentExport || CurrentExportDependencies.CurrentCellExport);
	if (CurrentExportDependencies.CurrentExport)
	{
		ForEachExportHarvestingRealm([this](ESaveRealm HarvestingRealm)
			{
				FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
				RealmData.GetObjectDependencies().Add(CurrentExportDependencies.CurrentExport,
					MoveTemp(CurrentExportDependencies.ObjectReferences));
				RealmData.GetNativeObjectDependencies().Add(CurrentExportDependencies.CurrentExport,
					MoveTemp(CurrentExportDependencies.NativeObjectReferences));
				RealmData.GetCellDependencies().Add(CurrentExportDependencies.CurrentExport,
					MoveTemp(CurrentExportDependencies.CellReferences));
			});
		CurrentExportDependencies.CurrentExport = nullptr;
	}
	else if (CurrentExportDependencies.CurrentCellExport)
	{
		ForEachExportHarvestingRealm([this](ESaveRealm HarvestingRealm)
			{
				FHarvestedRealm& RealmData = SaveContext.GetHarvestedRealm(HarvestingRealm);
				RealmData.GetCellObjectDependencies().Add(CurrentExportDependencies.CurrentCellExport,
					MoveTemp(CurrentExportDependencies.ObjectReferences));
				RealmData.GetCellCellDependencies().Add(CurrentExportDependencies.CurrentCellExport,
					MoveTemp(CurrentExportDependencies.CellReferences));
			});
		CurrentExportDependencies.CurrentCellExport = nullptr;
	}
}

FString FPackageHarvester::GetUnsaveableReason(UObject* Required, ESaveRealm RealmInWhichItIsUnsaveable)
{
	TObjectPtr<UObject> Culprit;
	FString Reason;
	ESaveableStatus Status = GetSaveableStatusForRealm(Required, RealmInWhichItIsUnsaveable, Culprit, Reason);
	if (Status != ESaveableStatus::Success)
	{
		return FString::Printf(TEXT("It %s."), *Reason);
	}

	bool bShouldBeExport = Required->IsInPackage(SaveContext.GetPackage());
	if (bShouldBeExport)
	{
		return FString(TEXTVIEW("It should be an export but was excluded for an unknown reason."));
	}
	else
	{
		return FString(TEXTVIEW("It should be an import but was excluded for an unknown reason."));

	}
}

ESaveableStatus FPackageHarvester::GetSaveableStatusForRealm(UObject* Obj, ESaveRealm RealmInWhichItIsUnsaveable,
	TObjectPtr<UObject>& OutCulprit, FString& OutReason)
{
	// Copy some of the code from operator<<(UObject*), TryHarvestExport, TryHarvestImport to find out why the Required object was not included
	if (!Obj || Obj->GetOutermost()->GetFName() == GLongCoreUObjectPackageName)
	{
		// No object or in CoreUObject, it is saveable
		return ESaveableStatus::Success;
	}

	UE::SavePackageUtilities::FObjectStatus& ObjectStatus = SaveContext.GetCachedObjectStatus(Obj);
	SaveContext.UpdateSaveableStatus(Obj, ObjectStatus);
	if (ObjectStatus.SaveableStatus != ESaveableStatus::Success)
	{
		if (ObjectStatus.SaveableStatus == ESaveableStatus::OuterUnsaveable)
		{
			check(ObjectStatus.SaveableStatusCulprit != nullptr &&
				ObjectStatus.SaveableStatusCulpritStatus != ESaveableStatus::Success);
			OutCulprit = ObjectStatus.SaveableStatusCulprit;
			OutReason = FString::Printf(TEXT("has outer %s which %s"), *OutCulprit.GetPathName(),
				LexToString(ObjectStatus.SaveableStatusCulpritStatus));
		}
		else
		{
			OutCulprit = Obj;
			OutReason = LexToString(ObjectStatus.SaveableStatus);
		}
		return ObjectStatus.SaveableStatus;
	}

	const ITargetPlatform* TargetPlatform = SaveContext.GetTargetPlatform();
	if (!SaveContext.RealmIncludesObject_BaseCase(RealmInWhichItIsUnsaveable, Obj))
	{
		OutCulprit = Obj;
		OutReason = FString::Printf(TEXT("returned false for RealmIncludesObject_BaseCase: The object's native class flags marked it unsaveable. ")
			TEXT("IsEditorOnly=%u, NeedsLoadForClient=%u, NeedsLoadForServer=%u, NeedsLoadForTargetPlatform=%u, TargetPlatform->AllowObject=%u."),
			(uint32)Obj->IsEditorOnly(), (uint32)Obj->NeedsLoadForClient(), (uint32)Obj->NeedsLoadForServer(),
#if WITH_ENGINE
			(uint32)(TargetPlatform ? Obj->NeedsLoadForTargetPlatform(TargetPlatform) : true),
			(uint32)(TargetPlatform ? TargetPlatform->AllowObject(Obj) : true)
#else
			1U,
			1U
#endif
		);
		return ESaveableStatus::ExcludedByPlatform;
	}

	// If the object outer is excluded, the object must be excluded too.
	UObject* ObjOuter = Obj->GetOuter();
	FString RecursiveReason;
	ESaveableStatus RecursiveStatus;
	if (ObjOuter)
	{
		RecursiveStatus = GetSaveableStatusForRealm(ObjOuter, RealmInWhichItIsUnsaveable, OutCulprit, RecursiveReason);
		if (RecursiveStatus != ESaveableStatus::Success)
		{
			check(OutCulprit);
			if (RecursiveStatus == ESaveableStatus::OuterUnsaveable)
			{
				OutReason = MoveTemp(RecursiveReason);
			}
			else
			{
				OutReason = FString::Printf(TEXT("has outer %s which %s"), *OutCulprit->GetPathName(), *RecursiveReason);
			}
			return ESaveableStatus::OuterUnsaveable;
		}
	}

	// If the object class is excluded, the object must be excluded too.
	UClass* ObjClass = Obj->GetClass();
	if (ObjClass)
	{
		RecursiveStatus = GetSaveableStatusForRealm(ObjClass, RealmInWhichItIsUnsaveable, OutCulprit, RecursiveReason);
		if (RecursiveStatus != ESaveableStatus::Success)
		{
			OutCulprit = ObjClass;
			OutReason = FString::Printf(TEXT("has class %s which %s"), *ObjClass->GetPathName(), *RecursiveReason);
			return ESaveableStatus::ClassUnsaveable;
		}
	}

	// If this is a struct and the parent struct is excluded, then this class is excluded too.
	UStruct* ThisStruct = Cast<UStruct>(Obj);
	UObject* SuperStruct = ThisStruct ? ThisStruct->GetSuperStruct() : nullptr;
	if (SuperStruct)
	{
		RecursiveStatus = GetSaveableStatusForRealm(SuperStruct, RealmInWhichItIsUnsaveable, OutCulprit, RecursiveReason);
		if (RecursiveStatus != ESaveableStatus::Success)
		{
			OutCulprit = SuperStruct;
			OutReason = FString::Printf(TEXT("has superclass %s which %s"), *SuperStruct->GetPathName(), *RecursiveReason);
			return ESaveableStatus::ClassUnsaveable;
		}
	}

	// If the object archetype is excluded, then this object is excluded too.
	UObject* Archetype = Obj->GetArchetype();
	if (Archetype)
	{
		RecursiveStatus = GetSaveableStatusForRealm(Archetype, RealmInWhichItIsUnsaveable, OutCulprit, RecursiveReason);
		if (RecursiveStatus != ESaveableStatus::Success)
		{
			OutCulprit = Archetype;
			OutReason = FString::Printf(TEXT("has archetype %s which %s"), *Archetype->GetPathName(), *RecursiveReason);
			return ESaveableStatus::ClassUnsaveable;
		}
	}

	bool bShouldBeExport = Obj->IsInPackage(SaveContext.GetPackage());
	if (!bShouldBeExport)
	{
		// Imports additionally can be excluded if their package is excluded for the platform
		bool bExcludePackageFromCook = FCoreUObjectDelegates::ShouldCookPackageForPlatform.IsBound() ?
			!FCoreUObjectDelegates::ShouldCookPackageForPlatform.Execute(Obj->GetOutermost(), CookingTarget()) : false;
		if (bExcludePackageFromCook)
		{
			OutCulprit = Obj;
			OutReason = FString::Printf(TEXT("is in package %s which is excluded from the cook by FCoreUObjectDelegates::ShouldCookPackageForPlatform."),
				*Obj->GetOutermost()->GetName());
			return ESaveableStatus::ExcludedByPlatform;
		}
	}

	return ESaveableStatus::Success;
}
