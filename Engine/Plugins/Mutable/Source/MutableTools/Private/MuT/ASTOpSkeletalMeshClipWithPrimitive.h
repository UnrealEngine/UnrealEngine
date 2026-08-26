// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Types.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	/** */
	class ASTOpSkeletalMeshClipWithPrimitive final : public ASTOp
	{
	public:

		ASTChild Source;
		ASTChild ClipPrimitive;

		EFaceCullStrategy FaceCullStrategy = EFaceCullStrategy::AllVerticesCulled;
		
	public:

		ASTOpSkeletalMeshClipWithPrimitive();
		ASTOpSkeletalMeshClipWithPrimitive(const ASTOpSkeletalMeshClipWithPrimitive&) = delete;
		~ASTOpSkeletalMeshClipWithPrimitive();

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::SK_CLIPWITHPRIMITIVE; }
		virtual uint32 Hash() const override;
		virtual bool IsEqual(const ASTOp&) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef) const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual void Link(FProgram&, FLinkerOptions*) override;
		virtual FSourceDataDescriptor GetSourceDataDescriptor(FGetSourceDataDescriptorContext*) const override;
	};


}

