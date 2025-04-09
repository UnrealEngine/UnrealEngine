// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/CollectionOutfitFacade.h"
#include "ChaosOutfitAsset/BodyUserData.h"
#include "ChaosOutfitAsset/OutfitAssetPrivate.h"
#include "ChaosOutfitAsset/OutfitCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#define LOCTEXT_NAMESPACE "CollectionOutfitFacade"

namespace UE::Chaos::OutfitAsset
{
	namespace Private
	{
		// Utility class to transfer const access from the pointer to the pointed data
		template<typename T>
		class TConstPreservingPointer
		{
		public:
			TConstPreservingPointer(T* const InPtr = nullptr) : Ptr(InPtr) {}
			TConstPreservingPointer(const TConstPreservingPointer&) = delete;  // Non copyable as to preserve the source const access
			TConstPreservingPointer& operator=(const TConstPreservingPointer&) = delete;
			TConstPreservingPointer& operator=(T* const InPtr)
			{
				Ptr = InPtr;
				return *this;
			}
			bool IsValid() const
			{
				return Ptr != nullptr;
			}
			operator bool() const
			{
				return IsValid();
			}
			const T* operator->() const
			{
				return Ptr;
			}
			const T& operator*() const
			{
				return *Ptr;
			}
			T* operator->()
			{
				return Ptr;
			}
			T& operator*()
			{
				check(IsValid());
				return *Ptr;
			}
		private:
			T* Ptr = nullptr;
		};

		template<typename T>
		using TManagedArrayPtr = TConstPreservingPointer<TManagedArray<T>>;

		// Outfit collection schema implementation
		struct FOutfitCollection
		{
			FManagedArrayCollection& ManagedArrayCollection;

			struct
			{
				TManagedArrayPtr<FGuid> Guid;  // Outfit guid to distinguish between separated sized outfit merged into a single outfit
				TManagedArrayPtr<int32> BodySize;  // Body size index in the BodySizes table
				TManagedArrayPtr<FString> Name;  // Name of the source asset making this outfit size
				TManagedArrayPtr<int32> PiecesStart;  // Outfit piece start index in the Pieces table
				TManagedArrayPtr<int32> PiecesCount;  // Number of outfit pieces for this outfit
			} Outfits;

			struct
			{
				TManagedArrayPtr<FGuid> Guid;  // Outfit Piece GUID (same as FChaosOutfitPiece::Guid), in case the name is duplicated
				TManagedArrayPtr<FString> Name;  // Outfit Piece Name (for debugging, same as FChaosOutfitPiece::Name)
			} Pieces;

			struct
			{
				TManagedArrayPtr<FString> Name;  // Name of this body size
				TManagedArrayPtr<int32> BodyPartsStart;  // Body part start index in the BodyParts table
				TManagedArrayPtr<int32> BodyPartsCount;  // Number of body parts for this body size
			} BodySizes;

			struct
			{
				TManagedArrayPtr<FString> SkeletalMesh;  // Body parts skeletal mesh (several per sizes, e.g. body, head)
			} BodyParts;

			struct
			{
				TManagedArrayPtr<FString> Name;  // Measurements name (several per sizes, e.g. one for Height, Waist, ...etc.)
			} Measurements;

