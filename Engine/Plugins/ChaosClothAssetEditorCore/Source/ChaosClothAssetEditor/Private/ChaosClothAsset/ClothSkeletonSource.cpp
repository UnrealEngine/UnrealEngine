// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothSkeletonSource.h"

#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowTypePolicy.h"
#include "DataflowRendering/DataflowSkeletonSourceRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ReferenceSkeleton.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

UE_DATAFLOW_POLICY_DECLARE_TYPENAME(FManagedArrayCollection)

namespace UE::Chaos::ClothAsset
{
	namespace
	{
		const FName ClothCollectionSourceName("ClothCollection");

		const USkeletalMesh* FindClothSkeletalMesh(const FDataflowOutput& Output, Dataflow::FContext& Context)
		{
			static const FManagedArrayCollection EmptyCollection;
			// copy the collection since we need a shared pointer for the facade
			FManagedArrayCollection Collection = Output.ReadValue<FManagedArrayCollection>(Context, EmptyCollection);
			const TSharedRef<const FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(Collection));

			const FCollectionClothConstFacade ClothFacade(ClothCollection);
			if (!ClothFacade.IsValid())
			{
				return nullptr;
			}

			// we only read skeletons from the game thread so a sync load is fine here , and the skeletal mesh is usually already loaded by the import node anyway
			return Cast<USkeletalMesh>(ClothFacade.GetSkeletalMeshSoftObjectPathName().TryLoad());
		}

		bool HasClothReferenceSkeleton(const FDataflowOutput& Output, Dataflow::FContext& Context)
		{
			return FindClothSkeletalMesh(Output, Context) != nullptr;
		}

		bool ReadClothReferenceSkeleton(const FDataflowOutput& Output, Dataflow::FContext& Context, FReferenceSkeleton& OutReferenceSkeleton)
		{
			if (const USkeletalMesh* const SkeletalMesh = FindClothSkeletalMesh(Output, Context))
			{
				OutReferenceSkeleton = SkeletalMesh->GetRefSkeleton();
				return true;
			}
			return false;
		}
	}

	void RegisterClothSkeletonSource()
	{
		Dataflow::FSkeletonSourceRegistry::GetInstance().Register<FManagedArrayCollection>(ClothCollectionSourceName, &HasClothReferenceSkeleton, &ReadClothReferenceSkeleton);
	}

	void UnregisterClothSkeletonSource()
	{
		Dataflow::FSkeletonSourceRegistry::GetInstance().Unregister<FManagedArrayCollection>(ClothCollectionSourceName);
	}

}  // End namespace UE::Chaos::ClothAsset
