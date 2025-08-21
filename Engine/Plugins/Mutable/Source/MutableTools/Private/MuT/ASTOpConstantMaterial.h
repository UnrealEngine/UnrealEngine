// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace mu
{

struct FProgram;

//---------------------------------------------------------------------------------------------
//!
//---------------------------------------------------------------------------------------------
class ASTOpConstantMaterial final : public ASTOp
{
public:

	//!
	int32 MaterialId = INDEX_NONE;

public:

	ASTOpConstantMaterial(int32 MaterialId = INDEX_NONE);

	EOpType GetOpType() const override { return EOpType::MI_CONSTANT; }
	uint64 Hash() const override;
	void ForEachChild(const TFunctionRef<void(ASTChild&)>) override {}
	bool IsEqual(const ASTOp& otherUntyped) const override;
	Ptr<ASTOp> Clone(MapChildFuncRef mapChild) const override;
	void Link(FProgram& program, FLinkerOptions* Options) override;
};

}