			explicit FOutfitCollection(FManagedArrayCollection& InManagedArrayCollection)
				: ManagedArrayCollection(InManagedArrayCollection)
			{
				using namespace OutfitCollection;
				Outfits.Guid = ManagedArrayCollection.FindAttribute<FGuid>(Attribute::Outfits::Guid, Group::Outfits);
				Outfits.BodySize = ManagedArrayCollection.FindAttribute<int32>(Attribute::Outfits::BodySize, Group::Outfits);
				Outfits.Name = ManagedArrayCollection.FindAttribute<FString>(Attribute::Outfits::Name, Group::Outfits);
				Outfits.PiecesStart = ManagedArrayCollection.FindAttribute<int32>(Attribute::Outfits::PiecesStart, Group::Outfits);
				Outfits.PiecesCount = ManagedArrayCollection.FindAttribute<int32>(Attribute::Outfits::PiecesCount, Group::Outfits);
				Pieces.Guid = ManagedArrayCollection.FindAttribute<FGuid>(Attribute::Pieces::Guid, Group::Pieces);
				Pieces.Name = ManagedArrayCollection.FindAttribute<FString>(Attribute::Pieces::Name, Group::Pieces);
				BodySizes.Name = ManagedArrayCollection.FindAttribute<FString>(Attribute::BodySizes::Name, Group::BodySizes);
				BodySizes.BodyPartsStart = ManagedArrayCollection.FindAttribute<int32>(Attribute::BodySizes::BodyPartsStart, Group::BodySizes);
				BodySizes.BodyPartsCount = ManagedArrayCollection.FindAttribute<int32>(Attribute::BodySizes::BodyPartsCount, Group::BodySizes);
				BodyParts.SkeletalMesh = ManagedArrayCollection.FindAttribute<FString>(Attribute::BodyParts::SkeletalMesh, Group::BodyParts);
				Measurements.Name = ManagedArrayCollection.FindAttribute<FString>(Attribute::Measurements::Name, Group::Measurements);
			}

			bool IsValid() const
			{
				using namespace OutfitCollection;
				return
					Outfits.Guid &&
					Outfits.BodySize &&
					Outfits.Name &&
					Outfits.PiecesStart &&
					Outfits.PiecesCount &&
					Pieces.Guid &&
					Pieces.Name &&
					BodySizes.Name &&
					BodySizes.BodyPartsStart &&
					BodySizes.BodyPartsCount &&
					BodyParts.SkeletalMesh &&
					Measurements.Name;
			}

			void DefineSchema()
			{
				using namespace OutfitCollection;
				Outfits.Guid = &ManagedArrayCollection.AddAttribute<FGuid>(Attribute::Outfits::Guid, Group::Outfits);
				Outfits.BodySize = &ManagedArrayCollection.AddAttribute<int32>(Attribute::Outfits::BodySize, Group::Outfits, Group::BodySizes);
				Outfits.Name = &ManagedArrayCollection.AddAttribute<FString>(Attribute::Outfits::Name, Group::Outfits);
				Outfits.PiecesStart = &ManagedArrayCollection.AddAttribute<int32>(Attribute::Outfits::PiecesStart, Group::Outfits, Group::Pieces);
				Outfits.PiecesCount = &ManagedArrayCollection.AddAttribute<int32>(Attribute::Outfits::PiecesCount, Group::Outfits);
				Pieces.Guid = &ManagedArrayCollection.AddAttribute<FGuid>(Attribute::Pieces::Guid, Group::Pieces);
				Pieces.Name = &ManagedArrayCollection.AddAttribute<FString>(Attribute::Pieces::Name, Group::Pieces);
				BodySizes.Name = &ManagedArrayCollection.AddAttribute<FString>(Attribute::BodySizes::Name, Group::BodySizes);
				BodySizes.BodyPartsStart = &ManagedArrayCollection.AddAttribute<int32>(Attribute::BodySizes::BodyPartsStart, Group::BodySizes, Group::BodyParts);
				BodySizes.BodyPartsCount = &ManagedArrayCollection.AddAttribute<int32>(Attribute::BodySizes::BodyPartsCount, Group::BodySizes);
				BodyParts.SkeletalMesh = &ManagedArrayCollection.AddAttribute<FString>(Attribute::BodyParts::SkeletalMesh, Group::BodyParts);
				Measurements.Name = &ManagedArrayCollection.AddAttribute<FString>(Attribute::Measurements::Name, Group::Measurements);
			}
		};
	}  // namespace Private

	FCollectionOutfitConstFacade::FCollectionOutfitConstFacade(const TSharedRef<const FManagedArrayCollection>& InManagedArrayCollection)
		: OutfitCollection(MakeUnique<const Private::FOutfitCollection>(const_cast<FManagedArrayCollection&>(InManagedArrayCollection.Get())))
		, ManagedArrayCollection(InManagedArrayCollection.ToSharedPtr())
	{}

