// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessFTextBindings.h"

#include "NessBuild.h"
#include "NessLoad.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "UObject/TextProperty.h"

namespace UE::Ness
{

void FTextKeyBinding::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
	const FString Str = static_cast<const FTextKey*>(Range)->ToString();
	TStringBinding<FString>::SaveLeaves(&Str, Out);
}

void FTextKeyBinding::LoadLeaves(void* Range, FLeafRangeLoadView Items) const
{
	FString Str;
	TStringBinding<FString>::LoadLeaves(&Str, Items);
	*static_cast<FTextKey*>(Range) = FTextKey(Str);
}

bool FTextKeyBinding::DiffLeaves(const void* RangeA, const void* RangeB) const
{
	return *static_cast<const FTextKey*>(RangeA) != *static_cast<const FTextKey*>(RangeB);
}

bool FTextBindingBase::Diff(const FText& A, const FText& B, const FBindContext&)
{
	return !FTextProperty::Identical_Implementation(A, B, 0);
}

FTextBinding::FTextBinding(TPropertySpecifier<NumMembers>& Spec)
{
	Spec.Members[M::Payload] = SpecDynamicStruct;

	PayloadIds[(int32)ETextPersistenceKind::CultureInvariant]	= IndexStructDualId<Ids, FTextInvariantBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::Localized]			= IndexStructDualId<Ids, FTextLocalizedBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::StringTableEntry]	= IndexStructDualId<Ids, FTextStringTableBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::NamedFormat]		= IndexStructDualId<Ids, FTextNamedFormatBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::OrderedFormat]		= IndexStructDualId<Ids, FTextOrderedFormatBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::ArgumentFormat]		= IndexStructDualId<Ids, FTextNamedFormatBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsNumber]			= IndexStructDualId<Ids, FTextAsNumberBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsPercent]			= IndexStructDualId<Ids, FTextAsPercentBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsCurrency]			= IndexStructDualId<Ids, FTextAsCurrencyBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsDate]				= IndexStructDualId<Ids, FTextAsDateBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsTime]				= IndexStructDualId<Ids, FTextAsTimeBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::AsDateTime]			= IndexStructDualId<Ids, FTextAsDateTimeBinding::FCustomTypename>();
	PayloadIds[(int32)ETextPersistenceKind::Transform]			= IndexStructDualId<Ids, FTextTransformBinding::FCustomTypename>();
}

void FTextBinding::Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
{
	const ETextPersistenceKind Kind = FTextPersistence::GetKind(Src);
	const FBindId PayloadId = PayloadIds[(int32)Kind];
	checkf(!(PayloadId == FBindId{}), TEXT("FTextBinding: no payload binding registered for kind %d"), (int32)Kind);

	Dst.AddStruct(MemberIds[M::Payload], PayloadId, SaveStruct(&Src, PayloadId, Ctx));
}

void FTextBinding::Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	if (Method == ECustomLoadMethod::Construct)
	{
		::new (&Dst) FText();
	}

	FMemberLoader Members(Src);
	if (!Members.HasMore())
	{
		Dst = FText::GetEmpty();
		return;
	}

	// The payload's own schema id selects the per-kind binding, which reconstructs the FText in place.
	LoadStruct(&Dst, Members.GrabStruct());
}

} // namespace UE::Ness
