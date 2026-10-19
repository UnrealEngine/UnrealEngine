// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowRendering/DataflowSkeletonSourceRegistry.h"

#include "Dataflow/DataflowInputOutput.h"
#include "Misc/AssertionMacros.h"

namespace UE::Dataflow
{
	FSkeletonSourceRegistry& FSkeletonSourceRegistry::GetInstance()
	{
		static FSkeletonSourceRegistry Instance;
		return Instance;
	}

	void FSkeletonSourceRegistry::Register(const FName& ConnectionType, FHasReferenceSkeletonFunc HasReferenceSkeletonFunc, FReadReferenceSkeletonFunc ReadReferenceSkeletonFunc)
	{
		if (!ensure(!ConnectionType.IsNone() && HasReferenceSkeletonFunc && ReadReferenceSkeletonFunc))
		{
			return;
		}

		FSkeletonSource SkeletonSource{ ConnectionType, MoveTemp(HasReferenceSkeletonFunc), MoveTemp(ReadReferenceSkeletonFunc) };
		if (FSkeletonSource* const ExistingSkeletonSource = SkeletonSources.FindByPredicate([&ConnectionType](const FSkeletonSource& Source)
			{
				return Source.ConnectionType == ConnectionType;
			}))
		{
			*ExistingSkeletonSource = MoveTemp(SkeletonSource);
		}
		else
		{
			SkeletonSources.Add(MoveTemp(SkeletonSource));
		}
	}

	void FSkeletonSourceRegistry::Unregister(const FName& ConnectionType)
	{
		SkeletonSources.RemoveAll([&ConnectionType](const FSkeletonSource& Source)
		{
			return Source.ConnectionType == ConnectionType;
		});
	}

	const FSkeletonSourceRegistry::FSkeletonSource* FSkeletonSourceRegistry::FindSkeletonSource(const FName& ConnectionType) const
	{
		return SkeletonSources.FindByPredicate([&ConnectionType](const FSkeletonSource& Source)
		{
			return Source.ConnectionType == ConnectionType;
		});
	}

	bool FSkeletonSourceRegistry::HasReferenceSkeleton(const FDataflowOutput& Output, FContext& Context) const
	{
		if (const FSkeletonSource* const SkeletonSource = FindSkeletonSource(Output.GetType()))
		{
			return SkeletonSource->HasReferenceSkeletonFunc(Output, Context);
		}
		return false;
	}

	bool FSkeletonSourceRegistry::ReadReferenceSkeleton(const FDataflowOutput& Output, FContext& Context, FReferenceSkeleton& OutReferenceSkeleton) const
	{
		if (const FSkeletonSource* const SkeletonSource = FindSkeletonSource(Output.GetType()))
		{
			return SkeletonSource->ReadReferenceSkeletonFunc(Output, Context, OutReferenceSkeleton);
		}
		return false;
	}
}