	FCollectionOutfitConstFacade::FCollectionOutfitConstFacade(const FManagedArrayCollection& InManagedArrayCollection)
		: OutfitCollection(MakeUnique<const Private::FOutfitCollection>(const_cast<FManagedArrayCollection&>(InManagedArrayCollection)))
	{}

	FCollectionOutfitConstFacade::~FCollectionOutfitConstFacade() = default;

	bool FCollectionOutfitConstFacade::IsValid() const
	{
		return GetOutfitCollection()->IsValid();
	}

	TArray<FGuid> FCollectionOutfitConstFacade::GetOutfitGuids() const
	{
		check(IsValid());
		TArray<FGuid> OutfitGuids;
		OutfitGuids.Reserve(GetOutfitCollection()->Outfits.Guid->Num());
		for (const FGuid& Guid : *GetOutfitCollection()->Outfits.Guid)
		{
			OutfitGuids.AddUnique(Guid);
		}
		return OutfitGuids;
	}

	TArray<FString> FCollectionOutfitConstFacade::GetOutfitBodyPartsSkeletalMeshes() const
	{
		check(IsValid());
		TArray<FString> BodyParts;
		BodyParts.Reserve(GetOutfitCollection()->BodyParts.SkeletalMesh->Num());
		for (const FString& SkeletalMesh : (*GetOutfitCollection()->BodyParts.SkeletalMesh))
		{
			BodyParts.AddUnique(SkeletalMesh);
		}
		return BodyParts;
	}

	TArray<int32> FCollectionOutfitConstFacade::GetOutfitBodySizes(const FGuid& Guid) const
	{
		check(IsValid());
		const int32 NumOutfits = GetOutfitCollection()->Outfits.Guid->Num();
		TArray<int32> OutfitBodySizes;
		OutfitBodySizes.Reserve(NumOutfits);
		for (int32 OutfitIndex = 0; OutfitIndex < NumOutfits; ++OutfitIndex)
		{
			if ((*GetOutfitCollection()->Outfits.Guid)[OutfitIndex] == Guid)
			{
				OutfitBodySizes.Add((*GetOutfitCollection()->Outfits.BodySize)[OutfitIndex]);
			}
		}
		return OutfitBodySizes;
	}

	const FString& FCollectionOutfitConstFacade::GetOutfitName(const FGuid& Guid, const int32 BodySize) const
	{
		for (int32 OutfitIndex = 0; OutfitIndex < GetOutfitCollection()->Outfits.Guid->Num(); ++OutfitIndex)
		{
			if ((*GetOutfitCollection()->Outfits.Guid)[OutfitIndex] == Guid &&
				(*GetOutfitCollection()->Outfits.BodySize)[OutfitIndex] == BodySize)
			{
				return (*GetOutfitCollection()->Outfits.Name)[OutfitIndex];
			}
		}
		static const FString EmptyString;
		return EmptyString;
	}

