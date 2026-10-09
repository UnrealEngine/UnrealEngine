// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Containers/ArrayView.h"

#define UE_API NESSCORE_API

namespace UE::Ness
{

struct FMemberDeclaration;
struct FStructDeclaration;

// Iterates over declared members except Super
class FDeclarationVisitor
{
public:
	UE_API explicit FDeclarationVisitor(const FStructDeclaration& Declaration);

	FOptionalDeclId				GetSuper() const		{ return Super; }
	bool						HasMore() const			{ return MemberIdx < Members.Num(); }

	UE_API FMemberDeclaration	GrabMember();

private:
	TConstArrayView<FMemberType>	Members;
	TConstArrayView<FMemberType>	InnerRangeTypes;
	TConstArrayView<FInnerId>		InnerIds;
	FOptionalDeclId					Super;
	uint16							MemberIdx = 0;
	uint16							InnerRangeIdx = 0;
	uint16							InnerIdIdx = 0;
};

} // namespace UE::Ness

#undef UE_API
