// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Containers/Array.h"
#include "SolverSerializer.h"
#include "Serialization/Archive.h"

namespace Chaos
{
	struct UE_INTERNAL FSerializedMultiPhysicsState
	{
		FSerializedMultiPhysicsState()
		{
		}

		FSerializedMultiPhysicsState(ESerializedDataContext DataContext)
		{
			Header.DataContext = DataContext;
		}

		CHAOS_API void ReadElementDataIntoBuffer(FSerializedDataBuffer& TargetBuffer);

		template<typename ElementType>
		void AppendDataFromElement(ElementType& InElement)
		{
			FDataEntryTag DataTag;
			DataTag.DataOffset = GetSize();
				
			InElement.SerializeState(MigratedStateAsBytes, Header.DataContext);

			DataTag.DataSize = GetSize() - DataTag.DataOffset;

			Header.DataTagPerElementIndex.Emplace(DataTag);
		}

		CHAOS_API void Serialize(FArchive& Ar);

		int32 GetSize() const
		{
			return MigratedStateAsBytes.GetSize();
		}

	private:

		FSerializedDataBuffer MigratedStateAsBytes;

		struct FDataEntryTag
		{
			int32 DataOffset = INDEX_NONE;
			int32 DataSize = INDEX_NONE;

			friend FArchive& operator<<(FArchive& Ar, FDataEntryTag& Data)
			{
				Ar << Data.DataOffset;
				Ar << Data.DataSize;
				return Ar;
			}

			bool IsValid() const
			{
				return DataOffset != INDEX_NONE && DataSize != INDEX_NONE;
			}
		};
	public:
		struct FHeader
		{
			ESerializedDataContext DataContext = Chaos::ESerializedDataContext::Invalid;
			int32 NumBodies = 0;
			int32 NumConstraints = 0;

			TArray<FDataEntryTag> DataTagPerElementIndex;
				
			friend FArchive& operator<<(FArchive& Ar, FHeader& Data)
			{
				Ar << Data.DataContext;
				Ar << Data.NumBodies;
				Ar << Data.NumConstraints;
				Ar << Data.DataTagPerElementIndex;

				return Ar;
			}

			bool IsValid() const
			{
				return DataContext != ESerializedDataContext::Invalid && NumBodies + NumConstraints == DataTagPerElementIndex.Num();
			}
		};

		void SetNumOfBodies(int32 NumBodies)
		{
			Header.NumBodies = NumBodies;
		}

		void SetNumOfConstraints(int32 NumConstraints)
		{
			Header.NumConstraints = NumConstraints;
		}

		const FHeader& GetHeader() const
		{
			return Header;
		}

	private:
		FHeader Header;
		int32 CurrentReadElementIndex = 0;
	};
}


