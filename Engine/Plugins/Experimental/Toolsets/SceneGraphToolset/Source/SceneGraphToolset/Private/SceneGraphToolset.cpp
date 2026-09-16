// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphToolset.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Component.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/VersePath.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEntity.h"
#include "Materials/MaterialInterface.h"
#include "MeshEntityComponent.h"
#include "Misc/PackageName.h"
#include "Misc/StringOutputDevice.h"
#include "ReplicationEntityComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "SceneGraphToolsetTestTypes.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphToolset)

DEFINE_LOG_CATEGORY_STATIC(LogSceneGraphToolset, Log, All);

namespace UE::SceneGraphToolset::Private
{
	static void BeginCoverage(FSceneGraphCoverage& Coverage, FString Scope, TArray<FString> IncludedData)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Complete;
		Coverage.Reasons.Reset();
		Coverage.Scope = MoveTemp(Scope);
		Coverage.IncludedData = MoveTemp(IncludedData);
	}

	static void MarkIncomplete(FSceneGraphCoverage& Coverage, const FString& Reason)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Partial;
		Coverage.Reasons.AddUnique(Reason);
	}

	static void MarkUnavailable(FSceneGraphCoverage& Coverage, const TCHAR* Reason)
	{
		Coverage.Status = ESceneGraphCoverageStatus::Unavailable;
		Coverage.Reasons.AddUnique(Reason);
	}

	static void MergeCoverage(FSceneGraphCoverage& Coverage, const FSceneGraphCoverage& Other)
	{
		for (const FString& Reason : Other.Reasons)
		{
			MarkIncomplete(Coverage, Reason);
		}
	}

	static void IncludeOptionalData(FSceneGraphCoverage& Coverage, bool bProperties, bool bOverrides, bool bSubobjects)
	{
		if (bProperties)
		{
			Coverage.IncludedData.Add(TEXT("Properties"));
		}
		if (bOverrides)
		{
			Coverage.IncludedData.Add(TEXT("Overrides"));
		}
		if (bSubobjects)
		{
			Coverage.IncludedData.Add(TEXT("Subobjects"));
		}
	}

	// Log unconditionally as well: RaiseScriptError is silent without a script frame, which is the case when a tool is
	// called from C++ or a test rather than through the registry.
	static void RaiseError(const FString& Message)
	{
		UE_LOGF(LogSceneGraphToolset, Error, "%ls", *Message);
		UKismetSystemLibrary::RaiseScriptError(Message);
	}

	/**
	 * Every tool reads live UObject and Scene Graph state (GetGlobalFTransform ensures the game thread itself), so a call
	 * from any other thread is answered with an unavailable report instead of racing the editor.
	 */
	static bool RequireGameThread(FSceneGraphCoverage& Coverage, const TCHAR* InToolName)
	{
		if (IsInGameThread())
		{
			return true;
		}
		MarkUnavailable(Coverage, TEXT("InvalidRequest"));
		RaiseError(FString::Printf(TEXT("%s requires the editor game thread."), InToolName));
		return false;
	}

	static const TCHAR* OverriddenStateToString(const EOverriddenState State)
	{
		switch (State)
		{
		case EOverriddenState::NoOverrides: return TEXT("NoOverrides");
		case EOverriddenState::HasOverrides: return TEXT("HasOverrides");
		case EOverriddenState::AllOverridden: return TEXT("AllOverridden");
		case EOverriddenState::SubObjectsHasOverrides: return TEXT("SubObjectsHasOverrides");
		case EOverriddenState::Added: return TEXT("Added");
		}

		return TEXT("Unknown");
	}

	static const TCHAR* OverriddenOperationToString(const EOverriddenPropertyOperation Operation)
	{
		switch (Operation)
		{
		case EOverriddenPropertyOperation::None: return TEXT("None");
		case EOverriddenPropertyOperation::Modified: return TEXT("Modified");
		case EOverriddenPropertyOperation::Replace: return TEXT("Replace");
		case EOverriddenPropertyOperation::Add: return TEXT("Add");
		case EOverriddenPropertyOperation::Remove: return TEXT("Remove");
		case EOverriddenPropertyOperation::SubObjectsShadowing: return TEXT("SubObjectsShadowing");
		case EOverriddenPropertyOperation::Externalized: return TEXT("Externalized");
		}

		return TEXT("Unknown");
	}

	static const FOverriddenPropertySet* GetUsableOverrides(const UObject* Object)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		return Object && Manager && Manager->IsEnabled(Object) ? Manager->GetOverriddenProperties(Object) : nullptr;
	}

	static FString GetRootOverrideOperation(const UObject* Object)
	{
		const FOverriddenPropertySet* Set = GetUsableOverrides(Object);
		return Set ? OverriddenOperationToString(Set->GetRootOverriddenPropertyNode().GetOperation()) : TEXT("NotTracked");
	}

	static EOverriddenPropertyOperation GetPropertyOverrideOperation(const FOverriddenPropertySet& Set, const FProperty* Property)
	{
		const FPropertyVisitorPath Path{FPropertyVisitorInfo(Property)};
		return Set.GetOverriddenPropertyOperation(Path.GetRootIterator());
	}

	static FString GetAccessSpecifierString(const UObject* Object)
	{
		const UPackage* Package = Object ? Object->GetPackage() : nullptr;
		return Package ? AssetAccessSpecifierAsText(Package->GetAssetAccessSpecifier()).ToString() : FString();
	}

	/**
	 * The segment one node contributes to a readable property path. A node ID is not a path: for a property it is the
	 * property name followed by the type-name nodes (FOverriddenPropertyNodeID's FProperty constructor), and for an
	 * array element or an object map key it is "ID_<index>" with the object itself kept alongside. Take the property
	 * name for the first and the object's name for the second.
	 */
	static FString GetOverrideNodeSegment(const FOverriddenPropertyNodeID& InNodeID)
	{
		if (const UObject* Object = InNodeID.GetObject())
		{
			return Object->GetName();
		}

		const TArray<FName>& Names = InNodeID.GetPath().GetNames();
		return Names.IsEmpty() ? FString() : Names[0].ToString();
	}

	/**
	 * Every node under InNode that records an operation, in tree order, each with the path from the object's root.
	 * Sub-nodes are keyed by their own ID alone and never by the parent's, so the ancestor chain has to be carried down
	 * for a path to exist at all.
	 *
	 * A node whose operation only says "something below me changed" is still listed -- it names the property a reader
	 * would open -- but is marked bIntermediate, so a count of overridden properties does not charge one changed leaf
	 * to every ancestor above it.
	 */
	static void CollectOverrideNodes(const FOverriddenPropertyNode& InNode, const FString& InOwner, const FString& InPrefix,
		TArray<FSceneGraphOverrideEntry>& OutEntries)
	{
		for (const FOverriddenPropertyNode& SubNode : InNode.GetSubPropertyNodes())
		{
			const FString Segment = GetOverrideNodeSegment(SubNode.GetNodeID());
			const FString Path = InPrefix.IsEmpty() ? Segment : InPrefix + TEXT(".") + Segment;

			int32 EntryIndex = INDEX_NONE;
			if (SubNode.GetOperation() != EOverriddenPropertyOperation::None)
			{
				EntryIndex = OutEntries.Num();

				FSceneGraphOverrideEntry& Entry = OutEntries.AddDefaulted_GetRef();
				Entry.Owner = InOwner;
				Entry.PropertyPath = Path;
				Entry.Operation = OverriddenOperationToString(SubNode.GetOperation());
			}

			CollectOverrideNodes(SubNode, InOwner, Path, OutEntries);

			// Anything the recursion added sits below this node, which makes this node an ancestor of a change rather
			// than the change itself. Index rather than reference: the recursion reallocates OutEntries.
			if (EntryIndex != INDEX_NONE)
			{
				OutEntries[EntryIndex].bIntermediate = OutEntries.Num() > EntryIndex + 1;
			}
		}
	}

	/** Overrides that name a property that actually changed, i.e. not the ancestors recorded on the way down to one */
	static int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries)
	{
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : InEntries)
		{
			Count += Entry.bIntermediate ? 0 : 1;
		}

		return Count;
	}

	/**
	 * Summary state for the object and the overrides recorded on it. Objects that do not use overridable serialization
	 * report NotOverridable.
	 *
	 * Overrides are collected even when the caller did not request the lists, so leaf-operation counts stay available.
	 * The caller drops the list afterwards. Per-property effective operations are queried separately, including root Replace.
	 */
	static void DescribeOverrides(UObject* InObject, const FString& InOwner, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		if (Manager == nullptr || InObject == nullptr || Manager->IsEnabled(InObject) == false)
		{
			OutState = TEXT("NotOverridable");
			return;
		}

		OutState = OverriddenStateToString(Manager->GetOverriddenState(InObject));

		if (const FOverriddenPropertySet* OverriddenProperties = Manager->GetOverriddenProperties(InObject))
		{
			const int32 Begin = OutEntries.Num();
			CollectOverrideNodes(OverriddenProperties->GetRootOverriddenPropertyNode(), InOwner, FString(), OutEntries);
			for (int32 Index = Begin; Index < OutEntries.Num(); ++Index)
			{
				FSceneGraphOverrideEntry& Entry = OutEntries[Index];
				if (!Entry.PropertyPath.Split(TEXT("."), &Entry.TopLevelProperty, nullptr))
				{
					Entry.TopLevelProperty = Entry.PropertyPath;
				}
				if (const FProperty* Property = InObject->GetClass()->FindPropertyByName(FName(*Entry.TopLevelProperty)))
				{
					Entry.bTopLevelPropertyResolved = true;
					Entry.bTopLevelTransient = Property->HasAnyPropertyFlags(CPF_Transient);
					Entry.bTopLevelDuplicateTransient = Property->HasAnyPropertyFlags(CPF_DuplicateTransient);
					Entry.bTopLevelSkipSerialization = Property->HasAnyPropertyFlags(CPF_SkipSerialization);
					Entry.bTopLevelAlwaysOverridden = Property->HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden);
				}
			}
		}
	}

	/**
	 * The prefab whose default object owns InEntity's archetype, and whether the archetype is that default object
	 * itself. This is most of what tells inheritance apart from nesting:
	 *
	 *   - an entity authored in the prefab is archetyped to a native class default object -> no prefab;
	 *   - an entity inherited from a base prefab is archetyped to the matching entity inside the base's default
	 *     object -> the base prefab, archetype is not a CDO;
	 *   - the root of a nested instance is archetyped to the nested prefab's default object -> that prefab, archetype
	 *     is a CDO;
	 *   - an entity inside a nested instance is archetyped to an entity inside the nested prefab's default object ->
	 *     that prefab, archetype is not a CDO.
	 *
	 * Only most, because the second and fourth cases coincide whenever a prefab both derives from another and places an
	 * instance of it: same prefab, same non-CDO archetype. The walk settles that pair from ancestry instead; the flag
	 * still separates the first and third, which ancestry cannot.
	 *
	 * UE::SceneGraphUtil::GetPrefab cannot answer any of this: it walks up the parent chain when the archetype chain
	 * yields nothing, so for an inherited entity it reports the derived prefab, not the base.
	 */
	static UEntityPrefab* FindArchetypeOwningPrefab(const verse::entity* InEntity, bool& bOutArchetypeIsDefaultObject)
	{
		bOutArchetypeIsDefaultObject = false;

		const UObject* Archetype = InEntity ? InEntity->GetArchetype() : nullptr;
		if (Archetype == nullptr)
		{
			return nullptr;
		}

		const UObject* DefaultObject = Archetype;
		while (DefaultObject != nullptr && DefaultObject->HasAnyFlags(RF_ClassDefaultObject) == false)
		{
			DefaultObject = DefaultObject->GetOuter();
		}

		if (DefaultObject == nullptr)
		{
			return nullptr;
		}

		bOutArchetypeIsDefaultObject = (DefaultObject == Archetype);

		const UClass* DefaultObjectClass = DefaultObject->GetClass();
		return DefaultObjectClass ? Cast<UEntityPrefab>(DefaultObjectClass->ClassGeneratedBy) : nullptr;
	}

	static FString GetVersePathString(const UEntityPrefab* InPrefab)
	{
		const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(InPrefab));
		return AssetData.IsValid() ? AssetData.GetVersePath().ToString() : FString();
	}

	/** Base prefabs of InPrefab, nearest first, stopping at the first native class. */
	static void BuildParentChain(const UEntityPrefab* InPrefab, TArray<FSceneGraphPrefabChainLink>& OutChain,
		TSet<const UEntityPrefab*>& OutChainSet, FString& OutNativeBaseClassName)
	{
		OutChain.Reset();
		OutChainSet.Reset();
		OutNativeBaseClassName.Reset();

		const UClass* Class = InPrefab ? InPrefab->GeneratedClass.Get() : nullptr;
		if (Class == nullptr)
		{
			return;
		}

		for (const UClass* Super = Class->GetSuperClass(); Super != nullptr; Super = Super->GetSuperClass())
		{
			const UEntityPrefab* BasePrefab = Cast<UEntityPrefab>(Super->ClassGeneratedBy);
			if (BasePrefab == nullptr)
			{
				// First class not generated by a prefab is the native base; nothing above it can be a prefab either
				OutNativeBaseClassName = Super->GetName();
				break;
			}

			FSceneGraphPrefabChainLink& Link = OutChain.AddDefaulted_GetRef();
			Link.PrefabPath = BasePrefab->GetPathName();
			Link.GeneratedClassName = Super->GetName();
			Link.PackageName = GetNameSafe(BasePrefab->GetPackage());
			Link.AccessSpecifier = GetAccessSpecifierString(BasePrefab);
			Link.VersePath = GetVersePathString(BasePrefab);

			OutChainSet.Add(BasePrefab);
		}
	}

	/**
	 * The specifier text Verse sees, built the way the asset-reflection digest builds it
	 * (EntityFrameworkAssetTypes.cpp, FormatAccessSpecifier -- static there, so mirrored here): the level keyword in
	 * angle brackets, and for scoped the module paths sorted so the text is stable across runs.
	 */
	/** The keyword FormatAccessSpecifier emits for a level, or null for a level added after this table was written. */
	static const TCHAR* GetVerseAccessLevelKeyword(const EVerseAccessLevel InLevel)
	{
		switch (InLevel)
		{
		case EVerseAccessLevel::Public: return TEXT("public");
		case EVerseAccessLevel::Internal: return TEXT("internal");
		case EVerseAccessLevel::Protected: return TEXT("protected");
		case EVerseAccessLevel::Private: return TEXT("private");
		case EVerseAccessLevel::Scoped: return TEXT("scoped");
		case EVerseAccessLevel::EpicInternal: return TEXT("epic_internal");
		default: return nullptr;
		}
	}

	static FSceneGraphVerseAccess DescribeVerseAccess(const FVerseAccessSpecifier& InSpec)
	{
		FSceneGraphVerseAccess Access;

		if (InSpec.GetAccess().IsSet() == false)
		{
			return Access;
		}

		const EVerseAccessLevel Level = InSpec.GetAccess().GetValue();

		Access.bSet = true;
		// Same keyword table as the digest, so the text matches what Verse compiles against by construction. The enum's
		// UMETA display names happen to be the same keywords; they are only the fallback for a level this table predates.
		const TCHAR* Keyword = GetVerseAccessLevelKeyword(Level);
		Access.Level = Keyword ? FString(Keyword) : StaticEnum<EVerseAccessLevel>()->GetDisplayNameTextByValue(static_cast<int64>(Level)).ToString();

		const TConstArrayView<FString> Scopes = InSpec.GetAccessScopes();
		Access.Scopes.Append(Scopes.GetData(), Scopes.Num());

		if (Level == EVerseAccessLevel::Scoped)
		{
			TArray<FString> SortedScopes = Access.Scopes;
			SortedScopes.Sort();
			Access.Specifier = SortedScopes.IsEmpty() ? FString() : FString::Printf(TEXT("<scoped{%s}>"), *FString::Join(SortedScopes, TEXT(",")));
		}
		else
		{
			Access.Specifier = FString::Printf(TEXT("<%s>"), *Access.Level);
		}

		return Access;
	}

	/**
	 * Read access of the Verse field that owns InObject, and whether the object declares that field or merely inherits
	 * its presence from an archetype. Declaration is answered the way VerseFieldsAPI.cpp answers it (WasSubobjectAddedHere):
	 * an override record that says Added, or no record at all, which is treated as declared here on purpose so a field
	 * nothing else claims is not locked.
	 */
	static void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
		FSceneGraphFieldAccessInfo& OutInfo)
	{
		OutAccess = FSceneGraphVerseAccess();
		bOutDeclaredHere = true;
		OutInfo = FSceneGraphFieldAccessInfo();

		const UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(InObject);
		if (Subobject == nullptr)
		{
			return;
		}

		OutAccess = DescribeVerseAccess(UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject));

		if (FOverridableManager* Manager = FOverridableManager::TryGet())
		{
			if (const FOverriddenPropertySet* Overrides = Manager->GetOverriddenProperties(InObject))
			{
				bOutDeclaredHere = Overrides->WasAdded();
			}
		}

		if (!bOutDeclaredHere)
		{
			const FProperty* AccessProperty = InObject->GetClass()->FindPropertyByName(TEXT("VerseAccessibility"));
			const UObject* Archetype = InObject->GetArchetype();
			if (AccessProperty && IsValid(Archetype) && !Archetype->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				OutInfo.bHasInvalidLocalAccessOverride = !AccessProperty->Identical_InContainer(InObject, Archetype);
				if (const FOverriddenPropertySet* Overrides = GetUsableOverrides(InObject))
				{
					for (const FOverriddenPropertyNode& Node : Overrides->GetRootOverriddenPropertyNode().GetSubPropertyNodes())
					{
						// A whole-object replacement alone does not prove an access edit.
						if (Node.GetNodeID() == FOverriddenPropertyNodeID(AccessProperty) && Node.GetOperation() != EOverriddenPropertyOperation::None)
						{
							OutInfo.bHasInvalidLocalAccessOverride = true;
						}
					}
				}
			}
		}

		TSet<const UObject*> Seen;
		for (const UBaseVerseSubobject* Current = Subobject; IsValid(Current) && !Seen.Contains(Current);
			Current = Cast<UBaseVerseSubobject>(Current->GetArchetype()))
		{
			if (Current->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				break;
			}
			Seen.Add(Current);
			const FOverriddenPropertySet* Overrides = GetUsableOverrides(Current);
			if (!Overrides || Overrides->WasAdded())
			{
				OutInfo.bResolved = true;
				OutInfo.DeclaringObjectPath = Current->GetPathName();
				OutInfo.DeclaringOwnerPath = Current->GetOuter() ? Current->GetOuter()->GetPathName() : FString();
				const FVerseAccessSpecifier Spec = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Current);
				OutInfo.EffectiveReadAccess = DescribeVerseAccess(Spec.GetAccess().IsSet() ? Spec : FVerseAccessSpecifier(EVerseAccessLevel::Public));
				return;
			}
		}
	}

	/**
	 * What the digest falls back to for the class name when access was not authored on the asset: the package's own
	 * scope. Approximate -- the real fallback goes through the Verse asset-reflection access level -- but it names
	 * the right specifier for the two exposed cases, which is what a reader needs.
	 */
	static FString GetFallbackVerseAccessSpecifier(const UObject* InObject)
	{
		const UPackage* Package = InObject ? InObject->GetPackage() : nullptr;
		if (Package == nullptr)
		{
			return FString();
		}

		switch (Package->GetAssetAccessSpecifier())
		{
		case EAssetAccessSpecifier::Public: return TEXT("<public>");
		case EAssetAccessSpecifier::EpicInternal: return TEXT("<epic_internal>");
		case EAssetAccessSpecifier::Private: return TEXT("<internal>");
		}

		return FString();
	}

	/**
	 * What the prefab told Verse about itself at last save. Read from the same asset-registry tag the Verse digest reads
	 * (EntityFrameworkAssetTypes.cpp, ReflectInstancedAsset) rather than from the live object, so the answer is the one
	 * Verse code is actually compiled against; bVerseDataFromLastSave says so on the result.
	 */
	static void ReadPrefabVerseData(const UEntityPrefab* InPrefab, const FAssetData& AssetData, FSceneGraphPrefabDescription& OutDescription)
	{
		OutDescription.bVerseRegistryEntryAvailable = AssetData.IsValid();
		if (AssetData.IsValid() == false)
		{
			// Nothing was read, so every field below keeps its default. Say so rather than let a reader -- or the lint --
			// take "no access authored" from what is really "no answer".
			OutDescription.bVerseDataFromLastSave = false;
			MarkIncomplete(OutDescription.Coverage, TEXT("VerseRegistryEntryUnavailable"));
			return;
		}

		OutDescription.VersePath = AssetData.GetVersePath().ToString();

		FString SimulationTag;
		OutDescription.bIsSimulationPrefab = AssetData.GetTagValue(EntityPrefabMetaData::Name_SimulationPrefabAssetRegistryTag.Resolve(), SimulationTag)
			&& SimulationTag.Equals(TEXT("True"), ESearchCase::IgnoreCase);

		FString MetaDataString;
		OutDescription.bVerseMetadataTagAvailable =
			AssetData.GetTagValue(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), MetaDataString);
		if (OutDescription.bVerseMetadataTagAvailable)
		{
			FEntityPrefabMetaData MetaData;
			FStringOutputDevice ErrorPipe;
			const TCHAR* ImportResult = FEntityPrefabMetaData::StaticStruct()->ImportText(
				*MetaDataString, &MetaData, nullptr, PPF_None, &ErrorPipe, FEntityPrefabMetaData::StaticStruct()->GetName());

			if (ImportResult != nullptr && FString(ImportResult).TrimStartAndEnd().IsEmpty() && ErrorPipe.IsEmpty())
			{
				OutDescription.bVerseMetadataParsed = true;
				OutDescription.bVerseDataFromLastSave = true;
				OutDescription.bIsConcrete = MetaData.bIsConcrete;
				OutDescription.ReadAccess = DescribeVerseAccess(MetaData.ReadAccess);
				OutDescription.ConstructAccess = DescribeVerseAccess(MetaData.ConstructAccess);
			}
		}
		if (!OutDescription.bVerseMetadataParsed)
		{
			MarkIncomplete(OutDescription.Coverage, OutDescription.bVerseMetadataTagAvailable ? TEXT("InvalidVerseMetadata") : TEXT("MissingVerseMetadata"));
			return;
		}

		// The digest only honours authored access when both halves are present, since presave writes them atomically
		OutDescription.bVerseAccessAuthored = OutDescription.ReadAccess.bSet && OutDescription.ConstructAccess.bSet;

		// Rebuilt to match the digest's two shapes. Prefabs are unconditionally <final> until SOL-9782.
		const FString Name = InPrefab->GetName();
		const TCHAR* Concrete = OutDescription.bIsConcrete ? TEXT("<concrete>") : TEXT("");

		if (OutDescription.bVerseAccessAuthored)
		{
			OutDescription.VerseClassStub = FString::Printf(TEXT("%s%s := class%s<final>%s(entity){}"),
				*Name, *OutDescription.ReadAccess.Specifier, *OutDescription.ConstructAccess.Specifier, Concrete);
		}
		else
		{
			OutDescription.VerseClassStub = FString::Printf(TEXT("%s%s := class<final>%s(entity){}"),
				*Name, *GetFallbackVerseAccessSpecifier(InPrefab), Concrete);
		}
	}

	static void AddFinding(FSceneGraphPrefabDescription& OutDescription, const TCHAR* InCode, bool bWarning, const FString& InSubject,
		const FString& InMessage, const FString& InObjectPath = FString())
	{
		FSceneGraphFinding& Finding = OutDescription.Findings.AddDefaulted_GetRef();
		Finding.Code = InCode;
		Finding.Severity = bWarning ? TEXT("Warning") : TEXT("Info");
		Finding.Subject = InSubject;
		Finding.ObjectPath = InObjectPath.IsEmpty() ? OutDescription.PrefabPath : InObjectPath;
		Finding.Message = InMessage;

		if (bWarning)
		{
			OutDescription.NumWarnings++;
		}
	}

	/**
	 * How restrictive a level is, for comparing the two halves of a prefab's access. Higher is narrower. The order is a
	 * heuristic: scoped and epic_internal both restrict to a set of modules and are not strictly comparable to each
	 * other, so they share a rank; what matters is that both sit between public and internal.
	 */
	static int32 GetAccessRestrictiveness(const FString& InLevel)
	{
		if (InLevel == TEXT("public"))
		{
			return 0;
		}
		if (InLevel == TEXT("epic_internal"))
		{
			return 1;
		}
		if (InLevel == TEXT("scoped"))
		{
			return 1;
		}
		if (InLevel == TEXT("internal"))
		{
			return 2;
		}
		if (InLevel == TEXT("protected"))
		{
			return 2;
		}
		if (InLevel == TEXT("private"))
		{
			return 3;
		}
		return 0;
	}

	static bool ReadBoolCVar(const TCHAR* InName, bool bDefault)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(InName);
		return Variable ? Variable->GetBool() : bDefault;
	}

	/**
	 * Cross-checks the Verse access data against itself, the package, and the reflection switches. Every rule here is
	 * something that is silently ignored or contradicts itself rather than a style preference:
	 *
	 *   - the digest only honours authored access when both halves are set (EntityFrameworkAssetTypes.cpp), so a
	 *     half-authored asset gets the package fallback with no warning anywhere;
	 *   - construction wider than reference is the class-level analogue of the var rule the Verse book gives
	 *     (write access "must be at least as restrictive as the read specifier");
	 *   - authored field access on an inherited presence is discarded (VerseFieldsAPI.cpp only records it when
	 *     WasSubobjectAddedHere), so it looks authored in the details panel and does nothing;
	 *   - the two reflection CVars gate whether any of this reaches Verse at all.
	 *
	 * Two of the findings are about the answer rather than the asset: one when the Verse data could not be read at all,
	 * and one when the walk was truncated, since the per-entity rule below then only saw part of the tree. Both exist so
	 * an empty Findings never has to be read as an all-clear it did not earn.
	 */
	static void LintPrefabDescription(const UEntityPrefab* InPrefab, FSceneGraphPrefabDescription& OutDescription)
	{
		const FString PrefabSubject = TEXT("prefab");

		const UPackage* Package = InPrefab ? InPrefab->GetPackage() : nullptr;
		const EAssetAccessSpecifier PackageAccess = Package ? Package->GetAssetAccessSpecifier() : EAssetAccessSpecifier::Private;
		const bool bPackageExposed = PackageAccess == EAssetAccessSpecifier::Public || PackageAccess == EAssetAccessSpecifier::EpicInternal;

		// Nothing was read, so every access field is a default. Said first, because it makes the rest unanswerable
		// rather than merely unauthored.
		if (OutDescription.bVerseDataFromLastSave == false)
		{
			AddFinding(OutDescription, TEXT("VerseDataUnavailable"), true, PrefabSubject,
				TEXT("The prefab's Verse metadata could not be read. Check bVerseRegistryEntryAvailable, bVerseMetadataTagAvailable ")
				TEXT("and bVerseMetadataParsed. Access and concrete fields are defaults, not evidence of unauthored values."));
		}

		// Reflection switches. Off means the rest of the access data is decorative, which is the first thing to know.
		if (ReadBoolCVar(TEXT("Entity.EnableVerseEntityPrefabAccessSpecifierReflection"), true) == false)
		{
			AddFinding(OutDescription, TEXT("AccessReflectionDisabled"), true, PrefabSubject,
				TEXT("Entity.EnableVerseEntityPrefabAccessSpecifierReflection is off in this editor, so authored read/construct access ")
				TEXT("is not emitted to Verse; every prefab falls back to its package scope."));
		}

		// Entity.EnableConcreteEntityPrefabs is the console name of bEnableVerseEntityConcretePrefabReflection
		// (EntityFrameworkAssetTypes.cpp); it is the only switch on <concrete> emission.
		if (ReadBoolCVar(TEXT("Entity.EnableConcreteEntityPrefabs"), true) == false)
		{
			AddFinding(OutDescription, TEXT("ConcreteReflectionDisabled"), false, PrefabSubject,
				OutDescription.bIsConcrete
					? TEXT("The prefab qualifies as <concrete> but Entity.EnableConcreteEntityPrefabs is off in this editor, ")
					  TEXT("so <concrete> is not emitted to Verse.")
					: TEXT("Entity.EnableConcreteEntityPrefabs is off in this editor, so <concrete> is never emitted to Verse ")
					  TEXT("regardless of bIsConcrete."));
		}

		// Half-authored access: the one state the editor lets you save that the digest then ignores entirely
		if (OutDescription.ReadAccess.bSet != OutDescription.ConstructAccess.bSet)
		{
			AddFinding(OutDescription, TEXT("HalfAuthoredAccess"), true, PrefabSubject,
				FString::Printf(TEXT("Only %s access is authored. The Verse digest requires both read and construct access to be set ")
					TEXT("and otherwise ignores both, so this prefab currently gets the package fallback: %s."),
					OutDescription.ReadAccess.bSet ? TEXT("read") : TEXT("construct"),
					*GetFallbackVerseAccessSpecifier(InPrefab)));
		}

		if (OutDescription.bVerseAccessAuthored)
		{
			// Construction should not be wider than reference: code that can write PE_Foo{} but cannot name PE_Foo
			if (GetAccessRestrictiveness(OutDescription.ConstructAccess.Level) < GetAccessRestrictiveness(OutDescription.ReadAccess.Level))
			{
				AddFinding(OutDescription, TEXT("ConstructWiderThanRead"), true, PrefabSubject,
					FString::Printf(TEXT("Construct access %s is wider than read access %s. Callers who may construct the prefab cannot ")
						TEXT("reference its type; construct access should be at least as restrictive as read access."),
						*OutDescription.ConstructAccess.Specifier, *OutDescription.ReadAccess.Specifier));
			}

			// Verse says one thing about exposure, the package says another
			const FString& ReadLevel = OutDescription.ReadAccess.Level;
			if (ReadLevel == TEXT("public") && PackageAccess != EAssetAccessSpecifier::Public)
			{
				AddFinding(OutDescription, TEXT("VerseAccessContradictsPackage"), true, PrefabSubject,
					FString::Printf(TEXT("Read access is <public> but the package is %s. ")
						TEXT("Verse declares the type public while the asset itself is not publicly referenceable."),
						*OutDescription.AccessSpecifier));
			}
			else if (ReadLevel == TEXT("epic_internal") && PackageAccess == EAssetAccessSpecifier::Public)
			{
				AddFinding(OutDescription, TEXT("VerseAccessContradictsPackage"), true, PrefabSubject,
					TEXT("Read access is <epic_internal> but the package is Public. ")
					TEXT("The asset is exposed to creators while its Verse type is restricted to Epic code; check which one is intended."));
			}
			else if ((ReadLevel == TEXT("internal") || ReadLevel == TEXT("private") || ReadLevel == TEXT("protected")) && bPackageExposed)
			{
				AddFinding(OutDescription, TEXT("VerseAccessContradictsPackage"), false, PrefabSubject,
					FString::Printf(TEXT("Read access is %s while the package is %s. The asset is exposed but its Verse type is not usable outside its own module."),
						*OutDescription.ReadAccess.Specifier, *OutDescription.AccessSpecifier));
			}
		}
		else if (OutDescription.bVerseDataFromLastSave && bPackageExposed
			&& OutDescription.ReadAccess.bSet == false && OutDescription.ConstructAccess.bSet == false)
		{
			// Not wrong, but an exposed asset whose Verse access is whatever the package happens to imply is worth knowing about
			AddFinding(OutDescription, TEXT("PackageExposedWithoutAuthoredAccess"), false, PrefabSubject,
				FString::Printf(TEXT("The package is %s but no Verse access is authored, ")
					TEXT("so the type's access is the package fallback %s and construction has no specifier of its own."),
					*OutDescription.AccessSpecifier, *GetFallbackVerseAccessSpecifier(InPrefab)));
		}

		// Everything above holds for the asset whatever slice of it was walked. The per-entity rule below can only see
		// the nodes that came back, so say when that is not the whole prefab: no finding on a truncated walk means
		// "not inspected", not "clean".
		if (OutDescription.NumNodesReturned < OutDescription.NumEntitiesExpanded
			|| OutDescription.Coverage.Reasons.Contains(TEXT("InvalidOwnership"))
			|| OutDescription.Coverage.Reasons.Contains(TEXT("NotFullyLoaded"))
			|| OutDescription.Coverage.Reasons.Contains(TEXT("FieldAccessUnresolved")))
		{
			AddFinding(OutDescription, TEXT("FindingsPartialDueToTruncation"), true, PrefabSubject,
				FString::Printf(TEXT("Per-entity findings cover %d of %d counted entities. Check Coverage.Reasons for node/depth limits, ")
					TEXT("skipped nested instances or unavailable objects before interpreting an empty finding list."),
					OutDescription.NumNodesReturned, OutDescription.NumEntitiesExpanded));
		}

		// Field access authored on a presence this prefab does not declare is recorded on the object but never reaches
		// Verse. The declaring object path identifies where the field's access can be authored.
		for (const FSceneGraphEntityNode& Node : OutDescription.Nodes)
		{
			if (Node.ParentId >= 0 && Node.FieldAccess.bHasInvalidLocalAccessOverride)
			{
				AddFinding(OutDescription, TEXT("StaleFieldAccessOnInheritedField"), true, Node.Name,
					FString::Printf(TEXT("A local field access change on this inherited entity is ignored. Edit the declaration at %s instead."),
						*Node.FieldAccess.DeclaringObjectPath), Node.EntityPath);
			}

			for (const FSceneGraphComponentInfo& Component : Node.Components)
			{
				if (Component.FieldAccess.bHasInvalidLocalAccessOverride)
				{
					AddFinding(OutDescription, TEXT("StaleFieldAccessOnInheritedField"), true, Node.Name + TEXT(".") + Component.Name,
						FString::Printf(TEXT("A local field access change on this inherited component is ignored. Edit the declaration at %s instead."),
							*Component.FieldAccess.DeclaringObjectPath), Component.ComponentPath);
				}
			}
		}
	}

	/**
	 * Every property the object's class declares below InBase, as export text. Stopping at InBase keeps the engine
	 * plumbing (owner pointers, notification state, the entity's own owned-entities array) out of the answer and leaves
	 * what the Verse class actually authored. Verse mangles field names as "__verse_0x<hash>_<Name>"; Name is the tail.
	 */
	static void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties)
	{
		if (InObject == nullptr)
		{
			return;
		}

		for (TFieldIterator<FProperty> It(InObject->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			const FProperty* Property = *It;
			const UClass* OwnerClass = Property->GetOwnerClass();
			if (OwnerClass == nullptr || OwnerClass->IsChildOf(InBase) == false || OwnerClass == InBase)
			{
				continue;
			}

			if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient))
			{
				continue;
			}

			FSceneGraphPropertyValue& Value = OutProperties.AddDefaulted_GetRef();
			Value.RawName = Property->GetName();
			Value.Type = Property->GetCPPType();

			// "__verse_0xC6DF029C_AlwaysRelevant" -> "AlwaysRelevant"
			Value.Name = Value.RawName;
			const FStringView VerseManglingPrefix = TEXTVIEW("__verse_0x");
			if (Value.Name.StartsWith(VerseManglingPrefix))
			{
				int32 Underscore = INDEX_NONE;
				if (Value.Name.RightChop(VerseManglingPrefix.Len()).FindChar(TEXT('_'), Underscore))
				{
					Value.Name = Value.Name.RightChop(10 + Underscore + 1);
				}
			}

			// The parent argument only scopes relative object paths in the exported text; ExportText does not write to it.
			Property->ExportText_InContainer(0, Value.Value, InObject, InObject, const_cast<UObject*>(InObject), PPF_None);

			const FOverriddenPropertySet* Set = GetUsableOverrides(InObject);
			Value.bOverrideStateKnown = Set != nullptr;
			const EOverriddenPropertyOperation Operation = Set ? GetPropertyOverrideOperation(*Set, Property) : EOverriddenPropertyOperation::None;
			Value.OverrideOperation = Set ? OverriddenOperationToString(Operation) : TEXT("NotTracked");
			Value.bOverridden = Operation != EOverriddenPropertyOperation::None;
		}
	}

	/**
	 * The asset a wrapper object points at, found by reflection rather than by class, so it works for every flavour of
	 * Verse asset pointer without this module depending on them. The first non-null asset reference wins: these
	 * wrappers hold one.
	 */
	static FString DescribeReferencedAsset(const UObject* InObject)
	{
		for (TFieldIterator<FProperty> It(InObject->GetClass()); It; ++It)
		{
			if (const FSoftObjectProperty* SoftProperty = CastField<FSoftObjectProperty>(*It))
			{
				const FSoftObjectPtr& Value = SoftProperty->GetPropertyValue_InContainer(InObject);
				if (Value.IsNull() == false)
				{
					return Value.ToString();
				}
			}
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(*It))
			{
				const UObject* Value = ObjectProperty->GetObjectPropertyValue_InContainer(InObject);
				if (Value != nullptr && Value->IsAsset())
				{
					return Value->GetPathName();
				}
			}
		}

		return FString();
	}

	struct FWalkOptions
	{
		/** Negative is unlimited for both, matching the tool parameters; zero really does mean zero */
		int32 MaxDepth = -1;
		int32 MaxNodes = 500;
		bool bIncludeOverrides = true;
		bool bDescendIntoNestedInstances = false;
		bool bIncludeProperties = false;

		/** List the objects outered to each entity and component. They are counted either way. */
		bool bIncludeSubobjects = false;

		/**
		 * A world walk classifies against the level rather than a prefab: nothing is inherited, any entity archetyped to a
		 * prefab is part of a placed instance, the root itself may be an instance root, and global positions are meaningful.
		 */
		bool bWorld = false;
	};

	struct FWalkCounters
	{
		FWalkCounters()
		{
			BeginCoverage(Coverage, TEXT("Entity traversal"), {});
		}

		FSceneGraphCoverage Coverage;
		int32 NumAuthoredHere = 0;
		int32 NumInheritedFromBase = 0;
		int32 NumPrefabInstanceRoots = 0;
		int32 NumOverriddenProperties = 0;
		int32 NumEntitiesInExternalPackages = 0;
		bool bTruncated = false;

		struct FClassTally
		{
			int32 Count = 0;

			/** Only populated for classes that wrap an asset reference, so that a redundant population is visible */
			TSet<FString> DistinctAssets;
		};

		TMap<FString, FClassTally> ClassTallies;

		void TallyObject(const UObject* InObject, const FString& InReferencedAsset)
		{
			FClassTally& Tally = ClassTallies.FindOrAdd(InObject->GetClass()->GetPathName());
			Tally.Count++;
			if (InReferencedAsset.IsEmpty() == false)
			{
				Tally.DistinctAssets.Add(InReferencedAsset);
			}
		}
	};

	/**
	 * Counts, and optionally lists, the objects outered to an entity or component. The recursion stops at every entity
	 * and component because the walk reports those itself and attributes their subobjects to them -- without that the
	 * populations under child entities would be counted once per ancestor.
	 */
	static void GatherSubobjects(const UObject* InOwner,
		TArray<FSceneGraphSubobjectInfo>* OutList,
		int32& OutCount,
		FWalkCounters& Counters)
	{
		ForEachObjectWithOuter(InOwner, [OutList, &OutCount, &Counters](UObject* Object)
		{
			if (!IsValid(Object))
			{
				MarkIncomplete(Counters.Coverage, TEXT("InvalidObject"));
				return;
			}
			if (Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				MarkIncomplete(Counters.Coverage, TEXT("NotFullyLoaded"));
				return;
			}
			if (Object->IsA<verse::entity>() || Object->IsA<verse::component>())
			{
				return;
			}

			const FString ReferencedAsset = DescribeReferencedAsset(Object);
			Counters.TallyObject(Object, ReferencedAsset);
			OutCount++;

			int32 NumNested = 0;
			GatherSubobjects(Object, OutList, NumNested, Counters);
			OutCount += NumNested;

			if (OutList != nullptr)
			{
				FSceneGraphSubobjectInfo& Info = OutList->AddDefaulted_GetRef();
				Info.Name = Object->GetName();
				Info.ObjectPath = Object->GetPathName();
				Info.OuterPath = Object->GetOuter()->GetPathName();
				Info.ClassPath = Object->GetClass()->GetPathName();
				Info.ClassName = GetNameSafe(Object->GetClass());
				Info.ReferencedAsset = ReferencedAsset;
				Info.NumNestedSubobjects = NumNested;
			}
		}, EGetObjectsFlags::None);
	}

	/** Flattens the tallies into the reported array, most numerous first so the head of the list is the cost. */
	static void EmitClassCounts(const FWalkCounters& Counters, TArray<FSceneGraphClassCount>& OutCounts, int32& OutTotal)
	{
		OutCounts.Reserve(Counters.ClassTallies.Num());
		OutTotal = 0;

		for (const TPair<FString, FWalkCounters::FClassTally>& Pair : Counters.ClassTallies)
		{
			FSceneGraphClassCount& Entry = OutCounts.AddDefaulted_GetRef();
			Entry.ClassPath = Pair.Key;
			Entry.ClassName = FPackageName::ObjectPathToObjectName(Pair.Key);
			Entry.Count = Pair.Value.Count;
			Entry.NumDistinctReferencedAssets = Pair.Value.DistinctAssets.Num();
			OutTotal += Pair.Value.Count;
		}

		OutCounts.Sort([](const FSceneGraphClassCount& Left, const FSceneGraphClassCount& Right)
		{
			// Name breaks ties so repeated calls on an unchanged scene return the same order
			return Left.Count != Right.Count ? Left.Count > Right.Count : Left.ClassPath < Right.ClassPath;
		});
	}

	/**
	 * The one tree walk both the prefab and the world tools use, so a node means the same thing whichever produced it.
	 * Appends to OutNodes; a caller walking several roots gets one flat array with a ParentId of -1 per root.
	 *
	 * @param Prefab The prefab whose default object is being walked, or null for a world walk.
	 * @param ChainSet The prefab's base prefabs, for telling inherited entities apart from nested instances. Empty for a world walk.
	 * @param HomePackage The package entities are expected to live in; anything elsewhere is reported as external.
	 */
	static void WalkEntityTree(verse::entity* RootEntity,
		const UEntityPrefab* Prefab,
		const TSet<const UEntityPrefab*>& ChainSet,
		const UPackage* HomePackage,
		const FWalkOptions& Options,
		TArray<FSceneGraphEntityNode>& OutNodes,
		FWalkCounters& Counters)
	{
		if (IsValid(RootEntity) == false)
		{
			MarkIncomplete(Counters.Coverage, TEXT("InvalidObject"));
			return;
		}

		struct FPending
		{
			verse::entity* Entity = nullptr;
			int32 ParentId = -1;
			int32 Depth = 0;

			/** Set on everything below a prefab instance root, which is what tells nesting apart from inheritance */
			bool bInsideNestedInstance = false;
		};

		// Explicit stack rather than recursion so MaxNodes can stop the walk cleanly, and so the output order is
		// depth-first with children in authored order (pushed reversed, popped forwards)
		TArray<FPending> Stack;
		TSet<verse::entity*> Seen;
		Stack.Push({ RootEntity, -1, 0, false });

		TArray<TNonNullPtr<verse::component>> Components;
		TArray<TNonNullPtr<verse::entity>> Children;

		while (Stack.IsEmpty() == false)
		{
			if (Options.MaxNodes >= 0 && OutNodes.Num() >= Options.MaxNodes)
			{
				Counters.bTruncated = true;
				MarkIncomplete(Counters.Coverage, TEXT("MaxNodes"));
				break;
			}

			const FPending Pending = Stack.Pop(EAllowShrinking::No);
			verse::entity* Entity = Pending.Entity;
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				MarkIncomplete(Counters.Coverage, TEXT("InvalidOwnership"));
				break;
			}
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				MarkIncomplete(Counters.Coverage, TEXT("NotFullyLoaded"));
				continue;
			}
			Seen.Add(Entity);
			const bool bIsRoot = (Entity == RootEntity);

			FSceneGraphEntityNode& Node = OutNodes.AddDefaulted_GetRef();
			Node.Id = OutNodes.Num() - 1;
			Node.ParentId = Pending.ParentId;
			Node.Depth = Pending.Depth;
			Node.Name = Entity->GetName();
			Node.EntityPath = Entity->GetPathName();
			Node.ClassPath = Entity->GetClass()->GetPathName();
			Node.OuterPath = Entity->GetOuter() ? Entity->GetOuter()->GetPathName() : FString();
			Node.ParentEntityPath = Entity->GetParentNative() ? Entity->GetParentNative()->GetPathName() : FString();
			Node.ClassName = GetNameSafe(Entity->GetClass());
			Counters.TallyObject(Entity, FString());

			// An instance root carries the instanced prefab's generated class. A prefab's own root carries its own generated
			// class and is not an instance of itself; a world walk's root may well be one. Answered before the origin
			// below, which needs it.
			if (Options.bWorld || bIsRoot == false)
			{
				if (const UEntityPrefab* InstanceOf = Cast<UEntityPrefab>(Entity->GetClass()->ClassGeneratedBy))
				{
					Node.bIsPrefabInstanceRoot = true;
					Node.InstanceOfPrefab = InstanceOf->GetPathName();
					Counters.NumPrefabInstanceRoots++;
				}
			}

			// Origin
			bool bArchetypeIsDefaultObject = false;
			const UEntityPrefab* ArchetypePrefab = FindArchetypeOwningPrefab(Entity, bArchetypeIsDefaultObject);

			if (Options.bWorld)
			{
				// In a level there are two kinds of entity: authored in the level, or part of a placed instance
				if (ArchetypePrefab == nullptr)
				{
					Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
					Counters.NumAuthoredHere++;
				}
				else
				{
					Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
					Node.OriginPrefab = ArchetypePrefab->GetPathName();
				}
			}
			else if (bIsRoot)
			{
				Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
				Counters.NumAuthoredHere++;
			}
			else if (Pending.bInsideNestedInstance)
			{
				// Ancestry, not the archetype. A prefab that both derives from another and places an instance of it
				// archetypes that instance's interior into the same default object as the entities it inherits, so the
				// archetype alone would call the interior inherited. Being under an instance root settles it.
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab ? ArchetypePrefab->GetPathName() : FString();
			}
			else if (Node.bIsPrefabInstanceRoot && bArchetypeIsDefaultObject)
			{
				// A placement made in this prefab: archetyped straight to the instanced prefab's default object. An
				// instance root that came from a base is archetyped inside that base instead and falls through to
				// InheritedFromBase below, which is the truer answer for it -- the placement was not authored here.
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab ? ArchetypePrefab->GetPathName() : FString();
			}
			else if (ArchetypePrefab == nullptr || ArchetypePrefab == Prefab)
			{
				Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
				Counters.NumAuthoredHere++;
			}
			else if (ChainSet.Contains(ArchetypePrefab))
			{
				Node.Origin = ESceneGraphEntityOrigin::InheritedFromBase;
				Node.OriginPrefab = ArchetypePrefab->GetPathName();
				Counters.NumInheritedFromBase++;
			}
			else
			{
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab->GetPathName();
			}

			// Transform
			if (const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
			{
				Node.bHasTransformComponent = true;
				if (IsValid(TransformComponent) && !TransformComponent->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					const FTransform LocalTransform = TransformComponent->GetLocalFTransform();
					Node.bHasLocalTransform = true;
					Node.Translation = LocalTransform.GetTranslation();
					Node.Rotation = LocalTransform.Rotator();
					Node.Scale = LocalTransform.GetScale3D();
				}
				else
				{
					MarkIncomplete(Counters.Coverage, TEXT("LocalTransformUnavailable"));
				}
			}

			// Only meaningful for placed entities; a prefab default object has no position in any world
			if (Options.bWorld && (!Node.bHasTransformComponent || Node.bHasLocalTransform))
			{
				Node.bHasGlobalTransform = true;
				Node.GlobalTranslation = UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetTranslation();
			}

			// Overrides on the entity object itself, then on each component as its own object
			DescribeOverrides(Entity, TEXT("entity"), Node.OverriddenState, Node.Overrides);
			Node.RootOverrideOperation = GetRootOverrideOperation(Entity);
			Counters.NumOverriddenProperties += CountLeafOverrides(Node.Overrides);

			// A prefab's root is its class default object, not a field of anything, so "declared here" has no meaning for
			// it and its override record would report it as inherited
			if (Options.bWorld || bIsRoot == false)
			{
				DescribeFieldAccess(Entity, Node.FieldReadAccess, Node.bFieldDeclaredHere, Node.FieldAccess);
				if (!Node.FieldAccess.bResolved)
				{
					MarkIncomplete(Counters.Coverage, TEXT("FieldAccessUnresolved"));
				}
			}

			if (Options.bIncludeProperties)
			{
				DescribeProperties(Entity, verse::entity::StaticClass(), Node.Properties);
			}

			// Collected either way; dropped here when the caller only wanted the summary state
			if (Options.bIncludeOverrides == false)
			{
				Node.Overrides.Empty();
			}

			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				if (!IsValid(Component.Get()) || Component->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					MarkIncomplete(Counters.Coverage, TEXT("NotFullyLoaded"));
					continue;
				}
				FSceneGraphComponentInfo& ComponentInfo = Node.Components.AddDefaulted_GetRef();
				ComponentInfo.Name = Component->GetName();
				ComponentInfo.ComponentPath = Component->GetPathName();
				ComponentInfo.ClassPath = Component->GetClass()->GetPathName();
				ComponentInfo.EntityPath = Node.EntityPath;
				ComponentInfo.OuterPath = Component->GetOuter() ? Component->GetOuter()->GetPathName() : FString();
				ComponentInfo.RootOverrideOperation = GetRootOverrideOperation(Component.Get());
				ComponentInfo.ClassName = GetNameSafe(Component->GetClass());
				Counters.TallyObject(Component.Get(), FString());
				GatherSubobjects(Component.Get(),
					Options.bIncludeSubobjects ? &ComponentInfo.Subobjects : nullptr,
					ComponentInfo.NumSubobjects,
					Counters);
				DescribeOverrides(Component, ComponentInfo.Name, ComponentInfo.OverriddenState, ComponentInfo.Overrides);
				Counters.NumOverriddenProperties += CountLeafOverrides(ComponentInfo.Overrides);
				DescribeFieldAccess(Component.Get(), ComponentInfo.FieldReadAccess, ComponentInfo.bFieldDeclaredHere, ComponentInfo.FieldAccess);
				if (!ComponentInfo.FieldAccess.bResolved)
				{
					MarkIncomplete(Counters.Coverage, TEXT("FieldAccessUnresolved"));
				}

				if (Options.bIncludeProperties)
				{
					DescribeProperties(Component.Get(), verse::component::StaticClass(), ComponentInfo.Properties);
				}

				if (Options.bIncludeOverrides == false)
				{
					ComponentInfo.Overrides.Empty();
				}

				// The settings an authored replication component carries. On an asset IsReplicationEnabled() reduces to the
				// authored EnableReplication, since a default object has no parents to fold in.
				if (const verse::replication_component* ReplicationComponent = Cast<verse::replication_component>(Component.Get()))
				{
					ComponentInfo.bIsReplication = true;
					ComponentInfo.bReplicationEnabled = ReplicationComponent->IsReplicationEnabled();
					ComponentInfo.bAlwaysRelevant = ReplicationComponent->IsAlwaysRelevant();
					ComponentInfo.NetCullDistance = ReplicationComponent->GetNetCullDistance();
				}

				// Collision flags decide whether a marker component on this entity can ever be reached through a physics
				// hit, which is the question a duplicated marker (visual entity and collision proxy both tagged) turns on
				if (const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(Component.Get()))
				{
					ComponentInfo.bIsMesh = true;
					ComponentInfo.bCollidable = MeshComponent->IsCollidable();
					ComponentInfo.bQueryable = MeshComponent->IsQueryable(Eaccessor{});
					ComponentInfo.bNeverDistanceCull = MeshComponent->GetNeverDistanceCull();
					ComponentInfo.bCastFarShadow = MeshComponent->GetCastFarShadow();
				}
			}

			// Anything else hanging off the entity: the components above were skipped by the recursion, and so were the
			// child entities, which report their own
			GatherSubobjects(Entity,
				Options.bIncludeSubobjects ? &Node.Subobjects : nullptr,
				Node.NumSubobjects,
				Counters);

			// Storage
			const UPackage* EntityPackage = Entity->GetPackage();
			Node.PackageName = GetNameSafe(EntityPackage);
			Node.bInExternalPackage = (HomePackage != nullptr && EntityPackage != HomePackage);
			if (Node.bInExternalPackage)
			{
				Counters.NumEntitiesInExternalPackages++;
			}

			// Children
			Children.Reset();
			Entity->GetEntities(Children);
			Node.NumChildren = Children.Num();

			if (Children.IsEmpty())
			{
				continue;
			}

			// A caller who names an instance root as the walk's root wants its contents, so the omission applies below it
			if (Node.bIsPrefabInstanceRoot && bIsRoot == false && Options.bDescendIntoNestedInstances == false)
			{
				Node.bChildrenOmitted = true;
				Node.ChildrenOmittedReason = TEXT("NestedPrefabInstance");
				MarkIncomplete(Counters.Coverage, TEXT("NestedInstancesExcluded"));
				continue;
			}

			if (Options.MaxDepth >= 0 && Pending.Depth >= Options.MaxDepth)
			{
				Node.bChildrenOmitted = true;
				Node.ChildrenOmittedReason = TEXT("MaxDepth");
				MarkIncomplete(Counters.Coverage, TEXT("MaxDepth"));
				continue;
			}

			// A prefab's own root is never flagged as an instance root, so this only starts counting at a real nesting
			const bool bChildrenInsideNestedInstance = Pending.bInsideNestedInstance || Node.bIsPrefabInstanceRoot;

			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Stack.Push({ Children[Index], Node.Id, Pending.Depth + 1, bChildrenInsideNestedInstance });
			}
		}
	}

	struct FLevelRoot
	{
		ULevel* Level = nullptr;
		verse::entity* Root = nullptr;
	};

	/** The scene graph root of every level open for editing -- asset-editor previews, PIE and inactive worlds are skipped */
	static TArray<FLevelRoot> GatherEditorLevelRoots()
	{
		TArray<FLevelRoot> Roots;

		if (GEngine == nullptr)
		{
			return Roots;
		}

		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			UWorld* World = WorldContext.World();
			if (IsValid(World) == false || World->WorldType != EWorldType::Editor)
			{
				continue;
			}

			// GetLevels() includes the persistent level
			for (ULevel* Level : World->GetLevels())
			{
				if (IsValid(Level) == false)
				{
					continue;
				}

				ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
				if (IsValid(LevelEntityActor) == false)
				{
					continue;
				}

				// GetLevelEntity returns a TNotNull, so it cannot sit in a ternary against nullptr
				verse::entity* Root = LevelEntityActor->GetLevelEntity();
				if (IsValid(Root))
				{
					Roots.Add({ Level, Root });
				}
			}
		}

		return Roots;
	}

	/** Shared scope validation: a loaded asset/preview/PIE entity is not an editor-scene root. */
	static bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, const FString& Path, FLevelRoot& OutRoot)
	{
		verse::entity* Selected = FindObject<verse::entity>(nullptr, *Path);
		if (!IsValid(Selected) || Selected->HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad))
		{
			return false;
		}
		TSet<verse::entity*> Seen;
		for (verse::entity* Ancestor = Selected; IsValid(Ancestor) && !Seen.Contains(Ancestor); Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (const FLevelRoot* Root = Roots.FindByPredicate([Ancestor](const FLevelRoot& Entry) { return Entry.Root == Ancestor; }))
			{
				OutRoot = { Root->Level, Selected };
				return true;
			}
		}
		return false;
	}

	/** A full source survey with explicit failure coverage; never recurse into invalid ownership. */
	static void VisitEntitySubtree(verse::entity* InRoot, FSceneGraphCoverage& Coverage, TFunctionRef<void(verse::entity*)> Visitor)
	{
		TArray<verse::entity*> Pending = { InRoot };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		while (!Pending.IsEmpty())
		{
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				MarkIncomplete(Coverage, TEXT("InvalidOwnership"));
				break;
			}
			Seen.Add(Entity);
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				MarkIncomplete(Coverage, TEXT("NotFullyLoaded"));
				continue;
			}
			Visitor(Entity);
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
	}

	/** Includes a selected world prefab root. Asset CDOs themselves are not placements. */
	static void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, FSceneGraphCoverage& Coverage)
	{
		TArray<TNonNullPtr<verse::component>> Components;
		VisitEntitySubtree(InRoot, Coverage, [&](verse::entity* Entity)
		{
			++OutEntities;
			Components.Reset();
			Entity->GetComponents(Components);
			OutComponents += Components.Num();
			if (!Entity->HasAnyFlags(RF_ClassDefaultObject))
			{
				if (const UEntityPrefab* InstanceOf = Cast<UEntityPrefab>(Entity->GetClass()->ClassGeneratedBy))
				{
					++OutInstanceRoots;
					if (OutDistinctPrefabs)
					{
						OutDistinctPrefabs->Add(InstanceOf);
					}
				}
			}
		});
	}

	/**
	 * The nearest ancestor that is a prefab instance root, or null. Guarded like the other ancestor walks here: a looping
	 * or invalid parent chain ends the search instead of hanging or dereferencing garbage.
	 */
	static const verse::entity* FindEnclosingInstanceRoot(const verse::entity* InEntity)
	{
		TSet<const verse::entity*> Seen;
		for (const verse::entity* Ancestor = InEntity ? InEntity->GetParentNative() : nullptr; IsValid(Ancestor) && !Seen.Contains(Ancestor);
			Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (Cast<UEntityPrefab>(Ancestor->GetClass()->ClassGeneratedBy) != nullptr)
			{
				return Ancestor;
			}
		}

		return nullptr;
	}

	static FARFilter MakePrefabFilter()
	{
		FARFilter Filter;
		// In-memory assets included on purpose: a prefab created or renamed in the editor and not yet saved is one the
		// caller can see in the content browser, so ListPrefabs must list it and ResolvePrefab must find it
		Filter.bIncludeOnlyOnDiskAssets = false;
		Filter.bRecursiveClasses = true;
		Filter.ClassPaths.Add(UEntityPrefab::StaticClass()->GetClassPathName());
		return Filter;
	}

	/** Reads the parent class off the asset registry tag UBlueprint writes, so ListPrefabs never has to load anything */
	static void ReadParentClassTag(const FAssetData& InAssetData, FString& OutParentClassPath, bool& bOutDerivesFromPrefab)
	{
		OutParentClassPath.Reset();
		bOutDerivesFromPrefab = false;

		if (InAssetData.GetTagValue(FBlueprintTags::ParentClassPath, OutParentClassPath) == false)
		{
			return;
		}

		// The tag is stored in export text form -- Class'/Package/Path.Object' -- where the leading part names
		// the *class of the class* (always /Script/CoreUObject.VerseClass here) and says nothing about where the
		// parent itself lives. Testing the raw tag therefore made every prefab look like it derived from a native
		// class. Unwrap to the plain object path first.
		OutParentClassPath = FPackageName::ExportTextPathToObjectPath(OutParentClassPath);

		// A prefab's generated class is "<PrefabName>_C" inside the prefab's own package, whereas a root prefab's
		// parent is the native Verse class (".../Entity.entity"). The "_C" suffix on the object name is the
		// load-free discriminator between the two.
		FString ObjectName;
		if (OutParentClassPath.Split(TEXT("."), nullptr, &ObjectName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			bOutDerivesFromPrefab = ObjectName.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive)
				&& OutParentClassPath.StartsWith(TEXT("/Script/")) == false;
		}
	}

} // namespace UE::SceneGraphToolset::Private

