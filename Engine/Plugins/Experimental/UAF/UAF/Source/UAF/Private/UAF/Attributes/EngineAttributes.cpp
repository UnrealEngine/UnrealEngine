// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/EngineAttributes.h"

#include "UAF/Attributes/AttributeRuntimeRegistry.h"
#include "UAF/Attributes/Transformers/Accumulate.h"
#include "UAF/Attributes/Transformers/Interpolate.h"
#include "UAF/Attributes/Transformers/Overwrite.h"
#include "UAF/Attributes/Transformers/Sanitize.h"

namespace UE::UAF
{
	void RegisterEngineAttributes()
	{
		FAttributeRuntimeRegistry& RuntimeRegistry = FAttributeRuntimeRegistry::Get();

		RuntimeRegistry.RegisterSetMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FAccumulate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FAccumulate_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FInterpolate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FInterpolate_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FOverwrite_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FOverwrite_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FSanitize_BoneTransformAttribute>();

#if UE_UAF_VALIDATE_MAPPED_VALUES
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::FSanitize_FloatAttribute>();
#endif
	}
}
