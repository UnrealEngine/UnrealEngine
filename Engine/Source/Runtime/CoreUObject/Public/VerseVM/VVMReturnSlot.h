// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{
struct VFrame;

struct AUTORTFM_DISABLE FReturnSlot
{
	enum class EReturnKind : uint8
	{
		RestValue,
		Value,
	};

	template <typename ReturnSlotType>
	FReturnSlot(FAllocationContext Context, ReturnSlotType ReturnSlot)
	{
		Set(Context, ReturnSlot);
	}

	VValue Get(FAllocationContext Context)
	{
		if (Kind == EReturnKind::RestValue)
		{
			if (RestValue)
			{
				return RestValue->Get(Context);
			}
			else
			{
				return VValue();
			}
		}
		else
		{
			return Value.Get();
		}
	}

	void Set(FAllocationContext Context, VRestValue* InRestValue)
	{
		Kind = EReturnKind::RestValue;
		RestValue = InRestValue;
	}

	void SetTransactionally(FAllocationContext Context, VRestValue* InRestValue)
	{
		if (FTransaction* Transaction = Context.CurrentTransaction())
		{
			if (!Transaction->IsAutoRTFMEnabled())
			{
				LogBeforeWrite(Context);
				Set(Context, InRestValue);
				return;
			}
		}
		if (Kind == EReturnKind::Value)
		{
			Value.ResetTransactionally(Context);
			Context.WriteTransactionally(Kind, EReturnKind::RestValue);
		}
		Context.WriteTransactionally(RestValue, InRestValue);
	}

	void Set(FAllocationContext Context, VValue InValue)
	{
		Value.Set(Context, InValue);
		Kind = EReturnKind::Value;
	}

	void SetTransactionally(FAllocationContext Context, VValue InValue)
	{
		if (FTransaction* Transaction = Context.CurrentTransaction())
		{
			if (!Transaction->IsAutoRTFMEnabled())
			{
				LogBeforeWrite(Context);
				Set(Context, InValue);
				return;
			}
		}
		if (Kind == EReturnKind::RestValue)
		{
			Context.WriteTransactionally(RestValue, static_cast<VRestValue*>(nullptr));
			Context.WriteTransactionally(Kind, EReturnKind::Value);
		}
		Value.SetTransactionally(Context, InValue);
	}

	void Reset()
	{
		EffectToken.Reset(0);
		Kind = EReturnKind::RestValue;
		RestValue = nullptr;
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, FReturnSlot& Value)
	{
		Visitor.Visit(Value.EffectToken, TEXT("ReturnEffectToken"));
		if (Value.Kind == EReturnKind::Value)
		{
			Visitor.Visit(Value.Value, TEXT("ReturnSlot"));
		}
	}

	friend class FInterpreter;
	friend struct VFrame;

private:
	void LogBeforeWrite(FAllocationContext Context)
	{
		if (Kind == EReturnKind::Value)
		{
			VValue OldValue = Value.Get();
			Context.OnAbort([this, OldValue] { Set(FAllocationContextPromise{}, OldValue); });
		}
		else
		{
			VRestValue* OldRestValue = RestValue;
			Context.OnAbort([this, OldRestValue] { Set(FAllocationContextPromise{}, OldRestValue); });
		}
	}

	VRestValue EffectToken{0};
	union
	{
		// This points into Frame or the C++ stack, so we don't need to tell GC about it.
		VRestValue* RestValue;
		TWriteBarrier<VValue> Value;
	};
	EReturnKind Kind;
};
} // namespace Verse

#endif
