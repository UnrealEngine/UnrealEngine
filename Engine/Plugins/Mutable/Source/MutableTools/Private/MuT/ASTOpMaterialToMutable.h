// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Image.h"
#include "MuR/Material.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	class ASTOpMaterialToMutable final : public ASTOp
	{
	public:
		/** Loaded engine material to turn into a material resource. */
		ASTChild Object;

		/** Image parameters of the material which are evaluated at runtime. */
		TMap<FParameterKey, ASTChild> ImageOperations;

		ASTOpMaterialToMutable();
		ASTOpMaterialToMutable(const ASTOpMaterialToMutable&) = delete;
		virtual ~ASTOpMaterialToMutable() override;

		// ASTOp interface.
		virtual EOpType GetOpType() const override;
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef ) const override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
		virtual FImageDesc GetImageDesc(bool, FGetImageDescContext*) const override;
	};
}
