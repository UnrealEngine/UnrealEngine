// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

template<typename T> class TManagedArray;
struct FManagedArrayCollection;

namespace UE::Chaos::OutfitAsset
{
	namespace Private
	{
		struct FOutfitCollection;
	}

	/**
	 * Cloth outfit collection facade.
	 * Const access (read only) version.
	 */
	class FCollectionOutfitConstFacade
	{
	public:
		CHAOSOUTFITASSETENGINE_API explicit FCollectionOutfitConstFacade(const TSharedRef<const FManagedArrayCollection>& InManagedArrayCollection);
		CHAOSOUTFITASSETENGINE_API explicit FCollectionOutfitConstFacade(const FManagedArrayCollection& InManagedArrayCollection);

		FCollectionOutfitConstFacade() = delete;
		FCollectionOutfitConstFacade(const FCollectionOutfitConstFacade&) = delete;
		FCollectionOutfitConstFacade& operator=(const FCollectionOutfitConstFacade&) = delete;
		FCollectionOutfitConstFacade(FCollectionOutfitConstFacade&&) = default;
		FCollectionOutfitConstFacade& operator=(FCollectionOutfitConstFacade&&) = default;
		CHAOSOUTFITASSETENGINE_API virtual ~FCollectionOutfitConstFacade();

		/** Return whether the facade is defined on the collection. */
		CHAOSOUTFITASSETENGINE_API bool IsValid() const;

		/** Return the sized outfits GUID, one per sized outfit which can contain different sized outfits. */
		CHAOSOUTFITASSETENGINE_API TArray<FGuid> GetOutfitGuids() const;

		/** Return all unique body part skeletal meshes used by this outfit. */
		CHAOSOUTFITASSETENGINE_API TArray<FString> GetOutfitBodyPartsSkeletalMeshes() const;

		/** Return the body size available for the specified outfit GUID. */
		CHAOSOUTFITASSETENGINE_API TArray<int32> GetOutfitBodySizes(const FGuid& Guid) const;

		/** Return the name of the original asset making up the specified outfit body size. */
		CHAOSOUTFITASSETENGINE_API const FString& GetOutfitName(const FGuid& Guid, const int32 BodySize) const;

		/** Return the outfit pieces making up the specified outfit body size. */
		CHAOSOUTFITASSETENGINE_API TMap<FGuid, FString> GetOutfitPieces(const FGuid& Guid, const int32 BodySize) const;

		/** Return the number of body sizes. */
		CHAOSOUTFITASSETENGINE_API int32 GetNumBodySizes() const;

		/** Return whether this body size already exist. */
		CHAOSOUTFITASSETENGINE_API bool HasBodySize(const FString& Name) const;

		/** Return the specified body size name which is unique. */
		CHAOSOUTFITASSETENGINE_API const FString& GetBodySizeName(const int32 BodySize) const;

		/** Return the body part skeletal meshes path name for the specified body size. */
		CHAOSOUTFITASSETENGINE_API TConstArrayView<FString> GetBodySizeBodyPartsSkeletalMeshes(const int32 BodySize) const;

		/** Return the body part skeletal meshes path name for the specified body size. */
		CHAOSOUTFITASSETENGINE_API TMap<FString, float> GetBodySizeMeasurements(const int32 BodySize) const;


	protected:
		const Private::FOutfitCollection* GetOutfitCollection() const { return OutfitCollection.Get(); }

		TUniquePtr<const Private::FOutfitCollection> OutfitCollection;
		TSharedPtr<const FManagedArrayCollection> ManagedArrayCollection;  // Only used to keep the shared ref alive
	};

	/**
	 * Cloth outfit collection facade.
	 * Non-const access (read/write) version.
	 */
	class FCollectionOutfitFacade final : public FCollectionOutfitConstFacade
	{
	public:
		CHAOSOUTFITASSETENGINE_API explicit FCollectionOutfitFacade(const TSharedRef<FManagedArrayCollection>& InManagedArrayCollection);
		CHAOSOUTFITASSETENGINE_API explicit FCollectionOutfitFacade(FManagedArrayCollection& InManagedArrayCollection);
	
		FCollectionOutfitFacade() = delete;
		FCollectionOutfitFacade(const FCollectionOutfitFacade&) = delete;
		FCollectionOutfitFacade& operator=(const FCollectionOutfitFacade&) = delete;
		FCollectionOutfitFacade(FCollectionOutfitFacade&&) = default;
		FCollectionOutfitFacade& operator=(FCollectionOutfitFacade&&) = default;
		CHAOSOUTFITASSETENGINE_API virtual ~FCollectionOutfitFacade() override;

		/** Add the Selection attributes to the underlying collection. */
		CHAOSOUTFITASSETENGINE_API void DefineSchema();

		/**
		 * Add a new body size and returns its index.
		 * Any pre-existing sizes data will be replaced.
		 */
		CHAOSOUTFITASSETENGINE_API int32 AddBodySize(
			const FString& Name,
			const TConstArrayView<FString> BodyPartsSkeletalMeshes,
			const TMap<FString, float>& Measurements);

		/**
		 * Add a new sized outfit under the specified outfit GUID.
		 * Any pre-existing sizes data will be replaced.
		 */
		CHAOSOUTFITASSETENGINE_API void AddOutfit(
			const FGuid& Guid,
			const int32 BodySize,
			const FString& Name,
			const TMap<FGuid, FString>& Pieces);

		/**
		 * Append an existing outfit facade to this collection.
		 * Any pre-existing sizes data will be replaced.
		 */
		CHAOSOUTFITASSETENGINE_API void Append(const FCollectionOutfitConstFacade& Other);

		/**
		 * Append an existing outfit facade to this collection.
		 * Any pre-existing sizes data will be replaced.
		 */
		void Append(const FManagedArrayCollection& InManagedArrayCollection)
		{
			FCollectionOutfitConstFacade Other(InManagedArrayCollection);
			Append(Other);
		}

	private:
		Private::FOutfitCollection* GetOutfitCollection() { return const_cast<Private::FOutfitCollection*>(OutfitCollection.Get()); }
	};
}
