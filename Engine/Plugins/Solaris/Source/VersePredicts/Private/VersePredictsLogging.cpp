// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsLogging.h"

#if !WITH_ENGINE
#include "VersePredictsTesting.h"
#endif

DEFINE_LOG_CATEGORY(LogVersePredicts)

int GPredictsLogIndentSize = 0;

FString DebugStr(const FVersePredictsID* ObjectID)
{
	return ObjectID ? DebugStr(*ObjectID) : TEXT("null");
}

static const TCHAR* KindPrefix(EPredictsKind Kind)
{
	switch (Kind)
	{
	case EPredictsKind::String:       return TEXT("s");
	case EPredictsKind::Class:        return TEXT("c");
	case EPredictsKind::ObjectHeader: return TEXT("h");
	case EPredictsKind::Object:       return TEXT("o");
	case EPredictsKind::VObjectStub:  return TEXT("v");
	case EPredictsKind::Function:     return TEXT("f");
	}
	check(false);
	return TEXT("");
}

FString DebugStr(FVersePredictsID ObjectID)
{
	return FString::Printf(TEXT("%s%s%u.%" UINT64_FMT),
		ObjectID.IsDead() ? TEXT("~") : TEXT(""),
		KindPrefix(ObjectID.Kind()),
		ObjectID.Seq(),
		ObjectID.Gen());
}

FString DebugStr(const UObject* Obj)
{
	if (!Obj)
	{
		return TEXT("null");
	}

	const FString Ptr = FString::Printf(TEXT("0x%p"), Obj).ToLower();
	const bool bValid = IsValid(Obj);
	const FString Invalid = bValid ? TEXT("") : TEXT("(garbage) ");
	return FString::Printf(TEXT("%s%s(%s)"), *Invalid, *Ptr, bValid ? *Obj->GetName() : TEXT(""));
}


FString DebugStr(FVersePredictsNode NodeID)
{
	FString TestMode;
#if !WITH_ENGINE
	TestMode = *Verse::Predicts::Testing::TestModeString();
#endif

	const FString ClientOrServer = NodeID.IsClient()
		? *FString::Printf(TEXT("client[%d]"), NodeID.Value)
		: TEXT("server");

	return FString::Printf(TEXT("%s%s"), *TestMode, *ClientOrServer);
}

#if WITH_VERSE_VM
FString DebugStr(const Verse::VObject* Obj)
{
	const FString Ptr = FString::Printf(TEXT("0x%p"), Obj).ToLower();
	return FString::Printf(TEXT("vo(%s)"), *Ptr);
}

FString DebugStr(const Verse::VValue& Value)
{
	const FUtf8String ValueStr{Value.ToString(Verse::FAllocationContextPromise{},
											  Verse::EValueStringFormat::Diagnostic)};
	return FString::Printf(TEXT("vv(%hs)"), *ValueStr);
}
#endif
