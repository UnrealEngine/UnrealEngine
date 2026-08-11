// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/PoseValueBundleSnapshot.h"

#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

namespace UE::UAF
{
	FPoseValueBundleSnapshot::FPoseValueBundleSnapshot() = default;

	void FPoseValueBundleSnapshot::SetPose(const FPoseValueBundle& InPose)
	{
		Pose = InPose;

		const FAttributeNamedSetPtr& NamedSet = InPose.GetNamedSet();
		Schema = NamedSet.IsValid() ? NamedSet->GetSchema() : nullptr;
	}

	const FPoseValueBundle* FPoseValueBundleSnapshot::GetPose(const UUAFAttributeSchema* CurrentSchema) const
	{
		if (!Schema.IsValid() || Schema.Get() != CurrentSchema)
		{
			return nullptr;
		}

		return &Pose;
	}
}
