// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::AssetProvenance::Sensitivity
{
class ISensitiveDataStorageService;

/** A registered storage service and the name it was registered under. */
struct FSensitiveDataServiceRef
{
	/** Written into every manifest's context data, so it must never change. */
	FName Identifier;

	/** The registered service. */
	TSharedRef<ISensitiveDataStorageService> Service;

	explicit FSensitiveDataServiceRef(FName InIdentifier, const TSharedRef<ISensitiveDataStorageService>& InService)
		: Identifier(InIdentifier), Service(InService)
	{}
};
}
