// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsRestoreOverridableInternal.h"
#include "PlainPropsBind.h"
#include "PlainPropsUObjectRuntime.h"
#include "Containers/Array.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/Class.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/UnrealType.h"

namespace PlainProps::UE
{

// Todo: This should be moved to an appropriate context that we can pass around.
thread_local FOverriddenPropertySet* TlsRestoreOverrides = nullptr;

// Determines whether an override operation is Modified or Replaced. A struct member is considered 
// replaced if all of its members have been serialized. 
// Note: in FOverriddenPropertySet::NotifyPropertyChange we consider an edited property as
// 'Replaced' when StructProperty->Struct->UseNativeSerialization() is true.
static EOverriddenPropertyOperation DetermineOverrideOperation(FStructView SerializedStruct, 
															   const FRestoreContext& Ctx)
{
	FMemberReader It(SerializedStruct);

	uint16 NumSerializedMembers = 0;

	while (It.HasMore())
	{
		if (It.PeekKind() == EMemberKind::Struct)
		{
			EOverriddenPropertyOperation SubOp = DetermineOverrideOperation(It.GrabStruct(), Ctx);
			if (SubOp == EOverriddenPropertyOperation::Modified)
			{
				// When the sub-operation is Modified, then this member is not fully
				// replaced and more sub-operations will be nested under it.
				return EOverriddenPropertyOperation::Modified;
			}
		}
		else
		{
			It.SkipMember();
		}

		++NumSerializedMembers;
	}

	// This is a temporary workaround to find whether we have serialized all members or not.
	// This could be optimized but we could also be using LoadIds instead.
	// Note: assume we are using ESchemaFormat::StableNames.
	check(SerializedStruct.Schema.Id.Idx < static_cast<uint32>(Ctx.RuntimeIds.Num()));
	FBindId BindId = FBindId(reinterpret_cast<const FDeclId*>(Ctx.RuntimeIds.GetData())[SerializedStruct.Schema.Id.Idx]);

	uint16 NumDeclMembers = 0;
	const FStructDeclaration* Decl = nullptr;
	if (Ctx.Schemas.FindStruct(BindId, Decl))
	{
		NumDeclMembers = Decl->NumMembers;
	}
	else if (const FStructDeclaration* CustomDecl = Ctx.Customs.FindDeclaration(BindId))
	{
		NumDeclMembers = CustomDecl->NumMembers;
	}

	return (NumSerializedMembers == NumDeclMembers) ? EOverriddenPropertyOperation::Replace : EOverriddenPropertyOperation::Modified;
}

static void RestoreStruct(const UStruct* Struct, FStructView StructView, FOverriddenPropertySet& Overrides, FArchiveSerializedPropertyChain& PropertyChain, const FRestoreContext& Ctx);

static void RestoreProperty(FProperty* Property, 
							FMemberType Type, 
							FArchiveSerializedPropertyChain& PropertyChain,
							FOverriddenPropertySet& Overrides,
							FMemberReader& Reader,
							const FRestoreContext& Ctx)
{
	FStructView SubStructView;

	// Properties with the ExperimentalOverridableLogic flag have already been restored
	// during loading via a custom binding.
	bool bSkipOverride = Property->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic);

	EOverriddenPropertyOperation Op = EOverriddenPropertyOperation::Replace;

	switch (Type.GetKind())
	{
		case EMemberKind::Leaf:
			Reader.GrabLeaf();
			break;

		case EMemberKind::Struct:
		{
			SubStructView = Reader.GrabStruct();

			if (!bSkipOverride)
			{
				Op = DetermineOverrideOperation(SubStructView, Ctx);
			}
		}
		break;

		case EMemberKind::Range:
			Reader.GrabRange();
			break;
	}

	if (!bSkipOverride)
	{
		check(Op != EOverriddenPropertyOperation::None);

		Overrides.RestoreOverriddenPropertyOperation(Op, &PropertyChain, Property);

		if (Type.GetKind() == EMemberKind::Struct)
		{
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				PropertyChain.PushProperty(Property, Property->IsEditorOnlyProperty());
				RestoreStruct(StructProperty->Struct, SubStructView, Overrides, PropertyChain, Ctx);
				PropertyChain.PopProperty(Property, Property->IsEditorOnlyProperty());
			}
		}		
	}
}

static void RestoreStruct(const UStruct* Struct, 
							FStructView StructView,
							FOverriddenPropertySet& Overrides,
							FArchiveSerializedPropertyChain& PropertyChain,
							const FRestoreContext& Ctx)
{	
	FMemberReader It(StructView);

	while (It.HasMore())
	{
		if (FOptionalMemberId Name = It.PeekName())
		{
			FMemberType Type = It.PeekType();

			FName MemberFName = GUE.Names.ResolveName(Name.Get().Id).ToName();
			checkSlow(MemberFName != NAME_None);

			if (FProperty* Property = Struct->FindPropertyByName(MemberFName))
			{
				RestoreProperty(Property, Type, PropertyChain,
								Overrides, It, Ctx);

				continue;
			}
		}

		It.SkipMember();
	}
}

void RestoreStructOverrides(const UStruct* Struct, FStructView StructView, 
							FOverriddenPropertySet& Overrides, 
							const FRestoreContext& Ctx)
{
	FArchiveSerializedPropertyChain PropertyChain;

	RestoreStruct(Struct, StructView, Overrides, PropertyChain, Ctx);
}

FScopeRestoreOverrides::FScopeRestoreOverrides(FOverriddenPropertySet* OverriddenProperties)
	: PrevOverrides(TlsRestoreOverrides)
{
	TlsRestoreOverrides = OverriddenProperties;
}

FScopeRestoreOverrides::~FScopeRestoreOverrides()
{
	TlsRestoreOverrides = PrevOverrides;
}

FOverriddenPropertySet* GetRestoreOverrides()
{
	return TlsRestoreOverrides;
}

} // namespace PlainProps::UE
