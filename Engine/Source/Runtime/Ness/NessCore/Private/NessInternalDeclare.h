// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDeclare.h"
#include "NessSpecify.h"

namespace Ness
{

inline const uint8* GetMetadataPtr(const FStructDeclaration& Decl)
{
	return Align(reinterpret_cast<const uint8*>(Decl.GetInnerRangeTypes() + Decl.NumInnerRanges), SizeOf(Decl.MemberMetadataAlignment));
}

inline uint8* GetMetadataPtr(FStructDeclaration& Decl)
{
	return const_cast<uint8*>(GetMetadataPtr(static_cast<const FStructDeclaration&>(Decl)));
}

FStructDeclaration* AllocateDeclaration(const FStructSpec& Spec, uint16 NumInnerRanges, uint16 NumInnerIds);

} // namespace Ness
