// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;

	/**
	 * Bake a SkinWeightProfile into the skin weights of a SkeletalMesh and discard the profile.
	 */
	class ASTOpSkeletalMeshBakeSkinWeightProfile final : public ASTOp
	{
	public:
		/** Skeletal mesh to bake the profile into. */
		ASTChild Source;

		/** Name of the profile to bake. */
		FName ProfileName;

	public:

		ASTOpSkeletalMeshBakeSkinWeightProfile();
		ASTOpSkeletalMeshBakeSkinWeightProfile(const ASTOpSkeletalMeshBakeSkinWeightProfile&) = delete;
		virtual ~ASTOpSkeletalMeshBakeSkinWeightProfile() override;

		// ASTOp interface
		virtual EOpType GetOpType() const override { return EOpType::SK_BAKESKINWEIGHTPROFILE; }
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)>) override;
		virtual bool IsEqual(const ASTOp& OtherUntyped) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef MapChild) const override;
		virtual void Link(FProgram& Program, FLinkerOptions*) override;
		virtual FSourceDataDescriptor GetSourceDataDescriptor(FGetSourceDataDescriptorContext*) const override;
	};

}
