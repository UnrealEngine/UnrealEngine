// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMVisitVariables.h"

#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMDebuggerVisitor.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMOverloaded.h"
#include "VerseVM/VVMValuePrinting.h"
#include "VerseVM/VVMVerseClass.h"

#include <cinttypes>

namespace Verse::SocketDebugger
{
namespace
{
// Initial `FVariablesVisitor` state.  Each `Visit` invocation results in a
// variable reference with name matching the passed `ElementName`.
struct FVariablesField
{
};

// `FVariablesVisitor` state during `VisitArray`.  Each `Visit` invocation
// results in a variable reference with name matching the index in the array
// (given by the number of previous `Visit` invocations).
struct FVariablesArrayElement
{
	uint64 Index;
};

// `FVariablesVisitor` state before the first of each pair of `Visit`
// invocations during `VisitMap`.
struct FVariablesMapKey
{
};

// `FVariablesVisitor` state before the second of each pair of `Visit`
// invocation during `VisitMap`.  Stores the key (assumed to be the value
// passed to the first of each pair of `Visit` invocations).
struct TVariablesMapValue
{
	VValue Key;
};

struct FVariablesVisitor : FDebuggerVisitor
{
	FVariablesVisitor(FClient* Client, FRunningContext Context, TArray<TSharedPtr<FJsonValue>>* Variables)
		: Client(Client)
		, Context(Context)
		, Variables(Variables)
	{
	}

	// Note, nested uses of `VisitArray` are not supported.  However, no
	// `VValue` currently requires this.
	void VisitArray(TFunctionRef<void()> VisitElements) override
	{
		State.Emplace<FVariablesArrayElement>(0);
		VisitElements();
		State.Emplace<FVariablesField>();
	}

	// Note, nested uses of `VisitMap` are not supported.  However, no `VValue`
	// currently requires this.
	void VisitMap(TFunctionRef<void()> VisitElements) override
	{
		State.Emplace<FVariablesMapKey>();
		VisitElements();
		State.Emplace<FVariablesField>();
	}

	void VisitOption(TFunctionRef<void()> VisitElement) override
	{
		VisitElement();
	}

	void VisitObject(TFunctionRef<void()> VisitFields) override
	{
		VisitFields();
	}

	void Visit(const FOpResult& Result, FUtf8StringView ElementName) override
	{
		if (LIKELY(Result.IsReturn()))
		{
			Visit(Result.Value, ElementName);
		}
		else
		{
			// At present, the Debugger should only ever be exposed to Errors and Returns.
			V_DIE_UNLESS(Result.IsError());
			Variables->Emplace(ToJson(FUtf8String(ElementName), FUtf8String("(Runtime Error)"), NoVariablesReference));
		}
	}

	void Visit(VValue Value, FUtf8StringView ElementName) override
	{
		::Visit(
			FOverloaded{
				[this, Value, ElementName](FVariablesField) {
					VisitField(ElementName, Value);
				},
				[this, Value](FVariablesArrayElement Element) {
					VisitArrayElement(Element.Index, Value);
				},
				[this, Value](FVariablesMapKey) {
					State.Emplace<TVariablesMapValue>(Value);
				},
				[this, Value](TVariablesMapValue Pair) {
					VisitMapElement(Pair.Key, Value);
				}},
			State);
	}

	void VisitField(FUtf8StringView ElementName, VValue Value)
	{
		Variables->Emplace(ToJson(FUtf8String(ElementName), Value));
	}

	void VisitArrayElement(uint64 Index, VValue Value)
	{
		Variables->Emplace(ToJson(
			FUtf8String::Printf("%" PRIu64, Index),
			Value));
		State.Emplace<FVariablesArrayElement>(Index + 1);
	}

	void VisitMapElement(VValue Key, VValue Value)
	{
		Variables->Emplace(ToJson(
			ToString(Key, Context, EValueStringFormat::VerseSyntax),
			Value));
		State.Emplace<FVariablesMapKey>();
	}

	TSharedRef<FJsonValueObject> ToJson(FUtf8String Name, VValue Value)
	{
		return ToJson(MoveTemp(Name), ToString(Value, Context, EValueStringFormat::VerseSyntax), GetVariablesReference(Value));
	}

	TSharedRef<FJsonValueObject> ToJson(FUtf8String Name, FUtf8String Desc, int64 VariablesReference)
	{
		TSharedRef<FJsonObject> Variable = ::MakeShared<FJsonObject>();
		Variable->SetStringField(TEXT("name"), MoveTemp(Name));
		Variable->SetStringField(TEXT("value"), MoveTemp(Desc));
		Variable->SetNumberField(TEXT("variablesReference"), VariablesReference);
		return ::MakeShared<FJsonValueObject>(Variable);
	}

	int64 GetVariablesReference(VValue Arg)
	{
		if (VCell* Cell = Arg.ExtractCell())
		{
			return Client->AllocateCell(Context, *Cell);
		}
		else if (UObject* Object = Arg.ExtractUObject())
		{
			return Client->AllocateObject(Context, Object);
		}
		return NoVariablesReference;
	}

	FClient* Client;
	FRunningContext Context;
	TArray<TSharedPtr<FJsonValue>>* Variables;
	TVariant<
		FVariablesField,
		FVariablesArrayElement,
		FVariablesMapKey,
		TVariablesMapValue>
		State;
	static constexpr int64 NoVariablesReference = 0;
};
} // namespace

TArray<TSharedPtr<FJsonValue>> VisitVariables(FClient& Client, FRunningContext Context, VCell& Cell)
{
	TArray<TSharedPtr<FJsonValue>> Variables;
	FVariablesVisitor Visitor{&Client, Context, &Variables};
	Cell.VisitMembers(Context, Visitor);
	return Variables;
}

TArray<TSharedPtr<FJsonValue>> VisitVariables(FClient& Client, FRunningContext Context, UObject* Object)
{
	TArray<TSharedPtr<FJsonValue>> Variables;
	FVariablesVisitor Visitor{&Client, Context, &Variables};
	UVerseClass::VisitMembers(Context, Object, Visitor);
	return Variables;
}
} // namespace Verse::SocketDebugger

#endif
