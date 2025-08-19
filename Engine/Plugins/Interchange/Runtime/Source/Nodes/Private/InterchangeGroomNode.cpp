// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeGroomNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeGroomNode)

namespace UE::Interchange
{
	const FAttributeKey& FGroomNodeStaticData::PayloadKey()
	{
		static FAttributeKey AttributeKey(TEXT("__PayloadKey__"));
		return AttributeKey;
	}

	const FAttributeKey& FGroomNodeStaticData::PayloadTypeKey()
	{
		static FAttributeKey AttributeKey(TEXT("__PayloadTypeKey__"));
		return AttributeKey;
	}
}

FString UInterchangeGroomNode::GetTypeName() const
{
	const FString TypeName = TEXT("GroomNode");
	return TypeName;
}

const TOptional<FInterchangeGroomPayloadKey> UInterchangeGroomNode::GetPayloadKey() const
{
	FString PayloadKey;
	EInterchangeGroomPayLoadType PayloadType;

	//PayLoadKey
	{
		if (!Attributes->ContainAttribute(UE::Interchange::FGroomNodeStaticData::PayloadKey()))
		{
			return {};
		}
		UE::Interchange::FAttributeStorage::TAttributeHandle<FString> AttributeHandle = Attributes->GetAttributeHandle<FString>(UE::Interchange::FGroomNodeStaticData::PayloadKey());
		if (!AttributeHandle.IsValid())
		{
			return {};
		}
		UE::Interchange::EAttributeStorageResult Result = AttributeHandle.Get(PayloadKey);
		if (!IsAttributeStorageResultSuccess(Result))
		{
			LogAttributeStorageErrors(Result, TEXT("UInterchangeGroomNode.GetPayloadKey"), UE::Interchange::FGroomNodeStaticData::PayloadKey());
			return {};
		}
	}

	//PayLoadType
	{
		if (!Attributes->ContainAttribute(UE::Interchange::FGroomNodeStaticData::PayloadTypeKey()))
		{
			return {};
		}
		UE::Interchange::FAttributeStorage::TAttributeHandle<EInterchangeGroomPayLoadType> AttributeHandle = Attributes->GetAttributeHandle<EInterchangeGroomPayLoadType>(UE::Interchange::FGroomNodeStaticData::PayloadTypeKey());
		if (!AttributeHandle.IsValid())
		{
			return {};
		}

		UE::Interchange::EAttributeStorageResult Result = AttributeHandle.Get(PayloadType);
		if (!IsAttributeStorageResultSuccess(Result))
		{
			LogAttributeStorageErrors(Result, TEXT("UInterchangeGroomNode.GetPayloadTypeKey"), UE::Interchange::FGroomNodeStaticData::PayloadTypeKey());
			return {};
		}
	}

	return TOptional<FInterchangeGroomPayloadKey>(FInterchangeGroomPayloadKey(PayloadKey, PayloadType));
}

void UInterchangeGroomNode::SetPayloadKey(const FString& PayloadKey, EInterchangeGroomPayLoadType PayLoadType)
{
	UE::Interchange::EAttributeStorageResult Result = Attributes->RegisterAttribute(UE::Interchange::FGroomNodeStaticData::PayloadKey(), PayloadKey);
	if (!IsAttributeStorageResultSuccess(Result))
	{
		LogAttributeStorageErrors(Result, TEXT("UInterchangeGroomNode.SetPayloadKey"), UE::Interchange::FGroomNodeStaticData::PayloadKey());
		return;
	}
	Result = Attributes->RegisterAttribute(UE::Interchange::FGroomNodeStaticData::PayloadTypeKey(), PayLoadType);
	if (!IsAttributeStorageResultSuccess(Result))
	{
		LogAttributeStorageErrors(Result, TEXT("UInterchangeGroomNode.SetPayloadTypeKey"), UE::Interchange::FGroomNodeStaticData::PayloadTypeKey());
	}
}
