// Copyright Epic Games, Inc. All Rights Reserved.


#include "MuR/Material.h"

#include "Containers/UnrealString.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformCrt.h"
#include "HAL/UnrealMemory.h"
#include "MuR/MutableTrace.h"

namespace mu
{
	TSharedPtr<FMaterial> FMaterial::Clone() const
	{
		TSharedPtr<FMaterial> Result = MakeShared<FMaterial>();

		Result->Material = Material;
		Result->ReferenceID = ReferenceID;

		return Result;
	}

	bool FMaterial::operator==(const FMaterial& Other) const
	{
		return ReferenceID == Other.ReferenceID && Material == Other.Material;
	};
}
