// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VBPVMFunctionRef.h"

#include "UObject/Class.h"
#include "UObject/ObjectInstancingGraph.h"
#include "VerseVM/VVMVerseFunction.h"

void FVerseFunctionRef::InstanceSubobjects(FVerseFunctionRef const* DefaultFunction, TNotNull<UObject*> Owner, FObjectInstancingGraph* InstanceGraph)
{
	if (SelfObject)
	{
		UObject* DefaultObject = DefaultFunction ? DefaultFunction->SelfObject.Get() : nullptr;
		UObject* InstancedObject = InstanceGraph->InstancePropertyValue(
			DefaultObject,
			SelfObject,
			Owner,
			EInstancePropertyValueFlags::CausesInstancing | EInstancePropertyValueFlags::AllowSelfReference);
		SelfObject = InstancedObject;
	}
}

bool FVerseFunctionRef::CanBeCalledFromPredicts() const
{
	if (!ensureAlways(IsValid()))
	{
		return false;
	}
	UVerseClass* Class = Cast<UVerseClass>(SelfObject->GetClass());
	if (!ensureAlways(Class))
	{
		return false;
	}
	return Class->CanMemberFunctionBeCalledFromPredicts(CoercedOriginalFunctionName());
}

FName FVerseFunctionRef::CoercedOriginalFunctionName() const
{
	UVerseClass* Class = CastChecked<UVerseClass>(SelfObject->GetClass());

	FName CandidateName = GetFunctionName();
	while (true)
	{
		UVerseFunction* Coercion = Cast<UVerseFunction>(Class->FindFunctionByName(CandidateName));
		if (!Coercion || Coercion->CoercedOriginalName.IsNone())
		{
			return CandidateName;
		}
		CandidateName = Coercion->CoercedOriginalName;
	}
}
