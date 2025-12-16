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

		RuntimeRegistry.RegisterBoundValueMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterBoundValueMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterBoundValueMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterBoundValueMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterUnboundValueMapInitializer<FFloatAnimationAttribute>();
		RuntimeRegistry.RegisterUnboundValueMapInitializer<FIntegerAnimationAttribute>();
		RuntimeRegistry.RegisterUnboundValueMapInitializer<FStringAnimationAttribute>();
		RuntimeRegistry.RegisterUnboundValueMapInitializer<FBoneTransformAnimationAttribute>();

		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FAccumulate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FAccumulate_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FApplyAdditiveSpace_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FApplyAdditiveSpace_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FInterpolate_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FInterpolate_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FLayer_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FLayer_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FMakeAdditiveSpace_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FMakeAdditiveSpace_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FOverwrite_BoneTransformAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FOverwrite_FloatAttribute>();
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FSanitize_BoneTransformAttribute>();

#if UE_UAF_VALIDATE_MAPPED_VALUES
		RuntimeRegistry.RegisterValueTransformer<Transformers::Private::FSanitize_FloatAttribute>();
#endif
	}
}
