// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/OverrideOperations.h"

#include "HAL/IConsoleManager.h"
#include "Logging/LogCategory.h"
#include "ScopedTransaction.h"
#include "Algo/Copy.h"
#include "Engine/Engine.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverrideEventHelper.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogOverrideOps, Display, All);

#define LOCTEXT_NAMESPACE "OverrideOperations"

namespace UE::OverrideOperations
{
	
static FAutoConsoleCommand CommandResetObject(
	TEXT("Obj.Reset"),
	TEXT("Resets the object and subobjects to its defaults. Args: Path"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.IsEmpty())
			{
				UE_LOGF(LogOverrideOps, Display, "Missing object path argument.");
				return;
			}
			
			const FString& ObjectPath = Args[0];
			UObject* Object = FindFirstObject<UObject>(ObjectPath);
			if (!IsValid(Object))
			{
				UE_LOGF(LogOverrideOps, Display, "Unable to find valid object with path '%ls'.", *ObjectPath);
				return;
			}

			FString Name = Object->GetName();
			
			FScopedTransaction ScopedTransaction(LOCTEXT("ResetObject", "Reset Object"));
			if (!ResetObjectTree(Object))
			{
				UE_LOGF(LogOverrideOps, Warning, "Failed resetting object %ls.", *Name);
				return;
			}
			UE_LOGF(LogOverrideOps, Display, "Resetted object %ls.", *Name);
		}),
	ECVF_Default
	);
	
namespace Private
{
	
/** Helper that retrieves all subobjects of Object that are referenced from within its object tree. */
template<typename PredicateType>
static void GetReferencedSubObjects(TSet<TNotNull<UObject*>>& OutObjects, TNotNull<UObject*> Object, bool bIncludeNested, PredicateType&& Predicate)
{
	OutObjects.Reset();
	
	UObject* Root = Object;
	do
	{
		UObject* Archetype = Root->GetArchetype();
		if (Archetype->HasAnyFlags(RF_ClassDefaultObject))
		{
			break;
		}
		
		Root = Root->GetOuter();
	} while (Root);
	
	if (!Root)
	{
		ensureMsgf(Root, TEXT("Expected object to have a root."));
		return;
	}
	
	Root->GetClass()->Visit(Root, [&OutObjects, Object, bIncludeNested, &Predicate](const FPropertyVisitorContext& Context)
		{
			check(Context.Path.Num() > 0);
		
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Context.Path.Top().Property))
			{
				check(Context.Data.PropertyData);
			
				UObject* SubObject = ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData);
				if (!SubObject
					|| !(bIncludeNested ? SubObject->IsIn(Object) : SubObject->GetOuter() == Object)
					|| OutObjects.Contains(SubObject)
					|| !Predicate(SubObject))
				{
					return EPropertyVisitorControlFlow::StepOver;
				}
				
				OutObjects.Add(SubObject);
			}
			return EPropertyVisitorControlFlow::StepInto;
		});
}

/** Retrieves the object and all its descendants that are relevant and referenced from within the object's tree. */
static bool GetObjectTree(TSet<TNotNull<UObject*>>& OutObjects, TNotNull<UObject*> Object)
{
	auto IsRelevantObject = [](TNotNull<const UObject*> SubObject)
		{
			return IsValidChecked(SubObject) && !SubObject->HasAnyFlags(RF_MirroredGarbage | RF_Transient);
		};
		
	if (!IsRelevantObject(Object))
	{
		return false;
	}
	
	constexpr bool bIncludeNested = true;
	GetReferencedSubObjects(OutObjects, Object, bIncludeNested, IsRelevantObject);
	OutObjects.Add(Object);
	return true;
}

static void PrepopulateInstancingGraphRecursive(FObjectInstancingGraph& InstancingGraph, const TSet<TNotNull<UObject*>>& ObjectTree,
	TNotNull<UObject*> Object)
{
	ForEachObjectWithOuter(Object, [&InstancingGraph, &ObjectTree](UObject* SubObject)
		{
			if (ObjectTree.Contains(SubObject))
			{
				// If the subobject is not inherited, it might be removed by the reset, so we skip it.
				TNotNull<UObject*> SubObjectArchetype = SubObject->GetArchetype();
				if (!SubObjectArchetype->HasAnyFlags(RF_ClassDefaultObject))
				{
					InstancingGraph.PrepopulateWithInstance(SubObject, SubObjectArchetype);
					PrepopulateInstancingGraphRecursive(InstancingGraph, ObjectTree, SubObject);
				}
			}
		}, EGetObjectsFlags::None, RF_MirroredGarbage | RF_Transient);
}
	
