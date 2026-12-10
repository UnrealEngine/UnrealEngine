// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessVisitDeclaration.h"
#include "NessDeclare.h"
#include "NessDeepMemberType.h"
#include "NessInternalMemberUtil.h"

namespace Ness
{

FDeclarationVisitor::FDeclarationVisitor(const FStructDeclaration& Declaration)
: Members(Declaration.GetTypes(), Declaration.NumMembers)
, InnerRangeTypes(Declaration.GetInnerRangeTypes(), Declaration.NumInnerRanges)
, InnerIds(Declaration.GetInnerIds(), Declaration.NumInnerIds)
, Super(Declaration.Super)
{}

FDeepMemberType FDeclarationVisitor::GrabMember()
{
	check(HasMore());
	const FMemberType Type = Members[MemberIdx++];

	FMemberType InnerRangeType = Type;
	FMemberType InnermostType = Type;
	TConstArrayView<FMemberType> InnerTypes;
	if (Type.IsRange())
	{
		InnerTypes = GrabInnerRangeTypes(InnerRangeTypes, /* in-out */ InnerRangeIdx);
		InnerRangeType = InnerTypes[0];
		InnermostType = InnerTypes.Last();
	}

	const FOptionalInnerId InnerId = HasInnerId(InnermostType) ? ToOptional(InnerIds[InnerIdIdx++]) : NoId;
	const uint16 NumInnerRanges = IntCastChecked<uint16>(InnerTypes.Num());
	const FMemberType* NestedRangeTypes = NumInnerRanges > 1 ? &InnerTypes[0] : nullptr;
	return { Type, InnerRangeType, NumInnerRanges, InnerId, NestedRangeTypes };
}

} // namespace Ness
