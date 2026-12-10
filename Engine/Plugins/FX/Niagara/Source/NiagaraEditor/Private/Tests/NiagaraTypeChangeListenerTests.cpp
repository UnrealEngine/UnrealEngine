// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "HAL/IConsoleManager.h"
#include "Engine/UserDefinedEnum.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraCompilationTestUtilities.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemCompilingManager.h"
#include "NiagaraTypeRegistry.h"
#include "NiagaraTypes.h"
#include "Serialization/ArchiveReplaceObjectRef.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/ReferencerFinder.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace NiagaraTypeChangeListenerTests
{
	// Registered types keep their slots for good, so the names are stable and a rerun finds or rebinds the same types
	UUserDefinedEnum* FindOrCreateUserEnum()
	{
		const FName EnumName(TEXT("NiagaraTypeChangeListenerTestEnum"));
		if (UUserDefinedEnum* Existing = FindObject<UUserDefinedEnum>(GetTransientPackage(), *EnumName.ToString()))
		{
			return Existing;
		}
		return Cast<UUserDefinedEnum>(FEnumEditorUtils::CreateUserDefinedEnum(GetTransientPackage(), EnumName, RF_Public | RF_Transient));
	}

	UUserDefinedStruct* FindOrCreateUserStruct(const TCHAR* Name)
	{
		if (UUserDefinedStruct* Existing = FindObject<UUserDefinedStruct>(GetTransientPackage(), Name))
		{
			return Existing;
		}
		return FStructureEditorUtils::CreateUserDefinedStruct(GetTransientPackage(), FName(Name), RF_Transient);
	}

	// Starts a compile of a new system and checks it's still running, so the change that follows has a compile to finish
	UNiagaraSystem* StartCompile(FAutomationTestBase& Test)
	{
		UNiagaraSystem* System = FNiagaraCompilationTestUtilities::CreateSystemWithCpuEmitter(true);
		if (!Test.TestNotNull(TEXT("The system is created"), System))
		{
			return nullptr;
		}
		System->RequestCompile(true);
		return Test.TestTrue(TEXT("The compile is still running when the type changes"), System->HasActiveCompilations()) ? System : nullptr;
	}

	// Sends a struct change notification and returns whether compiles were still running when the listeners had seen PreChange
	bool AreCompilesActiveAfterStructPreChange(UUserDefinedStruct& Changed, UNiagaraSystem& System)
	{
		FStructureEditorUtils::FStructEditorManager::Get().PreChange(&Changed, FStructureEditorUtils::Unknown);
		const bool bActive = System.HasActiveCompilations();
		FStructureEditorUtils::FStructEditorManager::Get().PostChange(&Changed, FStructureEditorUtils::Unknown);
		return bActive;
	}

	// A content root of its own, holding one registered enum, for tests that mount and dismount the root
	struct FTypeContentRoot
	{
		FTypeContentRoot()
			: MountPoint(FString::Printf(TEXT("/NiagaraTypeChangeListenerTest%s/"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)))
			, ContentPath(FPaths::ProjectSavedDir() / TEXT("NiagaraTypeChangeListenerTests") / MountPoint.Mid(1))
			, Package(CreatePackage(*(MountPoint + TEXT("Types"))))
			, Enum(NewObject<UEnum>(Package.Get(), TEXT("Mounted"), RF_Transient))
			, Handle(FNiagaraTypeDefinition(Enum.Get()))
		{
		}

		~FTypeContentRoot()
		{
			if (FPackageName::MountPointExists(MountPoint))
			{
				FPackageName::UnRegisterMountPoint(MountPoint, ContentPath);
			}
			FNiagaraTypeRegistry::InvalidateTypesByPath(MountPoint);
		}

		const FString MountPoint;
		const FString ContentPath;
		TStrongObjectPtr<UPackage> Package;
		TStrongObjectPtr<UEnum> Enum;
		const FNiagaraTypeDefinitionHandle Handle;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerEnumTest, "Niagara.Editor.Compilation.TypeChange.UserEnumEditFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerEnumTest::RunTest(const FString& Parameters)
{
	FNiagaraTestScopedUndoBuffer UndoBuffer;
	UUserDefinedEnum* UserEnum = NiagaraTypeChangeListenerTests::FindOrCreateUserEnum();
	if (!TestNotNull(TEXT("The user enum is created"), UserEnum))
	{
		return false;
	}
	TStrongObjectPtr<UUserDefinedEnum> EnumRoot(UserEnum);
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(UserEnum) };

	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	FEnumEditorUtils::FEnumEditorManager::Get().PreChange(UserEnum, FEnumEditorUtils::Changed);
	TestFalse(TEXT("Compiles have finished once the enum editor announces a change to a registered enum"), System->HasActiveCompilations());
	FEnumEditorUtils::FEnumEditorManager::Get().PostChange(UserEnum, FEnumEditorUtils::Changed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerStructTest, "Niagara.Editor.Compilation.TypeChange.UserStructEditFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerStructTest::RunTest(const FString& Parameters)
{
	FNiagaraTestScopedUndoBuffer UndoBuffer;
	UUserDefinedStruct* UserStruct = NiagaraTypeChangeListenerTests::FindOrCreateUserStruct(TEXT("NiagaraTypeChangeListenerTestStruct"));
	if (!TestNotNull(TEXT("The user struct is created"), UserStruct))
	{
		return false;
	}
	TStrongObjectPtr<UUserDefinedStruct> StructRoot(UserStruct);
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(UserStruct, FNiagaraTypeDefinition::EAllowUnfriendlyStruct::Allow) };

	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	TestFalse(TEXT("Compiles have finished once the struct editor announces a change to a registered struct"), NiagaraTypeChangeListenerTests::AreCompilesActiveAfterStructPreChange(*UserStruct, *System));
	return true;
}

// The struct compiler rewrites every struct that holds the changed one by value, so a change to an unregistered struct inside
// a registered one changes the registered type too
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerNestedStructTest, "Niagara.Editor.Compilation.TypeChange.NestedUserStructEditFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerNestedStructTest::RunTest(const FString& Parameters)
{
	FNiagaraTestScopedUndoBuffer UndoBuffer;
	UUserDefinedStruct* InnerStruct = NiagaraTypeChangeListenerTests::FindOrCreateUserStruct(TEXT("NiagaraTypeChangeListenerTestInnerStruct"));
	UUserDefinedStruct* OuterStruct = NiagaraTypeChangeListenerTests::FindOrCreateUserStruct(TEXT("NiagaraTypeChangeListenerTestOuterStruct"));
	if (!TestNotNull(TEXT("The inner struct is created"), InnerStruct) || !TestNotNull(TEXT("The outer struct is created"), OuterStruct))
	{
		return false;
	}
	TStrongObjectPtr<UUserDefinedStruct> InnerRoot(InnerStruct);
	TStrongObjectPtr<UUserDefinedStruct> OuterRoot(OuterStruct);
	if (FStructureEditorUtils::GetVarDesc(OuterStruct).Num() == 1)
	{
		FStructureEditorUtils::AddVariable(OuterStruct, FEdGraphPinType(UEdGraphSchema_K2::PC_Struct, NAME_None, InnerStruct, EPinContainerType::None, false, FEdGraphTerminalType()));
		FStructureEditorUtils::CompileStructure(OuterStruct);
	}
	TestFalse(TEXT("The inner struct isn't registered"), FNiagaraTypeRegistry::IsRegisteredTypeObject(InnerStruct));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(OuterStruct, FNiagaraTypeDefinition::EAllowUnfriendlyStruct::Allow) };

	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	TestFalse(TEXT("Compiles have finished once a struct inside a registered struct is announced as changing"), NiagaraTypeChangeListenerTests::AreCompilesActiveAfterStructPreChange(*InnerStruct, *System));
	return true;
}

// Force delete and consolidation replace references to a type, and the registry moves or invalidates its slot in the next
// GC. Compiles must finish before that GC.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerReplacedReferenceTest, "Niagara.Editor.Compilation.TypeChange.ReplacedTypeFinishesCompilesBeforeGC", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerReplacedReferenceTest::RunTest(const FString& Parameters)
{
	const FString PackagePath = FString::Printf(TEXT("/Temp/NiagaraTypeChangeListenerTests/Replaced_%s/Types"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TStrongObjectPtr<UPackage> Package(CreatePackage(*PackagePath));
	UEnum* OldEnum = NewObject<UEnum>(Package.Get(), TEXT("Replaced"), RF_Transient);
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(OldEnum) };
	ON_SCOPE_EXIT
	{
		FNiagaraTypeRegistry::InvalidateTypesByPath(FPackageName::GetLongPackagePath(PackagePath) + TEXT("/"));
	};

	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	// Repoint every reference the way the editor's force delete does, the registry's included
	OldEnum->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	UEnum* NewEnum = NewObject<UEnum>(Package.Get(), TEXT("Replaced"), RF_Transient);
	const TMap<UObject*, UObject*> Replacements{ { OldEnum, NewEnum } };
	for (UObject* Referencer : FReferencerFinder::GetAllReferencers(TArray<UObject*>{ OldEnum }, nullptr))
	{
		FArchiveReplaceObjectRef<UObject> ReplaceArchive(Referencer, Replacements);
	}
	TestTrue(TEXT("The replaced reference is pending until GC"), FNiagaraTypeRegistry::HasTypeChangesPendingGC());

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("Compiles finished before the GC that moved the slot"), System->HasActiveCompilations());
	TestTrue(TEXT("GC moved the slot to the new object"), Handle->ClassStructOrEnum == NewEnum);
	return true;
}

// Undo restores a type's data before anything announces the change. A plain enum sends no change notifications of its own on
// undo, so only the undo hook can finish the compile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerUndoTest, "Niagara.Editor.Compilation.TypeChange.UndoFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerUndoTest::RunTest(const FString& Parameters)
{
	// The listener watches the editor's undo buffer, so the transaction goes there rather than into a scoped test buffer.
	// A new transaction discards whatever the user could redo.
	if (GEditor->Trans->CanRedo())
	{
		AddWarning(TEXT("Skipped: the editor's undo buffer has transactions to redo, and this test would discard them."));
		return true;
	}
	const FString PackagePath = FString::Printf(TEXT("/Temp/NiagaraTypeChangeListenerTests/Undo_%s/Types"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TStrongObjectPtr<UPackage> Package(CreatePackage(*PackagePath));
	TStrongObjectPtr<UEnum> Enum(NewObject<UEnum>(Package.Get(), TEXT("Undone"), RF_Transient | RF_Transactional));
	const FNiagaraTypeDefinitionHandle Handle{ FNiagaraTypeDefinition(Enum.Get()) };
	ON_SCOPE_EXIT
	{
		FNiagaraTypeRegistry::InvalidateTypesByPath(FPackageName::GetLongPackagePath(PackagePath) + TEXT("/"));
	};

	TArray<TPair<FName, int64>> Entries{ { FName("Undone::First"), 0 } };
	Enum->SetEnums(Entries, UEnum::ECppForm::Namespaced, UEnum::EUnderlyingType::uint8, EEnumFlags::None, UEnum::EAddMaxKeyIfMissing::Yes);

	// The buffer drops a transaction that changes nothing, so this one changes a value. It keeps the names: undo restores an
	// enum's names without removing the ones it had, which would leave them in the global enum name map.
	GEditor->BeginTransaction(INVTEXT("Niagara type change listener test"));
	Enum->Modify();
	Entries[0].Value = 1;
	Enum->SetEnums(Entries, UEnum::ECppForm::Namespaced, UEnum::EUnderlyingType::uint8, EEnumFlags::None, UEnum::EAddMaxKeyIfMissing::Yes);
	GEditor->EndTransaction();

	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	TestTrue(TEXT("The transaction is undone"), GEditor->UndoTransaction(false));
	TestEqual(TEXT("The undo restored the enum"), Enum->GetValueByIndex(0), int64(0));
	TestFalse(TEXT("Compiles have finished once a transaction holding a registered type is undone"), System->HasActiveCompilations());
	return true;
}

// A remounted plugin's types are registered again at the paths its unmount invalidated
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerRemountTest, "Niagara.Editor.Compilation.TypeChange.ContentPathMountFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerRemountTest::RunTest(const FString& Parameters)
{
	NiagaraTypeChangeListenerTests::FTypeContentRoot Root;
	FNiagaraTypeRegistry::InvalidateTypesByPath(Root.MountPoint);
	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	FPackageName::RegisterMountPoint(Root.MountPoint, Root.ContentPath);
	TestFalse(TEXT("Compiles have finished once a content path holding a registered type is mounted"), System->HasActiveCompilations());
	return true;
}

// The plugin manager invalidates an unmounting plugin's types, then dismounts its content path, then runs the GC that checks
// the plugin's packages for leaks
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerDismountTest, "Niagara.Editor.Compilation.TypeChange.ContentPathDismountFinishesCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerDismountTest::RunTest(const FString& Parameters)
{
	NiagaraTypeChangeListenerTests::FTypeContentRoot Root;
	FPackageName::RegisterMountPoint(Root.MountPoint, Root.ContentPath);
	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	if (!System)
	{
		return false;
	}

	FNiagaraTypeRegistry::InvalidateTypesByPath(Root.MountPoint);
	FPackageName::UnRegisterMountPoint(Root.MountPoint, Root.ContentPath);
	TestFalse(TEXT("Compiles have finished once a content path holding an unmounted type is dismounted"), System->HasActiveCompilations());
	TestFalse(TEXT("No finished compile still holds its types once a content path holding an unmounted type is dismounted"), FNiagaraSystemCompilingManager::Get().HasFinishedCompiles());
	return true;
}

// An aborted compile leaves its system's list but keeps holding its types until the manager removes it. One still queued
// when it's aborted takes several passes of the manager to go: it launches at the end of one, and its worker marks it aborted
// after that.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraTypeChangeListenerAbortedDismountTest, "Niagara.Editor.Compilation.TypeChange.ContentPathDismountRemovesAbortedCompiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraTypeChangeListenerAbortedDismountTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* MaxActiveTaskCount = IConsoleManager::Get().FindConsoleVariable(TEXT("fx.Niagara.Compilation.MaxActiveTaskCount"));
	if (!TestNotNull(TEXT("The active compile limit exists"), MaxActiveTaskCount))
	{
		return false;
	}
	const int32 OriginalMaxActiveTaskCount = MaxActiveTaskCount->GetInt();
	ON_SCOPE_EXIT
	{
		MaxActiveTaskCount->Set(OriginalMaxActiveTaskCount, ECVF_SetByCode);
	};

	NiagaraTypeChangeListenerTests::FTypeContentRoot Root;
	FPackageName::RegisterMountPoint(Root.MountPoint, Root.ContentPath);

	// The compile stays queued while no task may launch, and launches once the limit is back
	MaxActiveTaskCount->Set(0, ECVF_SetByCode);
	TStrongObjectPtr<UNiagaraSystem> System(NiagaraTypeChangeListenerTests::StartCompile(*this));
	MaxActiveTaskCount->Set(OriginalMaxActiveTaskCount, ECVF_SetByCode);
	if (!System)
	{
		return false;
	}

	System->KillAllActiveCompilations();
	FNiagaraSystemCompilingManager& CompilingManager = FNiagaraSystemCompilingManager::Get();
	if (!TestTrue(TEXT("The manager still holds the aborted compile"), CompilingManager.HasFinishedCompiles()))
	{
		return false;
	}

	FNiagaraTypeRegistry::InvalidateTypesByPath(Root.MountPoint);
	FPackageName::UnRegisterMountPoint(Root.MountPoint, Root.ContentPath);
	TestFalse(TEXT("No aborted compile is left once a content path holding an unmounted type is dismounted"), CompilingManager.HasFinishedCompiles());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
