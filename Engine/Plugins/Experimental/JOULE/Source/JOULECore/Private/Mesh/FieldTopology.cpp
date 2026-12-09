// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <map>
#include <utility>
#include <vector>

void JOULE::FFieldTopology::Remap(const std::vector<int32>& NewToOld)
{
	std::map<int32, std::array<int32, 3>> Remapped;
	for (int32 NewVert = 0; NewVert < static_cast<int32>(NewToOld.size()); ++NewVert)
	{
		const std::map<int32, std::array<int32, 3>>::const_iterator Found = Overrides.find(NewToOld[NewVert]);
		if (Found != Overrides.end())
		{
			Remapped[NewVert] = Found->second;
		}
	}

	Overrides = std::move(Remapped);
	++Rev;
}
