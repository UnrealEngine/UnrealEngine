// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFSubTreeInput.h"

#include "Serialization/Archive.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/PropertyTag.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFSubTreeInput)

namespace UE::UAF::Private
{
	static const UE::UAF::FUAFAnimNodeDescEx& GetEmptyAnimNodeDescEx()
	{
		static const UE::UAF::FUAFAnimNodeDescEx Empty;
		return Empty;
	}
}

const UE::UAF::FUAFAnimNodeDescEx& FUAFSharedAnimNodeDescEx::Get() const
{
	return Node.IsValid() ? Node->Desc : UE::UAF::Private::GetEmptyAnimNodeDescEx();
}

#if WITH_EDITOR
UE::UAF::FUAFAnimNodeDescEx& FUAFSharedAnimNodeDescEx::MakeUniqueForEdit()
{
	if (!Node.IsValid() || !Node.IsUnique())
	{
		Node = MakeShared<FNode>(Get());
	}

	return *GetMutableDesc();
}
#endif

bool FUAFSharedAnimNodeDescEx::Serialize(FArchive& Ar)
{
	bool bHasDesc = Node.IsValid();
	Ar << bHasDesc;

	UScriptStruct* DescStruct = UE::UAF::FUAFAnimNodeDescEx::StaticStruct();
	if (Ar.IsLoading())
	{
		if (bHasDesc)
		{
			// Load into a new node, because other structs can share the current one.
			TSharedRef<FNode> Loaded = MakeShared<FNode>();
			DescStruct->SerializeItem(Ar, &Loaded->Desc, nullptr);
			Node = MoveTemp(Loaded);
		}
		else
		{
			Node.Reset();
		}
	}
	else if (bHasDesc)
	{
		// An archive that replaces object references writes them in place, as it does for any struct.
		DescStruct->SerializeItem(Ar, GetMutableDesc(), nullptr);
	}

	return true;
}

bool FUAFSharedAnimNodeDescEx::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	// A property saved as a plain FUAFAnimNodeDescEx loads into this struct.
	UScriptStruct* DescStruct = UE::UAF::FUAFAnimNodeDescEx::StaticStruct();
	if (!Tag.GetType().IsStruct(DescStruct->GetFName()))
	{
		return false;
	}

	TSharedRef<FNode> Loaded = MakeShared<FNode>();
	DescStruct->SerializeItem(Slot, &Loaded->Desc, nullptr);
	Node = MoveTemp(Loaded);
	return true;
}

bool FUAFSharedAnimNodeDescEx::Identical(const FUAFSharedAnimNodeDescEx* Other, uint32 PortFlags) const
{
	if (Other != nullptr && Node == Other->Node)
	{
		return true;
	}

	// An unset node equals an empty one, so a default struct never saves a difference.
	const UE::UAF::FUAFAnimNodeDescEx& OtherDesc = Other != nullptr ? Other->Get() : UE::UAF::Private::GetEmptyAnimNodeDescEx();
	return UE::UAF::FUAFAnimNodeDescEx::StaticStruct()->CompareScriptStruct(&Get(), &OtherDesc, PortFlags);
}

bool FUAFSharedAnimNodeDescEx::ExportTextItem(FString& ValueStr, const FUAFSharedAnimNodeDescEx& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	// The text has the form of a plain FUAFAnimNodeDescEx, so text exported from either type imports.
	// Exporting without defaults keeps the text independent of DefaultValue, which can differ at import.
	UE::UAF::FUAFAnimNodeDescEx::StaticStruct()->ExportText(ValueStr, &Get(), nullptr, Parent, PortFlags, ExportRootScope);
	return true;
}

bool FUAFSharedAnimNodeDescEx::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	UScriptStruct* DescStruct = UE::UAF::FUAFAnimNodeDescEx::StaticStruct();
	TSharedRef<FNode> Imported = MakeShared<FNode>();
	const TCHAR* Result = DescStruct->ImportText(Buffer, &Imported->Desc, Parent, PortFlags, ErrorText, DescStruct->GetName());
	if (Result == nullptr)
	{
		// A handled native import returns true, and the null cursor reports the failure.
		// Returning false would fall back to a reflected import, which finds no properties, succeeds and keeps the old node.
		Buffer = nullptr;
		return true;
	}

	Buffer = Result;
	Node = MoveTemp(Imported);
	return true;
}

void FUAFSharedAnimNodeDescEx::AddStructReferencedObjects(FReferenceCollector& Collector)
{
	if (!Node.IsValid())
	{
		return;
	}

	// A GC pass can reach the node through several copies at once, and a worker that removes a garbage reference writes the reference in place.
	// So only the first copy that the pass reaches collects the node, as FSharedStruct does.
	// A collector outside a GC pass, such as the copy barrier, has no pass counter and always collects.
	const TOptional<uint32> PassCounter = Collector.GetReachabilityPassCounter();
	if (PassCounter.IsSet() && Node->LastGCPassIndex.exchange(PassCounter.GetValue(), std::memory_order_acq_rel) == PassCounter.GetValue())
	{
		return;
	}

	Collector.AddPropertyReferencesWithStructARO(UE::UAF::FUAFAnimNodeDescEx::StaticStruct(), GetMutableDesc());
}

void FUAFSharedAnimNodeDescEx::GetPreloadDependencies(TArray<UObject*>& OutDeps)
{
	if (!Node.IsValid())
	{
		return;
	}

	UScriptStruct* DescStruct = UE::UAF::FUAFAnimNodeDescEx::StaticStruct();
	void* DescMemory = GetMutableDesc();
	if (UScriptStruct::ICppStructOps* CppStructOps = DescStruct->GetCppStructOps())
	{
		CppStructOps->GetPreloadDependencies(DescMemory, OutDeps);
	}

	// The iterator steps into nested structs and containers, so it reaches the node descs that the instanced structs hold.
	for (TPropertyValueIterator<FStructProperty> It(DescStruct, DescMemory); It; ++It)
	{
		if (UScriptStruct::ICppStructOps* CppStructOps = It.Key()->Struct->GetCppStructOps())
		{
			CppStructOps->GetPreloadDependencies(const_cast<void*>(It.Value()), OutDeps);
		}
	}
}

EPropertyVisitorControlFlow FUAFSharedAnimNodeDescEx::Visit(FPropertyVisitorContext& Context, const TFunctionRef<EPropertyVisitorControlFlow(const FPropertyVisitorContext&)> InFunc) const
{
	if (!Node.IsValid())
	{
		return EPropertyVisitorControlFlow::StepOver;
	}

	// The visitor gets a non-const pointer to the shared node, and must not write through it.
	// Code that changes the node first replaces it through Set or MakeUniqueForEdit.
	FPropertyVisitorContext SubContext = Context.VisitPropertyData(GetMutableDesc());
	return UE::UAF::FUAFAnimNodeDescEx::StaticStruct()->Visit(SubContext, InFunc);
}

void* FUAFSharedAnimNodeDescEx::ResolveVisitedPathInfo(const FPropertyVisitorInfo& Info) const
{
	if (!Node.IsValid())
	{
		return nullptr;
	}

	return UE::UAF::FUAFAnimNodeDescEx::StaticStruct()->ResolveVisitedPathInfo(GetMutableDesc(), Info);
}
