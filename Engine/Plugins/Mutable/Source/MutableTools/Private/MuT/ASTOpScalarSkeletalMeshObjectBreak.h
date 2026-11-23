// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	class NodeSkeletalMeshObject;
	struct FProgram;
	
	class ASTOpScalarSkeletalMeshObjectBreak final : public ASTOp
	{
	public:
		
		/** The skeletal mesh object to get the overlay material max draw distance from */
		ASTChild SkeletalMeshObject;

		ASTOpScalarSkeletalMeshObjectBreak();
		virtual ~ASTOpScalarSkeletalMeshObjectBreak() override;

		// ASTOp interface.
		virtual EOpType GetOpType() const override;
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef ) const override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
	};
}