/** Helper function that fills the instancing graph from the root and object tree with relevant objects. */
static void PrepopulateInstancingGraph(FObjectInstancingGraph& InstancingGraph, TNotNull<UObject*> Root, const TSet<TNotNull<UObject*>>& ObjectTree)
{
	PrepopulateInstancingGraphRecursive(InstancingGraph, ObjectTree, Root);
	InstancingGraph.SetDestinationRoot(Root);
}	
	
static void ResetObjectInternal(TNotNull<UObject*> Object, FObjectInstancingGraph& InstancingGraph,
	const TFunction<bool(TNotNull<const FProperty*>)>& PropertyPredicate)
{
	TNotNull<UClass*> ObjectClass = Object->GetClass();
	
	TArray<TNotNull<FProperty*>> PropertiesToReset;
	for (TFieldIterator<FProperty> PropIt(ObjectClass); PropIt; ++PropIt)
	{
		TNotNull<FProperty*> Property = *PropIt;
		if (!PropertyPredicate || PropertyPredicate(Property))
		{
			PropertiesToReset.Add(Property);
		}
	}
	
	if (PropertiesToReset.IsEmpty())
	{
		return;
	}
	
	for (TNotNull<FProperty*> Property : PropertiesToReset)
	{
		FEditPropertyChain Chain;
		Chain.AddTail(Property);
		Object->PreEditChange(Chain);
	}
	
	TNotNull<UObject*> Archetype = Object->GetArchetype();
	TNotNull<UClass*> ArchetypeClass = Archetype->GetClass();
	const bool bUsesDynamicInstancing = ObjectClass->ShouldUseDynamicSubobjectInstancing();
	for (TNotNull<FProperty*> Property : PropertiesToReset)
	{
		// Reset the value to its default.
		Property->CopyCompleteValue_InContainer(Object, Archetype);

		// Assign or instance subobject references.
		if (bUsesDynamicInstancing || Property->ContainsInstancedObjectProperty() || Property->HasAnyPropertyFlags(CPF_AllowSelfReference))
		{
			void* Data = Property->ContainerPtrToValuePtr<uint8>(Object);
			const void* DefaultData = Property->ContainerPtrToValuePtrForDefaults<uint8>(ArchetypeClass, Archetype);
			Property->InstanceSubobjects(Data, DefaultData, Object, &InstancingGraph);
		}
	}
	
	for (TNotNull<FProperty*> Property : PropertiesToReset)
	{
		FEditPropertyChain Chain;
		Chain.AddTail(Property);
		FPropertyChangedEvent PropertyChangedEvent(Property, EPropertyChangeType::ResetToDefault);
		FPropertyChangedChainEvent PropertyChangedChainEvent(Chain, PropertyChangedEvent);
		Object->PostEditChangeChainProperty(PropertyChangedChainEvent);
	}
}
	
static void ResetObjectTreeRecursive(TNotNull<UObject*> Object, FObjectInstancingGraph& InstancingGraph, const TSet<TNotNull<UObject*>>& ObjectTree,
	const TFunction<bool(TNotNull<const UObject*>)>& ObjectPredicate,
	const TFunction<bool(TNotNull<const UObject*>, TNotNull<const FProperty*>)>& PropertyPredicate)
{
	ResetObjectInternal(Object, InstancingGraph, [Object, &PropertyPredicate](TNotNull<const FProperty*> Property)
		{
			return PropertyPredicate(Object, Property);
		});
	
	// Only continue resetting subobjects that already existed before this reset AND are inherited.
	TArray<TNotNull<UObject*>> SubObjects;
	ForEachObjectWithOuter(Object, [&ObjectTree, &ObjectPredicate, &SubObjects](UObject* SubObject)
		{
			if (ObjectTree.Contains(SubObject) && !SubObject->GetArchetype()->HasAnyFlags(RF_ClassDefaultObject) &&
				(!ObjectPredicate || ObjectPredicate(SubObject)))
			{
				SubObjects.Add(SubObject);
			}
		}, EGetObjectsFlags::None);
	
	for (TNotNull<UObject*> SubObject : SubObjects)
	{
		ResetObjectTreeRecursive(SubObject, InstancingGraph, ObjectTree, ObjectPredicate, PropertyPredicate);
	}
}
	
