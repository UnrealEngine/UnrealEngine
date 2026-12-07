// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Style/StyleClassInfo.h"
#include "Style/StyleCore.h"
#include "Style/StyleScopeComponent.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include "SceneGraph.has_cascading_style.gen.h"
#include "Component.StyleNatives.gen.h"

namespace UE::SceneGraph::Style::Tests
{

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** Sets Entity.EnforceAccessSpecifiers and Entity.ForceEpicInternalHidden for one scope, restoring both afterwards. */
struct FScopedAccessSpecifiers
{
	FScopedAccessSpecifiers(bool bEnforce, bool bHideEpicInternal)
		: bPreviousEnforce(verse::CVarEnforceAccessSpecifiers.GetValueOnGameThread())
		, ForceHiddenVariable(IConsoleManager::Get().FindConsoleVariable(TEXT("Entity.ForceEpicInternalHidden")))
		, bPreviousForceHidden(ForceHiddenVariable && ForceHiddenVariable->GetBool())
	{
		verse::CVarEnforceAccessSpecifiers->Set(bEnforce);
		UE::AccessSpecifier::SetForceEpicInternalHidden(bHideEpicInternal);
	}
	~FScopedAccessSpecifiers()
	{
		UE::AccessSpecifier::SetForceEpicInternalHidden(bPreviousForceHidden);
		verse::CVarEnforceAccessSpecifiers->Set(bPreviousEnforce);
	}
	bool bPreviousEnforce;
	IConsoleVariable* ForceHiddenVariable;
	bool bPreviousForceHidden;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleRootTest, "SceneGraph.Style.StyleRoot", TestFlags)
bool FStyleRootTest::RunTest(const FString& Parameters)
{
	UClass* Root = verse::has_cascading_style::StaticClass();
	TestTrue(TEXT("has_cascading_style is an interface"), Root->HasAnyClassFlags(CLASS_Interface));
	TestTrue(TEXT("has_cascading_style has no base interface"), Root->Interfaces.IsEmpty());
	TestFalse(TEXT("style_scope_component is no style object"),
		verse::style_scope_component::StaticClass()->ImplementsInterface(Root));
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleClassInfoReinstancingTest, "SceneGraph.Style.ClassInfoReinstancing", TestFlags)
bool FStyleClassInfoReinstancingTest::RunTest(const FString& Parameters)
{
	const UClass& ScopeClass = *verse::style_scope_component::StaticClass();
	TestTrue(TEXT("style_scope_component is a scope"), GetStyleClassInfo(ScopeClass).bIsScope);
	TestTrue(TEXT("A looked-up class info is cached"), IsStyleClassInfoCached(ScopeClass));
	FCoreUObjectDelegates::OnObjectsReinstanced.Broadcast(FCoreUObjectDelegates::FReplacementObjectMap());
	TestFalse(TEXT("Reinstancing drops the cached class infos"), IsStyleClassInfoCached(ScopeClass));
	TestTrue(TEXT("and they rebuild on the next lookup"), GetStyleClassInfo(ScopeClass).bIsScope);
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleClassInfoAbortedFillTest, "SceneGraph.Style.ClassInfoAbortedFill", TestFlags)
bool FStyleClassInfoAbortedFillTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		AddInfo(TEXT("Skipped: the AutoRTFM runtime is disabled."));
		return true;
	}
	const UClass& ScopeClass = *verse::style_scope_component::StaticClass();
	ResetStyleClassInfoCache();
	bool bIsScope = false;
	const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		bIsScope = GetStyleClassInfo(ScopeClass).bIsScope;
		FindVerseProperty(ScopeClass, TEXT("EscapeStyleTypes"));
		AutoRTFM::AbortTransaction();
	});
	TestTrue(TEXT("The transaction aborted"), Result == AutoRTFM::ETransactionResult::AbortedByRequest);
	TestTrue(TEXT("A class info filled in an aborted transaction stays cached"), IsStyleClassInfoCached(ScopeClass));
	TestTrue(TEXT("and is the class's"), GetStyleClassInfo(ScopeClass).bIsScope);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleCascadeComponentAccessTest, "SceneGraph.Style.CascadeComponentAccess", TestFlags)
