// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"
#include "Containers/StringFwd.h"
#include "UObject/GCObject.h"

class UObject;

namespace UE::Dataflow
{
	/** interface to be implemented by the context that expose the asset store API */
	struct IContextAssetStoreInterface
	{
	public:
		/**
		* Typed version of the AddAsset virtual method
		* @see AddAsset
		*/
		template <typename T>
		inline T* AddAssetTyped(const FString& AssetPath)
		{
			return Cast<T>(AddAsset(AssetPath, T::StaticClass()));
		}

		/**
		* Create an new asset to be commited later ( when the terminal nodes are evaluated )
		* The return UObject is an object own by the transient package
		* When commited, the asset will be duplicated to a final package matching AssetPath
		*/
		virtual UObject* AddAsset(const FString& AssetPath, const UClass* AssetClass) = 0;

		/**
		* Commit the asset matching the AssetPath
		* If such asset was added previously this will duplicate it and save it to a package matching AssetPath
		* @return the newly created persistent asset corresponding to AssetPath
		*/
		virtual UObject* CommitAsset(const FString& AssetPath) = 0;

		/**
		* Clear all assets from the store
		*/
		virtual void ClearAssets() = 0;

	};

	/** asset store to managed creation and storage of assets during the evaluation of the Dataflow graph */
	struct FContextAssetStore: public FGCObject
	{
	public:
		/**
		* Create an new asset to be commited later ( when the terminal nodes are evaluated )
		* The return UObject is an object own by the transient package
		* When commited, the asset will be duplicated to a final package matching AssetPath
		*/
		DATAFLOWCORE_API UObject* AddAsset(const FString& AssetPath, const UClass* AssetClass);

		/**
		* Commit the asset matching the AssetPath 
		* If such asset was added previously this will duplicate it and save it to a package matching AssetPath
		* @return the newly created persistent asset corresponding to AssetPath
		*/
		DATAFLOWCORE_API UObject* CommitAsset(const FString& AssetPath);

		/**
		* Clear all assets from the store 
		*/
		DATAFLOWCORE_API void ClearAssets();

		//~ Begin FGCObject interface
		DATAFLOWCORE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		DATAFLOWCORE_API virtual FString GetReferencerName() const override { return TEXT("FContextAssetStore"); }
		//~ End FGCObject interface

	private:
		TMap<FString, TObjectPtr<UObject>> Assets;
	};

}


