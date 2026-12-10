// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessTypes.h"
#include "Containers/ArrayView.h"

#define UE_API NESSCORE_API

namespace Ness
{

struct FDeepMemberType;
struct FStructDeclaration;

// Iterates over declared members except Super
class FDeclarationVisitor
{
public:
	UE_API explicit FDeclarationVisitor(const FStructDeclaration& Declaration);

	FOptionalDeclId				GetSuper() const		{ return Super; }
	bool						HasMore() const			{ return MemberIdx < Members.Num(); }

	UE_API FDeepMemberType	GrabMember();

private:
	TConstArrayView<FMemberType>	Members;
	TConstArrayView<FMemberType>	InnerRangeTypes;
	TConstArrayView<FInnerId>		InnerIds;
	FOptionalDeclId					Super;
	uint16							MemberIdx = 0;
	uint16							InnerRangeIdx = 0;
	uint16							InnerIdIdx = 0;
};

} // namespace Ness

#undef UE_API