UEntityPrefab* USceneGraphToolset::ResolvePrefab(const FString& PrefabNameOrPath)
{
	using namespace UE::SceneGraphToolset::Private;

	if (PrefabNameOrPath.IsEmpty())
	{
		RaiseError(TEXT("No prefab name or path given."));
		return nullptr;
	}

	// A path loads directly. Anything else is a bare asset name to look up.
	if (PrefabNameOrPath.Contains(TEXT("/")))
	{
		UEntityPrefab* Prefab = Cast<UEntityPrefab>(FSoftObjectPath(PrefabNameOrPath).TryLoad());
		if (Prefab == nullptr)
		{
			RaiseError(FString::Printf(TEXT("\"%s\" did not load as an entity prefab."), *PrefabNameOrPath));
		}
		return Prefab;
	}

	if (IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		RaiseError(TEXT("Prefab name discovery is incomplete while the asset registry scans. Use an exact asset path or retry after scanning."));
		return nullptr;
	}

	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssets(MakePrefabFilter(), Assets);

	TArray<const FAssetData*> ExactMatches;
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetName.ToString().Equals(PrefabNameOrPath, ESearchCase::IgnoreCase))
		{
			ExactMatches.Add(&Asset);
		}
	}

	if (ExactMatches.IsEmpty())
	{
		RaiseError(FString::Printf(TEXT("No entity prefab named \"%s\". Use ListPrefabs to search by substring."), *PrefabNameOrPath));
		return nullptr;
	}

	if (ExactMatches.Num() > 1)
	{
		// Listing the candidates lets the caller retry with a path instead of guessing which one was meant
		TArray<FString> Paths;
		for (const FAssetData* Match : ExactMatches)
		{
			Paths.Add(Match->GetObjectPathString());
		}
		RaiseError(FString::Printf(TEXT("\"%s\" is ambiguous; pass one of these paths instead: %s"), *PrefabNameOrPath, *FString::Join(Paths, TEXT(", "))));
		return nullptr;
	}

	UEntityPrefab* Prefab = Cast<UEntityPrefab>(ExactMatches[0]->GetAsset());
	if (Prefab == nullptr)
	{
		RaiseError(FString::Printf(TEXT("\"%s\" failed to load."), *ExactMatches[0]->GetObjectPathString()));
	}
	return Prefab;
}

