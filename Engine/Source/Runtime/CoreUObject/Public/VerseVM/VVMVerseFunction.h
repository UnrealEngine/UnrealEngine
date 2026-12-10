// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMVersePathData.h"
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
UCLASS(MinimalAPI)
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
#if WITH_EDITOR
	COREUOBJECT_API virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) override;
#endif

#if WITH_EDITOR
	// False when a cook for TargetPlatform excludes this function or drops its bytecode, so it never runs there.
	COREUOBJECT_API bool HasScriptInCook(const class ITargetPlatform* TargetPlatform) const;
#endif

	EVerseFunctionFlags VerseFunctionFlags = EVerseFunctionFlags::None;

	FName CoercedOriginalName = {};

	// This object's Verse path and associated UVersePathRegistryPayload maintaining the path's lifetime
	Verse::FVersePathData VersePathData;

	// Sets both PathRegistryPayload and the stored blob index together (the index is looked up from Registry by VersePath),
	// so the two are never set independently. Registry must be non-null.
	COREUOBJECT_API void SetVersePathRegistryPayloadAndPath(UE::VersePathRegistry::UVersePathRegistryPayload* Registry, const UE::Core::FStrongVersePath& VersePath);

	// Returns this object's Verse path, or an invalid handle if it has no addressable Verse path.
	COREUOBJECT_API UE::Core::FWeakVersePath GetWeakVersePath() const;

	// Returns this object's VersePathRegistry handle, or FPathHandle::Null if it has no addressable Verse path.
	COREUOBJECT_API UE::VersePathRegistry::FPathHandle GetVersePathHandle() const;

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

	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	COREUOBJECT_API static FName GetUFunctionFName(Verse::VFunction& Callee);

	UPROPERTY()
	Verse::TWriteBarrier<Verse::VFunction> Callee;
#endif

	virtual void Bind() override;

private:
#if WITH_VERSE_BPVM
	bool TryBindingCoroutine();
#endif
};
