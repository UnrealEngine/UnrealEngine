// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuT/AST.h"

namespace UE::Mutable::Private
{
	/** Apply a transform to the primitives in an expression. */
	class ASTOpPrimitiveTransform final : public ASTOp
	{
	public:

		ASTChild Source;
		ASTChild Matrix;

		ASTOpPrimitiveTransform();
		ASTOpPrimitiveTransform(const ASTOpPrimitiveTransform&) = delete;
		~ASTOpPrimitiveTransform();

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::PE_TRANSFORM; }
		virtual uint32 Hash() const override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef) const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
	};
}
