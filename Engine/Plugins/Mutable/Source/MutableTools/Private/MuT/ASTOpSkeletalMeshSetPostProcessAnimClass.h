// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	/** Replace the Post Process Anim Blueprint of a Skeletal Mesh. */
	class ASTOpSkeletalMeshSetPostProcessAnimClass final : public ASTOp
	{
	public:
		/** Skeletal Mesh whose Post Process Anim Blueprint is replaced. */
		ASTChild SkeletalMesh;

		/** New Post Process Anim Blueprint. */
		ASTChild PostProcessAnimClass;

	public:

		ASTOpSkeletalMeshSetPostProcessAnimClass();
		ASTOpSkeletalMeshSetPostProcessAnimClass(const ASTOpSkeletalMeshSetPostProcessAnimClass&) = delete;
		virtual ~ASTOpSkeletalMeshSetPostProcessAnimClass() override;

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::SK_SETPOSTPROCESSANIMCLASS; }
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp& OtherUntyped) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef MapChild) const override;
		virtual void Link(FProgram& Program, FLinkerOptions* Options) override;
		virtual FSourceDataDescriptor GetSourceDataDescriptor(FGetSourceDataDescriptorContext*) const override;
		virtual EClosedMeshTest IsClosedMesh(TMap<const ASTOp*, EClosedMeshTest>* Cache) const override;
	};
}