bool FStyleCascadeComponentAccessTest::RunTest(const FString& Parameters)
{
	verse::entity* Entity = NewObject<verse::entity>();
	verse::style_scope_component* Hidden = NewObject<verse::style_scope_component>(Entity);
	verse::component* Visible = NewObject<verse::lambda_test_component>(Entity);
	if (!TestTrue(TEXT("epic_internal component attached"),
			Entity->AddComponentsNative({Hidden}, EVerseAccessLevel::EpicInternal))
		|| !TestTrue(TEXT("public component attached"), Entity->AddComponentsNative({Visible})))
	{
		return false;
	}
	// Access checks deny a caller the Verse path registry doesn't know, so the caller needs a registered path.
	const FEntityTestHelpers::FScopedVerseCaller VerseCaller;
	const UE::Core::FWeakVersePath& CallerPath = VerseCaller.GetPath();

	FCascadeObjects Unenforced;
	{
		const FScopedAccessSpecifiers NotEnforced(/*bEnforce*/ false, /*bHideEpicInternal*/ false);
		CollectCascadeObjects(*Entity, CallerPath, Unenforced);
	}
	TestTrue(TEXT("Without enforcement every component cascades"),
		Unenforced.Contains(Hidden) && Unenforced.Contains(Visible));

	const FScopedAccessSpecifiers HiddenEpicInternal(/*bEnforce*/ true, /*bHideEpicInternal*/ true);
	TArray<TNonNullPtr<verse::component>> CallerComponents;
	Entity->GetComponents(CallerComponents, EEntityIterationFlags::IncludePending, CallerPath);
	FCascadeObjects Enforced;
	CollectCascadeObjects(*Entity, CallerPath, Enforced);
	TestEqual(TEXT("The cascade has the entity and the components GetComponents returns"), Enforced.Num(),
		CallerComponents.Num() + 1);
	TestFalse(TEXT("A component the caller cannot access does not cascade"), Enforced.Contains(Hidden));
	TestTrue(TEXT("An accessible component still cascades"), Enforced.Contains(Visible));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleNativeCascadeObjectsTest, "SceneGraph.Style.NativeCascadeObjects", TestFlags)
bool FStyleNativeCascadeObjectsTest::RunTest(const FString& Parameters)
{
	verse::entity* Entity = NewObject<verse::entity>();
	verse::style_scope_component* Hidden = NewObject<verse::style_scope_component>(Entity);
	verse::component* Visible = NewObject<verse::lambda_test_component>(Entity);
	if (!TestTrue(TEXT("epic_internal component attached"),
			Entity->AddComponentsNative({Hidden}, EVerseAccessLevel::EpicInternal))
		|| !TestTrue(TEXT("public component attached"), Entity->AddComponentsNative({Visible})))
	{
		return false;
	}
	const FScopedAccessSpecifiers HiddenEpicInternal(/*bEnforce*/ true, /*bHideEpicInternal*/ true);

	FCascadeObjects Native;
	CollectCascadeObjects(*Entity, Native);
	TestTrue(TEXT("Native code sees a component no Verse caller can access"), Native.Contains(Hidden));
	if (TestEqual(TEXT("Native code sees the entity and both components"), Native.Num(), 3))
	{
		TestTrue(TEXT("The entity comes first"), Native[0] == Entity);
		TestTrue(TEXT("The accessible component cascades too"), Native.Contains(Visible));
	}

	const FEntityTestHelpers::FScopedVerseCaller VerseCaller;
	FCascadeObjects Caller;
	CollectCascadeObjects(*Entity, VerseCaller.GetPath(), Caller);
	TestFalse(TEXT("The caller-path overload still hides it"), Caller.Contains(Hidden));
	TestTrue(TEXT("and keeps the accessible component"), Caller.Contains(Visible));
	return true;
}

#if WITH_VERSE_BPVM
// The fixtures below pass synthetic classes as verse::castable_type, which only the BPVM accepts:
// the Verse VM looks every native type up among its imports.
// The Verse-path coverage is in the SceneGraphTests MTF Verse tests.

/**
 * Cascading interfaces and style classes shaped as Verse makes them: an interface class lists its base interfaces as
 * implemented interfaces, and a class lists every interface it implements, bases included.
 * Rooted because they are made once per process and only the static below references them: the collections that tests
 * run (CollectedObjects among them) would otherwise destroy classes later tests still use.
 */