FSceneGraphPrefabList USceneGraphToolset::ListPrefabs(const FString& NameFilter, int32 MaxResults)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphPrefabList Result;
	BeginCoverage(Result.Coverage, TEXT("Prefab registry; name filter: ") + NameFilter, { TEXT("PrefabMetadata") });
	if (!RequireGameThread(Result.Coverage, TEXT("ListPrefabs")))
	{
		return Result;
	}
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	if (Registry.IsLoadingAssets())
	{
		MarkIncomplete(Result.Coverage, TEXT("RegistryLoading"));
	}
	TArray<FAssetData> Assets;
	Registry.GetAssets(MakePrefabFilter(), Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
	for (const FAssetData& Asset : Assets)
	{
		if (!NameFilter.IsEmpty() && !Asset.AssetName.ToString().Contains(NameFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}
		++Result.NumMatchingPrefabs;
		if (MaxResults >= 0 && Result.Prefabs.Num() >= MaxResults)
		{
			MarkIncomplete(Result.Coverage, TEXT("MaxResults"));
			continue;
		}
		FSceneGraphPrefabSummary& Summary = Result.Prefabs.AddDefaulted_GetRef();
		Summary.PrefabPath = Asset.GetObjectPathString();
		Summary.PackageName = Asset.PackageName.ToString();
		ReadParentClassTag(Asset, Summary.ParentClassPath, Summary.bDerivesFromPrefab);
		if (Summary.ParentClassPath.IsEmpty())
		{
			MarkIncomplete(Result.Coverage, TEXT("MissingParentMetadata"));
		}
	}
	return Result;
}

FSceneGraphPrefabParentChain USceneGraphToolset::GetPrefabParentChain(const FString& PrefabNameOrPath)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphPrefabParentChain Result;
	BeginCoverage(Result.Coverage, TEXT("Prefab inheritance: ") + PrefabNameOrPath, { TEXT("ParentChain") });
	if (!RequireGameThread(Result.Coverage, TEXT("GetPrefabParentChain")))
	{
		return Result;
	}
	const UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		MarkUnavailable(Result.Coverage, TEXT("PrefabUnavailable"));
		if (Prefab)
		{
			RaiseError(TEXT("Prefab has no generated class."));
		}
		return Result;
	}
	TSet<const UEntityPrefab*> ChainSet;
	Result.Coverage.Scope = TEXT("Prefab inheritance: ") + Prefab->GetPathName();
	BuildParentChain(Prefab, Result.ParentChain, ChainSet, Result.NativeBaseClassName);
	return Result;
}