/** Walks through all instance object properties of Root and outputs their subobjects into OutSubObjects. */
static void GetInstancedSubObjects(TSet<TNotNull<UObject*>>& OutSubObjects, TNotNull<UObject*> Root,
	EGetObjectsFlags GetObjectsFlags = EGetObjectsFlags::IncludeNestedObjects, EObjectFlags ExcludeFlags = RF_NoFlags)
{
	TNotNull<UClass*> Class = Root->GetClass();
	Class->Visit(Root, [&OutSubObjects, Root, GetObjectsFlags, ExcludeFlags](const FPropertyVisitorContext& Context)
		{
			const FPropertyVisitorPath& Path = Context.Path;
			const FPropertyVisitorData& Data = Context.Data;
			const FProperty* Property = Path.Top().Property;

			if (!Property->ContainsInstancedObjectProperty())
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			if (!Property->HasAnyPropertyFlags(CPF_InstancedReference))
			{
				return EPropertyVisitorControlFlow::StepInto;
			}

			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			UObject* Object = ObjectProperty ? ObjectProperty->GetObjectPropertyValue(Data.PropertyData) : nullptr;
			if (!Object || EnumHasAnyFlags(Object->GetFlags(), ExcludeFlags) ||
				(!EnumHasAnyFlags(GetObjectsFlags, EGetObjectsFlags::EvenIfUnreachable) && !IsValid(Object)))
			{
				return EPropertyVisitorControlFlow::StepOver;
			}
			
			check(Object->IsIn(Root));
			check(!OutSubObjects.Contains(Object));

			OutSubObjects.Add(Object);

			const bool bIncludeNested = EnumHasAnyFlags(GetObjectsFlags, EGetObjectsFlags::IncludeNestedObjects);
			return bIncludeNested ? EPropertyVisitorControlFlow::StepInto : EPropertyVisitorControlFlow::StepOver;
		}, FPropertyVisitorContext::EScope::ObjectRefs);
}

/** Helper to recursively create subobjects on NewInstance that are missing on OldInstance. */
static void PreCreateSubObjectsRecursive(TMap<TNotNull<UObject*>, TNotNull<UObject*>>& ReplacedObjects, TNotNull<UObject*> NewInstance,
	TNotNull<UObject*> OldInstance, const TSet<TNotNull<UObject*>>& AllowedOldObjects)
{
	ReplacedObjects.Add(OldInstance, NewInstance);
	
	TArray<UObject*> OldSubObjects;
	GetObjectsWithOuter(OldInstance, OldSubObjects, EGetObjectsFlags::None, RF_Transient | RF_MirroredGarbage);
	for (UObject* OldSubObject : OldSubObjects)
	{
		FName SubObjectName = OldSubObject->GetFName();
		TNotNull<UClass*> SubObjectClass = OldSubObject->GetClass();
		UObject* NewSubObject = StaticFindObjectFast(nullptr, NewInstance, SubObjectName);
		if (!NewSubObject)
		{
			if (!AllowedOldObjects.Contains(OldSubObject))
			{
				continue;
			}
			
			TNotNull<UObject*> NewInstanceArchetype = NewInstance->GetArchetype();
			UObject* Template = StaticFindObjectFast(SubObjectClass, NewInstanceArchetype, SubObjectName, EFindObjectFlags::ExactClass);
			NewSubObject = NewObject<UObject>(NewInstance, SubObjectClass, SubObjectName, OldSubObject->GetFlags(), Template);
		}
		PreCreateSubObjectsRecursive(ReplacedObjects, NewSubObject, OldSubObject, AllowedOldObjects);
	}
}
/** Creates missing subobjects on NewInstance based on OldInstance. Writes all old objects and their equivalents into ReplacedObjects. */
static void PreCreateSubObjects(TMap<TNotNull<UObject*>, TNotNull<UObject*>>& ReplacedObjects, TNotNull<UObject*> NewInstance, TNotNull<UObject*> OldInstance)
{
	TSet<TNotNull<UObject*>> OldSubObjects;
	GetInstancedSubObjects(OldSubObjects, OldInstance, EGetObjectsFlags::IncludeNestedObjects);

	PreCreateSubObjectsRecursive(ReplacedObjects, NewInstance, OldInstance, OldSubObjects);
}

