// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataCommon)

namespace PCGMetadataDomainID
{
	const FPCGMetadataDomainID Default{EPCGMetadataDomainFlag::Default, -1, TEXT("Default")};
	const FPCGMetadataDomainID Elements{EPCGMetadataDomainFlag::Elements, -1, TEXT("Elements")};
	const FPCGMetadataDomainID Data{EPCGMetadataDomainFlag::Data, -1, TEXT("Data")};
	const FPCGMetadataDomainID Invalid{EPCGMetadataDomainFlag::Invalid, -1, TEXT("Invalid")};
}
