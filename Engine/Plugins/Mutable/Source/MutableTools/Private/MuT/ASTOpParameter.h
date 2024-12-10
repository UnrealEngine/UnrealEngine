// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Image.h"
#include "MuR/Operations.h"
#include "MuR/ParametersPrivate.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace mu
{
	struct FProgram;


	/** Parameter operation. */
	class ASTOpParameter final : public ASTOp
	{
	public:

		//! Type of parameter
		EOpType Type = EOpType::NONE;

		//!
		FParameterDesc Parameter;

		//** Ranges adding dimensions to this parameter. */
		TArray<FRangeData> Ranges;

		/** Index of the parameter in the program parameter list. Generated ar link time. */
		int32 LinkedParameterIndex = -1;

	public:

		~ASTOpParameter() override;

		virtual EOpType GetOpType() const override;
		virtual uint64 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef ) const override;
		virtual void Assert() override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
		virtual int EvaluateInt(ASTOpList& Facts, bool& bOutUnknown) const override;
		virtual FBoolEvalResult EvaluateBool(ASTOpList& Facts, FEvaluateBoolCache* = nullptr) const override;
		virtual FImageDesc GetImageDesc(bool, FGetImageDescContext*) const override;
		virtual bool IsColourConstant(FVector4f& OutColour) const override;

	};

}

