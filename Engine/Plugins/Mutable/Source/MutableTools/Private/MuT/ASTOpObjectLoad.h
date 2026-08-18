// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;


	/** Resolve a soft object into a loaded object. */
	class ASTOpObjectLoad final : public ASTOp
	{
	public:
		/** Soft object to load. */
		ASTChild SoftObject;

		ASTOpObjectLoad();
		ASTOpObjectLoad(const ASTOpObjectLoad&) = delete;
		virtual ~ASTOpObjectLoad() override;

		// ASTOp interface.
		virtual EOpType GetOpType() const override;
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef ) const override;
		virtual void Assert() override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
	};
}

