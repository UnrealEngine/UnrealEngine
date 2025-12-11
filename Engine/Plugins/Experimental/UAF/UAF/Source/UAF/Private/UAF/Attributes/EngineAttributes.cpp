// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/EngineAttributes.h"

#include "UAF/ValueRuntime/ValueRuntimeRegistry.h"
#include "UAF/ValueRuntime/Transformers/Accumulate.h"
#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"
#include "UAF/ValueRuntime/Transformers/Interpolate.h"
#include "UAF/ValueRuntime/Transformers/Layer.h"
#include "UAF/ValueRuntime/Transformers/Overwrite.h"
#include "UAF/ValueRuntime/Transformers/Sanitize.h"

namespace UE::UAF
{
	void RegisterEngineAttributes()
	{
		FValueRuntimeRegistry& RuntimeRegistry = FValueRuntimeRegistry::Get();

		RuntimeRegistry.RegisterSetMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterSetMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FAccumulate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FAccumulate_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FApplyAdditiveSpace_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FApplyAdditiveSpace_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FInterpolate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FInterpolate_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FLayer_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FLayer_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FMakeAdditiveSpace_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FMakeAdditiveSpace_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FOverwrite_BoneTransformAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FOverwrite_FloatAttribute>();
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FSanitize_BoneTransformAttribute>();

#if UE_UAF_VALIDATE_MAPPED_VALUES
		RuntimeRegistry.RegisterAttributeValueTransformer<Transformers::Private::FSanitize_FloatAttribute>();
#endif
	}
}