FSceneGraphPrefabDescription USceneGraphToolset::DescribePrefab(const FString& PrefabNameOrPath, int32 MaxDepth, int32 MaxNodes,
	const bool bIncludeOverrides, bool bDescendIntoNestedInstances, bool bIncludeProperties, bool bIncludeSubobjects)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphPrefabDescription Description;
	BeginCoverage(Description.Coverage, TEXT("Expanded prefab tree: ") + PrefabNameOrPath,
		{ TEXT("Entities"), TEXT("Components"), TEXT("LocalTransforms"), TEXT("OverrideState"), TEXT("VerseMetadata"),
			TEXT("ObjectCounts"), TEXT("FieldAccess"), TEXT("ParentChain"), TEXT("Findings") });
	IncludeOptionalData(Description.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	if (!RequireGameThread(Description.Coverage, TEXT("DescribePrefab")))
	{
		return Description;
	}

	UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (Prefab == nullptr)
	{
		MarkUnavailable(Description.Coverage, TEXT("PrefabUnavailable"));
		return Description;
	}

	UClass* GeneratedClass = Prefab->GeneratedClass;
	verse::entity* RootEntity = GeneratedClass ? GeneratedClass->GetDefaultObject<verse::entity>() : nullptr;
	if (RootEntity == nullptr)
	{
		RaiseError(FString::Printf(TEXT("\"%s\" has no generated entity class; it may need compiling."), *Prefab->GetPathName()));
		MarkUnavailable(Description.Coverage, TEXT("PrefabUnavailable"));
		return Description;
	}

	const UPackage* PrefabPackage = Prefab->GetPackage();

	Description.PrefabPath = Prefab->GetPathName();
	Description.Coverage.Scope = TEXT("Expanded prefab tree: ") + Description.PrefabPath;
	Description.PackageName = GetNameSafe(PrefabPackage);
	Description.AccessSpecifier = GetAccessSpecifierString(Prefab);
	Description.GeneratedClassName = GeneratedClass->GetName();

	TSet<const UEntityPrefab*> ChainSet;
	BuildParentChain(Prefab, Description.ParentChain, ChainSet, Description.NativeBaseClassName);
	ReadPrefabVerseData(Prefab, IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(Prefab), true), Description);

	// The expanded count ignores the walk's limits on purpose: it is the size of the thing, whatever slice of it the
	// caller asked to see
	VisitEntitySubtree(RootEntity, Description.Coverage, [&Description](verse::entity*) { ++Description.NumEntitiesExpanded; });

	FWalkOptions Options;
	Options.MaxDepth = MaxDepth;
	Options.MaxNodes = MaxNodes;
	Options.bIncludeOverrides = bIncludeOverrides;
	Options.bDescendIntoNestedInstances = bDescendIntoNestedInstances;
	Options.bIncludeProperties = bIncludeProperties;
	Options.bIncludeSubobjects = bIncludeSubobjects;

	FWalkCounters Counters;
	WalkEntityTree(RootEntity, Prefab, ChainSet, PrefabPackage, Options, Description.Nodes, Counters);
	EmitClassCounts(Counters, Description.ObjectClassCounts, Description.NumObjectsTotal);

	Description.NumNodesReturned = Description.Nodes.Num();
	Description.bTruncated = Counters.bTruncated;
	MergeCoverage(Description.Coverage, Counters.Coverage);
	Description.NumAuthoredHere = Counters.NumAuthoredHere;
	Description.NumInheritedFromBase = Counters.NumInheritedFromBase;
	Description.NumNestedPrefabInstanceRoots = Counters.NumPrefabInstanceRoots;
	Description.NumOverriddenProperties = Counters.NumOverriddenProperties;
	Description.NumEntitiesInExternalPackages = Counters.NumEntitiesInExternalPackages;

	LintPrefabDescription(Prefab, Description);

	return Description;
}

