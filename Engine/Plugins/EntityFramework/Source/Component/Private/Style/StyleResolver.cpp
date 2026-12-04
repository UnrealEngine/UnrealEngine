// Copyright Epic Games, Inc. All Rights Reserved.

#include "Style/StyleCore.h"

#include "Component.h"
#include "Entity.h"
#include "Style/StyleClassInfo.h"
#include "Style/StyleScopeComponent.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMVerse.h"

#include "SceneGraph.has_cascading_style.gen.h"
#include "Component.StyleNatives.gen.h"

#include "SceneGraph.has_cascading_style.gen.ipp"
#include "SceneGraph.style_scope_component.gen.ipp"
#include "Component.StyleNatives.gen.ipp"

namespace verse
{
STYLE_SCOPE_COMPONENT_IMPL()
}

namespace UE::SceneGraph::Style
{

namespace
{

FDelegateHandle GPostGCHandle;
FEffectiveStyleMerger GEffectiveStyleMerger = nullptr;
#if WITH_EDITOR
FDelegateHandle GReinstancedHandle;
#endif
#if WITH_DEV_AUTOMATION_TESTS
TMap<FObjectKey, TArray<TWeakObjectPtr<UObject>>> GTestStyleObjects;
#endif

/**
 * The components of Entity as entity::GetComponents() returns them to the Verse code at CallerPath, so a style the caller
 * could not reach through GetComponents does not reach it through the cascade either. A null CallerPath is native code,
 * which sees every component.
 */
TArray<TNonNullPtr<verse::component>> GetCascadeComponents(const verse::entity& Entity,
	const UE::Core::FWeakVersePath* CallerPath)
{
	TArray<TNonNullPtr<verse::component>> Components;
	if (CallerPath)
	{
		Entity.GetComponents(Components, EEntityIterationFlags::IncludePending, *CallerPath);
	}
	else
	{
		Entity.GetComponents(Components, EEntityIterationFlags::IncludePending);
	}
	return Components;
}

/** Visits the entity, then its components, then (in tests) its test style objects: the cascade order. */
template <typename VisitorType>
void ForEachCascadeObject(const verse::entity& Entity, const UE::Core::FWeakVersePath* CallerPath, VisitorType&& Visitor)
{
	Visitor(static_cast<const UObject*>(&Entity));
	for (const TNonNullPtr<verse::component>& Component : GetCascadeComponents(Entity, CallerPath))
	{
		Visitor(static_cast<const UObject*>(Component.Get()));
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (!GTestStyleObjects.IsEmpty())
	{
		if (const TArray<TWeakObjectPtr<UObject>>* TestObjects = GTestStyleObjects.Find(&Entity))
		{
			for (const TWeakObjectPtr<UObject>& Object : *TestObjects)
			{
				if (const UObject* Resolved = Object.Get())
				{
					Visitor(Resolved);
				}
			}
		}
	}
#endif
}

const verse::style_scope_component* FindScope(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath)
{
	for (const TNonNullPtr<verse::component>& Component : GetCascadeComponents(Entity, &CallerPath))
	{
		if (const verse::style_scope_component* Scope = Cast<verse::style_scope_component>(Component.Get()))
		{
			return Scope;
		}
	}
	return nullptr;
}

/**
 * A style type escapes when an entry is it or one of its bases,
 * so an entry lets through itself and the types derived from it.
 * has_cascading_style asks for any style, so only an entry of has_cascading_style itself lets it through.
 */
bool EscapesScope(const verse::style_scope_component& Scope, const UClass* StyleType)
{
	const bool bRootType = StyleType == verse::has_cascading_style::StaticClass();
	for (const verse::castable_type& Type : Scope.EscapeStyleTypes.Get())
	{
		const UClass* Escape = Type.AsUEClassNullableUnsafeDoNotUse();
		if (!Escape)
		{
			continue;
		}
		// A Verse interface class lists its base interfaces as implemented interfaces, not as its super class.
		const bool bEscapes = bRootType
			? Escape == StyleType
			: Escape == StyleType || StyleType->IsChildOf(Escape) || StyleType->ImplementsInterface(Escape);
		if (bEscapes)
		{
			return true;
		}
	}
	return false;
}

/** The entity that owns Object in the cascade, with its cascade objects and Object's index among them. */
const verse::entity* FindStyleOwner(const UObject* Object, const UE::Core::FWeakVersePath& CallerPath, int32& OutIndex,
	FCascadeObjects& OutObjects)
{
	const verse::entity* Entity = Cast<verse::entity>(Object);
	if (!Entity)
	{
		if (const verse::component* Component = Cast<verse::component>(Object))
		{
			Entity = Component->GetEntity();
		}
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (!Entity && !GTestStyleObjects.IsEmpty())
	{
		for (auto It = GTestStyleObjects.CreateConstIterator(); !Entity && It; ++It)
		{
			if (It->Value.Contains(Object))
			{
				Entity = Cast<verse::entity>(It->Key.ResolveObjectPtr());
			}
		}
	}
#endif
	if (!Entity)
	{
		return nullptr;
	}
	CollectCascadeObjects(*Entity, CallerPath, OutObjects);
	OutIndex = OutObjects.IndexOfByKey(Object);
	return Entity;
}

/** The owner of Self with its cascade objects, and the index among them where the cascade after Self starts. */
const verse::entity* FindCascadeAfter(const UObject* Self, const UE::Core::FWeakVersePath& CallerPath,
	FCascadeObjects& OutObjects, int32& OutFirstIndex)
{
	int32 SelfIndex = INDEX_NONE;
	const verse::entity* Entity = FindStyleOwner(Self, CallerPath, SelfIndex, OutObjects);
	// Components follow the entity and later components follow earlier ones. Self outside its owner's objects has no
	// position among them, so none of them comes after it.
	OutFirstIndex = SelfIndex == INDEX_NONE ? OutObjects.Num() : SelfIndex + 1;
	return Entity;
}

TOptional<TInterfaceInstance<verse::has_cascading_style>> ToStyleInstance(const UObject* Implementer)
{
	if (Implementer)
	{
		return TInterfaceInstance<verse::has_cascading_style>(const_cast<UObject*>(Implementer));
	}
	return {};
}

/** The nearest implementer of StyleType, or what the registered merger builds in its place. */
const UObject* FindEffectiveStyle(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath,
	TConstArrayView<const UObject*> Objects, int32 FirstIndex, const UClass* StyleType)
{
	const UObject* Implementer = FindImplementer(Entity, CallerPath, Objects, FirstIndex, StyleType);
	if (Implementer && GEffectiveStyleMerger)
	{
		if (const UObject* Merged = GEffectiveStyleMerger(Entity, CallerPath, Objects, FirstIndex, *StyleType))
		{
			return Merged;
		}
	}
	return Implementer;
}

/** The Verse code that called the style natives, past the /Verse.org/SceneGraph function that forwards to them. */
UE::Core::FWeakVersePath GetStyleCallerVersePath()
{
	constexpr int32 CallerDepth = 2;
	return ::Verse::VerseVM::GetCallerVersePath(CallerDepth);
}

void OnPostGarbageCollect()
{
	// Classes die in a collection: class metadata is rebuilt lazily.
	ResetStyleClassInfoCache();
#if WITH_DEV_AUTOMATION_TESTS
	for (auto It = GTestStyleObjects.CreateIterator(); It; ++It)
	{
		if (!It->Key.ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
#endif
}

#if WITH_EDITOR
void OnObjectsReinstanced(const FCoreUObjectDelegates::FReplacementObjectMap& Replaced)
{
	// A reinstanced Verse class can change its interfaces and fields without a collection in between.
	ResetStyleClassInfoCache();
}
#endif

} // namespace

void CollectCascadeObjects(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath, FCascadeObjects& Out)
{
	ForEachCascadeObject(Entity, &CallerPath, [&Out](const UObject* Object) { Out.Add(Object); });
}

void CollectCascadeObjects(const verse::entity& Entity, FCascadeObjects& Out)
{
	ForEachCascadeObject(Entity, nullptr, [&Out](const UObject* Object) { Out.Add(Object); });
}

const UObject* FindImplementer(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath,
	TConstArrayView<const UObject*> Objects, int32 FirstIndex, const UClass* StyleType)
{
	const bool bInterfaceType = StyleType->HasAnyClassFlags(CLASS_Interface);
	// Iterative so that a deep parent chain can't exhaust the stack.
	const verse::entity* Current = &Entity;
	FCascadeObjects ParentObjects;
	while (true)
	{
		for (int32 Index = FirstIndex; Index < Objects.Num(); ++Index)
		{
			const UClass* Class = Objects[Index]->GetClass();
			// Most entities and components carry no style; the cached class info rejects them without walking interfaces.
			if (bInterfaceType && !GetStyleClassInfo(*Class).bIsStyleObject)
			{
				continue;
			}
			if (bInterfaceType ? Class->ImplementsInterface(StyleType) : Class->IsChildOf(StyleType))
			{
				return Objects[Index];
			}
		}
		const verse::entity* Parent = Current->GetParentNative();
		if (!Parent)
		{
			return nullptr;
		}
		if (const verse::style_scope_component* Scope = FindScope(*Current, CallerPath);
			Scope && !EscapesScope(*Scope, StyleType))
		{
			return nullptr;
		}
		ParentObjects.Reset();
		CollectCascadeObjects(*Parent, CallerPath, ParentObjects);
		Current = Parent;
		Objects = ParentObjects;
		FirstIndex = 0;
	}
}

const UObject* FindCascadedStyle(const UObject* Self, const UE::Core::FWeakVersePath& CallerPath, const UClass* StyleType)
{
	if (!Self || !StyleType)
	{
		return nullptr;
	}
	FCascadeObjects Objects;
	int32 FirstIndex = 0;
	const verse::entity* Entity = FindCascadeAfter(Self, CallerPath, Objects, FirstIndex);
	return Entity ? FindImplementer(*Entity, CallerPath, Objects, FirstIndex, StyleType) : nullptr;
}

FEffectiveStyleMerger SetEffectiveStyleMerger(FEffectiveStyleMerger Merger)
{
	check(IsInGameThread());
	const FEffectiveStyleMerger Previous = GEffectiveStyleMerger;
	GEffectiveStyleMerger = Merger;
	return Previous;
}

void StartupStyles()
{
	GPostGCHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddStatic(&OnPostGarbageCollect);
#if WITH_EDITOR
	GReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddStatic(&OnObjectsReinstanced);
#endif
}

void ShutdownStyles()
{
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(GPostGCHandle);
	GPostGCHandle.Reset();
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(GReinstancedHandle);
	GReinstancedHandle.Reset();
#endif
	ResetStyleClassInfoCache();
#if WITH_DEV_AUTOMATION_TESTS
	GTestStyleObjects.Reset();
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
void SetTestStyleObjects(const verse::entity& Entity, TConstArrayView<UObject*> Objects)
{
	TArray<TWeakObjectPtr<UObject>>& TestObjects = GTestStyleObjects.FindOrAdd(&Entity);
	TestObjects.Reset();
	for (UObject* Object : Objects)
	{
		TestObjects.Add(Object);
	}
}

void ClearTestStyleObjects()
{
	GTestStyleObjects.Reset();
}
#endif

} // namespace UE::SceneGraph::Style

namespace verse::StyleNatives
{

TOptional<TInterfaceInstance<verse::has_cascading_style>> FindCascadedStyleInternal(
	TInterfaceInstance<verse::has_cascading_style> Style, verse::castable_type StyleType)
{
	using namespace UE::SceneGraph::Style;
	check(IsInGameThread());
	const UObject* Self = Style.GetObject();
	const UClass* StyleClass = StyleType.AsUEClassNullableUnsafeDoNotUse();
	if (!Self || !StyleClass)
	{
		return {};
	}
	const UE::Core::FWeakVersePath CallerPath = GetStyleCallerVersePath();
	FCascadeObjects Objects;
	int32 FirstIndex = 0;
	const verse::entity* Entity = FindCascadeAfter(Self, CallerPath, Objects, FirstIndex);
	if (!Entity)
	{
		return {};
	}
	return ToStyleInstance(FindEffectiveStyle(*Entity, CallerPath, Objects, FirstIndex, StyleClass));
}

TOptional<TInterfaceInstance<verse::has_cascading_style>> ResolveEffectiveStyleInternal(
	TNonNullPtr<verse::entity> Entity, verse::castable_type StyleType)
{
	using namespace UE::SceneGraph::Style;
	check(IsInGameThread());
	const UClass* StyleClass = StyleType.AsUEClassNullableUnsafeDoNotUse();
	if (!StyleClass)
	{
		return {};
	}
	const UE::Core::FWeakVersePath CallerPath = GetStyleCallerVersePath();
	FCascadeObjects Objects;
	CollectCascadeObjects(*Entity, CallerPath, Objects);
	return ToStyleInstance(FindEffectiveStyle(*Entity, CallerPath, Objects, 0, StyleClass));
}

} // namespace verse::StyleNatives
