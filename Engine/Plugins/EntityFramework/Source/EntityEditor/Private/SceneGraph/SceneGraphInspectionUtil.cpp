// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/SceneGraphInspectionUtil.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Component.h"
#include "Containers/VersePath.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEntity.h"
#include "MeshEntityComponent.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "Misc/StringOutputDevice.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphEditorUtil.h"
#include "Templates/NonNullPointer.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

namespace UE::SceneGraphInspection
{
	void AppendCoverageGaps(TArray<ESceneGraphCoverageGap>& Gaps, const TArray<ESceneGraphCoverageGap>& Other)
	{
		for (const ESceneGraphCoverageGap Gap : Other)
		{
			Gaps.AddUnique(Gap);
		}
	}

	FSceneGraphEntityInfo MakeEntityInfo(verse::entity* Entity)
	{
		FSceneGraphEntityInfo Info;
		Info.Entity = Entity;
		Info.DisplayName = ::Verse::Names::UEPropToVerseName(Entity->GetFName());
		Info.EntityClass = Entity->GetClass();
		return Info;
	}

	FSceneGraphEntityComponentInfo MakeComponentInfo(verse::component* Component)
	{
		FSceneGraphEntityComponentInfo Info;
		Info.Component = Component;
		Info.ComponentName = ::Verse::Names::UEPropToVerseName(Component->GetFName());
		Info.ComponentClass = Component->GetClass();
		return Info;
	}

	FSceneGraphPrefabInfo MakePrefabInfo(UEntityPrefab* Prefab)
	{
		FSceneGraphPrefabInfo Out;
		Out.Prefab = Prefab;
		Out.Name = Prefab->GetName();
		Out.GeneratedClass = Prefab->GeneratedClass;
		Out.RootEntity = Cast<UBaseEntity>(Prefab->GeneratedClass->GetDefaultObject());
		Out.ParentClass = Prefab->ParentClass.Get();
		return Out;
	}

	FString GetLevelPackageName(const FLevelRoot& LevelRoot)
	{
		return LevelRoot.Level ? GetNameSafe(LevelRoot.Level->GetPackage()) : GetNameSafe(LevelRoot.Root->GetPackage());
	}

