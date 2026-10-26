// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessEngineBindings.h"
#include "NessUObjectRuntime.h"
#include "NessRoundtripTest.h" // EBindMode
#include "NessBind.h"
#include "NessDiff.h"
#include "NessLoad.h"
#include "NessSave.h"
#include "NessInternalPrivateMemberPtr.h"
#include "Algo/IndexOf.h"
#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AttributeCurve.h"
#include "Animation/AttributeTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "StructUtils/InstancedStruct.h"

// Temp hacks for non-intrusive prototype
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FAnimationAttributeIdentifier_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAnimationAttributeIdentifier, Name,					FName);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAnimationAttributeIdentifier, BoneName,				FName);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAnimationAttributeIdentifier, BoneIndex,				int32);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAnimationAttributeIdentifier, ScriptStruct,			TObjectPtr<UScriptStruct>);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAnimationAttributeIdentifier, ScriptStructPath,		FSoftObjectPath);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_BEGIN(FAttributeCurve_Private)
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeKey,				Value,						FInstancedStruct);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeCurve,			Keys,						TArray<FAttributeKey>);	
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeCurve,			ScriptStructPath,			FSoftObjectPath);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeCurve,			ScriptStruct,				TObjectPtr<UScriptStruct>);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeCurve,			bShouldInterpolate,			bool);
NESS_DEFINE_PRIVATE_MEMBER_PTR(FAttributeCurve,			Operator,					const UE::Anim::IAttributeBlendOperator*);
NESS_DEFINE_PRIVATE_MEMBER_NAMESPACE_END()

namespace UE::Ness::Animation
{

static FScopeId GetAnimationScope()
{
	return GUEIds.Scopes.Engine;
}

struct FAnimationAttributeIdentifierBinding : ICustomBinding
{
	using Type = FAnimationAttributeIdentifier;
	using Ids = FUEIds;

	const FMemberId MemberIds[4];
	
	FAnimationAttributeIdentifierBinding(TPropertySpecifier<4>& Spec)
	: MemberIds{Ids::IndexMember("Name"), Ids::IndexMember("BoneName"), Ids::IndexMember("BoneIndex"), Ids::IndexMember("ScriptStructPath")}
	{
		Spec.Members[0] = GUEIds.Structs.Name;
		Spec.Members[1] = GUEIds.Structs.Name;
		Spec.Members[2] = Specify<int32>();
		Spec.Members[3] = GUEIds.Structs.SoftObjectPath;
	}

	void Save(FMemberBuilder& Dst, const FAnimationAttributeIdentifier& Src, const FAnimationAttributeIdentifier* Default, const FSaveContext& Ctx) const
	{
		using namespace FAnimationAttributeIdentifier_Private;

		Dst.AddStruct(MemberIds[0], GUEIds.Structs.Name, SaveStruct(&(Src.*_Name), GUEIds.Structs.Name, Ctx));
		Dst.AddStruct(MemberIds[1], GUEIds.Structs.Name, SaveStruct(&(Src.*_BoneName), GUEIds.Structs.Name, Ctx));
		Dst.Add(MemberIds[2], Src.*_BoneIndex);
		Dst.AddStruct(MemberIds[3], GUEIds.Structs.SoftObjectPath, SaveStruct(&(Src.*_ScriptStructPath), GUEIds.Structs.SoftObjectPath, Ctx));
	}

	void Load(FAnimationAttributeIdentifier& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		using namespace FAnimationAttributeIdentifier_Private;

		FMemberLoader It(Src);
		LoadStruct(&(Dst.*_Name), It.GrabStruct());
		LoadStruct(&(Dst.*_BoneName), It.GrabStruct());
		Dst.*_BoneIndex = It.GrabLeaf().As<int32>();
		LoadStruct(&(Dst.*_ScriptStructPath), It.GrabStruct());
		Dst.*_ScriptStruct = Cast<UScriptStruct>((Dst.*_ScriptStructPath).ResolveObject());
	}

	inline static bool Diff(const FAnimationAttributeIdentifier& A, const FAnimationAttributeIdentifier& B, const FBindContext&)
	{
		return A != B;
	}
};

struct FAttributeCurveBinding : ICustomBinding
{
	using Type = FAttributeCurve;
	using Ids = FUEIds;

	const FDualStructId AttributeKeyId;
	const FMemberId MemberIds[3];
	
	FAttributeCurveBinding(TPropertySpecifier<3>& Spec)
	: AttributeKeyId(GetStructId<Ids, FAttributeKey>())
	, MemberIds{Ids::IndexMember("Keys"), Ids::IndexMember("ScriptStructPath"), Ids::IndexMember("DynamicKeys")}
	{
		Spec.Members[0] = DefaultRangeOf(AttributeKeyId);
		Spec.Members[1] = GUEIds.Structs.SoftObjectPath;
		Spec.Members[2] = DefaultRangeOf(SpecDynamicStruct);
	}

	static FTypedRange SaveKeysStatic(FBindId Id, TConstArrayView<FAttributeKey> Keys, const FSaveContext& Ctx)
	{
		FStructRangeSaver Out(Ctx.Scratch, Keys.Num());
		for (const FAttributeKey& Key : Keys)
		{
			Out.AddItem(SaveStruct(&Key, Id, Ctx));
		}
		return Out.Finalize(MakeStructRangeDeclaration(DefaultRangeMax, Id));
	}

