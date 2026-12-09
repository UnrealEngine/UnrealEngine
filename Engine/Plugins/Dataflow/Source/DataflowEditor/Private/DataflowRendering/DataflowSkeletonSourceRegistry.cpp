// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	void FSkeletonSourceRegistry::Register(const FName& ConnectionType, const FName& SourceName,
		FHasReferenceSkeletonFunc HasReferenceSkeletonFunc, FReadReferenceSkeletonFunc ReadReferenceSkeletonFunc)
	{
		if (!ensure(!ConnectionType.IsNone() && !SourceName.IsNone() && HasReferenceSkeletonFunc && ReadReferenceSkeletonFunc))
		{
			return;
		}

		FSkeletonSource SkeletonSource{ ConnectionType, SourceName, MoveTemp(HasReferenceSkeletonFunc), MoveTemp(ReadReferenceSkeletonFunc) };
		if (FSkeletonSource* const ExistingSkeletonSource = SkeletonSources.FindByPredicate([&ConnectionType, &SourceName](const FSkeletonSource& Source)
			{
				return Source.ConnectionType == ConnectionType && Source.SourceName == SourceName;
			}))
		{
			*ExistingSkeletonSource = MoveTemp(SkeletonSource);
		}
		else
		{
			SkeletonSources.Add(MoveTemp(SkeletonSource));
		}
	}

	void FSkeletonSourceRegistry::Unregister(const FName& ConnectionType, const FName& SourceName)
	{
		SkeletonSources.RemoveAll([&ConnectionType, &SourceName](const FSkeletonSource& Source)
		{
			return Source.ConnectionType == ConnectionType && Source.SourceName == SourceName;
		});
	}

	bool FSkeletonSourceRegistry::HasReferenceSkeleton(const FDataflowOutput& Output, FContext& Context) const
	{
		const FName ConnectionType = Output.GetType();
		for (const FSkeletonSource& SkeletonSource : SkeletonSources)
		{
			if (SkeletonSource.ConnectionType == ConnectionType && SkeletonSource.HasReferenceSkeletonFunc(Output, Context))
			{
				return true;
			}
		}
		return false;
	}

	bool FSkeletonSourceRegistry::ReadReferenceSkeleton(const FDataflowOutput& Output, FContext& Context, FReferenceSkeleton& OutReferenceSkeleton) const
	{
		const FName ConnectionType = Output.GetType();
		for (const FSkeletonSource& SkeletonSource : SkeletonSources)
		{
			if (SkeletonSource.ConnectionType == ConnectionType && SkeletonSource.ReadReferenceSkeletonFunc(Output, Context, OutReferenceSkeleton))
			{
				return true;
			}
		}
		return false;
	}
}
