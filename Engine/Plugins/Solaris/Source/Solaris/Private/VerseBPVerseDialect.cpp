// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseBPVerseDialect.h"

#include "Containers/Set.h"
#include "HAL/IConsoleManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#include "VerseActorContentScopes.h"
#include "VerseFallbackContentScope.h"
#include "VerseTask.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseClassFlags.h"

namespace Verse::BPVerseDialect
{
namespace
{
	bool GActorScopesEnabled = true;
	FAutoConsoleVariableRef CVarActorScopes(
		TEXT("verse.BPVerse.ActorScopes"),
		GActorScopesEnabled,
		TEXT("BPVerse dialect classes (Verse classes deriving from reflected UE or Blueprint classes) run engine-entered Verse under one content scope per actor, ")
		TEXT("so a Verse runtime error ends the tasks of that actor only. When off, they run under the per-world scope instead, as ordinary Verse ")
		TEXT("classes entered from the engine do."));

	/**
	 * The entry thunk, installed as UFunction::Func of every non-native UFunction of a dialect class. UFunction::Bind
	 * gives those functions UObject::ProcessInternal; this runs the same thing under the actor's content scope.
	 *
	 * Reached from UObject::ProcessEvent, the native-to-script boundary of every engine entry: BeginPlay/Tick stubs,
	 * timers, delegates, latent actions, BlueprintImplementableEvent and NativeEvent C++ stubs, RPCs. Also reached by
	 * script-to-script and Verse-to-Verse calls: the Blueprint VM runs a script function through its native pointer once
	 * that was redirected off ProcessInternal (ScriptCore.cpp, GetScriptFunctionExec), so every call into a dialect
	 * function enters here. A nested entry on the active scope's own owner is the common case and must stay cheap.
	 *
	 *   - A scope guard is already active (nested entry: a Verse task's Update pushes the task's scope before its
	 *     ProcessEvent, a VerseEvent callback, Verse spawning an actor whose BeginPlay is Verse): the active scope
	 *     applies, as everywhere else in Verse, so just continue to ProcessInternal.
	 *   - Otherwise the entry scope is the actor scope of Stack.Object in that object's world, from
	 *     Verse::ActorContentScopes, or the process scope for a worldless object (a CDO, an object outside any world);
	 *     it is pushed for the duration of the call.
	 *
	 * Resolution goes through Verse::FallbackContentScope, which already answers "the scope for the object of the top
	 * script frame" (that frame is Stack here, pushed by FFrame's constructor in ProcessEvent). With actor scopes off it
	 * resolves the world's scope, so the guard is pushed either way: the Verse the call reaches (Sleep, event
	 * subscription, spawn) relies on one being active, as it does for every other way into Verse.
	 */
	// UObject::ProcessInternal, as UFunction::Bind installs it on every script function. It is not exported from
	// CoreUObject, so it is taken from the first function the thunk replaces it on.
	FNativeFuncPtr GProcessInternal = nullptr;

	void EntryThunk(UObject* Context, FFrame& Stack, RESULT_DECL)
	{
		if (const TSharedRef<verse::FContentScope>* EntryScope = FallbackContentScope::TryGetEntryScope())
		{
			verse::FContentScopeGuard Guard(*EntryScope);
			GProcessInternal(Context, Stack, RESULT_PARAM);
			return;
		}

		if (GActorScopesEnabled)
		{
			// A guard is active: a nested entry. Verse of the owner the active scope belongs to runs under it (a task's
			// Update, an event callback). Verse entered on behalf of a different actor (Verse spawning an actor whose
			// BeginPlay is Verse, Verse calling an engine event on another actor) runs under that actor's own scope, so
			// the tasks it starts belong to that actor and not to whoever happened to call it.
			if (UObject* ScriptObject = Stack.Object ? Stack.Object : Context)
			{
				const TSharedRef<verse::FContentScope>& ActiveScope = verse::FContentScopeGuard::GetActiveScope();
				const UObject* ActiveOwner = ActiveScope->GetWorldContext();
				// A call on the active scope's own owner, a method calling another on Self, needs no owner resolution.
				if (ActiveOwner != ScriptObject && ActiveOwner != ActorContentScopes::ResolveScopeOwner(ScriptObject))
				{
					if (const TSharedRef<verse::FContentScope>* OwnScope = ActorContentScopes::FindScopeForObject(ScriptObject))
					{
						verse::FContentScopeGuard Guard(*OwnScope);
						GProcessInternal(Context, Stack, RESULT_PARAM);
						return;
					}
				}
			}
		}
		GProcessInternal(Context, Stack, RESULT_PARAM);
	}

	void InstallEntryThunk(UFunction* Function)
	{
		// Only what UFunction::Bind left as a script function; native functions and anything already redirected are kept.
		if (Function->HasAnyFunctionFlags(FUNC_Native))
		{
			return;
		}
		const FNativeFuncPtr Current = Function->GetNativeFunc();
		if (Current == nullptr || Current == &EntryThunk)
		{
			return;
		}
		if (GProcessInternal == nullptr)
		{
			GProcessInternal = Current;
		}
		else if (!ensureMsgf(Current == GProcessInternal, TEXT("Script function %s is bound to something other than UObject::ProcessInternal; not installing the BPVerse entry thunk on it."), *Function->GetPathName()))
		{
			return;
		}
		Function->SetNativeFunc(&EntryThunk);
	}

	// A coroutine's task class carries the dialect flag too, but its Update is only ever entered from
	// verse::task::Update, which has already pushed the task's own scope. Without the Blueprint VM there are no tasks.
	bool IsTaskClass(const UClass* Class)
	{
#if WITH_VERSE_BPVM
		return Class->IsChildOf(verse::task::StaticClass());
#else
		return false;
#endif
	}
}

bool IsBPVerseDialectClass(const UClass* Class)
{
	// The flag is stamped on every generated class of a BPVerse build. A Blueprint child of a Verse class is not a
	// UVerseClass itself but runs the Verse functions it inherits, so look at the nearest Verse ancestor.
	for (const UClass* Current = Class; Current != nullptr; Current = Current->GetSuperClass())
	{
		if (const ::UVerseClass* VerseClass = Cast<::UVerseClass>(Current))
		{
			return (VerseClass->SolClassFlags & VCLASS_BPVerseDialect) != VCLASS_None;
		}
	}
	return false;
}

bool AreActorScopesEnabled()
{
	return GActorScopesEnabled;
}

void InstallEntryThunks(UStruct* LinkedStruct)
{
	if (UFunction* Function = Cast<UFunction>(LinkedStruct))
	{
		if (IsBPVerseDialectClass(Function->GetOwnerClass()) && !IsTaskClass(Function->GetOwnerClass()))
		{
			InstallEntryThunk(Function);
		}
	}
	else if (UClass* Class = Cast<UClass>(LinkedStruct))
	{
		if (IsBPVerseDialectClass(Class) && !IsTaskClass(Class))
		{
			for (TFieldIterator<UFunction> It(Class, EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				InstallEntryThunk(*It);
			}
		}
	}
}
}