/** Helper type to store some data about properties that should be replaced. */
struct FPropertyToReplace
{
	TNotNull<UObject*> Owner;
	FPropertyVisitorPath Path;
	void* Data;
	TNotNull<UObject*> NewValue;
};
/** Searches the object tree of Object for references provided by ReplacedObjects and stores their info in OutProperties. */
template<typename ObjectPredicateType>
static void GetPropertiesToReplaceRecursive(TArray<FPropertyToReplace>& OutProperties, TNotNull<UObject*> Object,
	const TMap<TNotNull<UObject*>, TNotNull<UObject*>>& ReplacedObjects, const ObjectPredicateType& ObjectPredicate)
{
	UClass* Class = Object->GetClass();
	Class->Visit(Object, [Object, &OutProperties, &ReplacedObjects](const FPropertyVisitorContext& Context)
		{
			const FProperty* Property = Context.Path.Num() > 0 ? Context.Path.Top().Property : nullptr;
			if (!Property)
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			if (!ObjectProperty)
			{
				return EPropertyVisitorControlFlow::StepInto;
			}
	
			if (UObject* RefObject = ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData))
			{
				if (TNotNull<UObject*> const* Replacement = ReplacedObjects.Find(RefObject))
				{
					OutProperties.Emplace(Object, Context.Path, Context.Data.PropertyData, *Replacement);
				}
			}
			return EPropertyVisitorControlFlow::StepOver;						
		}, FPropertyVisitorContext::EScope::ObjectRefs);
	
	ForEachObjectWithOuter(Object, [&OutProperties, &ReplacedObjects, &ObjectPredicate](UObject* SubObject)
	{
		if (ObjectPredicate(SubObject))
		{
			GetPropertiesToReplaceRecursive(OutProperties, SubObject, ReplacedObjects, ObjectPredicate);
		}
	}, EGetObjectsFlags::None, RF_MirroredGarbage);
}
/** Replaces all object references provided by ReplacedObjects in the object tree of Root. Uses Pre/PostEditChange for notifications. */
template<typename ObjectPredicateType>
static void ReplaceReferences(TNotNull<UObject*> Root, const TMap<TNotNull<UObject*>, TNotNull<UObject*>>& ReplacedObjects,
	ObjectPredicateType&& ObjectPredicate)
{
	TArray<FPropertyToReplace> PropertiesToModify;
	GetPropertiesToReplaceRecursive(PropertiesToModify, Root, ReplacedObjects, ObjectPredicate);
	if (PropertiesToModify.IsEmpty())
	{
		return;
	}

	// Now, update the object references to the new ones. Use Pre/PostEditChange to notify and create overrides.
	
	// Go top to bottom, so we prepare the most outer objects first.
	for (auto It = PropertiesToModify.begin(); It != PropertiesToModify.end(); ++It)
	{
		FEditPropertyChain Chain((*It).Path.ToPropertyChain());
		It->Owner->PreEditChange(Chain);
	}
	
	for (auto It = PropertiesToModify.begin(); It != PropertiesToModify.end(); ++It)
	{
		const FObjectPropertyBase* Property = static_cast<const FObjectPropertyBase*>((*It).Path.Top().Property);
		Property->SetObjectPropertyValue((*It).Data, (*It).NewValue);
	}
	
	// Go backwards on the way out, so we close the bottom subobjects first.
	for (auto It = PropertiesToModify.rbegin(); It != PropertiesToModify.rend(); ++It)
	{
		FEditPropertyChain Chain((*It).Path.ToPropertyChain());
		
		const FPropertyVisitorInfo& TopInfo = (*It).Path.Top();
		FProperty* Property = const_cast<FProperty*>(TopInfo.Property);
		FPropertyChangedEvent PropertyChangedEvent(Property, EPropertyChangeType::Unspecified);
		TMap<FPropertyChangeEventContainerKey, int32> Keys;
		if (TopInfo.Index != INDEX_NONE)
		{
			Keys.Add(FPropertyChangeEventContainerKey(Property), TopInfo.Index);
			PropertyChangedEvent.SetArrayIndexPerObject(MakeArrayView(&Keys, 1));
		}

		FPropertyChangedChainEvent PropertyChangedChainEvent(Chain, PropertyChangedEvent);
		(*It).Owner->PostEditChangeChainProperty(PropertyChangedChainEvent);
	}
}

