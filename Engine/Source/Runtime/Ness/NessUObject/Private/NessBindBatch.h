// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"
#include "NessDeclare.h"
#include "NessIndexUE.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectHandle.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::Ness
{

class FMemberBuilder;
struct FMemcpyLoadPlan;
struct FSaveContext;
struct FStructLoadView;

////////////////////////////////////////////////////////////////////////////////
template <typename T>
bool DiffProperty(const T& A, const T& B)
{
	static_assert(!sizeof(T), "Unsupported type for DiffProperty");
	return false;
}

template <> inline bool DiffProperty(const FName& A, const FName& B) { return !A.IsEqual(B, ENameCase::CaseSensitive); }
template <> inline bool DiffProperty(const FObjectHandle& A, const FObjectHandle& B) { return A != B; }
template <> inline bool DiffProperty(const FSoftObjectPath& A, const FSoftObjectPath& B) { return A != B; }
template <> inline bool DiffProperty(const FWeakObjectPtr& A, const FWeakObjectPtr& B) { return A != B; }
template <> inline bool DiffProperty(const FSoftObjectPtr& A, const FSoftObjectPtr& B) { return A != B; }
template <> inline bool DiffProperty(const FLazyObjectPtr& A, const FLazyObjectPtr& B) { return A != B; }

template<class Type, class BatchType>
struct TCustomPropertyBinding final
	: public ICustomBinding
{
	static constexpr bool bFastLoad = requires(Type* Tag, FMemcpyLoadPlan& Out) { BatchType::Plan(Tag, Out); };

	TCustomPropertyBinding(BatchType& InBatch) : Batch(InBatch) {}

	BatchType& Batch;

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline Base, const FSaveContext& Ctx) override
	{
		Batch.Save(Dst, *static_cast<const Type*>(Src), Ctx);
	}

	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod) const override
	{
		if constexpr (bFastLoad)
		{
			unimplemented();
		}
		else
		{
			Batch.Load(*static_cast<Type*>(Dst), Src);
		}
	}

	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override
	{
		return DiffProperty(*static_cast<const Type*>(A), *static_cast<const Type*>(B));
	}

	virtual void PlanCustom(FMemcpyLoadPlan& Out) const override
	{
		if constexpr (bFastLoad)
		{
			Batch.Plan((Type*)nullptr, Out);
		}
	}
};

template<class BatchType>
struct TCustomPropertyBindings
{
	TCustomPropertyBindings(BatchType& Batch, const FCustomBindings& Underlay)
	: Overlay(Underlay)
	, Name(Batch)
	, ObjectPtr(Batch)
	, SoftObjectPtr(Batch)
	, WeakObjectPtr(Batch)
	, LazyObjectPtr(Batch)
	{
		Bind(GUEIds.Structs.Name, Name);
		Bind(GUEIds.Structs.ClassPtr, ObjectPtr); // TSubclassOf<> is essentially a TObjectPtr
		Bind(GUEIds.Structs.ObjectPtr, ObjectPtr);
		Bind(GUEIds.Structs.SoftObjectPtr, SoftObjectPtr);
		Bind(GUEIds.Structs.WeakObjectPtr, WeakObjectPtr);
		Bind(GUEIds.Structs.LazyObjectPtr, LazyObjectPtr);
	}

	template<class Type>
	void Bind(FDualStructId Id, TCustomPropertyBinding<Type, BatchType>& Binding)
	{
		Overlay.BindStruct(Id, Binding, Declare(BatchType::Spec((Type*)nullptr, Id)), {});
	}

	FCustomBindingsOverlay								Overlay;
	TCustomPropertyBinding<FName, BatchType>			Name;
	TCustomPropertyBinding<FObjectHandle, BatchType>	ObjectPtr;
	TCustomPropertyBinding<FSoftObjectPtr, BatchType>	SoftObjectPtr;
	TCustomPropertyBinding<FWeakObjectPtr, BatchType>	WeakObjectPtr;
	TCustomPropertyBinding<FLazyObjectPtr, BatchType>	LazyObjectPtr;
};

} // namespace UE::Ness