	TMap<FGuid, FString> FCollectionOutfitConstFacade::GetOutfitPieces(const FGuid& Guid, const int32 BodySize) const
	{
		check(IsValid());

		auto GetOutfitPiecesRange = [this](const FGuid& Guid, const int32 BodySize) -> FIntVector2
			{
				for (int32 OutfitIndex = 0; OutfitIndex < GetOutfitCollection()->Outfits.Guid->Num(); ++OutfitIndex)
				{
					if ((*GetOutfitCollection()->Outfits.Guid)[OutfitIndex] == Guid &&
						(*GetOutfitCollection()->Outfits.BodySize)[OutfitIndex] == BodySize)
					{
						return FIntVector2(
							(*GetOutfitCollection()->Outfits.PiecesStart)[OutfitIndex],
							(*GetOutfitCollection()->Outfits.PiecesCount)[OutfitIndex]);
					}
				}
				return FIntVector2(INDEX_NONE, 0);
			};

		const FIntVector2 Range = GetOutfitPiecesRange(Guid, BodySize);
		const int32 PiecesStart = Range[0];
		const int32 PiecesCount = Range[1];
		const TConstArrayView<FGuid> Guids =
			PiecesCount &&
			GetOutfitCollection()->Pieces.Guid->IsValidIndex(PiecesStart) &&
			GetOutfitCollection()->Pieces.Guid->IsValidIndex(PiecesStart + PiecesCount - 1) ?
			TConstArrayView<FGuid>(GetOutfitCollection()->Pieces.Guid->GetData() + PiecesStart, PiecesCount) :
			TConstArrayView<FGuid>();
		const TConstArrayView<FString> Names =
			PiecesCount &&
			GetOutfitCollection()->Pieces.Name->IsValidIndex(PiecesStart) &&
			GetOutfitCollection()->Pieces.Name->IsValidIndex(PiecesStart + PiecesCount - 1) ?
			TConstArrayView<FString>(GetOutfitCollection()->Pieces.Name->GetData() + PiecesStart, PiecesCount) :
			TConstArrayView<FString>();
		check(Guids.Num() == Names.Num());

		TMap<FGuid, FString> OutfitPieces;
		OutfitPieces.Reserve(Guids.Num());
		for (int32 Index = 0; Index < Guids.Num(); ++Index)
		{
			OutfitPieces.Emplace(Guids[Index], Names[Index]);
		}
		return OutfitPieces;
	}

	int32 FCollectionOutfitConstFacade::GetNumBodySizes() const
	{
		check(IsValid());
		return GetOutfitCollection()->BodySizes.Name->Num();
	}

	bool FCollectionOutfitConstFacade::HasBodySize(const FString& Name) const
	{
		check(IsValid());
		return GetOutfitCollection()->BodySizes.Name->Find(Name) != INDEX_NONE;
	}

	const FString& FCollectionOutfitConstFacade::GetBodySizeName(int32 BodySize) const
	{
		check(IsValid());
		static const FString EmptyString;
		return GetOutfitCollection()->BodySizes.Name->IsValidIndex(BodySize) ?
			(*GetOutfitCollection()->BodySizes.Name)[BodySize] : EmptyString;
	}

	TConstArrayView<FString> FCollectionOutfitConstFacade::GetBodySizeBodyPartsSkeletalMeshes(int32 BodySize) const
	{
		check(IsValid());
		if (GetOutfitCollection()->BodySizes.Name->IsValidIndex(BodySize))
		{
			const int32 BodyPartsStart = (*GetOutfitCollection()->BodySizes.BodyPartsStart)[BodySize];
			const int32 BodyPartsCount = (*GetOutfitCollection()->BodySizes.BodyPartsCount)[BodySize];
			if (BodyPartsCount &&
				GetOutfitCollection()->BodyParts.SkeletalMesh->IsValidIndex(BodyPartsStart) &&
				GetOutfitCollection()->BodyParts.SkeletalMesh->IsValidIndex(BodyPartsStart + BodyPartsCount - 1))
			{
				return TConstArrayView<FString>(GetOutfitCollection()->BodyParts.SkeletalMesh->GetData() + BodyPartsStart, BodyPartsCount);
			}
		}
		return TConstArrayView<FString>();
	}

	TMap<FString, float> FCollectionOutfitConstFacade::GetBodySizeMeasurements(const int32 BodySize) const
	{
		using namespace OutfitCollection;
		check(IsValid());
		TMap<FString, float> Measurements;
		if (GetOutfitCollection()->BodySizes.Name->IsValidIndex(BodySize))
		{
			const FName Name((*GetOutfitCollection()->BodySizes.Name)[BodySize]);
			if (const TManagedArray<float>* Values = GetOutfitCollection()->ManagedArrayCollection.FindAttributeTyped<float>(Name, Group::Measurements))
			{
				const int32 NumMeasurements = GetOutfitCollection()->Measurements.Name->Num();
				Measurements.Reserve(NumMeasurements);
				for (int32 Index = 0; Index < NumMeasurements; ++Index)
				{
					Measurements.Emplace((*GetOutfitCollection()->Measurements.Name)[Index], (*Values)[Index]);
				}
			}
		}
		return Measurements;
	}