	TArray<FLevelRoot> GatherLevelRoots(UWorld& World)
	{
		TArray<FLevelRoot> Roots;

		// GetLevels() includes the persistent level
		for (ULevel* Level : World.GetLevels())
		{
			if (IsValid(Level) == false)
			{
				continue;
			}

			// Read-only lookup, so a level with no Scene Graph does not get a level-entity actor created for it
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

		return Roots;
	}

	UWorld* FindEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	TArray<FLevelRoot> GatherEditorLevelRoots()
	{
		UWorld* World = FindEditorWorld();
		return IsValid(World) ? GatherLevelRoots(*World) : TArray<FLevelRoot>();
	}

	bool RequireEditorLevelRoots(TArray<FLevelRoot>& OutRoots)
	{
		OutRoots = GatherEditorLevelRoots();
		if (!OutRoots.IsEmpty())
		{
			return true;
		}
		UKismetSystemLibrary::RaiseScriptError(TEXT("No level open for editing has a scene graph. Open a map and retry."));
		return false;
	}

	bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, verse::entity* Selected, FLevelRoot& OutRoot)
	{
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

	UEntityPrefab* GetGeneratingPrefab(const UClass* Class)
	{
		return Class ? Cast<UEntityPrefab>(Class->ClassGeneratedBy) : nullptr;
	}

	const UObject* FindOwningClassDefaultObject(const UObject* InObject)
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

	UObject* FindOwningClassDefaultObject(UObject* InObject)
	{
		return const_cast<UObject*>(FindOwningClassDefaultObject(static_cast<const UObject*>(InObject)));
	}

	void VisitEntitySubtree(verse::entity* InRoot, TArray<ESceneGraphCoverageGap>& Gaps, TFunctionRef<void(verse::entity*)> Visitor)
	{
		TArray<verse::entity*> Pending = { InRoot };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		while (!Pending.IsEmpty())
		{
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Gaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			Seen.Add(Entity);
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Gaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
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

	void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, TArray<ESceneGraphCoverageGap>& Gaps)
	{
		TArray<TNonNullPtr<verse::component>> Components;
		VisitEntitySubtree(InRoot, Gaps, [&OutEntities, &OutComponents, &OutInstanceRoots, OutDistinctPrefabs, &Components](verse::entity* Entity)
		{
			++OutEntities;
			Components.Reset();
			Entity->GetComponents(Components);
			OutComponents += Components.Num();
			if (!Entity->HasAnyFlags(RF_ClassDefaultObject))
			{
				if (const UEntityPrefab* InstanceOf = GetGeneratingPrefab(Entity->GetClass()))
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

	FARFilter MakePrefabFilter()
	{
		FARFilter Filter;
		// In-memory assets included on purpose: a prefab created or renamed in the editor and not yet saved is one the
		// caller can see in the content browser, so listing must show it and name resolution must find it
		Filter.bIncludeOnlyOnDiskAssets = false;
		Filter.bRecursiveClasses = true;
		Filter.ClassPaths.Add(UEntityPrefab::StaticClass()->GetClassPathName());
		return Filter;
	}

	// A prefab's generated class is "<PrefabName>_C" inside the prefab's own package, whereas a native Verse class
	// lives under /Script/ (".../Entity.entity"). The "_C" suffix on the object name is the load-free discriminator.
	bool IsPrefabGeneratedClassPath(const FString& ClassPath)
	{
		FString ObjectName;
		if (!ClassPath.Split(TEXT("."), nullptr, &ObjectName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			return false;
		}
		return ObjectName.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive) && !ClassPath.StartsWith(TEXT("/Script/"));
	}

	void ReadParentClassTag(const FAssetData& InAssetData, FString& OutParentClassPath, bool& bOutDerivesFromPrefab)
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
		bOutDerivesFromPrefab = IsPrefabGeneratedClassPath(OutParentClassPath);
	}

	void ReadGeneratedClassTag(const FAssetData& InAssetData, FString& OutClassPath, bool& bOutInferred)
	{
		// A generated class is always "<Asset>_C" in the asset's own package, so the fallback names the right class when the tag is missing.
		bOutInferred = !InAssetData.GetTagValue(FBlueprintTags::GeneratedClassPath, OutClassPath) || OutClassPath.IsEmpty();
		OutClassPath = bOutInferred ? InAssetData.GetObjectPathString() + TEXT("_C") : FPackageName::ExportTextPathToObjectPath(OutClassPath);
	}

	FString GetAccessSpecifierString(const UObject* Object)
	{
		const UPackage* Package = Object ? Object->GetPackage() : nullptr;
		return Package ? AssetAccessSpecifierAsText(Package->GetAssetAccessSpecifier()).ToString() : FString();
	}

	FString GetVersePathString(const UEntityPrefab* InPrefab)
	{
		const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(InPrefab));
		return AssetData.IsValid() ? AssetData.GetVersePath().ToString() : FString();
	}

	void BuildParentChain(const UEntityPrefab* InPrefab, FSceneGraphPrefabParentChain& OutChain, TSet<const UEntityPrefab*>& OutChainSet)
	{
		OutChain.ParentChain.Reset();
		OutChain.NativeBaseClass = nullptr;
		OutChainSet.Reset();

		UClass* Class = InPrefab ? InPrefab->GeneratedClass.Get() : nullptr;
		if (Class == nullptr)
		{
			return;
		}

		for (UClass* Super = Class->GetSuperClass(); Super != nullptr; Super = Super->GetSuperClass())
		{
			UEntityPrefab* BasePrefab = GetGeneratingPrefab(Super);
			if (BasePrefab == nullptr)
			{
				// First class not generated by a prefab is the native base; nothing above it can be a prefab either
				OutChain.NativeBaseClass = Super;
				break;
			}

			FSceneGraphPrefabChainLink& Link = OutChain.ParentChain.AddDefaulted_GetRef();
			Link.Prefab = MakePrefabInfo(BasePrefab);
			Link.PackageName = GetNameSafe(BasePrefab->GetPackage());
			Link.AccessSpecifier = GetAccessSpecifierString(BasePrefab);
			Link.VersePath = GetVersePathString(BasePrefab);

			OutChainSet.Add(BasePrefab);
		}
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

	const TCHAR* OverriddenOperationToString(const EOverriddenPropertyOperation Operation)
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

	TOptional<ESceneGraphOverrideOperation> ToSceneGraphOverrideOperation(const EOverriddenPropertyOperation Operation)
	{
		switch (Operation)
		{
		case EOverriddenPropertyOperation::Modified: return ESceneGraphOverrideOperation::Modified;
		case EOverriddenPropertyOperation::Replace: return ESceneGraphOverrideOperation::Replace;
		case EOverriddenPropertyOperation::Add: return ESceneGraphOverrideOperation::Add;
		case EOverriddenPropertyOperation::Remove: return ESceneGraphOverrideOperation::Remove;
		case EOverriddenPropertyOperation::SubObjectsShadowing: return ESceneGraphOverrideOperation::SubObjectsShadowing;
		case EOverriddenPropertyOperation::Externalized: return ESceneGraphOverrideOperation::Externalized;
		default: return TOptional<ESceneGraphOverrideOperation>();
		}
	}

	static const FOverriddenPropertySet* GetUsableOverrides(const UObject* Object)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		return Object && Manager && Manager->IsEnabled(Object) ? Manager->GetOverriddenProperties(Object) : nullptr;
	}

	FString GetRootOverrideOperation(const UObject* Object)
	{
		const FOverriddenPropertySet* Set = GetUsableOverrides(Object);
		return Set ? OverriddenOperationToString(Set->GetRootOverriddenPropertyNode().GetOperation()) : TEXT("NotTracked");
	}

	static EOverriddenPropertyOperation GetPropertyOverrideOperation(const FOverriddenPropertySet& Set, const FProperty* Property)
	{
		const FPropertyVisitorPath Path{FPropertyVisitorInfo(Property)};
		return Set.GetOverriddenPropertyOperation(Path.GetRootIterator());
	}

	/**
	 * The caller-facing path of a property: property names joined by dots, and a container element as its exported text,
	 * the same text the override system keys a map element by. An element is only ever the last segment.
	 */
	static FString BuildOverridePath(const FPropertyVisitorPath& Path, const FString& ElementText)
	{
		TStringBuilder<256> Builder;
		const int32 Num = Path.Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FPropertyVisitorInfo& Info = Path.GetPath()[Index];
			switch (Info.PropertyInfo)
			{
			case EPropertyVisitorInfoType::None:
			case EPropertyVisitorInfoType::StaticArrayIndex:
				if (Builder.Len() > 0)
				{
					Builder.Append(TEXT("."));
				}
				Builder.Append(Info.Property->GetName());
				break;
			default:
				Builder.Append(TEXT("."));
				Builder.Append(ElementText);
				break;
			}
		}
		return Builder.ToString();
	}

	bool IsSerializationBookkeeping(const ESceneGraphOverrideOperation Operation)
	{
		return Operation == ESceneGraphOverrideOperation::SubObjectsShadowing || Operation == ESceneGraphOverrideOperation::Externalized;
	}

	int32 CountLeafOverrides(const TArray<FSceneGraphOverrideEntry>& InEntries)
	{
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : InEntries)
		{
			Count += !Entry.bIntermediate && !IsSerializationBookkeeping(Entry.Operation) ? 1 : 0;
		}

		return Count;
	}

	void SetTopLevelProperty(FSceneGraphOverrideEntry& Entry, const FProperty& Property)
	{
		Entry.bTopLevelPropertyResolved = true;
		Entry.DisplayName = UE::SceneGraphEditorUtil::GetUserFacingPropertyDisplayName(TNotNull<const FProperty*>(&Property));
		Entry.bTopLevelTransient = Property.HasAnyPropertyFlags(CPF_Transient);
		Entry.bTopLevelDuplicateTransient = Property.HasAnyPropertyFlags(CPF_DuplicateTransient);
		Entry.bTopLevelSkipSerialization = Property.HasAnyPropertyFlags(CPF_SkipSerialization);
		Entry.bTopLevelAlwaysOverridden = Property.HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden);
	}

	void DescribeOverrides(UObject* InObject, FString& OutState, TArray<FSceneGraphOverrideEntry>& OutEntries)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		if (Manager == nullptr || InObject == nullptr || Manager->IsEnabled(InObject) == false)
		{
			OutState = TEXT("NotOverridable");
			return;
		}

		OutState = OverriddenStateToString(Manager->GetOverriddenState(InObject));
		if (Manager->GetOverriddenProperties(InObject) == nullptr)
		{
			return;
		}

		const int32 Begin = OutEntries.Num();
		InObject->GetClass()->Visit(InObject, [Manager, InObject, &OutEntries](const FPropertyVisitorContext& Context)
		{
			const FPropertyVisitorInfo& Info = Context.Path.Top();
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Info.Property);

			// A static array is one node and a map pair is keyed by its key, so these callbacks would repeat a node already visited.
			if ((Info.PropertyInfo == EPropertyVisitorInfoType::StaticArrayIndex && Info.Index > 0) || Info.PropertyInfo == EPropertyVisitorInfoType::MapValue)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Only a path ending on a recorded node is an override. The manager also answers Replace for an always-overridden
			// property that has no node, and answers the parent's operation as inherited below a Replace; neither is listed.
			bool bInherited = false;
			const FOverriddenPropertyNode* EndNode = nullptr;
			Manager->GetOverriddenPropertyOperation(InObject, Context.Path, &bInherited, &EndNode);
			if (bInherited || EndNode == nullptr)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}
			const EOverriddenPropertyOperation Recorded = EndNode->GetOperation();
			const TOptional<ESceneGraphOverrideOperation> Operation = ToSceneGraphOverrideOperation(Recorded);
			if (!Operation.IsSet())
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			const bool bContainerElement = Info.PropertyInfo != EPropertyVisitorInfoType::None && Info.PropertyInfo != EPropertyVisitorInfoType::StaticArrayIndex;
			FString ElementText;
			if (bContainerElement)
			{
				Info.Property->ExportTextItem_Direct(ElementText, Context.Data.PropertyData, /*DefaultValue*/ nullptr, /*Parent*/ nullptr, PPF_None);
			}
			UObject* ElementObject = ObjectProperty && bContainerElement ? ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData) : nullptr;