struct FTestStyleTypes
{
	UClass* InterfaceA = nullptr;
	UClass* InterfaceB = nullptr;
	/** Derives from InterfaceA. */
	UClass* DerivedA = nullptr;
	UClass* ClassA = nullptr;
	UClass* ClassB = nullptr;
	UClass* ClassDerivedA = nullptr;
	/** A plain class that implements no cascading interface. */
	UClass* Plain = nullptr;

	static const FTestStyleTypes& Get()
	{
		static FTestStyleTypes Types;
		if (!Types.InterfaceA)
		{
			UClass* Root = verse::has_cascading_style::StaticClass();
			UClass* InterfaceSuper = Root->GetSuperClass();
			Types.InterfaceA = NewTestClass(TEXT("SceneGraphTestStyleA"), InterfaceSuper, CLASS_Interface | CLASS_Abstract,
				{Root});
			Types.InterfaceB = NewTestClass(TEXT("SceneGraphTestStyleB"), InterfaceSuper, CLASS_Interface | CLASS_Abstract,
				{Root});
			Types.DerivedA = NewTestClass(TEXT("SceneGraphTestStyleDerivedA"), InterfaceSuper,
				CLASS_Interface | CLASS_Abstract, {Types.InterfaceA, Root});
			Types.ClassA = NewTestClass(TEXT("SceneGraphTestStyleClassA"), UObject::StaticClass(), CLASS_None,
				{Types.InterfaceA, Root});
			Types.ClassB = NewTestClass(TEXT("SceneGraphTestStyleClassB"), UObject::StaticClass(), CLASS_None,
				{Types.InterfaceB, Root});
			Types.ClassDerivedA = NewTestClass(TEXT("SceneGraphTestStyleClassDerivedA"), UObject::StaticClass(), CLASS_None,
				{Types.DerivedA, Types.InterfaceA, Root});
			Types.Plain = NewTestClass(TEXT("SceneGraphTestStylePlain"), UObject::StaticClass(), CLASS_None, {});
		}
		return Types;
	}

private:
	static UClass* NewTestClass(const TCHAR* Name, UClass* Super, EClassFlags Flags,
		std::initializer_list<UClass*> Interfaces)
	{
		UPackage* Package = GetTransientPackage();
		const FName ClassName = MakeUniqueObjectName(Package, UClass::StaticClass(), Name);
		UClass* Class = NewObject<UClass>(Package, ClassName, RF_Transient);
		Class->SetSuperStruct(Super);
		Class->ClassFlags |= Flags;
		for (UClass* Interface : Interfaces)
		{
			Class->Interfaces.Emplace(Interface, 0, false);
		}
		Class->Bind();
		Class->StaticLink(true);
		if (!(Flags & CLASS_Interface))
		{
			Class->AssembleReferenceTokenStream(true);
		}
		Class->AddToRoot();
		return Class;
	}
};

/** Removes the test style objects when a test returns early. */
struct FScopedStyleTest
{
	~FScopedStyleTest()
	{
		ClearTestStyleObjects();
	}
};

UObject* NewStyleObject(UClass* Class)
{
	return NewObject<UObject>(GetTransientPackage(), Class);
}

verse::entity* NewChildEntity(verse::entity& Parent)
{
	verse::entity* Child = NewObject<verse::entity>(&Parent);
	return Parent.AddEntitiesNative({Child}) ? Child : nullptr;
}

verse::style_scope_component* AddScope(verse::entity& Entity, std::initializer_list<UClass*> EscapeStyleTypes)
{
	verse::style_scope_component* Scope = NewObject<verse::style_scope_component>(&Entity);
	if (!Entity.AddComponentsNative({Scope}))
	{
		return nullptr;
	}
	TArray<verse::castable_type> Types;
	for (UClass* Type : EscapeStyleTypes)
	{
		Types.Add(verse::castable_type(Type));
	}
	Scope->EscapeStyleTypes.Set(MoveTemp(Types), Scope);
	return Scope;
}

const UObject* Resolve(verse::entity& Entity, UClass* StyleType)
{
	const TOptional<TInterfaceInstance<verse::has_cascading_style>> Found =
		verse::StyleNatives::ResolveEffectiveStyleInternal(TNonNullPtr<verse::entity>(&Entity),
			verse::castable_type(StyleType));
	return Found.IsSet() ? Found.GetValue().GetObject().Get() : nullptr;
}

