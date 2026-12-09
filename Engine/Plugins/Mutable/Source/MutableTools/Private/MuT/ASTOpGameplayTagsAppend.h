// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	/** Appends two sets of Gameplay Tags, without duplicates. Appending more sets is generated as a chain of these ops. */
	class ASTOpGameplayTagsAppend final : public ASTOp
	{
	public:
		ASTChild A;
		ASTChild B;

		ASTOpGameplayTagsAppend();
		ASTOpGameplayTagsAppend(const ASTOpGameplayTagsAppend&) = delete;
		virtual ~ASTOpGameplayTagsAppend() override;

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::GT_APPEND; }
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp& OtherUntyped) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef MapChild) const override;
		virtual void Link(FProgram& Program, FLinkerOptions* Options) override;
	};
}
