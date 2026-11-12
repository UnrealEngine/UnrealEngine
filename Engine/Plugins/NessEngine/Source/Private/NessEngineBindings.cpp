// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessEngineBindings.h"
#include "NessUObjectMacrosInternal.h"
#include "NessUObjectRuntime.h"
#include "NessUObjectBindingsInternal.h"
#include "NessRoundtripTest.h" // EBindMode
#include "NessBind.h"
#include "NessLoad.h"
#include "NessSave.h"
#include "NessVisualize.h"
#include "NessInternalPrivateMemberPtr.h"
#include "Algo/Compare.h"
#include "Engine/Texture2D.h"
#include "Engine/UserDefinedEnum.h"
#include "GameplayEffect.h"
#include "GameplayTagContainer.h"
#include "MovieSceneFrameMigration.h"
#include "Logging/StructuredLog.h"
#include "Misc/DefinePrivateMemberPtr.h"

#if WITH_EDITOR
#include "Kismet2/EnumEditorUtils.h"
#endif

DEFINE_LOG_CATEGORY(LogNessEngine);

// Temp hacks for non-intrusive prototype
UE_DEFINE_PRIVATE_MEMBER_PTR(FIntPoint, GTexture2DImportedSize, UTexture2D, ImportedSize);

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(UUserDefinedEnum_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(UUserDefinedEnum, DisplayNameMap, (TMap<FName, FText>));
#if WITH_EDITORONLY_DATA
NESS_DEFINE_PRIVATE_MEMBER_PTR(UUserDefinedEnum, EnumDescription, FText);
NESS_DEFINE_PRIVATE_MEMBER_PTR(UUserDefinedEnum, UniqueNameIndex, uint32);
#endif
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

////////////////////////////////////////////////////////////////////////////////////////////////

template <typename T>
struct TIsContiguousContainer<TIndirectArray<T>>
{
	enum { Value = true };
};

static bool DiffMip(const FTexture2DMipMap* A, const FTexture2DMipMap* B)
{
	unimplemented(); // todo
	return false;
}

// In :: since Algo::Compare calls UE::Core::Private:: instead of ::UE::Core::Private::,
// which fails to handle nested the Ness::UE namespace
static bool DiffMips(const TIndirectArray<FTexture2DMipMap>& A, const TIndirectArray<FTexture2DMipMap>& B)
{
	return !Algo::Compare(A, B, DiffMip);
}

namespace Ness::UE
{

static FEnumId			IndexEnum(FScopeId Scope, FAnsiStringView Name)			{ return GIds.Indexer.IndexEnum({Scope, GIds.Indexer.MakeTypename(Name)}); }
static FStructId		IndexStruct(FScopeId Scope, FAnsiStringView Name)		{ return GIds.Indexer.IndexStruct({Scope, GIds.Indexer.MakeTypename(Name)}); }
static FEnumId			IndexEngineEnum(FAnsiStringView Name)					{ return IndexEnum(GIds.Scopes.Engine, Name); }
static FStructId		IndexEngineStruct(FAnsiStringView Name)					{ return IndexStruct(GIds.Scopes.Engine, Name); }

////////////////////////////////////////////////////////////////////////////////////////////////

struct FTexture2DCook : ICustomBinding
{
	using Type = UTexture2D;

	const FEnumId TextureAddressId;
	const FDualStructId IntPointId;
	const FDualStructId PlatformTextureDataId;
	const FMemberId MemberIds[5];

	FTexture2DCook(TPropertySpecifier<5>& Spec)
	: TextureAddressId(IndexEngineEnum("TextureAddress"))
	, IntPointId(IndexStruct(GIds.Scopes.CoreUObject, "IntPoint"))
	, PlatformTextureDataId(IndexEngineStruct("PlatformTextureData"))
	, MemberIds{GIds.Indexer.NameMember("AddressX"),
				GIds.Indexer.NameMember("AddressY"),
				GIds.Indexer.NameMember("ImportedSize"),
				GIds.Indexer.NameMember("CookedFormats"),
				GIds.Indexer.NameMember("CookedTextures")}
	{
		Spec.Members[0] = Specify<TextureAddress>(TextureAddressId);
		Spec.Members[1] = Specify<TextureAddress>(TextureAddressId);
		Spec.Members[2] = FMemberSpec(IntPointId);
		Spec.Members[3] = DefaultRangeOf(Specify<EPixelFormat>(GIds.EnumIds.PixelFormat));
		Spec.Members[4] = DefaultRangeOf(PlatformTextureDataId);
	}
	
	inline void Save(FMemberBuilder& Dst, const UTexture2D& Src, const UTexture2D* Default, const FSaveContext& Ctx) const
	{
#if WITH_EDITOR // Todo: Encapsulate in a TScopedCookBinding, maybe use requires(WITH_EDTIOR)
		FTypedRange CookedTextures;
		FTypedRange CookedFormats = CookTexture(/* out */ CookedTextures, Src, Ctx);
		FIntPoint ImportedSize = Src.GetImportedSize();

		Dst.AddEnum(MemberIds[0], TextureAddressId, Src.AddressX.GetValue());
		Dst.AddEnum(MemberIds[1], TextureAddressId, Src.AddressY.GetValue());
		Dst.AddStruct(MemberIds[2], IntPointId, SaveStruct(&ImportedSize, IntPointId, Ctx));
		Dst.AddRange(MemberIds[3], CookedFormats);
		Dst.AddRange(MemberIds[4], CookedTextures);
#else
		unimplemented();
#endif // WITH_EDITOR
	}
		
	inline void Load(UTexture2D& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		check(Method == ECustomLoadMethod::Assign);
		FMemberLoader It(Src);
		
		Dst.AddressX = It.GrabLeaf().As<TextureAddress>();
		Dst.AddressY = It.GrabLeaf().As<TextureAddress>();
		LoadStruct(&(Dst.*GTexture2DImportedSize), It.GrabStruct());
		FLeafRangeLoadView CookedFormats = It.GrabRange().AsLeaves();
		FStructRangeLoadView CookedTextures = It.GrabRange().AsStructs();
		Dst.SetPlatformData(LoadTexture(CookedFormats, CookedTextures));
	}

	static bool Diff(const UTexture2D& A, const UTexture2D& B, const FBindContext& Ctx)
	{
		check(WITH_EDITOR);
		// Todo: Research how to implement this
		return A.GetPlatformData() != B.GetPlatformData();
	}

	static bool Diff(const UTexture2D& A, const UTexture2D& B, FDiffContext& Ctx)
	{
		return	A.GetTextureAddressX() != B.GetTextureAddressX() ||
				A.GetTextureAddressY() != B.GetTextureAddressY() ||
				A.GetImportedSize() != B.GetImportedSize() ||
				DiffTexture(*A.GetPlatformData(), *B.GetPlatformData(), Ctx);
	}
	
	FTypedRange CookTexture(FTypedRange& OutCookedTextures, const UTexture2D& Src, const FSaveContext& Ctx) const
	{
		unimplemented(); // todo
		return {};
	}
	
	FTexturePlatformData* LoadTexture(FLeafRangeLoadView CookedFormats, FStructRangeLoadView CookedTextures) const
	{
		unimplemented(); // todo
		return nullptr;
	}

	static bool DiffTexture(const FTexturePlatformData& A, const FTexturePlatformData& B, FDiffContext& Ctx)
	{
		return A.SizeX != B.SizeX || A.SizeY != B.SizeY || A.PackedData != B.PackedData || A.PixelFormat != B.PixelFormat ||
			A.OptData != B.OptData || DiffMips(A.Mips, B.Mips) || !!A.VTData != !!B.VTData;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Temporary solution, should name FFrameNumber and make a generic TRange struct binding
static FStructId NameStruct(TId<TRange<FFrameNumber>>)
{
	return FIds::IndexStruct(GIds.Scopes.CoreUObject, "FrameNumberRange");
}

struct FMovieSceneFrameRangeBinding : ICustomBinding
{
	using Type = FMovieSceneFrameRange;
	using Ids = FIds;

	const FMemberId MemberIds[1];
	const FDualStructId ValueId;

	FMovieSceneFrameRangeBinding(TPropertySpecifier<1>& Spec)
	: MemberIds{Ids::IndexMember("Value")}
	, ValueId(NameStruct(TId<TRange<FFrameNumber>>{}))
	{
		Spec.Members[0] = ValueId;
	}

	void Save(FMemberBuilder& Dst, const FMovieSceneFrameRange& Src, const FMovieSceneFrameRange* Default, const FSaveContext& Ctx) const
	{
		Dst.AddStruct(MemberIds[0], ValueId, SaveStructDelta(&Src.Value, FBaseline(Default ? &Default->Value : nullptr), ValueId, Ctx));
	}

	void Load(FMovieSceneFrameRange& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		LoadSoleStruct(&Dst.Value, Src);
	}

	bool Diff(const FMovieSceneFrameRange& A, const FMovieSceneFrameRange& B, const FBindContext&) const
	{
		return A.Value != B.Value;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FGameplayEffectVersionBinding : ICustomBinding
{
	using Type = FGameplayEffectVersion;
	using Ids = FIds;

	const FEnumId GameplayEffectVersionId;
	const FMemberId MemberIds[1];
	
	FGameplayEffectVersionBinding(TPropertySpecifier<1>& Spec)
	: GameplayEffectVersionId(GetEnumId<Ids, EGameplayEffectVersion>())
	, MemberIds{Ids::IndexMember("CurrentVersion")}
	{
		Spec.Members[0] = Specify<EGameplayEffectVersion>(GameplayEffectVersionId);
	}

	void Save(FMemberBuilder& Dst, const FGameplayEffectVersion& Src, const FGameplayEffectVersion* Default, const FSaveContext& Ctx) const
	{
		Dst.AddEnum(MemberIds[0], GameplayEffectVersionId, Src.CurrentVersion);
	}

	inline static void Plan(FMemcpyLoadPlan& Out)
	{
		check(sizeof(FGameplayEffectVersion) == sizeof(EGameplayEffectVersion));
		Out.Size = sizeof(FGameplayEffectVersion);
	}
	
	inline static bool Diff(FGameplayEffectVersion A, FGameplayEffectVersion B, const FBindContext&)
	{
		// TODO: do we need support for opting out of delta serialization?
		// The existing custom serialize implementation always returns false from Identical as a hack to disable delta serialization.
		check(A.Identical(&B, /*PortFlags*/0) == false); // detect if the existing code is changed
		return A.CurrentVersion != B.CurrentVersion;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Diffs tag containers like their native equality (WithIdenticalViaEquality), which ignores tag order.
// The member-wise diff of the schema binding saved containers whose tags only differ in order from
// their archetype, e.g. ABuildingActor::StaticGameplayTags rebuilt by UpdateStaticGameplayTags.
// Declares the same members as the schema binding, ParentTags is transient and rebuilt on load.
struct FGameplayTagContainerBinding : ICustomBinding
{
	using Type = FGameplayTagContainer;
	using Ids = FIds;

	const FMemberId MemberIds[1];
	const TMemberSerializer<TArray<FGameplayTag>> TagsSerializer;

	FGameplayTagContainerBinding(TPropertySpecifier<1>& Spec)
	: MemberIds{Ids::IndexMember("GameplayTags")}
	, TagsSerializer(Spec, MemberIds)
	{
		Spec.Members[0] = TagsSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FGameplayTagContainer& Src, const FGameplayTagContainer* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[0], TagsSerializer.SaveMember(Src.GetGameplayTagArray(), Ctx));
	}

	void Load(FGameplayTagContainer& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		if (Method == ECustomLoadMethod::Construct)
		{
			::new (&Dst) FGameplayTagContainer();
		}

		FMemberLoader Members(Src);
		if (Members.HasMore()) // Sparse, keep the default tags when absent
		{
			TArray<FGameplayTag> Tags;
			TagsSerializer.LoadMember(Tags, Members);
			Dst = FGameplayTagContainer::CreateFromArray(Tags);
		}
		check(!Members.HasMore());
	}

	static bool Diff(const FGameplayTagContainer& A, const FGameplayTagContainer& B, const FBindContext&)
	{
		return A != B;
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Custom binding needed because schema binding isn't currently supported for UField subclasses + Load fixup code
struct UUserDefinedEnumBinding : ICustomBinding
{
#if WITH_EDITORONLY_DATA
	UE_CUSTOM_BIND_MEMBERS(UUserDefinedEnum, DisplayNameMap, EnumDescription, UniqueNameIndex);
#else
	UE_CUSTOM_BIND_MEMBERS(UUserDefinedEnum, DisplayNameMap);
#endif
	const TMapRangeSerializer<FName, FText> DisplayNameMapSerializer;
#if WITH_EDITORONLY_DATA
	const TMemberSerializer<FText> EnumDescriptionSerializer;
#endif

	UUserDefinedEnumBinding(TPropertySpecifier<NumMembers>& Spec)
	: DisplayNameMapSerializer(Spec, MakeArrayView(&MemberIds[M::DisplayNameMap], 1))
#if WITH_EDITORONLY_DATA
	, EnumDescriptionSerializer(Spec, MakeArrayView(&MemberIds[M::EnumDescription], 1))
#endif
	{
		Spec.Super = GIds.Structs.Enum;
		Spec.Members[M::DisplayNameMap] = DisplayNameMapSerializer.SpecMember();
#if WITH_EDITORONLY_DATA
		Spec.Members[M::EnumDescription] = EnumDescriptionSerializer.SpecMember();
		Spec.Members[M::UniqueNameIndex] = Specify<uint32>();
#endif
	}

	void Save(FMemberBuilder& Dst, const UUserDefinedEnum& Src, const UUserDefinedEnum* Default, const FSaveContext& Ctx) const
	{
		using namespace UUserDefinedEnum_Private;
		SaveSuperDelta(Dst, &Src, FBaseline(Default), GIds.Structs.Enum, Ctx);
		Dst.Add(MemberIds[M::DisplayNameMap], DisplayNameMapSerializer.SaveMember(Src.*_DisplayNameMap, Ctx));
#if WITH_EDITORONLY_DATA
		Dst.Add(MemberIds[M::EnumDescription], EnumDescriptionSerializer.SaveMember(Src.*_EnumDescription, Ctx));
		Dst.Add(MemberIds[M::UniqueNameIndex], Src.*_UniqueNameIndex);
#endif
	}

	void Load(UUserDefinedEnum& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		using namespace UUserDefinedEnum_Private;
		FMemberLoader Members(Src);
		TryLoadSuper(&Dst, Members);
		DisplayNameMapSerializer.LoadMember(Dst.*_DisplayNameMap, Members);
#if WITH_EDITORONLY_DATA
		EnumDescriptionSerializer.LoadMember(Dst.*_EnumDescription, Members);
		Dst.*_UniqueNameIndex = Members.GrabLeaf().As<uint32>();
#endif
		check(!Members.HasMore());

#if WITH_EDITOR
		::UE::Private::EnumHelpers::MakeEnumValuesSequentialFromZero(Dst);
		FEnumEditorUtils::UpdateAfterPathChanged(&Dst);
		FEnumEditorUtils::EnsureAllDisplayNamesExist(&Dst);
#endif
	}

	static bool Diff(const UUserDefinedEnum& A, const UUserDefinedEnum& B, const FBindContext&) { return &A != &B; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

void PreCustomBindEngineTypes()
{
	// Todo: Currently needs to happend before PreCustomBindNiagaraTypes as it loads data enums...
	// Todo: Ownership / memory leak
	const FDualStructId UserDefinedEnumId(GIds.Indexer.IndexStruct(IndexType(UUserDefinedEnum::StaticClass())));
	new TScopedStructBinding<UUserDefinedEnum, FDefaultRuntime, UUserDefinedEnumBinding>(UserDefinedEnumId);
}

void CustomBindEngineTypes(EBindMode Mode)
{
	{ DbgVis::FLoadStructPlan _; DbgVis::FIdVisualizer{}.KeepDebugInfo(&_); }

	// Todo: Ownership / memory leak
	new TScopedDefaultUStructBinding<FGameplayEffectVersion, FGameplayEffectVersionBinding>();
	new TScopedDefaultUStructBinding<FGameplayTagContainer, FGameplayTagContainerBinding>();
	new TScopedDefaultUStructBinding<FMovieSceneFrameRange, FMovieSceneFrameRangeBinding>();

	if (Mode == EBindMode::Runtime)
	{
		new TScopedUClassBinding<UTexture2D, FDefaultRuntime, FTexture2DCook>();
	}
}

} // namespace Ness::UE

namespace Ness
{
template<> struct TOccupancyOf<FGameplayEffectVersion> : FRequireAll {};
} // namespace Ness