const UObject* FindCascaded(UObject* Self, UClass* StyleType)
{
	const TOptional<TInterfaceInstance<verse::has_cascading_style>> Found =
		verse::StyleNatives::FindCascadedStyleInternal(
			TInterfaceInstance<verse::has_cascading_style>(Self), verse::castable_type(StyleType));
	return Found.IsSet() ? Found.GetValue().GetObject().Get() : nullptr;
}

/** What the test mergers saw and return. Static because a merger is a plain function. */
struct FTestMergerState
{
	const UObject* Merged = nullptr;
	const UClass* MergedType = nullptr;
	int32 Calls = 0;
	const verse::entity* LastEntity = nullptr;
	int32 LastFirstIndex = INDEX_NONE;
	const UObject* LastFirstObject = nullptr;
	const UClass* LastStyleType = nullptr;

	static FTestMergerState& Get()
	{
		static FTestMergerState State;
		return State;
	}
};

/** Returns FTestMergerState's Merged for MergedType and nothing for every other style type. */
const UObject* TestMerger(const verse::entity& Entity, const UE::Core::FWeakVersePath& CallerPath,
	TConstArrayView<const UObject*> Objects, int32 FirstIndex, const UClass& StyleType)
{
	FTestMergerState& State = FTestMergerState::Get();
	++State.Calls;
	State.LastEntity = &Entity;
	State.LastFirstIndex = FirstIndex;
	State.LastFirstObject = Objects.IsValidIndex(FirstIndex) ? Objects[FirstIndex] : nullptr;
	State.LastStyleType = &StyleType;
	return &StyleType == State.MergedType ? State.Merged : nullptr;
}

/** Registers a merger for one scope and restores the one it replaced, with fresh merger state. */
struct FScopedStyleMerger
{
	explicit FScopedStyleMerger(FEffectiveStyleMerger Merger)
		: Previous(SetEffectiveStyleMerger(Merger))
	{
		FTestMergerState::Get() = FTestMergerState();
	}
	~FScopedStyleMerger()
	{
		SetEffectiveStyleMerger(Previous);
		FTestMergerState::Get() = FTestMergerState();
	}
	FEffectiveStyleMerger Previous;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleMergerResultTest, "SceneGraph.Style.MergerResult", TestFlags)
bool FStyleMergerResultTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	if (!TestNotNull(TEXT("Child attached"), Child))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootA = NewStyleObject(Types.ClassA);
	UObject* ChildA = NewStyleObject(Types.ClassA);
	UObject* ChildLaterA = NewStyleObject(Types.ClassA);
	SetTestStyleObjects(*Root, {RootA});
	SetTestStyleObjects(*Child, {ChildA, ChildLaterA});

	const FScopedStyleMerger Merger(&TestMerger);
	FTestMergerState& State = FTestMergerState::Get();
	UObject* Merged = NewStyleObject(Types.ClassA);
	State.Merged = Merged;
	State.MergedType = Types.InterfaceA;

	TestTrue(TEXT("ResolveEffectiveStyle returns the merger's object"), Resolve(*Child, Types.InterfaceA) == Merged);
	TestTrue(TEXT("The merger gets the resolved entity"), State.LastEntity == Child);
	TestEqual(TEXT("and its whole cascade"), State.LastFirstIndex, 0);
	TestTrue(TEXT("for the style type asked for"), State.LastStyleType == Types.InterfaceA);

	TestTrue(TEXT("FindCascadedStyle returns the merger's object"), FindCascaded(ChildA, Types.InterfaceA) == Merged);
	TestTrue(TEXT("The merger gets Self's owner"), State.LastEntity == Child);
	TestTrue(TEXT("and the cascade after Self"), State.LastFirstObject == ChildLaterA);
	TestTrue(TEXT("past its owner's objects too"), FindCascaded(ChildLaterA, Types.InterfaceA) == Merged);

	const int32 CallsBefore = State.Calls;
	TestNull(TEXT("Without an implementer the result stays empty"), Resolve(*Child, Types.InterfaceB));
	TestNull(TEXT("for FindCascadedStyle too"), FindCascaded(RootA, Types.InterfaceA));
	TestEqual(TEXT("and the merger is not asked"), State.Calls, CallsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleMergerDeclinesTest, "SceneGraph.Style.MergerDeclines", TestFlags)
bool FStyleMergerDeclinesTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	if (!TestNotNull(TEXT("Child attached"), Child))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootB = NewStyleObject(Types.ClassB);
	UObject* ChildB = NewStyleObject(Types.ClassB);
	SetTestStyleObjects(*Root, {RootB});
	SetTestStyleObjects(*Child, {ChildB});

	const FScopedStyleMerger Merger(&TestMerger);
	FTestMergerState& State = FTestMergerState::Get();
	State.Merged = NewStyleObject(Types.ClassA);
	State.MergedType = Types.InterfaceA;

	TestTrue(TEXT("A merger returning nothing keeps the nearest implementer"),
		Resolve(*Child, Types.InterfaceB) == ChildB);
	TestTrue(TEXT("for FindCascadedStyle too"), FindCascaded(ChildB, Types.InterfaceB) == RootB);
	TestEqual(TEXT("The merger was asked both times"), State.Calls, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleMergerUnregisteredTest, "SceneGraph.Style.MergerUnregistered", TestFlags)
bool FStyleMergerUnregisteredTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	if (!TestNotNull(TEXT("Child attached"), Child))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootA = NewStyleObject(Types.ClassA);
	UObject* ChildA = NewStyleObject(Types.ClassA);
	SetTestStyleObjects(*Root, {RootA});
	SetTestStyleObjects(*Child, {ChildA});

	const FScopedStyleMerger Merger(&TestMerger);
	FTestMergerState& State = FTestMergerState::Get();
	State.Merged = NewStyleObject(Types.ClassA);
	State.MergedType = Types.InterfaceA;
	TestTrue(TEXT("A registered merger replaces the result"), Resolve(*Child, Types.InterfaceA) == State.Merged);

	TestTrue(TEXT("Unregistering returns the registered merger"), SetEffectiveStyleMerger(nullptr) == &TestMerger);
	const int32 CallsBefore = State.Calls;
	TestTrue(TEXT("With no merger, ResolveEffectiveStyle returns the nearest implementer"),
		Resolve(*Child, Types.InterfaceA) == ChildA);
	TestTrue(TEXT("and FindCascadedStyle the next one"), FindCascaded(ChildA, Types.InterfaceA) == RootA);
	TestEqual(TEXT("The unregistered merger is not asked"), State.Calls, CallsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleClassInfoTest, "SceneGraph.Style.ClassInfo", TestFlags)
bool FStyleClassInfoTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	TestTrue(TEXT("A class implementing a cascading interface is a style object"),
		GetStyleClassInfo(*Types.ClassA).bIsStyleObject);
	TestTrue(TEXT("A class implementing a derived interface is a style object"),
		GetStyleClassInfo(*Types.ClassDerivedA).bIsStyleObject);
	TestFalse(TEXT("A plain class is no style object"), GetStyleClassInfo(*Types.Plain).bIsStyleObject);
	TestFalse(TEXT("An entity is no style object"), GetStyleClassInfo(*verse::entity::StaticClass()).bIsStyleObject);
	const FStyleClassInfo& ScopeInfo = GetStyleClassInfo(*verse::style_scope_component::StaticClass());
	TestTrue(TEXT("style_scope_component is a scope"), ScopeInfo.bIsScope);
	TestFalse(TEXT("style_scope_component is no style object"), ScopeInfo.bIsStyleObject);
	TestFalse(TEXT("An entity is no scope"), GetStyleClassInfo(*verse::entity::StaticClass()).bIsScope);
	const FStyleClassInfo* const FirstClassAInfo = &GetStyleClassInfo(*Types.ClassA);
	TestTrue(TEXT("The class info is cached"), &GetStyleClassInfo(*Types.ClassA) == FirstClassAInfo);

	ResetStyleClassInfoCache();
	TestTrue(TEXT("A reset rebuilds the class info"), GetStyleClassInfo(*Types.ClassA).bIsStyleObject);

	UClass* ScopeClass = verse::style_scope_component::StaticClass();
	TestNotNull(TEXT("A Verse field is found by its Verse name"),
		FindVerseProperty(*ScopeClass, TEXT("EscapeStyleTypes")));
	TestNull(TEXT("Verse names are case-sensitive"), FindVerseProperty(*ScopeClass, TEXT("escapestyletypes")));
	TestNull(TEXT("An unknown name is no field"), FindVerseProperty(*ScopeClass, TEXT("NoSuchField")));
	TestNull(TEXT("A missing field stays missing on the cached lookup"),
		FindVerseProperty(*ScopeClass, TEXT("NoSuchField")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleCascadeObjectsTest, "SceneGraph.Style.CascadeObjects", TestFlags)
bool FStyleCascadeObjectsTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	verse::entity* Entity = NewObject<verse::entity>();
	verse::style_scope_component* First = AddScope(*Entity, {});
	// An entity holds one component per class.
	verse::component* Second = NewObject<verse::lambda_test_component>(Entity);
	if (!TestNotNull(TEXT("First component attached"), First)
		|| !TestTrue(TEXT("Second component attached"), Entity->AddComponentsNative({Second})))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* TestObject = NewStyleObject(Types.ClassA);
	SetTestStyleObjects(*Entity, {TestObject});

	FCascadeObjects Objects;
	CollectCascadeObjects(*Entity, UE::Core::InvalidVersePathHandle, Objects);
	if (TestEqual(TEXT("The entity, its two components and the test object"), Objects.Num(), 4))
	{
		TestTrue(TEXT("The entity comes first"), Objects[0] == Entity);
		TestTrue(TEXT("Then its components"), Objects.Contains(First) && Objects.Contains(Second)
			&& Objects.IndexOfByKey(First) < 3 && Objects.IndexOfByKey(Second) < 3);
		TestTrue(TEXT("The test objects come last"), Objects[3] == TestObject);
	}

	verse::entity* Bare = NewObject<verse::entity>();
	FCascadeObjects BareObjects;
	CollectCascadeObjects(*Bare, UE::Core::InvalidVersePathHandle, BareObjects);
	TestTrue(TEXT("An entity without components is its only cascade object"),
		BareObjects.Num() == 1 && BareObjects[0] == Bare);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleCascadeOrderTest, "SceneGraph.Style.CascadeOrder", TestFlags)
