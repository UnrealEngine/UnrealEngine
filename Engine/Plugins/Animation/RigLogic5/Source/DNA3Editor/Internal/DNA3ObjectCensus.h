// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>

namespace dna3
{
	class DNA;
	class Fragment;
}

namespace UE::DNA3Editor
{
	struct FObjectTypeLabel
	{
		n2io::ObjectType Type;
		const TCHAR* Label;
	};

	// Every object type the dna3 schema owns, in its code order, with its display label.
	TConstArrayView<FObjectTypeLabel> ObjectTypeLabels();

	// The objects of Type defined in Fragment, those of the chunk that states no LOD included, through dna3algo::definedObjects.
	DNA3EDITOR_API int32 CountDefinedObjects(const dna3::Fragment& Fragment, n2io::ObjectType Type);

	// The sum over every fragment of DNA.
	DNA3EDITOR_API int32 CountDefinedObjects(const dna3::DNA& DNA, n2io::ObjectType Type);

	struct FUnitCensus
	{
		int32 Num = 0;
		// Their payload bytes.
		int64 Size = 0;
	};

	// The units of Fragment its image holds resident.
	DNA3EDITOR_API FUnitCensus CountResidentUnits(const dna3::Fragment& Fragment);

	// An image's UTF-8 text.
	DNA3EDITOR_API FString TextOf(n2io::Buffer<const char> Text);
}
