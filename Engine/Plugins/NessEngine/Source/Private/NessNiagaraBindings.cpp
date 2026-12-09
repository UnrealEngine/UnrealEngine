// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindUE.h"
#include "NiagaraTypes.h"

UE_NESS_BIND_NESTED_FLAT_ENUM(, FNiagaraTypeDefinition, FUnderlyingType, UT_None, UT_Class, UT_Struct, UT_Enum);
UE_NESS_BIND_NESTED_FLAG_ENUM(, FNiagaraTypeDefinition, FTypeFlags, TF_None, TF_Static); // TF_SerializedAsLWC and TF_AllowLWC_DEPRECATED should be unused

////////////////////////////////////////////////////////////////////////////////////////////////

struct FNiagaraTypeDefinition::FSerializer
{
UE_NESS_BEGIN_MEMBERS(FNiagaraTypeDefinition)
	UE_NESS_MEMBER(ClassStructOrEnum)
	UE_NESS_RETYPED_MEMBER(UnderlyingType, FUnderlyingType)
	UE_NESS_RETYPED_MEMBER(Flags, FTypeFlags)
UE_NESS_END_MEMBERS()

UE_NESS_FINISH_LOAD(FLoadScope& Op)
{
	Op.Dst.RegisteredTypeDefIndex = INDEX_NONE;  // InvalidateCachedIndex() isn't exported
	Op.Dst.GeneratePathNameHash();
}
};
UE_NESS_REBIND_DENSE_STRUCT(FNiagaraTypeDefinition::FSerializer);

////////////////////////////////////////////////////////////////////////////////////////////////

struct FNiagaraTypeDefinitionHandleSerializer
{
UE_NESS_BEGIN_MEMBERS(FNiagaraTypeDefinitionHandle)
	UE_NESS_SYNTHETIC_MEMBER(TypeDef, FNiagaraTypeDefinition)
UE_NESS_END_MEMBERS()

	static bool Diff(TypeDef, FDiffScope& Op)
	{
		return Op.A != Op.B;
	}
	static void Save(TypeDef, TOut<FNiagaraTypeDefinition> Out, FSaveScope& Op)
	{
		Out.SaveFull(*Op.Src);
	}
	static void Load(TypeDef, TIn<FNiagaraTypeDefinition> In, FLoadScope& Op)
	{
		Op.Dst = FNiagaraTypeDefinitionHandle(In.Load());
	}
};
UE_NESS_REBIND_DENSE_STRUCT(FNiagaraTypeDefinitionHandleSerializer);