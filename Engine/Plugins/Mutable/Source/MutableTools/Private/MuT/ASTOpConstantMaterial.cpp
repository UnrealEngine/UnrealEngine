// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuT/ASTOpConstantMaterial.h"

mu::ASTOpConstantMaterial::ASTOpConstantMaterial(int32 InMaterialId) : MaterialId(InMaterialId)
{
}

uint64 mu::ASTOpConstantMaterial::Hash() const
{
	uint64 res = std::hash<uint64>()(uint64(EOpType::MI_CONSTANT));
	hash_combine(res, (uint64)MaterialId);
	return res;
}

bool mu::ASTOpConstantMaterial::IsEqual(const ASTOp& OtherUntyped) const
{
	if (OtherUntyped.GetOpType() == GetOpType())
	{
		const ASTOpConstantMaterial* Other = static_cast<const ASTOpConstantMaterial*>(&OtherUntyped);
		return MaterialId == Other->MaterialId;
	}
	
	return false;
}

mu::Ptr<mu::ASTOp> mu::ASTOpConstantMaterial::Clone(MapChildFuncRef mapChild) const
{
	Ptr<ASTOpConstantMaterial> MaterialOp = new ASTOpConstantMaterial();
	MaterialOp->MaterialId = MaterialId;
	return MaterialOp;
}

void mu::ASTOpConstantMaterial::Link(FProgram& program, FLinkerOptions* Options)
{
	if (!linkedAddress)
	{
		OP::ResourceConstantArgs Args;
		FMemory::Memzero(Args);
		Args.value = MaterialId;

		linkedAddress = static_cast<OP::ADDRESS>(program.OpAddress.Num());
		program.OpAddress.Add(static_cast<uint32_t>(program.ByteCode.Num()));
		AppendCode(program.ByteCode, EOpType::MI_CONSTANT);
		AppendCode(program.ByteCode, Args);
	}
}
