// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMCell.h"
#include "VVMValue.h"
#include "VVMWriteBarrier.h"

namespace Verse
{
struct FTrail;
struct VFrame;

AUTORTFM_DISABLE uint32 GetTypeHash(VRestValue RestValue);

/// A Verse value "at rest" in a local variable, object field, array element, etc.
///
/// Logically these locations hold unification variables, which are initialized to unbound placeholders.
/// Most of these placeholders are immediately unified with a concrete value before they are used, so we
/// want to avoid the cost of allocating them in the first place.
///
/// Similarly, the VM generally follows placeholders when reading them from these "at rest" locations,
/// rather than proliferating redundant calls to Follow everywhere that handles VValues.
///
/// VRestValue thus represents either a fresh unbound placeholder encoded as a VValue::Root, which it will
/// convert into an allocated VPlaceholder on-demand, or some other VValue, which it will follow on-demand.
struct AUTORTFM_DISABLE VRestValue
{
	VRestValue(const VRestValue&) = default;
	VRestValue& operator=(const VRestValue&) = default;

	enum EConstruct
	{
		UnreachableIfClosed
	};
	AUTORTFM_ENABLE explicit consteval VRestValue(EConstruct, uint16 SplitDepth)
	{
		Value.SetConsteval(VValue::Root(SplitDepth));
	}

	V_FORCEINLINE explicit VRestValue(uint16 SplitDepth)
	{
		Reset(SplitDepth);
	}

	V_FORCEINLINE VRestValue(FAccessContext Context, VValue Value)
		: Value(Context, Value)
	{
	}

	V_FORCEINLINE void Reset(uint16 SplitDepth)
	{
		SetNonCellNorPlaceholder(VValue::Root(SplitDepth));
	}

	void ResetTransactionally(FAllocationContext Context, uint16 SplitDepth);

	void ResetTrailed(FAllocationContext Context, FTrail& Trail, uint16 SplitDepth)
	{
		SetNonCellNorPlaceholderTrailed(Context, Trail, VValue::Root(SplitDepth));
	}

	template <EWriteMode WriteMode>
	V_FORCEINLINE void Set(FAllocationContext Context, VValue NewValue)
	{
		if constexpr (WriteMode == EWriteMode::Transactional)
		{
			SetTransactionally(Context, NewValue);
		}
		else
		{
			Set(Context, NewValue);
		}
	}

	V_FORCEINLINE void Set(FAccessContext Context, VValue NewValue)
	{
		checkSlow(!NewValue.IsRoot());
		Value.Set(Context, NewValue);
	}

	void SetTransactionally(FAllocationContext, VValue);

	void SetTrailed(FAllocationContext, FTrail&, VValue);

	V_FORCEINLINE void SetNonCellNorPlaceholder(VValue NewValue)
	{
		Value.SetNonCellNorPlaceholder(NewValue);
	}

	void SetNonCellNorPlaceholderTransactionally(FAllocationContext Context, VValue NewValue);

	void SetNonCellNorPlaceholderTrailed(FAllocationContext Context, FTrail& Trail, VValue NewValue)
	{
		Value.SetNonCellNorPlaceholderTrailed(Context, Trail, NewValue);
	}

	AUTORTFM_ENABLE bool IsRoot() const
	{
		return Value.Get().IsRoot();
	}

	AUTORTFM_ENABLE bool CanDefQuickly() const
	{
		return IsRoot();
	}

	VValue GetRaw()
	{
		return Value.Get();
	}

	AUTORTFM_ENABLE VValue GetChecked() const
	{
		V_DIE_IF(CanDefQuickly());
		return Value.Follow();
	}

	VValue Get(FAllocationContext Context);

	COREUOBJECT_API VValue GetSlow(FAllocationContext Context);

	bool IsUninitialized() const
	{
		return Value.Get().IsUninitialized();
	}

	AUTORTFM_ENABLE bool operator==(const VRestValue& Other) const;

	COREUOBJECT_API void AppendToString(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth = 0) const;
	COREUOBJECT_API FUtf8String ToString(FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth = 0) const;
	COREUOBJECT_API TSharedPtr<FJsonValue> ToJSON(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth = 0, FJsonObject* Defs = nullptr) const;

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, VRestValue& InValue)
	{
		Visitor.Visit(InValue.Value, TEXT(""));
	}

	friend uint32 GetTypeHash(VRestValue RestValue);

private:
	VRestValue() = default;
	TWriteBarrier<VValue> Value;

	friend struct VArray;
	friend struct VFrame;
	friend struct VObject;
	friend struct VValue;
	friend struct VValueObject;
	friend struct FStructuredArchiveVisitor;
	friend ::FReferenceCollector;
};
} // namespace Verse

inline void FReferenceCollector::AddReferencedVerseValue(Verse::VRestValue& InValue, const UObject* ReferencingObject, const FProperty* ReferencingProperty)
{
	AddReferencedVerseValue(InValue.Value, ReferencingObject, ReferencingProperty);
}
#endif // WITH_VERSE_VM