FSceneGraphWorldRoots USceneGraphToolset::ListWorldRoots()
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphWorldRoots Result;
	BeginCoverage(Result.Coverage, TEXT("Loaded editor Scene Graph roots; unloaded cells excluded"), { TEXT("Levels"), TEXT("Counts") });
	if (!RequireGameThread(Result.Coverage, TEXT("ListWorldRoots")))
	{
		return Result;
	}

	const TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	if (Roots.IsEmpty())
	{
		MarkUnavailable(Result.Coverage, TEXT("NoSceneGraphRoots"));
		RaiseError(TEXT("No level open for editing has a scene graph. Open a map and retry."));
		return Result;
	}

	TArray<TNonNullPtr<verse::entity>> Children;
	for (const FLevelRoot& LevelRoot : Roots)
	{
		FSceneGraphWorldLevelInfo& Info = Result.Levels.AddDefaulted_GetRef();
		Info.LevelPackage = GetNameSafe(LevelRoot.Level->GetPackage());
		Info.RootEntityPath = LevelRoot.Root->GetPathName();

		Children.Reset();
		LevelRoot.Root->GetEntities(Children);
		Info.NumChildren = Children.Num();

		CountSubtree(LevelRoot.Root, Info.NumEntitiesExpanded, Info.NumComponentsExpanded, Info.NumPrefabInstanceRoots, nullptr, Result.Coverage);
	}

	return Result;
}

FSceneGraphWorldTree USceneGraphToolset::GetWorldEntityTree(const FString& RootEntityPath, int32 MaxDepth, int32 MaxNodes,
	const bool bIncludeOverrides, bool bDescendIntoNestedInstances, bool bIncludeProperties, bool bIncludeSubobjects)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphWorldTree Tree;
	BeginCoverage(Tree.Coverage,
		RootEntityPath.IsEmpty() ? TEXT("Loaded editor Scene Graph roots; unloaded cells excluded") : TEXT("Loaded editor subtree: ") + RootEntityPath,
		{ TEXT("Entities"), TEXT("Components"), TEXT("LocalTransforms"), TEXT("GlobalPositions"), TEXT("OverrideState"), TEXT("ObjectCounts"),
			TEXT("FieldAccess") });
	IncludeOptionalData(Tree.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	if (!RequireGameThread(Tree.Coverage, TEXT("GetWorldEntityTree")))
	{
		return Tree;
	}

	FWalkOptions Options;
	Options.MaxDepth = MaxDepth;
	Options.MaxNodes = MaxNodes;
	Options.bIncludeOverrides = bIncludeOverrides;
	Options.bDescendIntoNestedInstances = bDescendIntoNestedInstances;
	Options.bIncludeProperties = bIncludeProperties;
	Options.bIncludeSubobjects = bIncludeSubobjects;
	Options.bWorld = true;

	TArray<FLevelRoot> Roots;

	if (RootEntityPath.IsEmpty())
	{
		Roots = GatherEditorLevelRoots();
		if (Roots.IsEmpty())
		{
			MarkUnavailable(Tree.Coverage, TEXT("NoSceneGraphRoots"));
			RaiseError(TEXT("No level open for editing has a scene graph. Open a map and retry."));
			return Tree;
		}
	}
	else
	{
		FLevelRoot Selected;
		if (!ResolveEditorSubtree(GatherEditorLevelRoots(), RootEntityPath, Selected))
		{
			MarkUnavailable(Tree.Coverage, TEXT("InvalidRoot"));
			RaiseError(TEXT("Root is not an entity in the loaded editor scene: ") + RootEntityPath);
			return Tree;
		}
		Roots.Add(Selected);
	}

	TSet<const UEntityPrefab*> DistinctPrefabs;
	const TSet<const UEntityPrefab*> NoChain;
	FWalkCounters Counters;

	TArray<TNonNullPtr<verse::entity>> Children;
	for (const FLevelRoot& LevelRoot : Roots)
	{
		FSceneGraphWorldLevelInfo& Info = Tree.Levels.AddDefaulted_GetRef();
		Info.LevelPackage = LevelRoot.Level ? GetNameSafe(LevelRoot.Level->GetPackage()) : GetNameSafe(LevelRoot.Root->GetPackage());
		Info.RootEntityPath = LevelRoot.Root->GetPathName();

		Children.Reset();
		LevelRoot.Root->GetEntities(Children);
		Info.NumChildren = Children.Num();

		// Expanded counts ignore the walk's limits on purpose: they are the size of the thing, whatever slice was asked
		// for. Gathered for every level even after the walk has stopped, so truncating the nodes does not also shrink
		// the world the caller is told about.
		CountSubtree(LevelRoot.Root, Info.NumEntitiesExpanded, Info.NumComponentsExpanded, Info.NumPrefabInstanceRoots, &DistinctPrefabs, Tree.Coverage);
		Tree.NumEntitiesExpanded += Info.NumEntitiesExpanded;

		if (Counters.bTruncated == false)
		{
			const UPackage* HomePackage = LevelRoot.Level ? LevelRoot.Level->GetPackage() : LevelRoot.Root->GetPackage();
			WalkEntityTree(LevelRoot.Root, nullptr, NoChain, HomePackage, Options, Tree.Nodes, Counters);
		}
	}

	EmitClassCounts(Counters, Tree.ObjectClassCounts, Tree.NumObjectsTotal);

	Tree.NumNodesReturned = Tree.Nodes.Num();
	Tree.bTruncated = Counters.bTruncated;
	MergeCoverage(Tree.Coverage, Counters.Coverage);
	Tree.NumAuthoredInLevel = Counters.NumAuthoredHere;
	Tree.NumPrefabInstanceRoots = Counters.NumPrefabInstanceRoots;
	Tree.NumDistinctPrefabs = DistinctPrefabs.Num();
	Tree.NumOverriddenProperties = Counters.NumOverriddenProperties;
	Tree.NumEntitiesInExternalPackages = Counters.NumEntitiesInExternalPackages;

	return Tree;
}

FSceneGraphInstancedMeshReport USceneGraphToolset::ListInstancedMeshPopulations(const FString& NameFilter,
	const int32 MaxInstanceTransforms, int32 MaxPopulations)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphInstancedMeshReport Report;
	BeginCoverage(Report.Coverage, TEXT("Loaded editor ISM/HISM populations; name filter: ") + NameFilter,
		{ TEXT("Populations"), TEXT("InstanceCounts"), TEXT("EntityProjection") });
	if (MaxInstanceTransforms != 0)
	{
		Report.Coverage.IncludedData.Add(TEXT("InstanceTransforms"));
	}
	if (!RequireGameThread(Report.Coverage, TEXT("ListInstancedMeshPopulations")))
	{
		return Report;
	}

	auto CollisionEnabledToString = [](const ECollisionEnabled::Type InCollisionEnabled) -> const TCHAR*
	{
		switch (InCollisionEnabled)
		{
		case ECollisionEnabled::NoCollision: return TEXT("NoCollision");
		case ECollisionEnabled::QueryOnly: return TEXT("QueryOnly");
		case ECollisionEnabled::PhysicsOnly: return TEXT("PhysicsOnly");
		case ECollisionEnabled::QueryAndPhysics: return TEXT("QueryAndPhysics");
		case ECollisionEnabled::ProbeOnly: return TEXT("ProbeOnly");
		case ECollisionEnabled::QueryAndProbe: return TEXT("QueryAndProbe");
		default: return TEXT("Unknown");
		}
	};

	if (GEngine == nullptr)
	{
		MarkUnavailable(Report.Coverage, TEXT("NoEditorWorld"));
		RaiseError(TEXT("No engine world context is available."));
		return Report;
	}

	TSet<FString> DistinctMeshes;
	TSet<const AActor*> ReportedActors;
	bool bAnyEditorWorld = false;

	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		UWorld* World = WorldContext.World();
		if (IsValid(World) == false || World->WorldType != EWorldType::Editor)
		{
			continue;
		}

		bAnyEditorWorld = true;

		TArray<UInstancedStaticMeshComponent*> InstancedComponents;

		for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
		{
			AActor* Actor = *ActorIt;
			if (IsValid(Actor) == false)
			{
				continue;
			}

			// Catches the hierarchical flavour too, which is what the baked crowd uses
			InstancedComponents.Reset();
			Actor->GetComponents(InstancedComponents);

			for (const UInstancedStaticMeshComponent* Component : InstancedComponents)
			{
				if (IsValid(Component) == false)
				{
					continue;
				}

				const UStaticMesh* Mesh = Component->GetStaticMesh();
				const FString MeshPath = GetPathNameSafe(Mesh);

				// One filter across everything a caller might recognise the population by: the actor label and the mesh
				// name are rarely the same word
				if (NameFilter.IsEmpty() == false)
				{
					const bool bMatches = Actor->GetActorNameOrLabel().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| Actor->GetPathName().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| Component->GetName().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| MeshPath.Contains(NameFilter, ESearchCase::IgnoreCase);

					if (bMatches == false)
					{
						continue;
					}
				}

				if (MaxPopulations >= 0 && Report.Populations.Num() >= MaxPopulations)
				{
					Report.bTruncated = true;
					MarkIncomplete(Report.Coverage, TEXT("MaxPopulations"));
					break;
				}

				FSceneGraphInstancedMeshPopulation& Population = Report.Populations.AddDefaulted_GetRef();
				Population.ActorLabel = Actor->GetActorNameOrLabel();
				Population.ActorPath = Actor->GetPathName();
				Population.ActorClassName = GetNameSafe(Actor->GetClass());
				Population.ComponentName = Component->GetName();
				Population.ComponentPath = Component->GetPathName();
				Population.ComponentClassPath = Component->GetClass()->GetPathName();
				Population.ActorClassPath = Actor->GetClass()->GetPathName();
				Population.ComponentClassName = GetNameSafe(Component->GetClass());
				Population.StaticMesh = MeshPath;

				const ULevel* Level = Actor->GetLevel();
				const UPackage* LevelPackage = Level ? Level->GetPackage() : nullptr;
				Population.LevelPackage = GetNameSafe(LevelPackage);
				Population.bInExternalPackage = (LevelPackage != nullptr && Actor->GetPackage() != LevelPackage);

				const int32 NumMaterials = Component->GetNumMaterials();
				Population.Materials.Reserve(NumMaterials);
				for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
				{
					Population.Materials.Add(GetPathNameSafe(Component->GetMaterial(MaterialIndex)));
				}

				Population.NumCustomDataFloats = Component->NumCustomDataFloats;
				Population.NumLODs = Mesh ? Mesh->GetNumLODs() : 0;
				Population.CollisionEnabled = CollisionEnabledToString(Component->GetCollisionEnabled());
				Population.bCastShadow = Component->CastShadow;
				Population.bCastFarShadow = Component->bCastFarShadow;

				const FBoxSphereBounds Bounds = Component->Bounds;
				Population.BoundsOrigin = Bounds.Origin;
				Population.BoundsExtent = Bounds.BoxExtent;

				const int32 NumInstances = Component->GetInstanceCount();
				Population.NumInstances = NumInstances;

				// Rounded to a centimetre: the question this answers is whether instances sit on top of each other, not
				// whether two floats differ in their last bit
				TSet<FIntVector> DistinctPositions;
				DistinctPositions.Reserve(NumInstances);

				FTransform InstanceTransform;
				for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
				{
					if (Component->GetInstanceTransform(InstanceIndex, InstanceTransform, /*bWorldSpace*/ true) == false)
					{
						MarkIncomplete(Report.Coverage, TEXT("InstanceTransformUnavailable"));
						continue;
					}

					const FVector Location = InstanceTransform.GetTranslation();
					DistinctPositions.Add(FIntVector(FMath::RoundToInt(Location.X), FMath::RoundToInt(Location.Y), FMath::RoundToInt(Location.Z)));

					if (MaxInstanceTransforms < 0 || (MaxInstanceTransforms > 0 && Population.InstanceTransforms.Num() < MaxInstanceTransforms))
					{
						Population.InstanceTransforms.Add(InstanceTransform);
					}
				}

				Population.NumDistinctPositions = DistinctPositions.Num();
				Population.bInstanceTransformsTruncated = (MaxInstanceTransforms > 0 && NumInstances > MaxInstanceTransforms);
				if (Population.bInstanceTransformsTruncated)
				{
					MarkIncomplete(Report.Coverage, TEXT("MaxInstanceTransforms"));
				}

				Report.NumComponents++;
				Report.NumInstances += NumInstances;
				ReportedActors.Add(Actor);
				if (MeshPath.IsEmpty() == false)
				{
					DistinctMeshes.Add(MeshPath);
				}
			}

			if (Report.bTruncated)
			{
				break;
			}
		}

		if (Report.bTruncated)
		{
			break;
		}
	}

	if (bAnyEditorWorld == false)
	{
		MarkUnavailable(Report.Coverage, TEXT("NoEditorWorld"));
		RaiseError(TEXT("No level is open for editing. Open a map and retry."));
		return Report;
	}

	Report.NumActors = ReportedActors.Num();
	Report.NumDistinctMeshes = DistinctMeshes.Num();

	// The projection. Kept arithmetic and explicit rather than clever: it is meant to be argued with.
	int32 NumAssetReferences = 0;
	for (const FSceneGraphInstancedMeshPopulation& Population : Report.Populations)
	{
		NumAssetReferences += Population.NumInstances * (1 + Population.Materials.Num());
	}

	const int32 NumInstancesTotal = Report.NumInstances;
	Report.AsEntities.NumEntities = NumInstancesTotal;
	Report.AsEntities.NumTransformComponents = NumInstancesTotal;
	Report.AsEntities.NumMeshComponents = NumInstancesTotal;
	Report.AsEntities.NumReplicationComponents = NumInstancesTotal;
	Report.AsEntities.NumMeshValueSubobjects = NumInstancesTotal;
	Report.AsEntities.NumAssetReferenceSubobjects = NumAssetReferences;
	Report.AsEntities.NumObjectsTotal = Report.AsEntities.NumEntities + Report.AsEntities.NumTransformComponents + Report.AsEntities.NumMeshComponents
		+ Report.AsEntities.NumReplicationComponents + Report.AsEntities.NumMeshValueSubobjects + Report.AsEntities.NumAssetReferenceSubobjects;
	Report.AsEntities.Model =
		TEXT("One entity per instance, each carrying transform + mesh + replication components (an always-relevant replication policy), ")
		TEXT("one verse::mesh value object per mesh component, and one asset-pointer wrapper per referenced mesh and material. ")
		TEXT("Per-instance custom data is not modelled because it has no entity equivalent -- see NumCustomDataFloats for what a ")
		TEXT("translation would have to reproduce some other way.");

	return Report;
}

