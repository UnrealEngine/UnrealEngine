// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessFTextBindings.h"

#include "NessBuild.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "UObject/TextProperty.h"

namespace UE::Ness
{

// Ids for per-kind bindings
class FTextKindIds
{
	TStaticArray<FStructId, (int32)ETextPersistenceKind::Count> Ids;

	static FStructId IndexUObjectStruct(FAnsiStringView Name)
	{
		FTypenameId Typename(FRuntimeIds::IndexTypename(Name));
		return FRuntimeIds::IndexStruct({GUE.Scopes.CoreUObject, Typename});
	}

	FTextKindIds()
	{
		Ids[(int32)ETextPersistenceKind::CultureInvariant]	= IndexUObjectStruct("TextInvariant");
		Ids[(int32)ETextPersistenceKind::Localized]			= IndexUObjectStruct("TextLocalized");
		Ids[(int32)ETextPersistenceKind::StringTableEntry]	= IndexUObjectStruct("TextStringTable");
		Ids[(int32)ETextPersistenceKind::NamedFormat]		= IndexUObjectStruct("TextNamedFormat");
		Ids[(int32)ETextPersistenceKind::OrderedFormat]		= IndexUObjectStruct("TextOrderedFormat");
		Ids[(int32)ETextPersistenceKind::ArgumentFormat]	= Ids[(int32)ETextPersistenceKind::NamedFormat];
		Ids[(int32)ETextPersistenceKind::AsNumber]			= IndexUObjectStruct("TextAsNumber");
		Ids[(int32)ETextPersistenceKind::AsPercent]			= IndexUObjectStruct("TextAsPercent");
		Ids[(int32)ETextPersistenceKind::AsCurrency]		= IndexUObjectStruct("TextAsCurrency");
		Ids[(int32)ETextPersistenceKind::AsDate]			= IndexUObjectStruct("TextAsDate");
		Ids[(int32)ETextPersistenceKind::AsTime]			= IndexUObjectStruct("TextAsTime");
		Ids[(int32)ETextPersistenceKind::AsDateTime]		= IndexUObjectStruct("TextAsDateTime");
		Ids[(int32)ETextPersistenceKind::Transform]			= IndexUObjectStruct("TextTransform");
		
		for (int32 Idx = 0; Idx < Ids.Num(); ++Idx)
		{
			checkf(Ids[Idx] != FStructId{}, TEXT("Missing struct typename for ETextPersistenceKind %d"), Idx);
		}
	}

public:
	static const FTextKindIds& Get()
	{
		static FTextKindIds Cache;
		return Cache;
	}

	FDualStructId operator[](ETextPersistenceKind Kind) const
	{
		return FDualStructId(Ids[(int32)Kind]);
	}
};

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

FDualStructId FTextBindingBase::KindToStruct(ETextPersistenceKind Kind)
{
	return FTextKindIds::Get()[Kind];
}

FTextBinding::FTextBinding(TPropertySpecifier<NumMembers>& Spec)
: KindIds(FTextKindIds::Get())
{
	Spec.Members[M::Payload] = SpecDynamicStruct;
}

void FTextBinding::Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
{
	FBindId PayloadId = KindIds[FTextPersistence::GetKind(Src)];
	Dst.AddStruct(MemberIds[M::Payload], PayloadId, SaveStruct(&Src, PayloadId, Ctx));
}

void FTextBinding::Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	if (Method == ECustomLoadMethod::Construct)
	{
		::new (&Dst) FText();
	}

	// The payload's own schema id selects the per-kind binding, which reconstructs the FText in place.
	LoadSoleStruct(&Dst, Src);
}

} // namespace UE::Ness