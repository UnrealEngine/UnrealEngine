// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "MuR/Operations.h"
#include "MuR/Ptr.h"
#include "MuT/AST.h"


namespace UE::Mutable::Private
{
	struct FProgram;


	/** Adds a set of Gameplay Tags to an instance component (IN_ADDGAMEPLAYTAGS). */
	class ASTOpAddGameplayTags final : public ASTOp
	{
	public:
		static const EOpType Type = EOpType::IN_ADDGAMEPLAYTAGS;

		ASTChild Instance;
		ASTChild GameplayTags;

		ASTOpAddGameplayTags();
		ASTOpAddGameplayTags(const ASTOpAddGameplayTags&) = delete;
		virtual ~ASTOpAddGameplayTags() override;

		virtual EOpType GetOpType() const override;
		virtual uint32 Hash() const override;
		virtual void ForEachChild(const TFunctionRef<void(ASTChild&)> F) override;
		virtual bool IsEqual(const ASTOp& OtherUntyped) const override;
		virtual Ptr<ASTOp> Clone(MapChildFuncRef MapChild) const override;
		virtual void Link(FProgram& Program, FLinkerOptions* Options) override;
	};
}
