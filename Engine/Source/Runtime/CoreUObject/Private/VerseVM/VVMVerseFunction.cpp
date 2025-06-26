// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseFunction.h"

#if WITH_VERSE_BPVM
#include "VerseVM/VVMPackageName.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(VVMVerseFunction)

UVerseFunction::UVerseFunction(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UVerseFunction::UVerseFunction(const FObjectInitializer& ObjectInitializer, UFunction* InSuperFunction, EFunctionFlags InFunctionFlags, SIZE_T ParamsSize)
	: Super(ObjectInitializer, InSuperFunction, InFunctionFlags, ParamsSize)
{
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void UVerseFunction::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UVerseFunction* This = static_cast<UVerseFunction*>(InThis);
	Collector.AddReferencedVerseValue(This->Callee);
}
#endif

#if WITH_VERSE_BPVM
void UVerseFunction::Bind()
{
	if (EnumHasAnyFlags(FunctionFlags, FUNC_Native) && EnumHasAnyFlags(VerseFunctionFlags, EVerseFunctionFlags::UHTTaskUpdate))
	{
		UClass* OwnerClass = GetOwnerClass();
		if (OwnerClass != nullptr)
		{
			FName Name = GetFName();
			FNativeFunctionLookup* Found = OwnerClass->NativeFunctionLookupTable.FindByPredicate([=](const FNativeFunctionLookup& NativeFunctionLookup) { return Name == NativeFunctionLookup.Name; });
			if (Found)
			{
				SetNativeFunc(Found->Pointer);
				return;
			}
		}

		if (TryBindingCoroutine())
		{
			return;
		}
	}

	UFunction::Bind();
}

bool UVerseFunction::TryBindingCoroutine()
{
	UClass* TaskClass = GetOwnerClass();
	if (TaskClass == nullptr)
	{
		return false;
	}

	FNameBuilder TaskClassName(TaskClass->GetFName());
	TStringView TaskClassNameView(TaskClassName.ToView());
	if (!TaskClassNameView.StartsWith(Verse::FPackageName::TaskUClassPrefix))
	{
		return false;
	}

	TaskClassNameView.RightChopInline(FCString::Strlen(Verse::FPackageName::TaskUClassPrefix));
	int Index;
	if (!TaskClassNameView.FindChar('$', Index))
	{
		return false;
	}

	FStringView ClassNameView = TaskClassNameView.Left(Index);
	FStringView FuncNameView = TaskClassNameView.RightChop(Index + 1);
	UClass* VerseClass = FindObjectFast<UClass>(TaskClass->GetOuter(), FName(ClassNameView));
	if (VerseClass == nullptr)
	{
		return false;
	}

	FName Name(FuncNameView);
	FNativeFunctionLookup* Found = VerseClass->NativeFunctionLookupTable.FindByPredicate([=](const FNativeFunctionLookup& NativeFunctionLookup) { return Name == NativeFunctionLookup.Name; });
	if (Found)
	{
		SetNativeFunc(Found->Pointer);
		TaskClass->NativeFunctionLookupTable.Emplace(GetFName(), Found->Pointer);
		return true;
	}
	return false;
}

#endif
