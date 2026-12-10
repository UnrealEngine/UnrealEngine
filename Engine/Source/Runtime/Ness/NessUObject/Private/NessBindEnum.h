// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessTypes.h"
#include "Containers/ArrayView.h"

class UEnum;

namespace Ness::UE
{

FEnumId			DeclareEnum(const UEnum* Enum);
void			DropEnum(const UEnum* Enum);
void			DeclareNewEnums(TConstArrayView<const UEnum*> NewEnums);
bool			DeclareEnum(FEnumId Id, const UEnum* Enum);
ELeafWidth		WidthOfEnum(const UEnum* Enum);

} // namespace Ness::UE
