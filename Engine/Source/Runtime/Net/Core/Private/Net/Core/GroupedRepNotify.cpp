// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Core/GroupedRepNotify.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GroupedRepNotify)

namespace UE::Net
{

bool IsValidGroupedRepNotify(const UFunction* RepNotifyFunction)
{
	// Only 1 parameter allowed
	if (RepNotifyFunction->NumParms != 1 || RepNotifyFunction->ParmsSize != sizeof(FGroupedRepNotifyInfo))
	{
		return false;
	}

	// Parameter can't be return value
	TFieldIterator<FProperty> ParameterIt(RepNotifyFunction);
	if (!ParameterIt || !ParameterIt->HasAnyPropertyFlags(CPF_Parm) || ParameterIt->HasAnyPropertyFlags(CPF_ReturnParm))
	{
		return false;
	}

	// Parameter must be of type FGroupedRepNotifyInfo
	const FStructProperty* InfoParameter = CastField<FStructProperty>(*ParameterIt);
	return InfoParameter && (InfoParameter->Struct == FGroupedRepNotifyInfo::StaticStruct()) && (InfoParameter->GetOffset_ForUFunction() == 0);
}

}