			FSceneGraphOverrideEntry& Entry = OutEntries.AddDefaulted_GetRef();
			Entry.Object = InObject;
			Entry.PropertyPath = BuildOverridePath(Context.Path, ElementText);
			Entry.Operation = Operation.GetValue();
			Entry.SubObject = ElementObject;
			const FProperty& TopLevel = *Context.Path.GetPath()[0].Property;
			Entry.TopLevelProperty = TopLevel.GetName();
			SetTopLevelProperty(Entry, TopLevel);

			// Nothing below a Replace, another object or a container element is listed, so an element is always the last segment.
			const bool bDescend = !ObjectProperty && !bContainerElement && Recorded != EOverriddenPropertyOperation::Replace;
			return bDescend ? EPropertyVisitorControlFlow::StepInto : EPropertyVisitorControlFlow::StepOver;
		});

		// The visit is depth-first, so an entry's listed descendants follow it directly. An entry with none is the change
		// itself, whatever the recorded node holds below it, which keeps the leaf count equal to the entries a caller can see.
		for (int32 Index = Begin; Index < OutEntries.Num(); ++Index)
		{
			OutEntries[Index].bIntermediate = Index + 1 < OutEntries.Num() && OutEntries[Index + 1].PropertyPath.StartsWith(OutEntries[Index].PropertyPath + TEXT("."));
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
		const UObject* DefaultObject = FindOwningClassDefaultObject(Archetype);
		if (DefaultObject == nullptr)
		{
			return nullptr;
		}

		bOutArchetypeIsDefaultObject = (DefaultObject == Archetype);
		return GetGeneratingPrefab(DefaultObject->GetClass());
	}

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

	/**
	 * The specifier text Verse sees, built the way the asset-reflection digest builds it
	 * (EntityFrameworkAssetTypes.cpp, FormatAccessSpecifier -- static there, so mirrored here): the level keyword in
	 * angle brackets, and for scoped the module paths sorted so the text is stable across runs.
	 */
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
	 * Declaration is answered the way VerseFieldsAPI.cpp answers it (WasSubobjectAddedHere): an override record that
	 * says Added, or no record at all, which is treated as declared here on purpose so a field nothing else claims is not locked.
	 */
	void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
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
	void ReadPrefabVerseData(const UEntityPrefab* InPrefab, const FAssetData& AssetData, FSceneGraphPrefabDescription& OutDescription)
	{
		if (AssetData.IsValid() == false)
		{
			// Nothing was read, so every field below keeps its default. Say so rather than let a reader -- or the lint --
			// take "no access authored" from what is really "no answer".
			OutDescription.bVerseDataFromLastSave = false;
			OutDescription.CoverageGaps.AddUnique(ESceneGraphCoverageGap::VerseRegistryEntryUnavailable);
			return;
		}

		OutDescription.VersePath = AssetData.GetVersePath().ToString();

		FString SimulationTag;
		OutDescription.bIsSimulationPrefab = AssetData.GetTagValue(EntityPrefabMetaData::Name_SimulationPrefabAssetRegistryTag.Resolve(), SimulationTag)
			&& SimulationTag.Equals(TEXT("True"), ESearchCase::IgnoreCase);

		FString MetaDataString;
		const bool bMetadataTagAvailable =
			AssetData.GetTagValue(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), MetaDataString);
		if (bMetadataTagAvailable)
		{
			FEntityPrefabMetaData MetaData;
			FStringOutputDevice ErrorPipe;
			const TCHAR* ImportResult = FEntityPrefabMetaData::StaticStruct()->ImportText(
				*MetaDataString, &MetaData, nullptr, PPF_None, &ErrorPipe, FEntityPrefabMetaData::StaticStruct()->GetName());

			if (ImportResult != nullptr && FString(ImportResult).TrimStartAndEnd().IsEmpty() && ErrorPipe.IsEmpty())
			{
				OutDescription.bVerseDataFromLastSave = true;
				OutDescription.bIsConcrete = MetaData.bIsConcrete;
				OutDescription.ReadAccess = DescribeVerseAccess(MetaData.ReadAccess);
				OutDescription.ConstructAccess = DescribeVerseAccess(MetaData.ConstructAccess);
			}
		}
		if (!OutDescription.bVerseDataFromLastSave)
		{
			OutDescription.CoverageGaps.AddUnique(bMetadataTagAvailable ?
				ESceneGraphCoverageGap::InvalidVerseMetadata : ESceneGraphCoverageGap::MissingVerseMetadata);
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
		Finding.ObjectPath = InObjectPath.IsEmpty() ? GetPathNameSafe(OutDescription.Prefab.Prefab) : InObjectPath;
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
	void LintPrefabDescription(const UEntityPrefab* InPrefab, FSceneGraphPrefabDescription& OutDescription)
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
				TEXT("The prefab's Verse metadata could not be read; CoverageGaps says whether the registry entry or its metadata tag ")
				TEXT("is missing or malformed. Access and concrete fields are defaults, not evidence of unauthored values."));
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
		// the entities that came back, so say when that is not the whole prefab: no finding on a truncated walk means
		// "not inspected", not "clean".
		if (OutDescription.NumEntitiesReturned < OutDescription.NumEntitiesExpanded ||
			OutDescription.CoverageGaps.Contains(ESceneGraphCoverageGap::InvalidOwnership) ||
			OutDescription.CoverageGaps.Contains(ESceneGraphCoverageGap::NotFullyLoaded) ||
			OutDescription.CoverageGaps.Contains(ESceneGraphCoverageGap::FieldAccessUnresolved))
		{
			AddFinding(OutDescription, TEXT("FindingsPartialDueToTruncation"), true, PrefabSubject,
				FString::Printf(TEXT("Per-entity findings cover %d of %d counted entities. Check bTruncated, each entity's ChildrenOmitted ")
					TEXT("and CoverageGaps before interpreting an empty finding list."),
					OutDescription.NumEntitiesReturned, OutDescription.NumEntitiesExpanded));
		}

		// Field access authored on a presence this prefab does not declare is recorded on the object but never reaches
		// Verse. The declaring object path identifies where the field's access can be authored.
		for (const FSceneGraphEntityDescription& Node : OutDescription.Entities)
		{
			if (Node.ParentId >= 0 && Node.FieldAccess.bHasInvalidLocalAccessOverride)
			{
				AddFinding(OutDescription, TEXT("StaleFieldAccessOnInheritedField"), true, Node.Entity.DisplayName,
					FString::Printf(TEXT("A local field access change on this inherited entity is ignored. Edit the declaration at %s instead."),
						*Node.FieldAccess.DeclaringObjectPath), GetPathNameSafe(Node.Entity.Entity));
			}

			for (const FSceneGraphComponentDescription& Component : Node.Components)
			{
				if (Component.FieldAccess.bHasInvalidLocalAccessOverride)
				{
					AddFinding(OutDescription, TEXT("StaleFieldAccessOnInheritedField"), true, Node.Entity.DisplayName + TEXT(".") + Component.Component.ComponentName,
						FString::Printf(TEXT("A local field access change on this inherited component is ignored. Edit the declaration at %s instead."),
							*Component.FieldAccess.DeclaringObjectPath), GetPathNameSafe(Component.Component.Component));
				}
			}
		}
	}

	/**
	 * Stopping at InBase keeps the engine plumbing (owner pointers, notification state, the entity's own owned-entities
	 * array) out of the answer and leaves what the Verse class actually authored. Verse mangles field names as
	 * "__verse_0x<hash>_<Name>"; Name is the tail.
	 */
	void DescribeProperties(const UObject* InObject, const UClass* InBase, TArray<FSceneGraphPropertyValue>& OutProperties)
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
	 * Found by reflection rather than by class, so it works for every flavour of Verse asset pointer without this
	 * module depending on them. The first non-null asset reference wins: these wrappers hold one.
	 */
	FString DescribeReferencedAsset(const UObject* InObject)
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

	void FWalkCounters::TallyObject(const UObject* InObject, const FString& InReferencedAsset)
	{
		FClassTally& Tally = ClassTallies.FindOrAdd(InObject->GetClass()->GetPathName());
		Tally.Count++;
		if (InReferencedAsset.IsEmpty() == false)
		{
			Tally.DistinctAssets.Add(InReferencedAsset);
		}
	}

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
		// Garbage is excluded at the source: an entity deleted through a transaction stays outered here, kept alive by the
		// undo buffer, and is a deletion rather than missing data.
		ForEachObjectWithOuter(InOwner, [OutList, &OutCount, &Counters](UObject* Object)
		{
			if (!IsValid(Object))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
				return;
			}
			if (Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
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
				Info.ReferencedAsset = FSoftObjectPath(ReferencedAsset);
				Info.NumNestedSubobjects = NumNested;
			}
		}, EGetObjectsFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage);
	}

	void EmitClassCounts(const FWalkCounters& Counters, TArray<FSceneGraphClassCount>& OutCounts, int32& OutTotal)
	{
		OutCounts.Reserve(Counters.ClassTallies.Num());
		OutTotal = 0;

		for (const TPair<FString, FWalkCounters::FClassTally>& Pair : Counters.ClassTallies)
		{
			FSceneGraphClassCount& Entry = OutCounts.AddDefaulted_GetRef();
			Entry.ClassPath = FSoftClassPath(Pair.Key);
			Entry.ClassName = FPackageName::ObjectPathToObjectName(Pair.Key);
			Entry.Count = Pair.Value.Count;
			Entry.NumDistinctReferencedAssets = Pair.Value.DistinctAssets.Num();
			OutTotal += Pair.Value.Count;
		}

		OutCounts.Sort([](const FSceneGraphClassCount& Left, const FSceneGraphClassCount& Right)
		{
			// Name breaks ties so repeated calls on an unchanged scene return the same order
			return Left.Count != Right.Count ? Left.Count > Right.Count : Left.ClassPath.ToString() < Right.ClassPath.ToString();
		});
	}

	void WalkEntityTree(verse::entity* RootEntity,
		const UEntityPrefab* Prefab,
		const TSet<const UEntityPrefab*>& ChainSet,
		const UPackage* HomePackage,
		const FWalkOptions& Options,
		TArray<FSceneGraphEntityDescription>& OutEntities,
		FWalkCounters& Counters)
	{
		if (IsValid(RootEntity) == false)
		{
			Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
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

		// Explicit stack rather than recursion so MaxEntities can stop the walk cleanly, and so the output order is
		// depth-first with children in authored order (pushed reversed, popped forwards)
		TArray<FPending> Stack;
		TSet<verse::entity*> Seen;
		Stack.Push({ RootEntity, -1, 0, false });

		TArray<TNonNullPtr<verse::component>> Components;
		TArray<TNonNullPtr<verse::entity>> Children;

		while (Stack.IsEmpty() == false)
		{
			if (Options.MaxEntities >= 0 && OutEntities.Num() >= Options.MaxEntities)
			{
				Counters.bTruncated = true;
				break;
			}

			const FPending Pending = Stack.Pop(EAllowShrinking::No);
			verse::entity* Entity = Pending.Entity;
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				continue;
			}
			Seen.Add(Entity);
			const bool bIsRoot = (Entity == RootEntity);

			FSceneGraphEntityDescription& Node = OutEntities.AddDefaulted_GetRef();
			Node.Id = OutEntities.Num() - 1;
			Node.ParentId = Pending.ParentId;
			Node.Depth = Pending.Depth;
			Node.Entity = MakeEntityInfo(Entity);
			Node.OuterPath = Entity->GetOuter() ? Entity->GetOuter()->GetPathName() : FString();
			Node.ParentEntity = Entity->GetParentNative();
			Counters.TallyObject(Entity, FString());

			// An instance root carries the instanced prefab's generated class. A prefab's own root carries its own generated
			// class and is not an instance of itself; a world walk's root may well be one. Answered before the origin
			// below, which needs it.
			if (Options.bWorld || bIsRoot == false)
			{
				if (UEntityPrefab* InstanceOf = GetGeneratingPrefab(Entity->GetClass()))
				{
					Node.bIsPrefabInstanceRoot = true;
					Node.InstanceOfPrefab = InstanceOf;
					Counters.NumPrefabInstanceRoots++;
				}
			}

			// Origin
			bool bArchetypeIsDefaultObject = false;
			UEntityPrefab* ArchetypePrefab = FindArchetypeOwningPrefab(Entity, bArchetypeIsDefaultObject);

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
					Node.OriginPrefab = ArchetypePrefab;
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
				Node.OriginPrefab = ArchetypePrefab;
			}
			else if (Node.bIsPrefabInstanceRoot && bArchetypeIsDefaultObject)
			{
				// A placement made in this prefab: archetyped straight to the instanced prefab's default object. An
				// instance root that came from a base is archetyped inside that base instead and falls through to
				// InheritedFromBase below, which is the truer answer for it -- the placement was not authored here.
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab;
			}
			else if (ArchetypePrefab == nullptr || ArchetypePrefab == Prefab)
			{
				Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
				Counters.NumAuthoredHere++;
			}
			else if (ChainSet.Contains(ArchetypePrefab))
			{
				Node.Origin = ESceneGraphEntityOrigin::InheritedFromBase;
				Node.OriginPrefab = ArchetypePrefab;
				Counters.NumInheritedFromBase++;
			}
			else
			{
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab;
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
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::LocalTransformUnavailable);
				}
			}

			// Only meaningful for placed entities; a prefab default object has no position in any world
			if (Options.bWorld && (!Node.bHasTransformComponent || Node.bHasLocalTransform))
			{
				Node.bHasGlobalTransform = true;
				Node.GlobalTranslation = UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetTranslation();
			}

			// Overrides on the entity object itself, then on each component as its own object
			DescribeOverrides(Entity, Node.OverriddenState, Node.Overrides);
			Node.RootOverrideOperation = GetRootOverrideOperation(Entity);
			Counters.NumOverriddenProperties += CountLeafOverrides(Node.Overrides);

			// A prefab's root is its class default object, not a field of anything, so "declared here" has no meaning for
			// it and its override record would report it as inherited
			if (Options.bWorld || bIsRoot == false)
			{
				DescribeFieldAccess(Entity, Node.FieldReadAccess, Node.bFieldDeclaredHere, Node.FieldAccess);
				if (!Node.FieldAccess.bResolved)
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::FieldAccessUnresolved);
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
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
					continue;
				}
				FSceneGraphComponentDescription& ComponentInfo = Node.Components.AddDefaulted_GetRef();
				ComponentInfo.Component = MakeComponentInfo(Component.Get());
				ComponentInfo.OuterPath = Component->GetOuter() ? Component->GetOuter()->GetPathName() : FString();
				ComponentInfo.RootOverrideOperation = GetRootOverrideOperation(Component.Get());
				Counters.TallyObject(Component.Get(), FString());
				GatherSubobjects(Component.Get(),
					Options.bIncludeSubobjects ? &ComponentInfo.Subobjects : nullptr,
					ComponentInfo.NumSubobjects,
					Counters);
				DescribeOverrides(Component, ComponentInfo.OverriddenState, ComponentInfo.Overrides);
				Counters.NumOverriddenProperties += CountLeafOverrides(ComponentInfo.Overrides);
				DescribeFieldAccess(Component.Get(), ComponentInfo.FieldReadAccess, ComponentInfo.bFieldDeclaredHere, ComponentInfo.FieldAccess);
				if (!ComponentInfo.FieldAccess.bResolved)
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::FieldAccessUnresolved);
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
				Node.ChildrenOmitted = ESceneGraphChildrenOmission::NestedPrefabInstance;
				continue;
			}

			if (Options.MaxDepth >= 0 && Pending.Depth >= Options.MaxDepth)
			{
				Node.ChildrenOmitted = ESceneGraphChildrenOmission::MaxDepth;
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

	int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides)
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

	int32 FArchetypeGraphBuilder::Intern(UObject* Object)
	{
		if (const int32* Existing = ObjectIds.Find(Object))
		{
			return *Existing;
		}
		// Records added before this builder keep their links; the snapshot only has to cover the ids this builder hands out.
		if (Archetypes.Num() < Report.Objects.Num())
		{
			Archetypes.SetNumZeroed(Report.Objects.Num());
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
		Record.Object = Object;
		Record.ObjectClass = Object->GetClass();
		Record.OuterPath = GetPathNameSafe(Object->GetOuter());
		Record.bIsClassDefaultObject = Object->HasAnyFlags(RF_ClassDefaultObject);
		Record.bIsArchetypeObject = Object->HasAnyFlags(RF_ArchetypeObject);
		Record.ClassDefaultObject = Object->GetClass()->GetDefaultObject(false);
		Record.ClassPrefab = GetGeneratingPrefab(Object->GetClass());
		// Searched through the helper rather than by walking a copy of Object in place: the null test that walk needs
		// makes the static analyzer treat Object itself as possibly null (C28182) for the rest of this function.
		if (UObject* OwningDefaultObject = FindOwningClassDefaultObject(Object))
		{
			Record.OwningClassDefaultObject = OwningDefaultObject;
			if (OwningDefaultObject != Object)
			{
				Record.PathWithinOwningClassDefaultObject = Object->GetPathName(OwningDefaultObject);
			}
			Record.OwningPrefab = GetGeneratingPrefab(OwningDefaultObject->GetClass());
		}
		const UPackage* OuterPackage = Object->GetOutermost();
		const UPackage* StoragePackage = Object->GetPackage();
		Record.OuterPackageName = GetNameSafe(OuterPackage);
		Record.StoragePackageName = GetNameSafe(StoragePackage);
		Record.bInExternalPackage = StoragePackage != OuterPackage;
		Record.bStoragePackageDirty = StoragePackage && StoragePackage->IsDirty();
		Record.bNeedsLoad = Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
		UObject* Archetype = nullptr;
		if (!Record.bNeedsLoad)
		{
			if (verse::entity* Entity = Cast<verse::entity>(Object))
			{
				Record.ParentEntity = Entity->GetParentNative();
			}
			Archetype = Object->GetArchetype();
			Record.Archetype = Archetype;
			FOverridableManager* Manager = FOverridableManager::TryGet();
			Record.bOverrideTrackingEnabled = Manager && Manager->IsEnabled(Object);
			DescribeOverrides(Object, Record.OverriddenState, Record.Overrides);
			Record.NumOverriddenProperties = CountLeafOverrides(Record.Overrides);
			Record.NumPlacementOverrides = CountPlacementOverrides(Object, Record.Overrides);
			Record.bIsTransformComponent = Object->IsA<verse::transform_component>();
			Record.ReferencedAsset = FSoftObjectPath(DescribeReferencedAsset(Object));
			Record.RootOverrideOperation = GetRootOverrideOperation(Object);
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

	void FArchetypeGraphBuilder::AddSource(UObject* Object, UBaseEntity* Entity, ESceneGraphArchetypeSourceRole Role)
	{
		if (SourceObjects.Contains(Object) || bObjectLimitReached)
		{
			return;
		}
		SourceObjects.Add(Object);
		FSceneGraphArchetypeSource& Source = Report.Sources.AddDefaulted_GetRef();
		Source.Object = Object;
		Source.Entity = Entity;
		Source.Role = Role;
		TSet<UObject*> Seen;
		UObject* Current = Object;
		while (Current)
		{
			if (!IsValid(Current))
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::InvalidObject;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
				break;
			}
			if (Seen.Contains(Current))
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::Cycle;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::ArchetypeCycle);
				break;
			}
			if (Source.Chain.Num() >= MaxChainDepth)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::MaxChainDepth;
				Report.bTruncated = true;
				break;
			}
			const int32 Id = Intern(Current);
			if (Id == INDEX_NONE)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::MaxObjects;
				break;
			}
			Seen.Add(Current);
			Source.Chain.Add(Id);
			++Report.Objects[Id].NumSourceChains;
			if (Report.Objects[Id].bNeedsLoad)
			{
				Source.ChainEnd = ESceneGraphArchetypeChainEnd::NotFullyLoaded;
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				break;
			}
			Current = Archetypes[Id];
		}
		if (Source.ChainEnd != ESceneGraphArchetypeChainEnd::NoArchetype)
		{
			++Report.NumIncompleteChains;
		}
	}

	void FArchetypeGraphBuilder::Finish()
	{
		for (int32 Id = 0; Id < Archetypes.Num(); ++Id)
		{
			if (const int32* ArchetypeId = ObjectIds.Find(Archetypes[Id]))
			{
				Report.Objects[Id].ArchetypeId = *ArchetypeId;
			}
		}
	}

	void BuildArchetypeGraph(const TArray<verse::entity*>& Roots, FSceneGraphArchetypeReport& Report, int32 MaxEntities, int32 MaxObjects,
		int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
	{
		// Popped from the end, so sorted descending to visit the roots in path order
		TArray<verse::entity*> Pending = Roots;
		Pending.Sort([](const verse::entity& A, const verse::entity& B) { return A.GetPathName() > B.GetPathName(); });
		if (MaxEntities == 0 || MaxObjects == 0)
		{
			Report.bTruncated = !Pending.IsEmpty();
			return;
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
				break;
			}
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			Seen.Add(Entity);
			++Report.NumEntitiesVisited;
			Builder.AddSource(Entity, Entity, ESceneGraphArchetypeSourceRole::Entity);
			// The source records the entity as NotFullyLoaded; what hangs off it cannot be read either.
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				continue;
			}
			if (bIncludeComponents)
			{
				Components.Reset();
				Entity->GetComponents(Components);
				for (const TNonNullPtr<verse::component>& Component : Components)
				{
					Builder.AddSource(Component, Entity, ESceneGraphArchetypeSourceRole::Component);
					if (Builder.bObjectLimitReached)
					{
						break;
					}
				}
			}
			if (bIncludeSubobjects)
			{
				// Direct outers, iteratively. Child entities are not entered here: they are sources of their own, under
				// the entity cap. Components can own further subobjects.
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
							Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
							continue;
						}
						if (Object->IsA<verse::entity>())
						{
							continue;
						}
						if (!Object->IsA<verse::component>())
						{
							Builder.AddSource(Object, Entity, ESceneGraphArchetypeSourceRole::Subobject);
						}
						if (!Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
						{
							Owners.Push(Object);
						}
						else
						{
							Report.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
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
	}
}
