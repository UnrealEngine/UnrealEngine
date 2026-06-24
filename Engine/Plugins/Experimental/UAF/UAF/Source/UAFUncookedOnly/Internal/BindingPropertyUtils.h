// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

class UObject;
class UStruct;
class UScriptStruct;
struct FBindableValueBase;
struct FUAFPropertyBinding;
struct FInstancedStruct;
enum class EUAFBindingSourceType : uint8;

// Type-driven editor traversal of an asset's binding properties.
namespace UE::UAF::UncookedOnly
{
	// Context for a visited binding property
	struct FUAFBindingSite
	{
		// Owning bindable, or null for a standalone function reference (a call that is not a value source).
		UAFUNCOOKEDONLY_API const FBindableValueBase* GetOwningBindable() const;
		const UScriptStruct* GetBindableType() const { return BindableType; }

		// How the owning bindable sources its value; unset when there is no owning bindable or no set binding.
		UAFUNCOOKEDONLY_API TOptional<EUAFBindingSourceType> GetBindingType() const;

		const FBindableValueBase* OwningBindable = nullptr;
		const UScriptStruct* BindableType = nullptr;
	};

	using FBindableVisitor = TFunctionRef<void(const void* NodeMemory, const FUAFBindingSite& Site)>;

	struct BindingPropertyUtils
	{
		// Walk one object/struct its properties, reporting each binding property whose (sub)type is InMatchType.
		static UAFUNCOOKEDONLY_API void Visit(const UObject& InObject, const UStruct* InMatchType, FBindableVisitor InVisitor);
		static UAFUNCOOKEDONLY_API void Visit(const FInstancedStruct& InInstancedStruct, const UStruct* InMatchType, FBindableVisitor InVisitor);

	private:
		static void VisitStruct(const UStruct* InStructType, const void* InStructMemory, const UStruct* InMatchType, const FBindableVisitor& InVisit, const FUAFBindingSite& InSite, int32 InDepth);
		static void HandleBindingProperty(const UStruct* InStructType, const void* InStructMemory, const UStruct* InMatchType, const FBindableVisitor& InVisit, const FUAFBindingSite& InSite, int32 InDepth);
	};
}
