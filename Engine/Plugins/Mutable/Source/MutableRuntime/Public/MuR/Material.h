// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformMath.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuR/Types.h"

#include "UObject/StrongObjectPtr.h"
#include "Materials/MaterialInterface.h"

#define UE_API MUTABLERUNTIME_API

namespace mu
{

    /** Material type resource */
	class FMaterial : public FResource
	{
	public:

		//-----------------------------------------------------------------------------------------
		// Life cycle
		//-----------------------------------------------------------------------------------------

        //! Clone this material
		UE_API TSharedPtr<FMaterial> Clone() const;

		// Resource interface
		int32 GetDataSize() const override { return 0; };

		//-----------------------------------------------------------------------------------------
		// Own interface
		//-----------------------------------------------------------------------------------------
		UE_API bool operator==(const FMaterial& Other) const;

		TStrongObjectPtr<UMaterialInterface> Material;

		int32 ReferenceID = INDEX_NONE;
	};
}

#undef UE_API