FSceneGraphPrefabInstances USceneGraphToolset::ListPrefabInstances(const FString& PrefabNameOrPath)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphPrefabInstances Result;
	BeginCoverage(Result.Coverage, TEXT("Loaded editor placements of exact prefab: ") + PrefabNameOrPath,
		{ TEXT("Instances"), TEXT("RootOverrideState") });
	if (!RequireGameThread(Result.Coverage, TEXT("ListPrefabInstances")))
	{
		return Result;
	}

	const UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (Prefab == nullptr)
	{
		MarkUnavailable(Result.Coverage, TEXT("PrefabUnavailable"));
		return Result;
	}

	const TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	if (Roots.IsEmpty())
	{
		MarkUnavailable(Result.Coverage, TEXT("NoSceneGraphRoots"));
		RaiseError(TEXT("No level open for editing has a scene graph. Open a map and retry."));
		return Result;
	}

	TArray<TNonNullPtr<verse::component>> Components;
	for (const FLevelRoot& LevelRoot : Roots)
	{
		const FString LevelPackage = GetNameSafe(LevelRoot.Level->GetPackage());

		// Descends through instances on purpose: a placement inside another prefab's instance costs the same as a
		// top-level one and is what bNestedInsideAnotherInstance is for
		VisitEntitySubtree(LevelRoot.Root, Result.Coverage, [&](verse::entity* Entity)
		{
			if (Cast<UEntityPrefab>(Entity->GetClass()->ClassGeneratedBy) != Prefab)
			{
				return;
			}

			FSceneGraphPrefabInstance& Instance = Result.Instances.AddDefaulted_GetRef();
			Instance.EntityPath = Entity->GetPathName();
			Instance.ClassPath = Entity->GetClass()->GetPathName();
			Instance.ArchetypePath = Entity->GetArchetype() ? Entity->GetArchetype()->GetPathName() : FString();
			Instance.LevelPackage = LevelPackage;
			Instance.WorldLocation = UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetTranslation();
			Instance.ParentEntityPath = GetPathNameSafe(Entity->GetParentNative());

			// Root and its components only; descendants are the instance's interior and belong to a tree walk
			TArray<FSceneGraphOverrideEntry> Entries;
			DescribeOverrides(Entity, TEXT("entity"), Instance.OverriddenState, Entries);
			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				if (!IsValid(Component.Get()) || Component->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					MarkIncomplete(Result.Coverage, TEXT("NotFullyLoaded"));
					continue;
				}
				FString Unused;
				DescribeOverrides(Component, Component->GetName(), Unused, Entries);
			}
			Instance.NumRootOverrides = CountLeafOverrides(Entries);

			if (const verse::entity* Enclosing = FindEnclosingInstanceRoot(Entity))
			{
				Instance.bNestedInsideAnotherInstance = true;
				Instance.EnclosingInstanceOfPrefab = GetPathNameSafe(Enclosing->GetClass()->ClassGeneratedBy);
			}
		});
	}

	return Result;
}

namespace UE::SceneGraphToolset::Private
{
	static FString ArchetypePathOrEmpty(const UObject* Object)
	{
		return Object ? Object->GetPathName() : FString();
	}

