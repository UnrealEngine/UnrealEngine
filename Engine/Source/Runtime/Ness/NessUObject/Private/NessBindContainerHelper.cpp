// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindContainerHelper.h"
#include "Misc/DefinePrivateMemberPtr.h"
#include "UObject/Field.h"
#include "UObject/Package.h"

// These must be defined exactly once. Declared extern in NessBindContainerHelper.h for the
// array/set/map/optional/overridable-container translation units that share ConstructValue/
// DestroyValue/HashValue.
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GInitPropertyValue, FProperty, InitializeValueInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(void(void*) const, GDestroyPropertyValue, FProperty, DestroyValueInternal);
UE_DEFINE_PRIVATE_MEMBER_PTR(uint32(const void*) const, GHashPropertyValue, FProperty, GetValueTypeHashInternal);

namespace Ness::UE
{

TUniquePtr<FProperty> DuplicateProperty(const FProperty* In)
{
	// Todo: remove duplication of property in favor or sharing internal function pointer ops
	// Todo: if the first option isn't done, duplicated property might have to be added to the cache to properly participate to GC
	return TUniquePtr<FProperty>(CastFieldChecked<FProperty>(FField::Duplicate(In, GetTransientPackage())));
}

FMemberSpec ToSpec(FMemberBinding Binding)
{
	FMemberSpec Out = Binding.InnermostType.IsLeaf()
		? FMemberSpec(ToLeafType(Binding.InnermostType.AsLeaf()), ToOptionalEnum(Binding.InnermostId))
		: FMemberSpec(Binding.InnermostId.Get().AsStructDeclId());

	for (FRangeBinding RangeBinding : ReverseIterate(Binding.RangeBindings))
	{
		Out.RangeWrap(RangeBinding.GetSizeType());
	}

	return Out;
}

FORCENOINLINE TBitArray<> MakeEmptySubset(int32 MaxIndex)
{
	return TBitArray<>(false, MaxIndex);
}

} // namespace Ness::UE