/** Converts all overrides from the SourceNode into DestNode based on Object. */
static void ConvertOverriddenNodeForReclass(TNotNull<UObject*> Object, FOverriddenPropertyNode& DestNode, const FOverriddenPropertyNode& SourceNode, TNotNull<const UObject*> SourceNodeOwner)
{
	TArray<FOverriddenPropertyNode>& DestSubNodes = DestNode.GetSubPropertyNodes();
	for (const FOverriddenPropertyNode& SourceSubNode : SourceNode.GetSubPropertyNodes())
	{
		EOverriddenPropertyOperation Operation = SourceSubNode.GetOperation();
		const FOverriddenPropertyNodeID& NodeID = SourceSubNode.GetNodeID();
		
		// Add this override to the destination node. Since we start copying from self and then go up the archetype chain, don't overwrite
		// existing overrides as those will come from self/the preceding archetype and thus should take precedence.
		switch (Operation)
		{
		case EOverriddenPropertyOperation::Replace:
		case EOverriddenPropertyOperation::Modified:
		case EOverriddenPropertyOperation::Remove:
			{
				FOverriddenPropertyNode* DestSubNode = DestSubNodes.FindByKey(NodeID);
				if (!DestSubNode)
				{
					// We could check here that the property even exists on the new class. But serialization will already fix invalid overrides for us.
					DestSubNode = &DestSubNodes.Add_GetRef(FOverriddenPropertyNode(NodeID));
					DestSubNode->SetOperation(Operation);
				}

				if (Operation == EOverriddenPropertyOperation::Modified)
				{
					ConvertOverriddenNodeForReclass(Object, *DestSubNode, SourceSubNode, SourceNodeOwner); // Go deeper if it's just modified.
				}
			}
			break;
		case EOverriddenPropertyOperation::Add:
			{
				// We need to adjust the node id to hold the correct instance object.
				const UObject* OldIDObject = nullptr;
				ForEachObjectWithOuterBreakable(SourceNodeOwner, [&OldIDObject, &NodeID](TNotNull<const UObject*> SubObject)
					{
						if (FOverriddenPropertyNodeID(SubObject) == NodeID)
						{
							OldIDObject = SubObject;
							return false;
						}
						return true;
					}, EGetObjectsFlags::EvenIfUnreachable); // Overrides only exist for direct subobjects.
				if (!OldIDObject)
				{
					UE_LOGF(LogTemp, Error, "Object '%ls' has invalid Add override node id: %ls", *Object->GetName(), *NodeID.ToDebugString());
					continue;
				}
			
				UObject* NewIDObject = StaticFindObjectFast(OldIDObject->GetClass(), Object, OldIDObject->GetFName(), EFindObjectFlags::ExactClass);					
				if (!NewIDObject)
				{
					// This object was probably deleted through a preceding "Remove" override.
					continue;
				}

				FOverriddenPropertyNodeID NewNodeID(NewIDObject);
				FOverriddenPropertyNode* DestSubNode = DestSubNodes.FindByKey(NewNodeID);
				if (!DestSubNode)
				{
					DestSubNode = &DestSubNodes.Add_GetRef(FOverriddenPropertyNode(NewNodeID));
					DestSubNode->SetOperation(Operation);
				}
				
				if (FOverriddenPropertySet* SubSet = FOverridableManager::Get().GetOverriddenProperties(NewIDObject))
				{
					SubSet->SetWasAdded(true);
				}
			}
			break;
		default:
			break;
		}
	}
}
/**
 * Adjusts overrides ON THE OLD OBJECT as preparation for CPFUO. Walks up the old object's archetype chain, until hitting one that also exists on the
 * new class, while trying to convert all overrides of the visited archetype.
 */
