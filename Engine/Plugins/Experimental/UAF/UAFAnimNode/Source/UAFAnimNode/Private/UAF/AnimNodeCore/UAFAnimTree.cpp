// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimTree.h"

#include "AssetRegistry/AssetData.h"

namespace UE::UAF
{

EUAFAnimTreeInputKind UUAFAnimTree::GetInputKind(const FAssetData& AssetData)
{
	FString TagValue;
	if (!AssetData.GetTagValue(GET_MEMBER_NAME_CHECKED(UUAFAnimTree, InputKind), TagValue))
	{
		return EUAFAnimTreeInputKind::Standalone;
	}

	const int64 Value = StaticEnum<EUAFAnimTreeInputKind>()->GetValueByNameString(TagValue);
	return Value != INDEX_NONE ? static_cast<EUAFAnimTreeInputKind>(Value) : EUAFAnimTreeInputKind::Invalid;
}
	
#if WITH_EDITORONLY_DATA
void UUAFAnimTree::SetEditorData(UObject* InEditorData)
{
	EditorData = InEditorData;
}
#endif
	
}
