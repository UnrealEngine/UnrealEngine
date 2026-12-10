// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

// Heap-backed, value-semantic optional for a SINGULAR sub-message field (proto presence).
//
// Unlike TOptional<T> — which stores T inline and therefore needs a COMPLETE T at the point the member
// is declared — TProtoMessageBox<T> stores a TUniquePtr<T>, so it works for:
//   * RECURSIVE / self-referential messages, e.g.  message Schema { optional Schema items = 4; }
//   * imported message types that are only forward-declared in the including header.
//
// It keeps value semantics (copies DEEP-copy the held message), and exposes the same surface the
// generated code already uses for a singular message field: IsSet() / GetValue() / operator= / Emplace.
// Methods that touch T (copy, GetValue, Emplace) require T to be complete at the call site (the .pb.cc),
// which is always true there; the header only needs a forward declaration.
template <typename T>
class TProtoMessageBox
{
public:
	TProtoMessageBox() = default;
	~TProtoMessageBox() = default;

	// Construct (set) from a value. Lets a boxed map value / repeated element be built directly from
	// a message instance, e.g. `TArray<TProtoMessageBox<FInner>> X = { E1, E2 };` or `Map.Add(K, Msg)`.
	// Implicit on purpose so boxed containers keep the same authoring surface as raw message containers.
	TProtoMessageBox(const T& Value)
	{
		Ptr = MakeUnique<T>(Value);
	}
	TProtoMessageBox(T&& Value)
	{
		Ptr = MakeUnique<T>(MoveTemp(Value));
	}

	TProtoMessageBox(const TProtoMessageBox& Other)
	{
		if (Other.Ptr.IsValid())
		{
			Ptr = MakeUnique<T>(*Other.Ptr);
		}
	}
	TProtoMessageBox(TProtoMessageBox&&) = default;

	TProtoMessageBox& operator=(const TProtoMessageBox& Other)
	{
		Ptr = Other.Ptr.IsValid() ? MakeUnique<T>(*Other.Ptr) : TUniquePtr<T>();
		return *this;
	}
	TProtoMessageBox& operator=(TProtoMessageBox&&) = default;

	// Assign from a value (sets presence) — matches the generated `Member = MoveTemp(Tmp);` MergeFrom path.
	TProtoMessageBox& operator=(const T& Value)
	{
		Ptr = MakeUnique<T>(Value);
		return *this;
	}
	TProtoMessageBox& operator=(T&& Value)
	{
		Ptr = MakeUnique<T>(MoveTemp(Value));
		return *this;
	}

	bool IsSet() const { return Ptr.IsValid(); }

	T& GetValue() { check(Ptr.IsValid()); return *Ptr; }
	const T& GetValue() const { check(Ptr.IsValid()); return *Ptr; }

	// Default-construct (or replace) the held value and return it.
	T& Emplace()
	{
		Ptr = MakeUnique<T>();
		return *Ptr;
	}

	void Reset() { Ptr.Reset(); }

private:
	TUniquePtr<T> Ptr;
};