static void ConvertOverridesForCPFUO(TNotNull<UObject*> OldObject, TNotNull<const UObject*> NewObject)
{
	FOverriddenPropertySet* Overrides = FOverridableManager::Get().GetOverriddenProperties(OldObject);
	if (!Overrides)
	{
		return;
	}
	
	TSet<TNotNull<const UObject*>> NewArchetypes;
	for (const UObject* Current = NewObject; Current; Current = Current->GetArchetype())
	{
		NewArchetypes.Add(Current);
	}
	
	FOverriddenPropertyNode& SourceNode = Overrides->GetRootOverriddenPropertyNode();
	FOverriddenPropertyNode OldSourceNode = std::exchange(SourceNode, FOverriddenPropertyNode());
	ConvertOverriddenNodeForReclass(OldObject, SourceNode, OldSourceNode, OldObject);
	
	// Copy over overrides of all archetypes of the source until we hit one of the target's archetype.
	for (UObject* Archetype = OldObject->GetArchetype(); Archetype && !NewArchetypes.Contains(Archetype); Archetype = Archetype->GetArchetype())
	{
		if (const FOverriddenPropertySet* ArchetypeOverrides = FOverridableManager::Get().GetOverriddenProperties(Archetype))
		{
			const FOverriddenPropertyNode& ArchetypeNode = ArchetypeOverrides->GetRootOverriddenPropertyNode();
			ConvertOverriddenNodeForReclass(OldObject, SourceNode, ArchetypeNode, Archetype);
		}
	}
}

/** RAII helper that caches overrides of the given object tree on construction and restores them on destruction. */
struct FCacheAndRestoreOverrides
{
	FCacheAndRestoreOverrides(TNotNull<UObject*> Object)
	{
		if (FOverriddenPropertySet* Set = FOverridableManager::Get().GetOverriddenProperties(Object))
		{
			Overrides.Add(*Set);
		}
	
		ForEachObjectWithOuter(Object, [this](UObject* SubObject)
		{
			if (FOverriddenPropertySet* Set = FOverridableManager::Get().GetOverriddenProperties(SubObject))
			{
				Overrides.Add(*Set);
			}
		});
	}

	~FCacheAndRestoreOverrides()
	{
		for (FOverriddenPropertySet& Data : Overrides)
		{
			if (UObject* Object = Data.GetOwner())
			{
				if (FOverriddenPropertySet* SetPtr = FOverridableManager::Get().GetOverriddenProperties(Object))
				{
					*SetPtr = MoveTemp(Data);
				}
			}
		}
	}

	TArray<FOverriddenPropertySet> Overrides;
};

/** Tests if the object is considered a DSO according to override or UE rules depending on status. */
static bool IsDefaultSubObject(TNotNull<UObject*> Object)
{
	if (Object->HasAnyFlags(RF_DefaultSubObject))
	{
		return true;
	}
	
	if (FOverridableManager::Get().IsEnabled(Object))
	{
		const UObject* Archetype = Object->GetArchetype();
		return Archetype && !Archetype->HasAnyFlags(RF_ClassDefaultObject);
	}
	
	return Object->IsDefaultSubobject();
}

}

bool ResetObject(TNotNull<UObject*> Object, const TFunction<bool(TNotNull<const FProperty*>)>& PropertyPredicate)
{
	// Gather the object and all its descendants that are relevant and referenced from within the object's tree.
	TSet<TNotNull<UObject*>> ObjectTree;
	Private::GetObjectTree(ObjectTree, Object);
	if (ObjectTree.IsEmpty())
	{
		return false;
	}
	
	// Modify all objects, in case they are removed.
	for (TNotNull<UObject*> ObjectToModify : ObjectTree)
	{
		ObjectToModify->Modify();
	}
	
	FObjectInstancingGraph InstancingGraph;
	Private::PrepopulateInstancingGraph(InstancingGraph, Object, ObjectTree);
	
	Private::ResetObjectInternal(Object, InstancingGraph, PropertyPredicate);
	return true;
}

bool ResetObjectTree(TNotNull<UObject*> Object, const TFunction<bool(TNotNull<const UObject*>)>& ObjectPredicate,
	const TFunction<bool(TNotNull<const UObject*>, TNotNull<const FProperty*>)>& PropertyPredicate)
{
	// Gather the object and all its descendants that are relevant and referenced from within the object's tree.
	TSet<TNotNull<UObject*>> ObjectTree;
	Private::GetObjectTree(ObjectTree, Object);
	if (ObjectTree.IsEmpty())
	{
		return false;
	}
	
	// Modify all objects, in case they are removed.
	for (TNotNull<UObject*> ObjectToModify : ObjectTree)
	{
		ObjectToModify->Modify();
	}
	
	FObjectInstancingGraph InstancingGraph;
	Private::PrepopulateInstancingGraph(InstancingGraph, Object, ObjectTree);
	
	Private::ResetObjectTreeRecursive(Object, InstancingGraph, ObjectTree, ObjectPredicate, PropertyPredicate);
	return true;
}