bool FStyleCascadeOrderTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	verse::entity* Grandchild = Child ? NewChildEntity(*Child) : nullptr;
	if (!TestNotNull(TEXT("Child attached"), Child) || !TestNotNull(TEXT("Grandchild attached"), Grandchild))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootA = NewStyleObject(Types.ClassA);
	UObject* RootLaterA = NewStyleObject(Types.ClassA);
	UObject* RootB = NewStyleObject(Types.ClassB);
	UObject* ChildA = NewStyleObject(Types.ClassA);
	UObject* Plain = NewStyleObject(Types.Plain);
	SetTestStyleObjects(*Root, {Plain, RootA, RootLaterA, RootB});
	SetTestStyleObjects(*Child, {ChildA});

	TestTrue(TEXT("The earlier object of an entity wins"), Resolve(*Root, Types.InterfaceA) == RootA);
	TestTrue(TEXT("An entity's own object wins over its parent's"), Resolve(*Child, Types.InterfaceA) == ChildA);
	TestTrue(TEXT("Without one of its own, the nearest ancestor's object cascades"),
		Resolve(*Grandchild, Types.InterfaceA) == ChildA);
	TestTrue(TEXT("Each interface resolves on its own"), Resolve(*Grandchild, Types.InterfaceB) == RootB);
	TestNull(TEXT("An interface nothing implements fails"), Resolve(*Grandchild, Types.DerivedA));
	TestTrue(TEXT("A class style type finds the objects of that class"), Resolve(*Grandchild, Types.ClassB) == RootB);
	TestTrue(TEXT("has_cascading_style finds the nearest style object, skipping objects without style"),
		Resolve(*Root, verse::has_cascading_style::StaticClass()) == RootA);
	TestTrue(TEXT("has_cascading_style up the parent chain"),
		Resolve(*Grandchild, verse::has_cascading_style::StaticClass()) == ChildA);
	TestNull(TEXT("A null style type fails"), Resolve(*Grandchild, nullptr));

	UObject* DerivedA = NewStyleObject(Types.ClassDerivedA);
	SetTestStyleObjects(*Grandchild, {DerivedA});
	TestTrue(TEXT("An object of a derived interface implements its base"),
		Resolve(*Grandchild, Types.InterfaceA) == DerivedA);
	TestTrue(TEXT("and resolves as the derived interface"), Resolve(*Grandchild, Types.DerivedA) == DerivedA);

	verse::entity* Lonely = NewObject<verse::entity>();
	TestNull(TEXT("An entity without style and parent fails"),
		Resolve(*Lonely, verse::has_cascading_style::StaticClass()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleScopeEscapeTest, "SceneGraph.Style.ScopeEscape", TestFlags)
bool FStyleScopeEscapeTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	UClass* RootType = verse::has_cascading_style::StaticClass();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	verse::entity* Grandchild = Child ? NewChildEntity(*Child) : nullptr;
	verse::style_scope_component* Scope = Child ? AddScope(*Child, {}) : nullptr;
	if (!TestNotNull(TEXT("Child attached"), Child) || !TestNotNull(TEXT("Grandchild attached"), Grandchild)
		|| !TestNotNull(TEXT("Scope attached"), Scope))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootA = NewStyleObject(Types.ClassA);
	UObject* RootB = NewStyleObject(Types.ClassB);
	SetTestStyleObjects(*Root, {RootA, RootB});
	auto SetEscapes = [Scope](std::initializer_list<UClass*> EscapeStyleTypes)
	{
		TArray<verse::castable_type> Escapes;
		for (UClass* Type : EscapeStyleTypes)
		{
			Escapes.Add(verse::castable_type(Type));
		}
		Scope->EscapeStyleTypes.Set(MoveTemp(Escapes), Scope);
	};

	TestNull(TEXT("An empty escape list keeps every style outside"), Resolve(*Grandchild, Types.InterfaceA));
	TestNull(TEXT("including has_cascading_style"), Resolve(*Grandchild, RootType));
	TestTrue(TEXT("The entity outside the scope still resolves its own style"),
		Resolve(*Root, Types.InterfaceA) == RootA);

	UObject* ChildB = NewStyleObject(Types.ClassB);
	SetTestStyleObjects(*Child, {ChildB});
	TestTrue(TEXT("Objects of the scoped entity cascade inside the scope"),
		Resolve(*Grandchild, Types.InterfaceB) == ChildB);
	TestTrue(TEXT("has_cascading_style finds them too"), Resolve(*Grandchild, RootType) == ChildB);
	SetTestStyleObjects(*Child, {});

	SetEscapes({Types.InterfaceA});
	TestTrue(TEXT("A listed interface escapes"), Resolve(*Grandchild, Types.InterfaceA) == RootA);
	TestNull(TEXT("An unlisted interface stays outside"), Resolve(*Grandchild, Types.InterfaceB));
	TestNull(TEXT("has_cascading_style stays outside when only another interface is listed"),
		Resolve(*Grandchild, RootType));
	TestTrue(TEXT("A class style type escapes with the interface it implements"),
		Resolve(*Grandchild, Types.ClassA) == RootA);

	SetEscapes({Types.ClassA});
	TestTrue(TEXT("A listed class lets itself escape"), Resolve(*Grandchild, Types.ClassA) == RootA);
	TestNull(TEXT("A listed class keeps the interface it implements inside"), Resolve(*Grandchild, Types.InterfaceA));
	TestNull(TEXT("and every other"), Resolve(*Grandchild, Types.InterfaceB));

	SetEscapes({Types.DerivedA});
	TestNull(TEXT("A listed derived interface keeps the implementers of only its base inside"),
		Resolve(*Grandchild, Types.InterfaceA));
	TestNull(TEXT("and the interfaces unrelated to it"), Resolve(*Grandchild, Types.InterfaceB));
	UObject* RootDerivedA = NewStyleObject(Types.ClassDerivedA);
	SetTestStyleObjects(*Root, {RootDerivedA, RootB});
	TestTrue(TEXT("A listed derived interface lets itself escape"),
		Resolve(*Grandchild, Types.DerivedA) == RootDerivedA);
	TestNull(TEXT("but not its base, even from an implementer of the derived interface"),
		Resolve(*Grandchild, Types.InterfaceA));
	SetEscapes({Types.InterfaceA});
	TestTrue(TEXT("A listed base interface lets a derived interface escape"),
		Resolve(*Grandchild, Types.DerivedA) == RootDerivedA);

	SetEscapes({RootType});
	TestTrue(TEXT("has_cascading_style listed lets every interface escape"),
		Resolve(*Grandchild, Types.InterfaceB) == RootB);
	TestTrue(TEXT("has_cascading_style listed lets itself escape"), Resolve(*Grandchild, RootType) == RootDerivedA);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleFindCascadedTest, "SceneGraph.Style.FindCascadedStyle", TestFlags)