	static int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides)
	{
		if (!Object->IsA<verse::transform_component>())
		{
			return 0;
		}
		static const FString LocalName = ::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")).ToString();
		static const FString GlobalName = ::Verse::Names::VersePropToUEFName(TEXT("GlobalTransformInternal")).ToString();
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : Overrides)
		{
			FString TopProperty;
			if (!Entry.PropertyPath.Split(TEXT("."), &TopProperty, nullptr))
			{
				TopProperty = Entry.PropertyPath;
			}
			Count += !Entry.bIntermediate && (TopProperty == LocalName || TopProperty == GlobalName) ? 1 : 0;
		}
		return Count;
	}

	/** InObject itself when it is a class default object, else the nearest outer that is one, else null */
	static const UObject* FindOwningClassDefaultObject(const UObject* InObject)
	{
		for (const UObject* Current = InObject; Current != nullptr; Current = Current->GetOuter())
		{
			if (Current->HasAnyFlags(RF_ClassDefaultObject))
			{
				return Current;
			}
		}
		return nullptr;
	}

	struct FArchetypeGraphBuilder
	{
		FSceneGraphArchetypeReport& Report;
		int32 MaxObjects;
		int32 MaxChainDepth;
		bool bIncludeOverrides;
		bool bIncludeProperties;
		TMap<UObject*, int32> ObjectIds;
		TArray<UObject*> Archetypes;
		TSet<UObject*> SourceObjects;
		bool bObjectLimitReached = false;

		int32 Intern(UObject* Object)
		{
			if (const int32* Existing = ObjectIds.Find(Object))
			{
				return *Existing;
			}
			if (MaxObjects >= 0 && Report.Objects.Num() >= MaxObjects)
			{
				bObjectLimitReached = true;
				Report.bTruncated = true;
				return INDEX_NONE;
			}
			const int32 Id = Report.Objects.Num();
			ObjectIds.Add(Object, Id);
			FSceneGraphArchetypeObject& Record = Report.Objects.AddDefaulted_GetRef();
			Record.Id = Id;
			Record.ObjectPath = Object->GetPathName();
			Record.ClassPath = Object->GetClass()->GetPathName();
			Record.OuterPath = ArchetypePathOrEmpty(Object->GetOuter());
			Record.bIsClassDefaultObject = Object->HasAnyFlags(RF_ClassDefaultObject);
			Record.bIsArchetypeObject = Object->HasAnyFlags(RF_ArchetypeObject);
			Record.ClassCDOPath = ArchetypePathOrEmpty(Object->GetClass()->GetDefaultObject(false));
			if (const UEntityPrefab* Prefab = Cast<UEntityPrefab>(Object->GetClass()->ClassGeneratedBy))
			{
				Record.ClassPrefabPath = Prefab->GetPathName();
			}
			// Searched through a helper rather than by walking a copy of Object in place: the null test that walk needs
			// makes the static analyzer treat Object itself as possibly null (C28182) for the rest of this function.
			if (const UObject* OwningCDO = FindOwningClassDefaultObject(Object))
			{
				Record.OwningCDOPath = OwningCDO->GetPathName();
				if (OwningCDO != Object)
				{
					Record.PathWithinCDO = Object->GetPathName(OwningCDO);
				}
				if (const UEntityPrefab* Prefab = Cast<UEntityPrefab>(OwningCDO->GetClass()->ClassGeneratedBy))
				{
					Record.OwningPrefabPath = Prefab->GetPathName();
				}
			}
			const UPackage* OuterPackage = Object->GetOutermost();
			const UPackage* StoragePackage = Object->GetPackage();
			Record.OuterPackageName = ArchetypePathOrEmpty(OuterPackage);
			Record.StoragePackageName = ArchetypePathOrEmpty(StoragePackage);
			Record.bInExternalPackage = StoragePackage != OuterPackage;
			Record.bStoragePackageDirty = StoragePackage && StoragePackage->IsDirty();
			Record.bNeedsLoad = Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
			UObject* Archetype = nullptr;
			if (!Record.bNeedsLoad)
			{
				if (const verse::entity* Entity = Cast<verse::entity>(Object))
				{
					Record.ParentEntityPath = ArchetypePathOrEmpty(Entity->GetParentNative());
				}
				Archetype = Object->GetArchetype();
				Record.ArchetypePath = ArchetypePathOrEmpty(Archetype);
				FOverridableManager* Manager = FOverridableManager::TryGet();
				Record.bOverrideTrackingEnabled = Manager && Manager->IsEnabled(Object);
				DescribeOverrides(Object, Record.ObjectPath, Record.OverriddenState, Record.Overrides);
				Record.NumOverriddenProperties = CountLeafOverrides(Record.Overrides);
				Record.NumPlacementOverrides = CountPlacementOverrides(Object, Record.Overrides);
				Record.bIsTransformComponent = Object->IsA<verse::transform_component>();
				Record.ReferencedAsset = DescribeReferencedAsset(Object);
				Record.RootOverrideOperation = Record.bOverrideTrackingEnabled ? TEXT("None") : TEXT("NotTracked");
				if (Record.bOverrideTrackingEnabled)
				{
					if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
					{
						Record.RootOverrideOperation = OverriddenOperationToString(Set->GetRootOverriddenPropertyNode().GetOperation());
					}
				}
				if (bIncludeProperties)
				{
					DescribeProperties(Object, UObject::StaticClass(), Record.Properties);
				}
				if (!bIncludeOverrides)
				{
					Record.Overrides.Reset();
				}
			}
			else
			{
				Record.OverriddenState = TEXT("NotInspected");
			}
			Archetypes.Add(Archetype);
			return Id;
		}

		void AddSource(UObject* Object, const FString& EntityPath, const TCHAR* Role)
		{
			if (SourceObjects.Contains(Object) || bObjectLimitReached)
			{
				return;
			}
			SourceObjects.Add(Object);
			FSceneGraphArchetypeSource& Source = Report.Sources.AddDefaulted_GetRef();
			Source.ObjectPath = ArchetypePathOrEmpty(Object);
			Source.EntityPath = EntityPath;
			Source.Role = Role;
			if (!IsValid(Object))
			{
				Source.Termination = TEXT("InvalidObject");
				Report.bHasIncompleteChains = true;
				MarkIncomplete(Report.Coverage, Source.Termination);
				return;
			}
			TSet<UObject*> Seen;
			UObject* Current = Object;
			while (Current)
			{
				if (!IsValid(Current))
				{
					Source.Termination = TEXT("InvalidObject");
					break;
				}
				if (Seen.Contains(Current))
				{
					Source.Termination = TEXT("Cycle");
					break;
				}
				if (Source.Chain.Num() >= MaxChainDepth)
				{
					Source.Termination = TEXT("MaxChainDepth");
					Report.bTruncated = true;
					break;
				}
				const int32 Id = Intern(Current);
				if (Id == INDEX_NONE)
				{
					Source.Termination = TEXT("MaxObjects");
					break;
				}
				Seen.Add(Current);
				Source.Chain.Add(Id);
				++Report.Objects[Id].NumSourceChains;
				if (Report.Objects[Id].bNeedsLoad)
				{
					Source.Termination = TEXT("NotFullyLoaded");
					break;
				}
				Current = Archetypes[Id];
			}
			if (!Current)
			{
				Source.bComplete = true;
				Source.Termination = TEXT("NoArchetype");
			}
			Report.bHasIncompleteChains |= !Source.bComplete;
			if (!Source.bComplete)
			{
				MarkIncomplete(Report.Coverage, Source.Termination);
			}
		}

		void Finish()
		{
			for (int32 Id = 0; Id < Report.Objects.Num(); ++Id)
			{
				if (const int32* ArchetypeId = ObjectIds.Find(Archetypes[Id]))
				{
					Report.Objects[Id].ArchetypeId = *ArchetypeId;
				}
			}
		}
	};

	static FSceneGraphArchetypeReport BuildArchetypeGraph(TArray<FLevelRoot> Roots, FSceneGraphArchetypeReport Report, int32 MaxEntities,
		int32 MaxObjects, int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
	{
		Roots.Sort([](const FLevelRoot& A, const FLevelRoot& B) { return A.Root->GetPathName() < B.Root->GetPathName(); });
		TArray<verse::entity*> Pending;
		for (int32 Index = Roots.Num() - 1; Index >= 0; --Index)
		{
			Pending.Push(Roots[Index].Root);
		}
		if (MaxEntities == 0 || MaxObjects == 0)
		{
			Report.bTruncated = !Pending.IsEmpty();
			if (Report.bTruncated)
			{
				MarkIncomplete(Report.Coverage, MaxEntities == 0 ? TEXT("MaxEntities") : TEXT("MaxObjects"));
			}
			return Report;
		}
		FArchetypeGraphBuilder Builder{ Report, MaxObjects, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		TArray<TNonNullPtr<verse::component>> Components;
		while (!Pending.IsEmpty() && !Builder.bObjectLimitReached)
		{
			if (MaxEntities >= 0 && Report.NumEntitiesVisited >= MaxEntities)
			{
				Report.bTruncated = true;
				MarkIncomplete(Report.Coverage, TEXT("MaxEntities"));
				break;
			}
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Report.Warnings.Add(TEXT("Invalid entity, ownership cycle or repeated ownership; source survey stopped."));
				MarkIncomplete(Report.Coverage, TEXT("InvalidOwnership"));
				break;
			}
			Seen.Add(Entity);
			++Report.NumEntitiesVisited;
			const FString EntityPath = Entity->GetPathName();
			Builder.AddSource(Entity, EntityPath, TEXT("Entity"));
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Report.Warnings.Add(TEXT("Entity needs load/postload; its descendants and components were not inspected: ") + EntityPath);
				continue;
			}
			if (bIncludeComponents)
			{
				Components.Reset();
				Entity->GetComponents(Components);
				for (const TNonNullPtr<verse::component>& Component : Components)
				{
					Builder.AddSource(Component, EntityPath, TEXT("Component"));
					if (Builder.bObjectLimitReached)
					{
						break;
					}
				}
			}
			if (bIncludeSubobjects)
			{
				// Enumerate direct outers iteratively. Do not descend into child entities here: they
				// have their own source records and entity limit. Components can contain other subobjects.
				TArray<UObject*> Owners = { Entity };
				while (!Owners.IsEmpty() && !Builder.bObjectLimitReached)
				{
					UObject* Owner = Owners.Pop(EAllowShrinking::No);
					TArray<UObject*> Owned;
					GetObjectsWithOuter(Owner, Owned, EGetObjectsFlags::None);
					Owned.Sort([](const UObject& A, const UObject& B) { return A.GetPathName() < B.GetPathName(); });
					for (UObject* Object : Owned)
					{
						if (!IsValid(Object))
						{
							MarkIncomplete(Report.Coverage, TEXT("InvalidObject"));
							continue;
						}
						if (Object->IsA<verse::entity>())
						{
							continue;
						}
						if (!Object->IsA<verse::component>())
						{
							Builder.AddSource(Object, EntityPath, TEXT("Subobject"));
						}
						if (!Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
						{
							Owners.Push(Object);
						}
						else
						{
							MarkIncomplete(Report.Coverage, TEXT("NotFullyLoaded"));
						}
						if (Builder.bObjectLimitReached)
						{
							break;
						}
					}
				}
			}
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
		Builder.Finish();
		return Report;
	}
} // namespace UE::SceneGraphToolset::Private

FSceneGraphArchetypeReport USceneGraphToolset::GetObjectArchetypeChain(const FString& ObjectPath, int32 MaxChainDepth,
	bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage, TEXT("Loaded object: ") + ObjectPath, { TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, false);
	Report.Scope = TEXT("Loaded object: ") + ObjectPath;
	if (!IsInGameThread() || ObjectPath.IsEmpty() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetObjectArchetypeChain requires the game thread, a nonempty full object path and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	UObject* Object = FindObject<UObject>(nullptr, *ObjectPath);
	if (!IsValid(Object))
	{
		const FString Error = FString::Printf(TEXT("Object is not loaded: %s"), *ObjectPath);
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	const verse::entity* Entity = Cast<verse::entity>(Object);
	if (!Entity)
	{
		Entity = Object->GetTypedOuter<verse::entity>();
	}
	const TCHAR* Role = Object->IsA<verse::entity>() ? TEXT("Entity") : Object->IsA<verse::component>() ? TEXT("Component") : TEXT("Object");
	FArchetypeGraphBuilder Builder{ Report, MaxChainDepth, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
	Builder.AddSource(Object, Entity ? Entity->GetPathName() : FString(), Role);
	Builder.Finish();
	return Report;
}

FSceneGraphArchetypeReport USceneGraphToolset::GetWorldArchetypeGraph(const FString& RootEntityPath, int32 MaxEntities, int32 MaxObjects,
	int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage,
		RootEntityPath.IsEmpty() ? TEXT("Loaded editor Scene Graph roots; unloaded cells excluded") : TEXT("Loaded editor subtree: ") + RootEntityPath,
		{ TEXT("Entities"), TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	Report.Scope = RootEntityPath.IsEmpty()
		? TEXT("All loaded editor Scene Graph roots; unloaded cells and unrelated prefab assets excluded.")
		: TEXT("Loaded editor subtree: ") + RootEntityPath;
	if (bIncludeComponents)
	{
		Report.Coverage.IncludedData.Add(TEXT("Components"));
	}
	if (!IsInGameThread() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetWorldArchetypeGraph requires the game thread and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	if (!RootEntityPath.IsEmpty())
	{
		FLevelRoot Selected;
		if (!ResolveEditorSubtree(Roots, RootEntityPath, Selected))
		{
			const FString Error = TEXT("Root is not an entity in the loaded editor scene: ") + RootEntityPath;
			Report.Warnings.Add(Error);
			MarkUnavailable(Report.Coverage, TEXT("InvalidRoot"));
			RaiseError(Error);
			return Report;
		}
		Roots = { Selected };
	}
	if (Roots.IsEmpty())
	{
		const FString Error = TEXT("No loaded editor Scene Graph roots. Open a map and load the relevant cells.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	return BuildArchetypeGraph(MoveTemp(Roots), MoveTemp(Report), MaxEntities, MaxObjects, MaxChainDepth,
		bIncludeComponents, bIncludeSubobjects, bIncludeOverrides, bIncludeProperties);
}

FSceneGraphArchetypeReport USceneGraphToolset::GetPrefabArchetypeGraph(const FString& PrefabNameOrPath, int32 MaxEntities, int32 MaxObjects,
	int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage, TEXT("Prefab CDO tree: ") + PrefabNameOrPath, { TEXT("Entities"), TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	if (bIncludeComponents)
	{
		Report.Coverage.IncludedData.Add(TEXT("Components"));
	}
	if (!IsInGameThread() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetPrefabArchetypeGraph requires the game thread and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (!Prefab)
	{
		Report.Warnings.Add(TEXT("Candidate prefab could not be resolved."));
		MarkUnavailable(Report.Coverage, TEXT("PrefabUnavailable"));
		return Report;
	}
	Report.Scope = TEXT("Prefab CDO tree: ") + Prefab->GetPathName();
	Report.Coverage.Scope = Report.Scope;
	verse::entity* CDO = Prefab->GeneratedClass ? Prefab->GeneratedClass->GetDefaultObject<verse::entity>() : nullptr;
	if (!IsValid(CDO))
	{
		const FString Error = TEXT("Prefab has no entity CDO: ") + Prefab->GetPathName();
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	return BuildArchetypeGraph({ { nullptr, CDO } }, MoveTemp(Report), MaxEntities, MaxObjects, MaxChainDepth,
		bIncludeComponents, bIncludeSubobjects, bIncludeOverrides, bIncludeProperties);
}

namespace UE::SceneGraphToolset::Private
{
	static FSceneGraphPackingPackage DescribePackingPackage(IAssetRegistry& Registry, FName PackageName)
	{
		FSceneGraphPackingPackage Result;
		Result.PackageName = PackageName.ToString();
		FAssetPackageData Data;
		if (Registry.TryGetAssetPackageData(PackageName, Data) == UE::AssetRegistry::EExists::Exists)
		{
			Result.RegistryDiskSize = Data.DiskSize;
		}
		const UPackage* Package = FindPackage(nullptr, *Result.PackageName);
		Result.bLoaded = Package != nullptr;
		Result.bDirty = Package && Package->IsDirty();
		return Result;
	}
} // namespace UE::SceneGraphToolset::Private

FSceneGraphPrefabPackingContext USceneGraphToolset::GetPrefabPackingContext(const FString& PrefabNameOrPath, int32 MaxResults)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphPrefabPackingContext Report;
	BeginCoverage(Report.Coverage, TEXT("Prefab registry dependencies and loaded editor placements: ") + PrefabNameOrPath,
		{ TEXT("DerivedPrefabs"), TEXT("PackageMetadata"), TEXT("PackageReferences"), TEXT("LoadedPlacements"), TEXT("RootOverrideState") });
	if (!IsInGameThread())
	{
		const FString Error = TEXT("GetPrefabPackingContext requires the editor game thread.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		RaiseError(Error);
		return Report;
	}
	UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		Report.Warnings.Add(TEXT("Candidate prefab could not be resolved or has no generated class."));
		MarkUnavailable(Report.Coverage, TEXT("PrefabUnavailable"));
		return Report;
	}
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	Report.PrefabPath = Prefab->GetPathName();
	Report.CDOPath = ArchetypePathOrEmpty(Prefab->GeneratedClass->GetDefaultObject(false));
	Report.AccessSpecifier = GetAccessSpecifierString(Prefab);
	Report.Package = DescribePackingPackage(Registry, Prefab->GetPackage()->GetFName());
	Report.bRegistryStillLoading = Registry.IsLoadingAssets();
	if (Report.bRegistryStillLoading)
	{
		MarkIncomplete(Report.Coverage, TEXT("RegistryLoading"));
	}
	const FString CandidateClass = Prefab->GeneratedClass->GetPathName();

	TArray<FAssetData> Assets;
	Registry.GetAssets(MakePrefabFilter(), Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
	TArray<FString> Parents;
	TArray<bool> Inferred;
	TMap<FString, int32> ClassToAsset;
	for (const FAssetData& Asset : Assets)
	{
		FString Parent;
		bool bDerivesFromPrefab = false;
		ReadParentClassTag(Asset, Parent, bDerivesFromPrefab);
		Report.NumPrefabsMissingParentTags += Parent.IsEmpty() ? 1 : 0;
		Parents.Add(Parent);
		FString GeneratedClass;
		const bool bInferred = !Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, GeneratedClass) || GeneratedClass.IsEmpty();
		GeneratedClass = bInferred ? Asset.GetObjectPathString() + TEXT("_C") : FPackageName::ExportTextPathToObjectPath(GeneratedClass);
		Inferred.Add(bInferred);
		Report.NumInferredGeneratedClassPaths += bInferred ? 1 : 0;
		ClassToAsset.Add(GeneratedClass, Parents.Num() - 1);
	}
	for (int32 Index = 0; Index < Assets.Num(); ++Index)
	{
		FString Parent = Parents[Index];
		TSet<FString> Seen;
		int32 Depth = 1;
		bool bCycle = false;
		while (!Parent.IsEmpty())
		{
			if (Seen.Contains(Parent))
			{
				bCycle = true;
				break;
			}
			if (Parent == CandidateClass)
			{
				if (MaxResults >= 0 && Report.DerivedPrefabs.Num() >= MaxResults)
				{
					Report.bDerivedPrefabsTruncated = true;
				}
				else
				{
					FSceneGraphDerivedPrefab& Derived = Report.DerivedPrefabs.AddDefaulted_GetRef();
					Derived.PrefabPath = Assets[Index].GetObjectPathString();
					Derived.ParentClassPath = Parents[Index];
					Derived.InheritanceDepth = Depth;
					Derived.bGeneratedClassPathInferred = Inferred[Index];
					Derived.Package = DescribePackingPackage(Registry, Assets[Index].PackageName);
				}
				break;
			}
			Seen.Add(Parent);
			const int32* ParentIndex = ClassToAsset.Find(Parent);
			if (!ParentIndex)
			{
				if (!Parent.StartsWith(TEXT("/Script/")))
				{
					MarkIncomplete(Report.Coverage, TEXT("ParentClassUnresolved"));
				}
				break;
			}
			Parent = Parents[*ParentIndex];
			++Depth;
		}
		// Only a walk that revisited a class is a cycle. Every healthy chain also ends with its last parent in Seen, because
		// the native root (or an unresolved parent) is added to Seen just before the lookup miss breaks the loop.
		if (bCycle)
		{
			MarkIncomplete(Report.Coverage, TEXT("ParentClassCycle"));
		}
	}

	auto DescribePackages = [&](TArray<FName>& Packages, TArray<FSceneGraphPackingPackage>& Output, bool& bTruncated)
	{
		Packages.Sort(FNameLexicalLess());
		for (FName Package : Packages)
		{
			if (MaxResults >= 0 && Output.Num() >= MaxResults)
			{
				bTruncated = true;
				break;
			}
			Output.Add(DescribePackingPackage(Registry, Package));
		}
	};
	TArray<FName> Referencers;
	TArray<FName> Dependencies;
	if (!Registry.GetReferencers(Prefab->GetPackage()->GetFName(), Referencers))
	{
		MarkIncomplete(Report.Coverage, TEXT("ReferencersUnavailable"));
	}
	if (!Registry.GetDependencies(Prefab->GetPackage()->GetFName(), Dependencies))
	{
		MarkIncomplete(Report.Coverage, TEXT("DependenciesUnavailable"));
	}
	DescribePackages(Referencers, Report.ReferencerPackages, Report.bReferencersTruncated);
	DescribePackages(Dependencies, Report.DependencyPackages, Report.bDependenciesTruncated);

	TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	Roots.Sort([](const FLevelRoot& A, const FLevelRoot& B) { return A.Root->GetPathName() < B.Root->GetPathName(); });
	TArray<verse::entity*> Pending;
	for (int32 Index = Roots.Num() - 1; Index >= 0; --Index)
	{
		Pending.Push(Roots[Index].Root);
	}
	TSet<verse::entity*> SeenEntities;
	TArray<TNonNullPtr<verse::entity>> Children;
	TArray<TNonNullPtr<verse::component>> Components;
	while (!Pending.IsEmpty())
	{
		verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
		if (!IsValid(Entity) || SeenEntities.Contains(Entity) || Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
		{
			Report.Warnings.Add(TEXT("Invalid, incompletely loaded or multiply-owned entity; loaded placement survey stopped."));
			MarkIncomplete(Report.Coverage, TEXT("InvalidOwnership"));
			Report.bLoadedPlacementsTruncated = true;
			break;
		}
		SeenEntities.Add(Entity);
		if (Entity->IsA(Prefab->GeneratedClass))
		{
			if (MaxResults >= 0 && Report.LoadedPlacements.Num() >= MaxResults)
			{
				Report.bLoadedPlacementsTruncated = true;
				break;
			}
			FSceneGraphPackingPlacement& Placement = Report.LoadedPlacements.AddDefaulted_GetRef();
			Placement.EntityPath = Entity->GetPathName();
			Placement.ClassPath = Entity->GetClass()->GetPathName();
			Placement.ArchetypePath = ArchetypePathOrEmpty(Entity->GetArchetype());
			Placement.bDerivedClass = Entity->GetClass() != Prefab->GeneratedClass;
			Placement.bNestedInPrefab = FindEnclosingInstanceRoot(Entity) != nullptr;
			Placement.Package = DescribePackingPackage(Registry, Entity->GetPackage()->GetFName());
			auto CountObject = [&](UObject* Object)
			{
				FOverridableManager* Manager = FOverridableManager::TryGet();
				if (!IsValid(Object) || Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) || !Manager || !Manager->IsEnabled(Object))
				{
					++Placement.NumRootUntrackedObjects;
					return;
				}
				FString State;
				TArray<FSceneGraphOverrideEntry> Overrides;
				DescribeOverrides(Object, Object->GetName(), State, Overrides);
				Placement.NumRootOverrides += CountLeafOverrides(Overrides);
				Placement.NumRootPlacementOverrides += CountPlacementOverrides(Object, Overrides);
				if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
				{
					const EOverriddenPropertyOperation Operation = Set->GetRootOverriddenPropertyNode().GetOperation();
					Placement.NumRootWholeObjectOverrides +=
						Operation != EOverriddenPropertyOperation::None && Operation != EOverriddenPropertyOperation::Modified ? 1 : 0;
				}
			};
			CountObject(Entity);
			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				CountObject(Component);
			}
		}
		Children.Reset();
		Entity->GetEntities(Children);
		for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
		{
			Pending.Push(Children[Index]);
		}
	}
	if (Roots.IsEmpty())
	{
		Report.Warnings.Add(TEXT("No loaded editor Scene Graph roots; no live placement coverage."));
		MarkIncomplete(Report.Coverage, TEXT("NoSceneGraphRoots"));
	}
	Report.Warnings.Add(TEXT("Registry references are direct package dependencies; they do not prove property overrides or enumerate every ")
		TEXT("external reference. Loaded placement override counts cover roots/components only; use the archetype graph for descendants ")
		TEXT("and subobjects."));
	Report.Warnings.Add(TEXT("Packing policy is not evaluated. Package disk sizes are registry metadata; actual savings require inspecting ")
		TEXT("serialization and measuring saved/cooked output. Dirty or undiscovered packages may differ from this evidence."));
	if (Report.NumPrefabsMissingParentTags)
	{
		MarkIncomplete(Report.Coverage, TEXT("MissingParentMetadata"));
	}
	if (Report.NumInferredGeneratedClassPaths)
	{
		MarkIncomplete(Report.Coverage, TEXT("InferredGeneratedClassPaths"));
	}
	if (Report.bDerivedPrefabsTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxDerivedPrefabs"));
	}
	if (Report.bReferencersTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxReferencers"));
	}
	if (Report.bDependenciesTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxDependencies"));
	}
	if (Report.bLoadedPlacementsTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("LoadedPlacementsIncomplete"));
	}
	return Report;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphArchetypeChainsTest,
	"AIAssistant.Toolsets.SceneGraph.ArchetypeChains",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphArchetypeChainsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneGraphToolset::Private;
	// Transient fixtures only: two separate identities inherit from the same CDO.
	UObject* ObjectA = NewObject<USceneGraphToolsetTestObject>();
	UObject* ObjectB = NewObject<USceneGraphToolsetTestObject>();
	UObject* Archetype = ObjectA->GetArchetype();
	const bool bWasDirty = ObjectA->GetPackage()->IsDirty();
	FOverridableManager* Manager = FOverridableManager::TryGet();
	const bool bWasTracked = Manager && Manager->IsEnabled(ObjectA);
	FSceneGraphArchetypeReport Report;
	FArchetypeGraphBuilder Builder{ Report, 100, 64, true, false };
	Builder.AddSource(ObjectA, FString(), TEXT("Object"));
	Builder.AddSource(ObjectB, FString(), TEXT("Object"));
	Builder.Finish();
	TestEqual(TEXT("Separate instances keep separate source records"), Report.Sources.Num(), 2);
	if (TestTrue(TEXT("Both sources reach an archetype"), Report.Sources[0].Chain.Num() > 1 && Report.Sources[1].Chain.Num() > 1))
	{
		TestTrue(TEXT("Source identities are distinct"), Report.Sources[0].Chain[0] != Report.Sources[1].Chain[0]);
		TestEqual(TEXT("Exact shared archetype is emitted once"), Report.Sources[0].Chain[1], Report.Sources[1].Chain[1]);
		const int32 ArchetypeId = Report.Sources[0].Chain[1];
		TestEqual(TEXT("Archetype path is preserved"), Report.Objects[ArchetypeId].ObjectPath, Archetype->GetPathName());
		TestEqual(TEXT("Shared template records both observed dependencies"), Report.Objects[ArchetypeId].NumSourceChains, 2);
		TestTrue(TEXT("CDO is distinguished from instance"), Report.Objects[ArchetypeId].bIsClassDefaultObject);
		TestTrue(TEXT("World/transient instance has no enclosing CDO"), Report.Objects[Report.Sources[0].Chain[0]].OwningCDOPath.IsEmpty());
	}
	TestTrue(TEXT("Normal chains terminate completely"), Report.Sources[0].bComplete && Report.Sources[1].bComplete);
	TestFalse(TEXT("Normal report is not truncated"), Report.bTruncated);
	TestEqual(TEXT("Inspection preserves archetype"), ObjectA->GetArchetype(), Archetype);
	TestEqual(TEXT("Inspection preserves package dirty state"), ObjectA->GetPackage()->IsDirty(), bWasDirty);
	TestEqual(TEXT("Inspection does not enable override tracking"), Manager && Manager->IsEnabled(ObjectA), bWasTracked);

	FSceneGraphArchetypeReport DepthLimited;
	FArchetypeGraphBuilder DepthBuilder{ DepthLimited, 100, 1, false, false };
	DepthBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	DepthBuilder.Finish();
	TestEqual(TEXT("Depth includes source object"), DepthLimited.Sources[0].Chain.Num(), 1);
	TestEqual(TEXT("Depth limit is explicit"), DepthLimited.Sources[0].Termination, FString(TEXT("MaxChainDepth")));
	TestTrue(TEXT("Depth-limited chain is flagged incomplete"), DepthLimited.bTruncated && DepthLimited.bHasIncompleteChains);
	TestEqual(TEXT("Unreturned archetype identity remains visible"), DepthLimited.Objects[0].ArchetypePath, Archetype->GetPathName());
	TestEqual(TEXT("Missing record is not a fabricated ID"), DepthLimited.Objects[0].ArchetypeId, INDEX_NONE);

	FSceneGraphArchetypeReport ObjectLimited;
	FArchetypeGraphBuilder ObjectBuilder{ ObjectLimited, 1, 64, false, false };
	ObjectBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	ObjectBuilder.Finish();
	TestEqual(TEXT("Unique object cap is respected"), ObjectLimited.Objects.Num(), 1);
	TestEqual(TEXT("Object cap is explicit"), ObjectLimited.Sources[0].Termination, FString(TEXT("MaxObjects")));

	FSceneGraphArchetypeReport Cyclic;
	FArchetypeGraphBuilder CycleBuilder{ Cyclic, 100, 64, false, false };
	const int32 ObjectAId = CycleBuilder.Intern(ObjectA);
	CycleBuilder.Archetypes[ObjectAId] = ObjectA; // Simulated corrupt edge in the snapshot; never mutate the UObject.
	CycleBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	TestEqual(TEXT("Cycle detected without recursion"), Cyclic.Sources[0].Termination, FString(TEXT("Cycle")));
	TestFalse(TEXT("Cycle is not reported complete"), Cyclic.Sources[0].bComplete);

	TArray<FSceneGraphOverrideEntry> PlacementEntries;
	FSceneGraphOverrideEntry& Local = PlacementEntries.AddDefaulted_GetRef();
	Local.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")).ToString() + TEXT(".Translation");
	FSceneGraphOverrideEntry& Origin = PlacementEntries.AddDefaulted_GetRef();
	Origin.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("Origin")).ToString();
	FSceneGraphOverrideEntry& Intermediate = PlacementEntries.AddDefaulted_GetRef();
	Intermediate.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("GlobalTransformInternal")).ToString();
	Intermediate.bIntermediate = true;
	TestEqual(TEXT("Only leaf local/global transform overrides are placement"),
		CountPlacementOverrides(verse::transform_component::StaticClass()->GetDefaultObject(), PlacementEntries), 1);
	TestEqual(TEXT("Same property spelling on another object is not placement"), CountPlacementOverrides(ObjectA, PlacementEntries), 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphInspectionSemanticsTest,
	"AIAssistant.Toolsets.SceneGraph.InspectionSemantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphInspectionSemanticsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneGraphToolset::Private;

	// Native test CDO supplies the inherited public access value; all edits are on transient instances.
	USceneGraphToolsetTestObject* Object = NewObject<USceneGraphToolsetTestObject>();
	FOverridableManager& Manager = FOverridableManager::Get();
	Manager.Enable(Object);
	FOverriddenPropertySet* Set = Manager.GetOverriddenProperties(Object);
	if (!TestNotNull(TEXT("Fixture has override tracking"), Set))
	{
		return false;
	}
	Set->SetWasAdded(false);
	FSceneGraphVerseAccess StoredAccess;
	FSceneGraphFieldAccessInfo Access;
	bool bDeclaredHere = true;
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestFalse(TEXT("Presence is inherited"), bDeclaredHere);
	TestTrue(TEXT("Inherited field access resolves"), Access.bResolved);
	TestFalse(TEXT("Inherited public access is not a local edit"), Access.bHasInvalidLocalAccessOverride);
	TestEqual(TEXT("Effective inherited access"), Access.EffectiveReadAccess.Level, FString(TEXT("public")));
	TestEqual(TEXT("Declaration identity is exact"), Access.DeclaringObjectPath, Object->GetArchetype()->GetPathName());

	UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Object, FVerseAccessSpecifier(EVerseAccessLevel::Private));
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestTrue(TEXT("A changed inherited access value is diagnosed"), Access.bHasInvalidLocalAccessOverride);
	TestEqual(TEXT("Ignored local access does not change effective access"), Access.EffectiveReadAccess.Level, FString(TEXT("public")));

	UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Object, FVerseAccessSpecifier(EVerseAccessLevel::Public));
	Set->GetRootOverriddenPropertyNode().SetOperation(EOverriddenPropertyOperation::Replace);
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestFalse(TEXT("Whole-object replacement alone is not an access edit"), Access.bHasInvalidLocalAccessOverride);
	TArray<FSceneGraphPropertyValue> Properties;
	DescribeProperties(Object, UObject::StaticClass(), Properties);
	const FSceneGraphPropertyValue* Value = Properties.FindByPredicate(
		[](const FSceneGraphPropertyValue& Entry) { return Entry.RawName == TEXT("TestValue"); });
	if (TestNotNull(TEXT("Fixture property is inspectable"), Value))
	{
		TestTrue(TEXT("Whole-object Replace overrides a property without a child entry"), Value->bOverrideStateKnown && Value->bOverridden);
		TestEqual(TEXT("Effective operation retained"), Value->OverrideOperation, FString(TEXT("Replace")));
	}
	TestEqual(TEXT("Root replacement is inspectable"), GetRootOverrideOperation(Object), FString(TEXT("Replace")));
	Manager.Disable(Object);
	Properties.Reset();
	DescribeProperties(Object, UObject::StaticClass(), Properties);
	TestTrue(TEXT("Untracked is explicit, not a known false override"),
		!Properties.IsEmpty() && !Properties[0].bOverrideStateKnown && Properties[0].OverrideOperation == TEXT("NotTracked"));

	UEntityPrefab* Prefab = NewObject<UEntityPrefab>();
	auto Metadata = [&](const FAssetData& Data)
	{
		FSceneGraphPrefabDescription Description;
		BeginCoverage(Description.Coverage, TEXT("Metadata fixture"), { TEXT("VerseMetadata") });
		ReadPrefabVerseData(Prefab, Data, Description);
		return Description;
	};
	auto AssetWithTags = [](FAssetDataTagMap Tags)
	{
		return FAssetData(TEXT("/Temp/SceneGraphInspection"), TEXT("/Temp"), TEXT("SceneGraphInspection"),
			UEntityPrefab::StaticClass()->GetClassPathName(), MoveTemp(Tags));
	};
	const FSceneGraphPrefabDescription MissingEntry = Metadata(FAssetData());
	TestFalse(TEXT("Absent registry entry is unavailable metadata"), MissingEntry.bVerseRegistryEntryAvailable || MissingEntry.bVerseDataFromLastSave);
	const FSceneGraphPrefabDescription MissingTag = Metadata(AssetWithTags({}));
	TestTrue(TEXT("Entry without tag is not successfully read"),
		MissingTag.bVerseRegistryEntryAvailable && !MissingTag.bVerseMetadataTagAvailable && !MissingTag.bVerseDataFromLastSave);
	FAssetDataTagMap Tags;
	Tags.Add(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), TEXT("not a struct"));
	const FSceneGraphPrefabDescription Malformed = Metadata(AssetWithTags(Tags));
	TestTrue(TEXT("Malformed metadata stays unknown"),
		Malformed.bVerseMetadataTagAvailable && !Malformed.bVerseMetadataParsed && !Malformed.bVerseDataFromLastSave);
	TestEqual(TEXT("Malformed metadata reduces coverage"), Malformed.Coverage.Status, ESceneGraphCoverageStatus::Partial);
	Tags.FindChecked(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve()) = TEXT("(bIsConcrete=True)");
	const FSceneGraphPrefabDescription Valid = Metadata(AssetWithTags(Tags));
	TestTrue(TEXT("Valid metadata is read"), Valid.bVerseMetadataParsed && Valid.bVerseDataFromLastSave && Valid.bIsConcrete);
	TestEqual(TEXT("Valid metadata completes coverage"), Valid.Coverage.Status, ESceneGraphCoverageStatus::Complete);
	Tags.FindChecked(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve()) = TEXT("(bIsConcrete=True) trailing");
	TestFalse(TEXT("Trailing garbage is not accepted as valid metadata"), Metadata(AssetWithTags(Tags)).bVerseMetadataParsed);

	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewObject<verse::entity>(Root);
	if (!TestTrue(TEXT("Fixture child is attached"), Root->AddEntitiesNative({ Child })))
	{
		return false;
	}
	verse::transform_component* Transform = NewObject<verse::transform_component>(Child);
	if (!TestTrue(TEXT("Fixture transform is attached"), Child->AddComponentsNative({ Transform })))
	{
		return false;
	}
	FWalkOptions Options;
	Options.bDescendIntoNestedInstances = true;
	Options.bIncludeProperties = true;
	Options.bIncludeSubobjects = true;
	UObject* Wrapper = NewObject<USceneGraphToolsetTestObject>(Transform);
	UObject* NestedWrapper = NewObject<USceneGraphToolsetTestObject>(Wrapper);
	TArray<FSceneGraphEntityNode> Nodes;
	FWalkCounters Counters;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	if (TestEqual(TEXT("Complete tree contains root and child"), Nodes.Num(), 2))
	{
		TestEqual(TEXT("Entity path round trips"), FindObject<verse::entity>(nullptr, *Nodes[1].EntityPath), Child);
		TestEqual(TEXT("Actual parent path retained"), Nodes[1].ParentEntityPath, Root->GetPathName());
		TestFalse(TEXT("Identity defaults do not imply component presence"), Nodes[0].bHasTransformComponent);
		TestTrue(TEXT("Child has its identity transform component"), Nodes[1].bHasTransformComponent);
		TestTrue(TEXT("Local transform values are available"), Nodes[1].bHasLocalTransform);
		if (TestEqual(TEXT("Component row returned"), Nodes[1].Components.Num(), 1))
		{
			TestEqual(TEXT("Component path round trips"), FindObject<verse::transform_component>(nullptr, *Nodes[1].Components[0].ComponentPath), Transform);
			const FSceneGraphArchetypeReport Chain = USceneGraphToolset::GetObjectArchetypeChain(Nodes[1].Components[0].ComponentPath);
			TestEqual(TEXT("Tree identity feeds the object tool"), Chain.Sources.Num(), 1);
			const TArray<FSceneGraphSubobjectInfo>& Subobjects = Nodes[1].Components[0].Subobjects;
			TestTrue(TEXT("Nested subobjects carry exact identity and outer"), Subobjects.ContainsByPredicate([&](const FSceneGraphSubobjectInfo& Info)
			{
				return Info.ObjectPath == NestedWrapper->GetPathName() && Info.OuterPath == Wrapper->GetPathName();
			}));
		}
	}
	Nodes.Reset();
	Counters = {};
	Options.MaxDepth = 0;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Depth omission is partial without a node-limit truncation"),
		Counters.Coverage.Reasons.Contains(TEXT("MaxDepth")) && !Counters.bTruncated);
	FSceneGraphPrefabDescription Partial;
	Partial.PrefabPath = Prefab->GetPathName();
	Partial.NumEntitiesExpanded = 2;
	Partial.NumNodesReturned = Nodes.Num();
	Partial.Nodes = Nodes;
	MergeCoverage(Partial.Coverage, Counters.Coverage);
	LintPrefabDescription(Prefab, Partial);
	TestTrue(TEXT("Depth-limited lint discloses incomplete findings"),
		Partial.Findings.ContainsByPredicate([](const FSceneGraphFinding& Finding) { return Finding.Code == TEXT("FindingsPartialDueToTruncation"); }));
	Nodes.Reset();
	Counters = {};
	Options.MaxDepth = -1;
	Options.MaxNodes = 0;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Zero node budget discloses omitted data"), Nodes.IsEmpty() && Counters.Coverage.Reasons.Contains(TEXT("MaxNodes")));

	FLevelRoot Selected;
	TestTrue(TEXT("An attached descendant belongs to the requested root"), ResolveEditorSubtree({ { nullptr, Root } }, Child->GetPathName(), Selected));
	TestFalse(TEXT("Detached entities are outside the editor roots"), ResolveEditorSubtree({}, Root->GetPathName(), Selected));
	TestFalse(TEXT("Asset CDO is not an editor root"),
		ResolveEditorSubtree({ { nullptr, Root } }, verse::entity::StaticClass()->GetDefaultObject()->GetPathName(), Selected));

	// Use the same prefab creation path as the editor factory, without saving any asset.
	UEntityPrefab* FixturePrefab = Cast<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(verse::entity::StaticClass(),
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UEntityPrefab::StaticClass(), TEXT("SceneGraphInspectionPrefab")),
		BPTYPE_Normal));
	// Checked as a plain null test rather than through TestTrue so the static analyzer can see the dereferences below are safe
	UClass* FixtureClass = FixturePrefab ? FixturePrefab->GeneratedClass.Get() : nullptr;
	if (FixtureClass == nullptr)
	{
		AddError(TEXT("Transient prefab fixture did not compile."));
		return false;
	}
	verse::entity* Placement = NewObject<verse::entity>(GetTransientPackage(), FixtureClass);
	int32 Entities = 0;
	int32 Components = 0;
	int32 Instances = 0;
	TSet<const UEntityPrefab*> DistinctPrefabs;
	FSceneGraphCoverage CountCoverage;
	BeginCoverage(CountCoverage, TEXT("Selected placement"), { TEXT("Counts") });
	CountSubtree(Placement, Entities, Components, Instances, &DistinctPrefabs, CountCoverage);
	TestTrue(TEXT("A selected leaf prefab counts as one placement and one distinct prefab"), Instances == 1 && DistinctPrefabs.Num() == 1);
	verse::entity* NestedPlacement = NewObject<verse::entity>(Placement, FixtureClass);
	verse::entity* Interior = NewObject<verse::entity>(NestedPlacement);
	if (!TestTrue(TEXT("Nested fixture attached"),
		Placement->AddEntitiesNative({ NestedPlacement }) && NestedPlacement->AddEntitiesNative({ Interior })))
	{
		return false;
	}
	Entities = Components = Instances = 0;
	DistinctPrefabs.Reset();
	CountSubtree(Placement, Entities, Components, Instances, &DistinctPrefabs, CountCoverage);
	TestEqual(TEXT("Selected prefab root and nested placement both count"), Instances, 2);
	TestEqual(TEXT("Selected subtree includes its prefab in distinct count"), DistinctPrefabs.Num(), 1);
	Entities = Components = Instances = 0;
	CountSubtree(FixtureClass->GetDefaultObject<verse::entity>(), Entities, Components, Instances, nullptr, CountCoverage);
	TestEqual(TEXT("Prefab CDO itself is not a placement"), Instances, 0);
	Nodes.Reset();
	Counters = {};
	Options = {};
	Options.bWorld = true;
	WalkEntityTree(Placement, nullptr, {}, Placement->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Nested contents excluded with explicit partial coverage"),
		Nodes.Num() == 2 && Counters.Coverage.Status == ESceneGraphCoverageStatus::Partial
			&& Counters.Coverage.Reasons.Contains(TEXT("NestedInstancesExcluded")));
	TestEqual(TEXT("Returned placement count includes selected root"), Counters.NumPrefabInstanceRoots, 2);
	Partial = {};
	Partial.NumEntitiesExpanded = 3;
	Partial.NumNodesReturned = Nodes.Num();
	Partial.Nodes = Nodes;
	MergeCoverage(Partial.Coverage, Counters.Coverage);
	LintPrefabDescription(FixturePrefab, Partial);
	TestTrue(TEXT("Nested-limited lint discloses incomplete findings"),
		Partial.Findings.ContainsByPredicate([](const FSceneGraphFinding& Finding) { return Finding.Code == TEXT("FindingsPartialDueToTruncation"); }));
	FSceneGraphArchetypeReport EmptyBudget;
	BeginCoverage(EmptyBudget.Coverage, TEXT("Fixture"), { TEXT("Entities") });
	EmptyBudget = BuildArchetypeGraph({ { nullptr, Root } }, MoveTemp(EmptyBudget), 0, 10, 64, true, false, false, false);
	TestTrue(TEXT("Archetype zero budget is explicit"),
		EmptyBudget.Coverage.Status == ESceneGraphCoverageStatus::Partial && EmptyBudget.Coverage.Reasons.Contains(TEXT("MaxEntities")));
	return !HasAnyErrors();
}
#endif