bool CanReplaceObjectWithNewClass(TNotNull<UObject*> Object, TNotNull<UClass*> NewClass, const FReplaceObjectWithNewClassParams& Params)
{
	if (Object->HasAnyFlags(RF_ClassDefaultObject | RF_MirroredGarbage) || !Object->CanModify())
	{
		return false;
	}
	
	if (NewClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists))
	{
		return false;
	}
	
	return true;
}

UObject* ReplaceObjectWithNewClass(TNotNull<UObject*> OldInstance, TNotNull<UClass*> NewClass, const FReplaceObjectWithNewClassParams& Params)
{
	TNotNull<UClass*> OldClass = OldInstance->GetClass();
	if (OldClass == NewClass)
	{
		return OldInstance;
	}
	
	if (!CanReplaceObjectWithNewClass(OldInstance, NewClass, Params))
	{
		UE_LOGF(LogOverrideOps, Error, "Unable to replace object '%ls' with new class.", *OldInstance->GetName());
		return nullptr;
	}
	
	// Move the old object out of the way.
	UObject* Outer = OldInstance->GetOuter();
	const FName Name = OldInstance->GetFName();
	{
		const FName ReplacedName = MakeUniqueObjectName(Outer, OldClass, *FString::Printf(TEXT("REPLACED_%s"), *Name.ToString()));
		if (!OldInstance->Rename(*ReplacedName.ToString(), nullptr, REN_DontCreateRedirectors))
		{
			UE_LOGF(LogOverrideOps, Error, "Failed reclassing '%ls': Unable to rename old object.", *OldInstance->GetName());
			return nullptr;
		}
	}
	
	// Construct the new object.
	EObjectFlags ObjectFlags = OldInstance->GetFlags();
	UPackage* ExternalPackage = OldInstance->GetExternalPackage();
	UObject* NewInstance = NewObject<UObject>(Outer, NewClass, Name, ObjectFlags, nullptr, false, nullptr, ExternalPackage);
	check(NewInstance && NewInstance != OldInstance);
	
	// Copy content from the old to the new objects.
	TMap<TNotNull<UObject*>, TNotNull<UObject*>> ReplacedObjects;
	{
		// Create missing subobjects from the old object.
		Private::PreCreateSubObjects(ReplacedObjects, NewInstance, OldInstance);

		// Cache all overrides of the old objects, as we temporarily modify them below.
		Private::FCacheAndRestoreOverrides CacheAndRestoreOverrides(OldInstance);
	
		// Convert overrides on the OLD objects as preparation for CPFUO below (DSOs may become non-DSOs or vice versa).
		for (const auto& [OldObject, NewObject] : ReplacedObjects)
		{
			Private::ConvertOverridesForCPFUO(OldObject, NewObject);
		}

		// Copy all properties and overrides from the old objects to the new objects.
		UEngine::FCopyPropertiesForUnrelatedObjectsParams Options;
		Options.bReplaceObjectClassReferences = false;
		Options.bReplaceInternalReferenceUponRead = true;
		Options.bNotifyObjectReplacement = false;
		Options.bOnlyHandleDirectSubObjects = true;
		TMap<UObject*, UObject*> ReplacementMappings;
		Algo::Copy(ReplacedObjects, ReplacementMappings); // CPFUO may modify the map, so create a copy.
		Options.OptionalReplacementMappings = &ReplacementMappings;
		for (const auto& [OldObject, NewObject] : ReplacedObjects)	
		{
			if (!Private::IsDefaultSubObject(NewObject))
			{
				UEngine::CopyPropertiesForUnrelatedObjects(OldObject, NewObject, Options);
				FOverridableManager::Get().RestoreOverrideState(OldObject, NewObject);
			}
		}
	}
	
	// Replace references if needed.
	for (TNotNull<UObject*> ObjectToSearch : Params.SearchForRefReplacement)
	{
		Private::ReplaceReferences(ObjectToSearch, ReplacedObjects, [OldInstance, NewInstance](TNotNull<const UObject*> Object)
			{
				return Object != OldInstance && Object != NewInstance; // Skip the old and new objects.
			});
	}
	
	if (Params.OutReplacedObjects)
	{
		*Params.OutReplacedObjects = MoveTemp(ReplacedObjects);
	}
	return NewInstance;
}
	
}

#undef LOCTEXT_NAMESPACE
