// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/CookedPropertyOrder.h"

#include "AutoRTFM.h"
#include "Containers/Set.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogCookedPropertyOrder, Log, All);

namespace UE::CookedPropertyOrder::Private
{
	/** Package and object name of a struct, which is always directly in its package. */
	using FStructKey = TPair<FName, FName>;

	struct FMove
	{
		FStructKey Struct;
		FName Property;
		FName Before;
	};

	/** Not changed after initialization, so schema creation reads it without a lock. */
	struct FState
	{
		FRWLock InitLock;
		std::atomic<bool> bInitialized = false;
		TArray<FMove> Moves;
		/** The structs Moves apply to, to skip the structs no move applies to with one lookup per super. */
		TSet<FStructKey> Structs;
	};

	static FState& GetState()
	{
		static FState State;
		return State;
	}

	static bool ParseStructKey(FStringView Path, FStructKey& OutKey)
	{
		int32 DotIndex;
		if (!Path.FindChar(TEXT('.'), DotIndex))
		{
			return false;
		}
		OutKey = FStructKey(FName(Path.Left(DotIndex)), FName(Path.RightChop(DotIndex + 1)));
		return true;
	}

	/** Reads the ini list once the config is loaded. */
	static bool TryInitialize(FState& State)
	{
		if (State.bInitialized.load(std::memory_order_acquire))
		{
			return true;
		}
		if (!GConfig || !GConfig->IsReadyForUse())
		{
			return false;
		}

		TArray<FString> Lines;
		GConfig->GetArray(TEXT("CookedPropertyOrder"), TEXT("Move"), Lines, GEngineIni);

		FWriteScopeLock WriteLock(State.InitLock);
		if (!State.bInitialized.load(std::memory_order_relaxed))
		{
			for (const FString& Line : Lines)
			{
				FString StructPath;
				FString Property;
				FString Before;
				FMove Move;
				if (FParse::Value(*Line, TEXT("Struct="), StructPath) &&
					FParse::Value(*Line, TEXT("Property="), Property) &&
					FParse::Value(*Line, TEXT("Before="), Before) &&
					ParseStructKey(StructPath, Move.Struct))
				{
					Move.Property = FName(Property);
					Move.Before = FName(Before);
					State.Structs.Add(Move.Struct);
					State.Moves.Add(MoveTemp(Move));
				}
				else
				{
					UE_LOGF(LogCookedPropertyOrder, Warning, "Ignoring [CookedPropertyOrder] entry '%ls', it needs Struct=/Script/Module.Type, Property and Before.", *Line);
				}
			}
			State.bInitialized.store(true, std::memory_order_release);
		}
		return true;
	}

	static FStructKey GetStructKey(const UStruct* Struct)
	{
		const UObject* Outer = Struct->GetOuter();
		return Outer && !Outer->GetOuter() ? FStructKey(Outer->GetFName(), Struct->GetFName()) : FStructKey();
	}

	/** The keys of Struct and its supers that moves apply to, base first. */
	static void FindMovedStructs(const FState& State, const UStruct* Struct, TArray<FStructKey, TInlineAllocator<8>>& OutKeys)
	{
		for (const UStruct* Super = Struct; Super; Super = Super->GetSuperStruct())
		{
			const FStructKey Key = GetStructKey(Super);
			if (State.Structs.Contains(Key))
			{
				OutKeys.Add(Key);
			}
		}
	}

	/** Names are unique in a struct's link, UHT does not allow shadowing. */
	static int32 FindProperty(TConstArrayView<FProperty*> Properties, FName Name)
	{
		return Properties.IndexOfByPredicate([Name](const FProperty* Property) { return Property->GetFName() == Name; });
	}