bool FStyleFindCascadedTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	UClass* RootType = verse::has_cascading_style::StaticClass();
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewChildEntity(*Root);
	if (!TestNotNull(TEXT("Child attached"), Child))
	{
		return false;
	}
	FScopedStyleTest Scoped;
	UObject* RootA = NewStyleObject(Types.ClassA);
	UObject* RootB = NewStyleObject(Types.ClassB);
	UObject* RootLaterA = NewStyleObject(Types.ClassA);
	UObject* ChildA = NewStyleObject(Types.ClassA);
	UObject* ChildB = NewStyleObject(Types.ClassB);
	SetTestStyleObjects(*Root, {RootA, RootB, RootLaterA});
	SetTestStyleObjects(*Child, {ChildA, ChildB});

	TestTrue(TEXT("The next object of the same entity comes first"),
		FindCascaded(RootA, Types.InterfaceA) == RootLaterA);
	TestNull(TEXT("The last object of the root has nothing cascaded"), FindCascaded(RootLaterA, Types.InterfaceA));
	TestTrue(TEXT("Past its entity's objects, the parent's cascade"), FindCascaded(ChildA, Types.InterfaceA) == RootA);
	TestTrue(TEXT("Another interface after Self on its entity"), FindCascaded(ChildA, Types.InterfaceB) == ChildB);
	TestTrue(TEXT("Objects before Self do not count"), FindCascaded(ChildB, Types.InterfaceB) == RootB);
	TestTrue(TEXT("has_cascading_style finds the next style object"), FindCascaded(ChildA, RootType) == ChildB);
	TestTrue(TEXT("has_cascading_style continues into the parent"), FindCascaded(ChildB, RootType) == RootA);
	TestNull(TEXT("A null style type fails"), FindCascaded(ChildA, nullptr));

	UObject* Detached = NewStyleObject(Types.ClassA);
	TestNull(TEXT("An object outside any entity has nothing cascaded"), FindCascaded(Detached, Types.InterfaceA));

	// A removed component still names its entity but is no longer among its cascade objects.
	verse::component* Removed = NewObject<verse::lambda_test_component>(Child);
	if (TestTrue(TEXT("Component attached"), Child->AddComponentsNative({Removed})))
	{
		Removed->RemoveFromEntity();
		TestTrue(TEXT("The removed component still names its entity"), Removed->GetEntity() == Child);
		TestTrue(TEXT("Past a removed component, the cascade skips its entity's objects and continues at the parent"),
			UE::SceneGraph::Style::FindCascadedStyle(Removed, UE::Core::InvalidVersePathHandle,
				Types.InterfaceA) == RootA);
		TestTrue(TEXT("for has_cascading_style too"),
			UE::SceneGraph::Style::FindCascadedStyle(Removed, UE::Core::InvalidVersePathHandle,
				RootType) == RootA);
	}

	verse::style_scope_component* Scope = AddScope(*Child, {Types.InterfaceB});
	if (TestNotNull(TEXT("Scope attached"), Scope))
	{
		TestNull(TEXT("A scope stops FindCascadedStyle as it stops resolution"),
			FindCascaded(ChildA, Types.InterfaceA));
		TestTrue(TEXT("Its listed interfaces still escape"), FindCascaded(ChildB, Types.InterfaceB) == RootB);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStyleCollectedObjectsTest, "SceneGraph.Style.CollectedObjects", TestFlags)
bool FStyleCollectedObjectsTest::RunTest(const FString& Parameters)
{
	const FTestStyleTypes& Types = FTestStyleTypes::Get();
	FScopedStyleTest Scoped;
	TStrongObjectPtr<verse::entity> Root(NewObject<verse::entity>());
	{
		UObject* Collected = NewStyleObject(Types.ClassA);
		SetTestStyleObjects(*Root, {Collected});
		TestTrue(TEXT("The object resolves while alive"), Resolve(*Root, Types.InterfaceA) == Collected);
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestNull(TEXT("A collected style object does not resolve"), Resolve(*Root, Types.InterfaceA));
	FCascadeObjects Objects;
	CollectCascadeObjects(*Root, UE::Core::InvalidVersePathHandle, Objects);
	TestEqual(TEXT("and leaves the cascade"), Objects.Num(), 1);
	TestTrue(TEXT("The class infos rebuild after a collection"), GetStyleClassInfo(*Types.ClassA).bIsStyleObject);
	return true;
}

#endif // WITH_VERSE_BPVM

} // namespace UE::SceneGraph::Style::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