	FCollectionOutfitFacade::FCollectionOutfitFacade(const TSharedRef<FManagedArrayCollection>& ManagedArrayCollection) :
		FCollectionOutfitConstFacade(ManagedArrayCollection)
	{
	}

	FCollectionOutfitFacade::FCollectionOutfitFacade(FManagedArrayCollection& InManagedArrayCollection)
		: FCollectionOutfitConstFacade(InManagedArrayCollection)
	{
	}

	FCollectionOutfitFacade::~FCollectionOutfitFacade() = default;

	void FCollectionOutfitFacade::DefineSchema()
	{
		GetOutfitCollection()->DefineSchema();
		check(IsValid());
	}

	int32 FCollectionOutfitFacade::AddBodySize(const FString& Name, const TConstArrayView<FString> BodyPartsSkeletalMeshes, const TMap<FString, float>& Measurements)
	{
		using namespace OutfitCollection;
		check(IsValid());

		int32 BodySize = GetOutfitCollection()->BodySizes.Name->Find(Name);
		if (BodySize == INDEX_NONE)
		{
			BodySize = GetOutfitCollection()->ManagedArrayCollection.AddElements(1, OutfitCollection::Group::BodySizes);
			(*GetOutfitCollection()->BodySizes.Name)[BodySize] = Name;
		}
		// Add or replace body parts
		int32& BodyPartsCount = (*GetOutfitCollection()->BodySizes.BodyPartsCount)[BodySize];
		int32& BodyPartsStart = (*GetOutfitCollection()->BodySizes.BodyPartsStart)[BodySize];
		if (BodyPartsCount && BodyPartsStart != INDEX_NONE)
		{
			GetOutfitCollection()->ManagedArrayCollection.RemoveElements(OutfitCollection::Group::BodyParts, BodyPartsCount, BodyPartsStart);
		}

		BodyPartsCount = BodyPartsSkeletalMeshes.Num();
		if (BodyPartsCount)
		{
			BodyPartsStart = GetOutfitCollection()->ManagedArrayCollection.AddElements(BodyPartsCount, Group::BodyParts);
			for (int32 Index = 0; Index < BodyPartsCount; ++Index)
			{
				(*GetOutfitCollection()->BodyParts.SkeletalMesh)[BodyPartsStart + Index] = BodyPartsSkeletalMeshes[Index];
			}
		}
		else
		{
			check(BodyPartsStart == INDEX_NONE);
		}

		// Add or replace body size measurements
		const FName AttributeName(Name);
		TManagedArray<float>* Values = GetOutfitCollection()->ManagedArrayCollection.FindAttributeTyped<float>(AttributeName, Group::Measurements);
		if (!Values)
		{
			Values = &GetOutfitCollection()->ManagedArrayCollection.AddAttribute<float>(AttributeName, Group::Measurements);
		}
		else
		{
			// Clear all existing measurements
			Values->Fill(UChaosOutfitAssetBodyUserData::InvalidMeasurement);
		}
		for (const TPair<FString, float>& Measurement : Measurements)
		{
			int32 Index = GetOutfitCollection()->Measurements.Name->Find(Measurement.Key);
			if (Index == INDEX_NONE)
			{
				// Add missing key
				Index = GetOutfitCollection()->ManagedArrayCollection.AddElements(1, OutfitCollection::Group::Measurements);
				(*GetOutfitCollection()->Measurements.Name)[Index] = Measurement.Key;
			}
			(*Values)[Index] = Measurement.Value;
		}

		return BodySize;
	}

