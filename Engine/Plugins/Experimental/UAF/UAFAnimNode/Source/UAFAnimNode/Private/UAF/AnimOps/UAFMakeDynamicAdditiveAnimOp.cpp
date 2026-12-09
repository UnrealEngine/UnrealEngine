// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "UAF/AnimOps/UAFMakeDynamicAdditiveAnimOp.h"

#include "TransformArray.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"
#include "UAF/ValueRuntime/Transformers/BoneSpace.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "Logging/StructuredLog.h"

namespace UE::UAF
{
	FUAFMakeDynamicAdditiveAnimOp::FUAFMakeDynamicAdditiveAnimOp()
		: FUAFAnimOp(2, 1)
	{
		InitializeAs<FUAFMakeDynamicAdditiveAnimOp>();
	}

	void FUAFMakeDynamicAdditiveAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
	{
		SCOPED_NAMED_EVENT(AnimOp_MakeAdditive, FColor::Blue);

		UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "AdditiveSpace", AdditiveSpace);

		// Stack order: Base (bottom), Source (top)
		// Pop Source first (top of stack), then Base (underneath)
		FPoseValueBundleCoWRef SourceInput = Evaluator.GetEvaluationStack().Pop();
		FPoseValueBundleCoWRef BaseInput = Evaluator.GetEvaluationStack().Pop();

		FValueSpace OutputSpace(EValueSpaceType::Local, true);
		switch (AdditiveSpace)
		{
		case EUAFAdditiveSpace::Mesh:
			OutputSpace = FValueSpace(EMixedSpaceFlags::MeshRotation, true);
			break;
		case EUAFAdditiveSpace::Root:
			OutputSpace = FValueSpace(EMixedSpaceFlags::RootRotation, true);
			break;
		case EUAFAdditiveSpace::Local:
			break;
		}

		// Mesh and root additives convert both inputs from local space first.
		// A local additive keeps the space of its base, and FMakeAdditiveSpace::Apply accepts only local, mesh rotation or root rotation space for it.
		// A bundle that holds values can still have no space, and IsEmpty does not catch that.
		const bool bConvertsInputs = AdditiveSpace != EUAFAdditiveSpace::Local;
		const auto IsLocalSpace = [](const FValueSpace& Space)
		{
			return Space.GetType() == EValueSpaceType::Local || (Space.GetType() == EValueSpaceType::Mixed && Space.GetMixedSpaceFlags() == EMixedSpaceFlags::None);
		};
		const auto IsRotationSpace = [](const FValueSpace& Space)
		{
			return Space.GetType() == EValueSpaceType::Mixed
				&& (Space.GetMixedSpaceFlags() == EMixedSpaceFlags::MeshRotation || Space.GetMixedSpaceFlags() == EMixedSpaceFlags::RootRotation);
		};
		const FValueSpace BaseSpace = BaseInput.Get().GetValueSpace();
		const FValueSpace SourceSpace = SourceInput.Get().GetValueSpace();
		const bool bIsBaseSpaceValid = IsLocalSpace(BaseSpace) || (!bConvertsInputs && IsRotationSpace(BaseSpace));
		const bool bIsSourceSpaceValid = !bConvertsInputs || IsLocalSpace(SourceSpace);

		bool bInvalidSetup = false;
		if (BaseInput.Get().IsEmpty())
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Base input is empty.");
		}
		else if (BaseInput.Get().IsAdditive())
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Base input is additive. Expected non-additive base.");
		}
		else if (!bIsBaseSpaceValid)
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Base input is in [%ls] space. Expected %ls.",
				*BaseSpace.ToString(), bConvertsInputs ? TEXT("local space") : TEXT("local, mesh rotation or root rotation space"));
		}

		if (SourceInput.Get().IsEmpty())
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Source input is empty.");
		}
		else if (SourceInput.Get().IsAdditive())
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Source input is additive. Expected non-additive Source.");
		}
		else if (!bIsSourceSpaceValid)
		{
			bInvalidSetup = true;
			UE_LOGF(LogAnimation, Error, "FUAFMakeDynamicAdditiveAnimOp - Source input is in [%ls] space. Expected local space.", *SourceSpace.ToString());
		}

		if (bInvalidSetup)
		{
			FPoseValueBundleStack Output(Evaluator.GetActiveNamedSet());
			Output.InitPoseWithValueSpace(OutputSpace);
			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Output)));
			return;
		}

		if (AdditiveSpace == EUAFAdditiveSpace::Mesh)
		{
			// Convert both inputs to mesh rotation space before computing the additive delta
			FPoseValueBundle& Base = BaseInput.GetMutable();
			FPoseValueBundle& Source = SourceInput.GetMutable();
			Transformers::FBoneSpace::LocalToMeshRotation(Base, Base);
			Transformers::FBoneSpace::LocalToMeshRotation(Source, Source);
		}
		else if (AdditiveSpace == EUAFAdditiveSpace::Root)
		{
			// Express rotations relative to the root bone so the delta does not depend on the root rotation of either input.
			FPoseValueBundle& Base = BaseInput.GetMutable();
			FPoseValueBundle& Source = SourceInput.GetMutable();
			Transformers::FBoneSpace::LocalToRootRotation(Base, Base);
			Transformers::FBoneSpace::LocalToRootRotation(Source, Source);
		}

		FPoseValueBundleStack Output(Evaluator.GetActiveNamedSet());
		Output.InitPoseWithValueSpace(OutputSpace);

		Transformers::FMakeAdditiveSpace::Apply(Evaluator.GetTransformerMap(), BaseInput.Get(), SourceInput.Get(), Output);

		if (AdditiveSpace == EUAFAdditiveSpace::Root)
		{
			// Root space additives never move the root.
			// Applying them restores the base root regardless, discarding the delta here keeps it out of traces and of blends between additives.
			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Output.FindBoneTransforms();
			if (BoneTransforms != nullptr && BoneTransforms->Num() > 0)
			{
				BoneTransforms->SetValue(FAttributeSetIndex(0), FBoneTransformAnimationAttribute{ TransformAdditiveIdentity });
			}
		}

		Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Output)));
	}

	void FUAFMakeDynamicAdditiveAnimOp::SetAdditiveSpace(const EUAFAdditiveSpace InAdditiveSpace)
	{
		AdditiveSpace = InAdditiveSpace;
	}
}
