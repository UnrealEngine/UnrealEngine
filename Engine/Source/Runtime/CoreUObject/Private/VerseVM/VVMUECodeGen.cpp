// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMUECodeGen.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectAllocator.h"
#include "UObject/UObjectConstructInternal.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseFunction.h"
#include "VerseVM/VVMVerseStruct.h"

namespace Verse::CodeGen::Private
{
void ConstructUVerseClassNoInit(
	const TCHAR* PackageName,
	const TCHAR* Name,
	UClass*& ReturnClass,
	void (*RegisterNativeFunc)(),
	uint32 InSize,
	uint32 InAlignment,
	EClassFlags InClassFlags,
	EClassCastFlags InClassCastFlags,
	const TCHAR* InConfigName,
	UClass::ClassConstructorType InClassConstructor,
	UClass::ClassVTableHelperCtorCallerType InClassVTableHelperCtorCaller,
	FUObjectCppClassStaticFunctions&& InCppClassStaticFunctions,
	UClass::StaticClassFunctionType InSuperClassFn,
	UClass::StaticClassFunctionType InWithinClassFn)
{
	UECodeGen_Private::ConstructUClassNoInitHelper<UVerseClass>(
		PackageName,
		Name,
		ReturnClass,
		RegisterNativeFunc,
		InSize,
		InAlignment,
		InClassFlags,
		InClassCastFlags,
		InConfigName,
		InClassConstructor,
		InClassVTableHelperCtorCaller,
		MoveTemp(InCppClassStaticFunctions),
		InSuperClassFn,
		InWithinClassFn,
		[](UVerseClass* VerseClass) {
			VerseClass->SolClassFlags |= VCLASS_UHTNative;
		});
}

void ConstructUVerseEnum(UEnum*& OutEnum, const UECodeGen_Private::FEnumParams& Params)
{
	UECodeGen_Private::ConstructUEnumHelper<UVerseEnum>(OutEnum, Params, [](UVerseEnum* VerseEnum, const UECodeGen_Private::FEnumParams& Params) {
		EnumAddFlags(VerseEnum->VerseEnumFlags, EVerseEnumFlags::UHTNative);
	});
}

void ConstructUVerseStruct(UScriptStruct*& OutStruct, const UECodeGen_Private::FStructParams& Params)
{
	UECodeGen_Private::ConstructUScriptStructHelper<UVerseStruct>(OutStruct, Params, [](UVerseStruct* VerseStruct, const UECodeGen_Private::FStructParams& Params) {
		VerseStruct->VerseClassFlags |= VCLASS_UHTNative;
	});
}

void ConstructUVerseFunction(UFunction** SingletonPtr, const UECodeGen_Private::FVerseFunctionParams& Params)
{
	UECodeGen_Private::ConstructUFunctionHelper<UVerseFunction>(*SingletonPtr, Params, SingletonPtr,
		[](UObject* Outer, UFunction* Super, FName FuncName, const UECodeGen_Private::FVerseFunctionParams& Params) -> UFunction* {
			UVerseFunction* NewFunction = new (EC_InternalUseOnlyConstructor, Outer, FuncName, Params.ObjectFlags) UVerseFunction(
				FObjectInitializer(),
				Super,
				Params.FunctionFlags,
				Params.StructureSize);
			NewFunction->AlternateName = FName(UTF8_TO_TCHAR(Params.AlternateName));
			return NewFunction;
		});
}

void ConstructUVerseClass(UClass*& OutClass, const UECodeGen_Private::FClassParams& Params)
{
	UECodeGen_Private::ConstructUClassHelper<UVerseClass>(OutClass, Params, [](UVerseClass* VerseClass, const UECodeGen_Private::FClassParams& Params) {
		if (int32 NumImplementedInterfaces = Params.NumImplementedInterfaces)
		{
			for (const UECodeGen_Private::FImplementedInterfaceParams *ImplementedInterface = Params.ImplementedInterfaceArray, *ImplementedInterfaceEnd = ImplementedInterface + NumImplementedInterfaces;
				 ImplementedInterface != ImplementedInterfaceEnd; ++ImplementedInterface)
			{
				if (ImplementedInterface->bDirectInterface)
				{
					UClass* (*ClassFunc)() = ImplementedInterface->ClassFunc;
					UClass* InterfaceClass = ClassFunc ? ClassFunc() : nullptr;
					if (InterfaceClass != nullptr)
					{
						VerseClass->DirectInterfaces.Add(CastChecked<UVerseClass>(InterfaceClass));
					}
				}
			}
		}
	});
}

} // namespace Verse::CodeGen::Private