	void FCollectionOutfitFacade::AddOutfit(const FGuid& Guid, const int32 BodySize, const FString& Name, const TMap<FGuid, FString>& Pieces)
	{
		using namespace OutfitCollection;
		check(IsValid());

		auto FindOutfitIndex = [this](const FGuid& Guid, const int32 BodySize) -> int32
			{
				for (int32 Index = 0; Index < GetOutfitCollection()->Outfits.Guid->Num(); ++Index)
				{
					if ((*GetOutfitCollection()->Outfits.Guid)[Index] == Guid &&
						(*GetOutfitCollection()->Outfits.BodySize)[Index] == BodySize)
					{
						return Index;
					}
				}
				return INDEX_NONE;
			};

		int32 OutfitIndex = FindOutfitIndex(Guid, BodySize);
		if (OutfitIndex == INDEX_NONE)
		{
			OutfitIndex = GetOutfitCollection()->ManagedArrayCollection.AddElements(1, OutfitCollection::Group::Outfits);
			(*GetOutfitCollection()->Outfits.Guid)[OutfitIndex] = Guid;
			(*GetOutfitCollection()->Outfits.BodySize)[OutfitIndex] = BodySize;
		}
		// Add or replace name
		(*GetOutfitCollection()->Outfits.Name)[OutfitIndex] = Name;

		// Add or replace pieces
		int32& PiecesCount = (*GetOutfitCollection()->Outfits.PiecesCount)[OutfitIndex];
		int32& PiecesStart = (*GetOutfitCollection()->Outfits.PiecesStart)[OutfitIndex];
		if (PiecesStart && PiecesCount != INDEX_NONE)
		{
			GetOutfitCollection()->ManagedArrayCollection.RemoveElements(OutfitCollection::Group::Pieces, PiecesCount, PiecesStart);
		}
		PiecesCount = Pieces.Num();
		if (PiecesCount)
		{
			PiecesStart = GetOutfitCollection()->ManagedArrayCollection.AddElements(PiecesCount, Group::Pieces);
			int32 Index = PiecesStart;
			for (const TPair<FGuid, FString>& Piece : Pieces)
			{
				(*GetOutfitCollection()->Pieces.Guid)[Index] = Piece.Key;
				(*GetOutfitCollection()->Pieces.Name)[Index] = Piece.Value;
				++Index;
			}
		}
		else
		{
			check(PiecesStart == INDEX_NONE);
		}
	}

	void FCollectionOutfitFacade::Append(const FCollectionOutfitConstFacade& Other)
	{
		check(IsValid());
		if (!Other.IsValid())
		{
			return;
		}

		// Merge body sizes
		const int32 NumBodySizes = Other.GetNumBodySizes();
		TArray<int32> RemappedBodySize;
		RemappedBodySize.SetNumUninitialized(NumBodySizes);
		for (int32 BodySize = 0; BodySize < NumBodySizes; ++BodySize)
		{
			UE_CLOG(HasBodySize(Other.GetBodySizeName(BodySize)), LogChaosOutfitAsset, Display,
				TEXT("Outfit Collection Append operation caused body size [%s] to be replaced."), *Other.GetBodySizeName(BodySize));

			// Add or replace the named body size
			RemappedBodySize[BodySize] = AddBodySize(
				Other.GetBodySizeName(BodySize),
				Other.GetBodySizeBodyPartsSkeletalMeshes(BodySize),
				Other.GetBodySizeMeasurements(BodySize));
		}

		// Merge sized outfits
		for (const FGuid& Guid : Other.GetOutfitGuids())
		{
			for (const int32 BodySize : Other.GetOutfitBodySizes(Guid))
			{
				AddOutfit(
					Guid,
					RemappedBodySize[BodySize],
					Other.GetOutfitName(Guid, RemappedBodySize[BodySize]),
					Other.GetOutfitPieces(Guid, RemappedBodySize[BodySize]));
			}
		}
	}
}	// namespace UE::Chaos::OutfitAsset

#undef LOCTEXT_NAMESPACE
