// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode_ControlRig_Library.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_ControlRig_Library)

FControlRigReference UAnimNodeControlRigLibrary::ConvertToControlRig(const FAnimNodeReference& Node, EAnimNodeReferenceConversionResult& Result)
{
	return FAnimNodeReference::ConvertToType<FControlRigReference>(Node, Result);
}

FControlRigReference UAnimNodeControlRigLibrary::SetControlRigClass(const FControlRigReference& Node, TSubclassOf<UControlRig> ControlRigClass)
{
	return SetControlRigAssetReference(Node, FControlRigAssetStrongReference(ControlRigClass));
}

FControlRigReference UAnimNodeControlRigLibrary::SetControlRigAssetReference(const FControlRigReference& Node, const FControlRigAssetStrongReference& ControlRigAssetReference)
{
	Node.CallAnimNodeFunction<FAnimNode_ControlRig>(
	TEXT("SetSequence"),
	[ControlRigAssetReference](FAnimNode_ControlRig& InControlRigNode)
	{
		InControlRigNode.SetControlRigAssetReference(ControlRigAssetReference);
	});

	return Node;
}