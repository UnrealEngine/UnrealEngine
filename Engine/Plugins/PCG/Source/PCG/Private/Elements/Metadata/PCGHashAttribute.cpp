// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Metadata/PCGHashAttribute.h"

#include "PCGParamData.h"

#define LOCTEXT_NAMESPACE "PCGHashAttributeElement"

FPCGElementPtr UPCGHashAttributeSettings::CreateElement() const
{
	return MakeShared<FPCGHashAttributeElement>();
}

bool FPCGHashAttributeElement::DoOperation(PCGMetadataOps::FOperationData& InOperationData) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGHashAttributeElement::Execute);

	PCGMetadataAttribute::CallbackWithRightType(InOperationData.MostComplexInputType, [this, &InOperationData]<typename AttributeType>(AttributeType) -> void
	{
		DoUnaryOp<AttributeType>(InOperationData, [](const AttributeType& Value) -> int32
		{
			return static_cast<int32>(PCG::Private::MetadataTraits<AttributeType>::Hash(Value));
		});
	});

	return true;
}

#undef LOCTEXT_NAMESPACE
