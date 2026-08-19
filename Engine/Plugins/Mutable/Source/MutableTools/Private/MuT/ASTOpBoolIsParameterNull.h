// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	class ASTOpBoolIsParameterNull final : public ASTOp
	{
	public:
		ASTChild Parameter;
		
		ASTOpBoolIsParameterNull();
		ASTOpBoolIsParameterNull(const ASTOpBoolIsParameterNull&) = delete;
		~ASTOpBoolIsParameterNull();

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::BO_IS_PARAMETER_NULL; }
		virtual uint32 Hash() const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef) const override;
        virtual void ForEachChild( const TFunctionRef<void(ASTChild&)> Func) override;
		virtual FBoolEvalResult EvaluateBool(ASTOpList& Facts, FEvaluateBoolCache*) const override;

	protected:
		virtual bool IsEqual(const ASTOp&) const override;

	private:
		virtual void Link(FProgram&, FLinkerOptions*) override;
		
	};


}