	static FTypedRange SaveKeysDynamic(FBindId Id, TConstArrayView<FAttributeKey> Keys, const FSaveContext& Ctx)
	{
		using namespace FAttributeCurve_Private;

		FStructRangeSaver Out(Ctx.Scratch, Keys.Num());
		for (const FAttributeKey& Key : Keys)
		{
			Out.AddItem(SaveStruct((Key.*_Value).GetMemory(), Id, Ctx));
		}
		return Out.Finalize(MakeStructRangeDeclaration(DefaultRangeMax, Id));
	}

	void Save(FMemberBuilder& Dst, const FAttributeCurve& Src, const FAttributeCurve* Default, const FSaveContext& Ctx) const
	{
		using namespace FAttributeCurve_Private;

		Dst.AddRange(MemberIds[0], SaveKeysStatic(AttributeKeyId, Src.*_Keys, Ctx));
		Dst.AddStruct(MemberIds[1], GUEIds.Structs.SoftObjectPath, SaveStruct(&(Src.*_ScriptStructPath), GUEIds.Structs.SoftObjectPath, Ctx));
		FBindId DynamicKeyId = Ctx.DynamicIds.GetStruct(Src.*_ScriptStruct);
		Dst.AddRange(MemberIds[2], SaveKeysDynamic(DynamicKeyId, Src.*_Keys, Ctx));
	}

	static void LoadKeysStatic(TArray<FAttributeKey>& Dst, FStructRangeLoadView Src)
	{
		Dst.SetNum(static_cast<int32>(Src.Num()));
		FAttributeKey* DstIt = Dst.GetData();
		for (FStructLoadView SrcIt : Src)
		{
			LoadStruct(DstIt++, SrcIt);
		}
	}

	static void LoadKeysDynamic(UScriptStruct* ScriptStruct, TArray<FAttributeKey>& Dst, FStructRangeLoadView Src)
	{
		using namespace FAttributeCurve_Private;

		check(Dst.Num() == Src.Num());
		FAttributeKey* DstIt = Dst.GetData();
		for (FStructLoadView SrcIt : Src)
		{
			FAttributeKey& Item = *DstIt++;
			(Item.*_Value).InitializeAs(ScriptStruct);
			LoadStruct((Item.*_Value).GetMutableMemory(), SrcIt);
		}
	}

	void Load(FAttributeCurve& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		using namespace FAttributeCurve_Private;

		FMemberLoader It(Src);
		LoadKeysStatic(Dst.*_Keys, It.GrabRange().AsStructs());
		LoadStruct(&(Dst.*_ScriptStructPath), It.GrabStruct());
		UScriptStruct* ScriptStruct = Cast<UScriptStruct>((Dst.*_ScriptStructPath).ResolveObject());
		LoadKeysDynamic(ScriptStruct, Dst.*_Keys, It.GrabRange().AsStructs());
		Dst.*_ScriptStruct = ScriptStruct;
		Dst.*_Operator = ::UE::Anim::AttributeTypes::GetTypeOperator(ScriptStruct);
		Dst.*_bShouldInterpolate = ::UE::Anim::AttributeTypes::CanInterpolateType(ScriptStruct);
	}

	bool Diff(const FAttributeCurve& A, const FAttributeCurve& B, const FBindContext& Ctx) const
	{
		using namespace FAttributeCurve_Private;

		if (A.*_ScriptStructPath != B.*_ScriptStructPath)
		{
			return true;
		}
		check(A.*_ScriptStruct == B.*_ScriptStruct);
		if (A.*_Operator != B.*_Operator)
		{
			return true;
		}
		if (A.*_bShouldInterpolate != B.*_bShouldInterpolate)
		{
			return true;
		}
		const TArray<FAttributeKey>& KeysA = A.*_Keys;
		const TArray<FAttributeKey>& KeysB = B.*_Keys;
		if (KeysA.Num() != KeysB.Num())
		{
			return true;
		}
		if (KeysA.IsEmpty())
		{
			return false;
		}

		const FBindId DynamicKeyId = Ctx.DynamicIds.GetStruct(A.*_ScriptStruct);
		for (int32 I = 0, Num = KeysA.Num(); I < Num; ++I)
		{
			// compare the reflected properties
			if (DiffStructs(&KeysA[I], &KeysB[I], AttributeKeyId, Ctx))
			{
				return true;
			}
			// compare the non-reflected dynamic struct properties
			if (DiffStructs((KeysA[I].*_Value).GetMemory(), (KeysB[I].*_Value).GetMemory(), DynamicKeyId, Ctx))
			{
				return true;
			}
		}
		return false;
	}
};

} // namespace UE::Ness::Animation

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{
void CustomBindAnimationTypes(EBindMode Mode)
{
	using namespace Animation;
	// Todo: Ownership / memory leak
	new TScopedDefaultUStructBinding<FAnimationAttributeIdentifier, FAnimationAttributeIdentifierBinding>();
	new TScopedDefaultUStructBinding<FAttributeCurve, FAttributeCurveBinding>();
}
} // namespace UE::Ness

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{
template<> struct TOccupancyOf<FAnimationAttributeIdentifier> : FRequireAll {};
template<> struct TOccupancyOf<FAttributeKey> : FRequireAll {};
template<> struct TOccupancyOf<FAttributeCurve> : FRequireAll {};
}  // namespace UE::Ness