	static bool BuildPropertyOrder(const FState& State, const UStruct* Struct, bool bSkipEditorOnly, TArray<FProperty*>& OutProperties)
	{
		TArray<FStructKey, TInlineAllocator<8>> MovedStructs;
		FindMovedStructs(State, Struct, MovedStructs);
		if (MovedStructs.IsEmpty())
		{
			return false;
		}

		// Moves place properties among all of them, editor-only ones included, which are then left out of a game schema
		TArray<FProperty*> Properties;
		for (FProperty* Property = Struct->PropertyLink; Property; Property = Property->PropertyLinkNext)
		{
			Properties.Add(Property);
		}

		bool bMoved = false;
		for (const FMove& Move : State.Moves)
		{
			if (!MovedStructs.Contains(Move.Struct))
			{
				continue;
			}
			const int32 From = FindProperty(Properties, Move.Property);
			const int32 Before = Move.Before.IsNone() ? From : FindProperty(Properties, Move.Before);
			if (From == INDEX_NONE || Before == INDEX_NONE)
			{
#if WITH_EDITORONLY_DATA
				// Without editor-only data a missing property can be an editor-only one, which no schema there has
				if (GetStructKey(Struct) == Move.Struct)
				{
					UE_LOGF(LogCookedPropertyOrder, Warning, "Ignoring [CookedPropertyOrder] move of %ls before %ls in %ls, the struct does not have both.",
						*Move.Property.ToString(), *Move.Before.ToString(), *Struct->GetPathName());
				}
#endif
				continue;
			}
#if WITH_EDITORONLY_DATA
			// Builds without editor-only data do not have Before, so they could not place the property the same way
			if (Properties[Before]->IsEditorOnlyProperty() && !Properties[From]->IsEditorOnlyProperty())
			{
				if (GetStructKey(Struct) == Move.Struct)
				{
					UE_LOGF(LogCookedPropertyOrder, Error, "Ignoring [CookedPropertyOrder] move of %ls in %ls, Before=%ls is editor-only; name the next property that is not.",
						*Move.Property.ToString(), *Struct->GetPathName(), *Move.Before.ToString());
				}
				continue;
			}
#endif
			FProperty* Property = Properties[From];
			Properties.RemoveAt(From);
			Properties.Insert(Property, Move.Before.IsNone() ? Properties.Num() : FindProperty(Properties, Move.Before));
			bMoved = true;
			UE_LOGF(LogCookedPropertyOrder, Verbose, "%ls keeps %ls before %ls in its cooked property order.",
				*Struct->GetPathName(), *Move.Property.ToString(), *Move.Before.ToString());
		}
		if (!bMoved)
		{
			return false;
		}

#if WITH_EDITORONLY_DATA
		if (bSkipEditorOnly)
		{
			Properties.RemoveAll([](const FProperty* Property) { return Property->IsEditorOnlyProperty(); });
		}
#endif
		OutProperties = MoveTemp(Properties);
		return true;
	}
}

namespace UE::CookedPropertyOrder
{
	bool GetPropertyOrder(const UStruct* Struct, bool bSkipEditorOnly, TArray<FProperty*>& OutProperties)
	{
		using namespace Private;
		FState& State = GetState();
		bool bInitialized = State.bInitialized.load(std::memory_order_acquire);
		if (!bInitialized)
		{
			// Initialization is kept if a transaction this is called from aborts
			AutoRTFM::Open([&State, &bInitialized]() { bInitialized = TryInitialize(State); });
			if (!bInitialized)
			{
				// The caller caches the order, so a schema created this early keeps its link order
				UE_LOGF(LogCookedPropertyOrder, Warning, "%ls keeps its link order, its schema is created before the config is loaded.", *Struct->GetPathName());
				return false;
			}
		}
		if (State.Moves.IsEmpty())
		{
			return false;
		}
		return BuildPropertyOrder(State, Struct, bSkipEditorOnly, OutProperties);
	}

#if WITH_EDITOR
	FString GetMovesString()
	{
		using namespace Private;
		FState& State = GetState();
		if (!TryInitialize(State))
		{
			return FString();
		}
		TStringBuilder<256> Result;
		for (const FMove& Move : State.Moves)
		{
			Result << Move.Struct.Key << TEXT('.') << Move.Struct.Value << TEXT(':') << Move.Property << TEXT(':') << Move.Before << TEXT(';');
		}
		return FString(Result);
	}

	void ResetForTest()
	{
		Private::FState& State = Private::GetState();
		FWriteScopeLock WriteLock(State.InitLock);
		State.Moves.Empty();
		State.Structs.Empty();
		State.bInitialized.store(false, std::memory_order_release);
	}
#endif
}
