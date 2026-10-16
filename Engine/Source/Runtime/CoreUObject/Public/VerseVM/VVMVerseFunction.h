// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMWriteBarrier.h"

#include "VVMVerseFunction.generated.h"

namespace Verse
{
struct VFunction;
}

UENUM(Flags)
enum class EVerseFunctionFlags : uint32
{
	None = 0x00000000u,
	UHTNative = 0x00000001u,
	UHTTaskUpdate = 0x00000002u,
	AccessibleFromEngineGameplay = 0x00000004u,
	CanAccessEpicInternal = 0x00000008u,
	// Creator code that is neither epic_internal nor callable from <predicts>: clients never run it (SOL-4610).
	CannotRunOnClient = 0x00000010u
};
ENUM_CLASS_FLAGS(EVerseFunctionFlags)

// A UFunction wrapper for a VerseVM callee
UCLASS(MinimalAPI, NeedsCookRequiresInstanceData)
class UVerseFunction : public UFunction
{
	GENERATED_BODY()

public:
	// This is the asset path that all `UVerseFunction`s get when generated.
	COREUOBJECT_API static const FTopLevelAssetPath VerseFunctionTopLevelAssetPath;

	COREUOBJECT_API explicit UVerseFunction(const FObjectInitializer& ObjectInitializer);
	COREUOBJECT_API explicit UVerseFunction(const FObjectInitializer& ObjectInitializer, UFunction* InSuperFunction, EFunctionFlags InFunctionFlags = FUNC_None, SIZE_T ParamsSize = 0);

#if UE_WITH_CONSTINIT_UOBJECT
	consteval UVerseFunction(
		UE::CodeGen::ConstInit::FObjectParams ObjectParams,
		UE::CodeGen::ConstInit::FUFieldParams UFieldParams,
		UE::CodeGen::ConstInit::FStructParams StructParams,
		UE::CodeGen::ConstInit::FFunctionParams FunctionParams,
		UE::CodeGen::ConstInit::FVerseFunctionParams InParams)
		: Super(ObjectParams, UFieldParams, StructParams, FunctionParams)
		, CompiledInAlternateNameUTF8(InParams.AlternateNameUTF8)
		, VerseFunctionFlags(EVerseFunctionFlags::UHTNative)
	{
	}

#endif

	union
	{
#if UE_WITH_CONSTINIT_UOBJECT
		// CONSTINIT_UOBJECT_TODO: Size increase
		const UTF8CHAR* CompiledInAlternateNameUTF8;
#endif // UE_WITH_CONSTINIT_UOBJECT
	   // The alternate name is used between the native function declaration and the expected verse name
		FName AlternateName = {};
	};

	COREUOBJECT_API virtual void Serialize(FArchive& Ar) override;
	COREUOBJECT_API virtual bool NeedsLoadForTargetPlatform(const class ITargetPlatform* TargetPlatform) const override;

	EVerseFunctionFlags VerseFunctionFlags = EVerseFunctionFlags::None;

	FName CoercedOriginalName = {};

	// UVersePathRegistryPayload UObject this function owns to keep the VersePathRegistry paths for this verse package registered.
	// Once all UVerseFunctions from this package are GC'd we will implicitly unregister the paths from the registry.
	UPROPERTY()
	TObjectPtr<UObject> PathRegistryPayload;

	bool IsUHTNative()
	{
		return EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::UHTNative);
	}

	bool IsAccessibleFromEngineGameplay() const
	{
		return EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::AccessibleFromEngineGameplay);
	}

	bool CanAccessEpicInternal() const
	{
		return EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::CanAccessEpicInternal);
	}

	static bool IsVerseGeneratedFunction(UField* Field)
	{
		if (UVerseFunction* VerseFunction = Cast<UVerseFunction>(Field))
		{
			return !VerseFunction->IsUHTNative();
		}
		return false;
	}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	COREUOBJECT_API static FName GetUFunctionFName(Verse::VFunction& Callee);

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	Verse::TWriteBarrier<Verse::VFunction> Callee;
#endif

	virtual void Bind() override;

private:
#if WITH_VERSE_BPVM
	bool TryBindingCoroutine();
#endif
};
